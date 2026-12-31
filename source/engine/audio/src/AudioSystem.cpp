#include <jettison/audio/AudioSystem.h>

#include "ClockedMusic.h"
#include "Decibels.h"
#include "DuckNode.h"
#include "EchoNode.h"
#include "JackClient.h"
#include "LiveInputNode.h"
#include "MiniaudioAllocator.h"
#include "MixClock.h"
#include "ModesNode.h"
#include "MuffleFilter.h"
#include "PitchResampler.h"
#include "ReflectionNode.h"
#include "RoomNode.h"

#include <jettison/acoustics/Ears.h>
#include <jettison/audio/EventSounds.h>
#include <jettison/audio/SoundRanks.h>
#include <jettison/audio/Structures.h>
#include <jettison/core/Assert.h>
#include <jettison/core/Bytes.h>
#include <jettison/core/Log.h>
#include <jettison/reflect/Reflect.h>
#include <jettison/time/MusicClock.h>
#include <jettison/vfs/FileSystem.h>

#include <miniaudio.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <format>
#include <iterator>
#include <limits>
#include <map>
#include <numbers>
#include <optional>
#include <ranges>
#include <span>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <vector>

namespace Jettison::Audio
{
namespace
{
constexpr Core::Category kAudio{"audio"};

// Frames mixed between two passes over the resource manager's jobs when there is no device, and so
// no job thread: well under a page of a streamed sound (miniaudio's are a second), so the next page
// is always decoded before the mix reaches it.
constexpr std::size_t kMixChunkFrames = 1024;
static_assert(kMixChunkFrames <= LiveInputNode::kMostFrames);

// The loudest a bus or the rooms are set to: 12 dB over as the sounds were made.
constexpr float kMostVolume = 4.0f;

// How long a bus or a sound takes to reach a volume it is set to, by miniaudio's smoothing: long enough
// that a step to silence does not click, short enough to be heard as at once.
constexpr std::uint32_t kVolumeEaseMilliseconds = 50;
constexpr std::uint32_t kMillisecondsPerSecond = 1000;
constexpr std::uint32_t kVolumeEaseFrames = kMixRate * kVolumeEaseMilliseconds / kMillisecondsPerSecond;

// How long a sound that cannot be heard is mixed on before it rests: its ease to silence, and as long
// again for a buffer that was being mixed as that began.
constexpr ma_uint64 kUnheardFrames = ma_uint64{2} * kVolumeEaseFrames;

// The least a sound may add to the mix, at its loudest from here on, before it rests: 60 dB under full,
// which a quiet room's own noise covers where kFaintestHeard, 20 dB over it, is still there to be
// heard.
constexpr float kFaintestMixed = 0.001f;

// How long after it has changed rank a sound may not rise: so none goes up and down, which would be
// heard as pumping, where one fall after another is one fade.
constexpr ma_uint64 kRankHoldFrames = kMixRate;

// How finely it is known how loud the rest of a file is: a tenth of a second.
constexpr std::size_t kLoudnessFrames = kMixRate / 10;

// How far past its falloff's maxDistance a sound is gone, as a share of that distance.
constexpr float kGonePast = 0.25f;

// The pitches a sound may be set to: miniaudio's resampler interpolates between samples and filters
// nothing, so further than this there is little of the sound left to hear.
constexpr float kMinPitch = 0.125f;
constexpr float kMaxPitch = 8.0f;

// Metres a second, in air at 20 degrees.
constexpr double kSpeedOfSound = 343.0;

// The most Doppler shifts a pitch, up or down: an octave. What closes at half the speed of sound or
// more is heard so, since past it the true shift runs away, and faster than sound has none.
constexpr double kMaxDopplerPitch = 2.0;

// How muffled a sound is that comes round a corner, for each right angle its way turns in all, and at
// most, however it winds: some 4 dB down and dull over 4 kHz for the first.
constexpr float kMufflePerRightAngle = 0.6f;
constexpr float kMostTurnMuffle = 0.9f;

// How far a way turns before the wall is wholly between: less, and part of the sound still comes
// straight by the door, 15 degrees.
constexpr double kPastWall = std::numbers::pi / 12.0;

// Of what comes by the door and what comes through the wall, the louder has the sound's place and its
// dullness: all but by itself where it is 6 dB over the other, as the ear has it.
constexpr double kLouderCounts = 4.0;

// How a sound's share of the room (MuffleNode::send) eases: two thirds of the way in 10 ms, and
// the least two shares are told apart by.
constexpr std::uint32_t kSendEaseMilliseconds = 10;
constexpr float kSendEase =
    static_cast<float>(kMillisecondsPerSecond) / (kMixRate * kSendEaseMilliseconds);
constexpr float kLeastSend = 1e-4f;

// The least a sound's distance is taken to let through: 100 dB down, further than any is mixed.
constexpr float kLeastLet = 1e-5f;

// How far an echo's delay may be from what it is held at, a millisecond, and how long it takes to be
// crossed to another as the listener goes.
constexpr std::uint32_t kEchoStepFrames = kMixRate / 1000;
constexpr std::uint32_t kEchoCrossFrames = kMixRate / 20;

// The faintest echo heard, 50 dB under the sound as it is close to, over the open air's quiet. And how
// much longer an echo's way must be than the sound's own to be told from it, and to be heard in full:
// some 35 and 50 ms.
constexpr float kFaintestEcho = 0.003f;
constexpr double kLeastEchoMetres = 12.0;
constexpr double kFullEchoMetres = 17.0;

// How much louder an echo is heard than what its face sends back, judged by ear.
constexpr float kEchoLevel = 2.0f;

// How much louder one that has its first reflections heard counts than one that comes for its place, 3
// dB, so that two much alike do not take turns.
constexpr float kReflectedKept = std::numbers::sqrt2_v<float>;

// The most of its ring's energy a sound's first reflections have. By a wall they would be as loud as
// the sound, and over a ring that is set by ear they would be the louder part of the place.
constexpr float kMostGiven = 0.5f;

// Reflections so many frames apart, a millisecond, add up as two sounds do, and nearer ones the more as
// one: those of the middle of a room, all at once, are as loud as six would be.
constexpr float kTogetherFrames = kMixRate / 1000.0f;

// Nearer than this a sound is as loud as it is there: in metres, for one the listener holds or makes.
constexpr double kNearestStraight = 1.0;

// How much later a sound is by its bus, whose resampler holds a frame, than what goes round that.
constexpr float kBusFrames = 1.0f;

// Over how much of the longest delay there is a reflection goes to nothing.
constexpr float kFarReflection = 0.25f;


std::uint32_t AbsDifference(std::uint32_t a, std::uint32_t b)
{
	return a > b ? a - b : b - a;
}


// How loud a sound from a side is in the left and in the right, by how far it is to the right, from -1
// to 1: as strong in all from any, and as itself in both from ahead.
std::array<float, kMixChannels> SidesOf(double right)
{
	const double turn = (right + 1.0) * std::numbers::pi / 4.0;
	return {
	    static_cast<float>(std::numbers::sqrt2 * std::cos(turn)),
	    static_cast<float>(std::numbers::sqrt2 * std::sin(turn))};
}


// Nearer than the first of these to the listener's eyes a sound is within the head, with no side to it,
// and from the second on, in metres, wholly to one, by headphones.
constexpr float kWithinHead = 0.1f;
constexpr float kBesideHead = 0.4f;


// The longest fade, in frames: miniaudio's fader holds its length as a 32-bit count and clamps
// what it is given, so a longer one would fade on a schedule its stop time does not share (about
// 25 hours at 48 kHz).
constexpr ma_uint64 kMaxFadeFrames = std::numeric_limits<std::uint32_t>::max();

constexpr double kSecondsPerMinute = 60.0;

// How far from where it was going a clock's place is another place, which music jumps to: 20 ms, more
// than a clock that is followed corrects itself by, and less than its shortest step.
constexpr double kLeapFrames = 0.02 * kMixRate;

// A sound that waits is let be once it is due in so many frames, 50 ms: longer than the longest block a
// sound server asks for, so that the mix cannot come to it as it is moved. And the frame that never is.
constexpr ma_uint64 kSettledFrames = kMixRate / 20;
constexpr ma_uint64 kNever = std::numeric_limits<ma_uint64>::max();


// The largest sound file played. The test content's music is 1.2 MB of FLAC, and the largest effect
// 103 KiB of WAV (2026-11-28): this is about six minutes of 16-bit stereo WAV at 48 kHz, or hours of
// compressed music, and bounds an effect, which is decoded whole.
constexpr std::size_t kMaxSoundBytes = 64 * Core::kMebibyte;

// A sound file's read-ahead, refilled by a ranged read: more than a second of compressed music (the
// test content's FLAC is 37 KiB a second), so decoding a page of streamed music, a second of it, takes
// a read or two, while a sound playing holds no more of its file than this.
constexpr std::size_t kReadAheadBytes = 64 * Core::kKibibyte;

// WAV: a RIFF file of form WAVE, chunks of a four-character id and a little-endian u32 size, each
// padded to an even length. Its format chunk is at least PCM's 16 bytes.
constexpr std::size_t kRiffHeaderBytes = 12;
constexpr std::size_t kChunkIdBytes = 4;
constexpr std::size_t kChunkHeaderBytes = 8;
constexpr std::uint32_t kWavFormatBytes = 16;

// Its cue chunk, the marks an editor sets: a u32 count, then 24 bytes each, the last four the frame it
// is at. The most of them read, far past the phrases of the longest line.
constexpr std::size_t kWavRateAt = 4;
constexpr std::size_t kWavCountBytes = 4;
constexpr std::size_t kWavMarkBytes = 24;
constexpr std::size_t kWavMarkFrameAt = 20;
constexpr std::uint64_t kMaxWavMarks = 256;

// The least gain a sound is heard at, 40 dB under itself, past which its words are not shown.
constexpr float kFaintestHeard = 0.01f;

// A sound at rest is asked every so many updates whether its ring alone would be heard now, which takes
// finding its room: with a thousand at rest that is most of what they cost.
constexpr std::size_t kRingTurns = 16;

// FLAC: "fLaC", then metadata blocks of a one-byte header (the last block's top bit set, then its
// type) and a big-endian 24-bit length, the first the 34-byte stream info.
constexpr std::size_t kFlacMagicBytes = 4;
constexpr std::size_t kFlacBlockHeaderBytes = 4;
constexpr std::uint8_t kFlacLastBlock = 0x80;
constexpr std::uint8_t kFlacBlockType = 0x7f;
constexpr std::uint8_t kFlacInvalidBlock = 127;
constexpr std::uint32_t kFlacStreamInfoBytes = 34;

// MP3: an optional ID3v2 tag (ten bytes, its size in four 7-bit bytes, ten more with a footer), then
// the first frame's four-byte header: eleven sync bits, and no reserved version, layer, bitrate or
// sample rate.
constexpr std::size_t kId3HeaderBytes = 10;
constexpr std::size_t kId3FlagsAt = 5;
constexpr std::size_t kId3SizeAt = 6;
constexpr std::uint8_t kId3Footer = 0x10;
constexpr unsigned kId3SizeBits = 7;
constexpr std::uint8_t kId3SizeHigh = 0x80;
constexpr std::size_t kMp3FrameHeaderBytes = 4;
constexpr std::uint32_t kMp3SyncByte = 0xff;
constexpr std::uint8_t kMp3Sync = 0xe0;
constexpr unsigned kMp3VersionShift = 3;
constexpr unsigned kMp3LayerShift = 1;
constexpr unsigned kMp3BitrateShift = 4;
constexpr unsigned kMp3RateShift = 2;
constexpr unsigned kMp3TwoBits = 3;
constexpr unsigned kMp3ReservedVersion = 1;
constexpr unsigned kMp3ReservedLayer = 0;
constexpr unsigned kMp3BadBitrate = 15;
constexpr unsigned kMp3ReservedRate = 3;

// Ogg: pages of a 27-byte header, the count of its segments the last of it, their sizes and what they
// hold. Vorbis's first page is one segment, its 30-byte identification, which has the two block sizes
// in a byte, as powers of two. A page's granule position is how many frames there are to its end, all
// ones for one on which no packet ends.
constexpr std::size_t kOggHeaderBytes = 27;
constexpr std::size_t kOggGranuleAt = 6;
constexpr std::size_t kOggSerialAt = 14;
constexpr std::size_t kOggSegmentsAt = 26;
constexpr std::uint64_t kOggNoGranule = std::numeric_limits<std::uint64_t>::max();
constexpr std::size_t kVorbisHeaderAt = kOggHeaderBytes + 1;
constexpr std::size_t kVorbisHeaderBytes = 30;
constexpr std::size_t kVorbisVersionAt = 7;
constexpr std::size_t kVorbisChannelsAt = 11;
constexpr std::size_t kVorbisRateAt = 12;
constexpr std::size_t kVorbisBlocksAt = 28;
constexpr unsigned kVorbisLongBlockShift = 4;
constexpr std::uint32_t kVorbisShortBlock = 0x0f;
constexpr std::uint32_t kVorbisLeastBlock = 6;
constexpr std::uint32_t kVorbisMostBlock = 13;

// The rates an Ogg file is played at, those of any recording, and the most samples it may have at the
// mix's: four hours of stereo, 5.5 GB where a sound is decoded whole. A length in a file is only a
// number that someone wrote, and what is decoded whole is allocated by it.
constexpr std::uint64_t kLeastOggRate = 8000;
constexpr std::uint64_t kMostOggRate = 192000;
constexpr std::uint64_t kMaxOggSamples = std::uint64_t{4} * 3600 * kMixRate * 2;


std::size_t BusIndex(Bus bus)
{
	return static_cast<std::size_t>(bus);
}


// From 0 to 1, a NaN none: it would stay in the filter for good.
float Share(float amount)
{
	return amount > 0.0f ? std::min(amount, 1.0f) : 0.0f;
}


// The pitch a sound is heard at for how fast it closes on the listener, from its position and velocity
// less the listener's: c / (c - closing), as a source moving through still air has it, which depends on
// the two's relative motion alone, the frame's own being nobody's to hear.
float DopplerPitch(const glm::dvec3 &position, const glm::dvec3 &velocity, double factor)
{
	const double distance = glm::length(position);
	const double closing = -glm::dot(velocity, position) / distance * factor;
	if (!std::isfinite(closing))
		return 1.0f;
	const double slowest = kSpeedOfSound / kMaxDopplerPitch;
	return static_cast<float>(
	    std::max(kSpeedOfSound / std::max(kSpeedOfSound - closing, slowest), 1.0 / kMaxDopplerPitch));
}

// A sound file open, read a range at a time through its read-ahead as the checks and miniaudio's
// decoders ask. miniaudio calls on its job thread for a streamed sound while the main thread opens
// others: Find and ReadRangeOf are safe from any thread, a pack opened again by Refresh included
// (Vfs::FileSystem). Every read is of the file found as it was opened, in its mount: one changed
// since (Vfs::FileSystem::ReadRangeOf) or gone fails to read, rather than a decoder reading bytes
// the checks never saw.
class OpenFile
{
  public:
	OpenFile(const Vfs::FileSystem &files, std::string path, const Vfs::FileInfo &info)
	    : m_pFiles{&files}, m_path{std::move(path)}, m_info{info}
	{
	}


	std::uint64_t Size() const
	{
		return m_info.size;
	}


	const std::string &Path() const
	{
		return m_path;
	}


	// The count bytes at the offset, which lie within Size(), count at most kReadAheadBytes; valid
	// until the next call. A file compressed in its pack, as an older pack or one with other
	// storedSuffixes holds a sound, would be decompressed whole for every read-ahead, so it is read
	// whole once, at most kMaxSoundBytes, which SoundProblem checks before it reads. Throws
	// std::runtime_error for a file changed or gone, and as ReadRangeInMount does.
	std::span<const std::byte> Bytes(std::uint64_t at, std::size_t count)
	{
		if (at < m_bufferAt || at + count > m_bufferAt + m_buffer.size())
		{
			const std::uint64_t from = m_info.compressed ? 0 : at;
			const std::uint64_t size = m_info.compressed
			                               ? m_info.size
			                               : std::min<std::uint64_t>(kReadAheadBytes, m_info.size - at);
			std::optional<std::vector<std::byte>> bytes =
			    m_pFiles->ReadRangeOf(m_info, m_path, from, size);
			if (!bytes)
				throw std::runtime_error(std::format("'{}' changed as it was read", m_path));
			m_buffer = std::move(*bytes);
			m_bufferAt = from;
		}
		return std::span<const std::byte>{m_buffer}.subspan(
		    static_cast<std::size_t>(at - m_bufferAt), count);
	}


	// Whether this is the file's first failed read: the decoder asks again after one, and a file that
	// failed is one problem and one warning.
	bool FirstFailure()
	{
		return !std::exchange(m_failed, true);
	}


	// Where miniaudio reads next.
	std::uint64_t Cursor() const
	{
		return m_cursor;
	}


	void MoveTo(std::uint64_t cursor)
	{
		m_cursor = cursor;
	}

  private:
	const Vfs::FileSystem *m_pFiles;
	std::string m_path;
	Vfs::FileInfo m_info;
	std::vector<std::byte> m_buffer;
	std::uint64_t m_bufferAt{0};
	std::uint64_t m_cursor{0};
	bool m_failed{false};
};

// miniaudio's VFS is a pointer to a struct whose first member is its callbacks.
struct VfsBridge
{
	ma_vfs_callbacks callbacks{};
	const Vfs::FileSystem *pFiles{nullptr};

	// A read that fails as a sound plays is counted here, on whichever thread decodes it.
	std::atomic<std::size_t> *pProblems{nullptr};
};


OpenFile &FileOf(ma_vfs_file file)
{
	return *static_cast<OpenFile *>(file);
}


// Logs from inside a callback miniaudio makes, which is C: an exception from the formatting
// would unwind through its frames and leave its locks held, so the line is lost instead. A problem
// counted inside a callback (OnRead, OnLog) is counted before its line is logged; an open refused is
// counted by Start, after OnOpen logs it.
template <typename... Args>
void LogInCallback(
    Core::Severity severity, Core::LogFormat<std::type_identity_t<Args>...> format,
    Args &&...args) noexcept
{
	try
	{
		Core::Log(severity, kAudio, format, std::forward<Args>(args)...);
	}
	catch (...) // NOLINT(bugprone-empty-catch): the line has nowhere else to go from inside miniaudio.
	{
	}
}


bool HasTag(std::span<const std::byte> bytes, std::size_t at, std::string_view tag)
{
	return bytes.size() >= at + tag.size() &&
	       std::memcmp(bytes.data() + at, tag.data(), tag.size()) == 0;
}


std::uint32_t ByteAt(std::span<const std::byte> bytes, std::size_t at)
{
	return std::to_integer<std::uint32_t>(bytes[at]);
}


// The walk asks for each chunk's header alone, so a long data chunk is passed over, not read. The
// file's marks, in seconds, rising, go in pMarks where it is given.
std::optional<std::string> WavProblem(OpenFile &file, std::vector<double> *pMarks = nullptr)
{
	const std::uint64_t fileSize = file.Size();
	if (fileSize < kRiffHeaderBytes)
		return "a RIFF file that is not a WAVE";
	const std::span<const std::byte> riff = file.Bytes(0, kRiffHeaderBytes);
	if (!HasTag(riff, kChunkHeaderBytes, "WAVE"))
		return "a RIFF file that is not a WAVE";
	const std::uint64_t end =
	    Core::LoadLittleEndian(riff.subspan(kChunkIdBytes), sizeof(std::uint32_t)) + kChunkHeaderBytes;
	if (end > fileSize)
		return std::format("a WAVE that claims {} bytes and has {}", end, fileSize);
	bool format = false;
	bool data = false;
	double rate = 0.0;
	std::vector<double> marks;
	std::uint64_t at = kRiffHeaderBytes;
	while (at < end)
	{
		if (end - at < kChunkHeaderBytes)
			return "a WAVE whose last chunk is cut short";
		const std::span<const std::byte> chunk = file.Bytes(at, kChunkHeaderBytes);
		const std::uint64_t size =
		    Core::LoadLittleEndian(chunk.subspan(kChunkIdBytes), sizeof(std::uint32_t));
		if (size > end - at - kChunkHeaderBytes)
			return std::format("a WAVE with a chunk of {} bytes past its end", size);

		// Asked before the file is read again, which moves the chunk's bytes.
		data = data || HasTag(chunk, 0, "data");
		if (HasTag(chunk, 0, "fmt "))
		{
			if (size < kWavFormatBytes)
				return "a WAVE whose format chunk is too short";
			format = true;
			rate = static_cast<double>(Core::LoadLittleEndian(
			    file.Bytes(at + kChunkHeaderBytes, kWavFormatBytes).subspan(kWavRateAt),
			    sizeof(std::uint32_t)));
		}
		else if (HasTag(chunk, 0, "cue "))
		{
			const std::uint64_t first = at + kChunkHeaderBytes + kWavCountBytes;
			const std::uint64_t count =
			    size < kWavCountBytes
			        ? 0
			        : Core::LoadLittleEndian(
			              file.Bytes(first - kWavCountBytes, kWavCountBytes), kWavCountBytes);
			if (size < kWavCountBytes || count > (size - kWavCountBytes) / kWavMarkBytes)
				return "a WAVE with more marks than its cue chunk holds";
			for (std::uint64_t mark = 0; mark < count && marks.size() < kMaxWavMarks; ++mark)
				marks.push_back(
				    static_cast<double>(Core::LoadLittleEndian(
				        file.Bytes(first + mark * kWavMarkBytes, kWavMarkBytes)
				            .subspan(kWavMarkFrameAt),
				        sizeof(std::uint32_t))));
		}
		at += kChunkHeaderBytes + size + (size & 1u);
	}
	if (!format || !data)
		return "a WAVE without its format and data chunks";
	if (pMarks != nullptr && rate > 0.0)
	{
		// The first phrase begins with the line, marked or not.
		std::erase(marks, 0.0);
		std::ranges::sort(marks);
		for (double &mark : marks)
			mark /= rate;
		*pMarks = std::move(marks);
	}
	return std::nullopt;
}


std::optional<std::string> FlacProblem(OpenFile &file)
{
	const std::uint64_t fileSize = file.Size();
	std::uint64_t at = kFlacMagicBytes;
	for (bool first = true;; first = false)
	{
		if (fileSize - at < kFlacBlockHeaderBytes)
			return "a FLAC file cut short in its metadata";
		const std::span<const std::byte> block = file.Bytes(at, kFlacBlockHeaderBytes);
		const std::uint32_t header = ByteAt(block, 0);
		const std::uint32_t type = header & kFlacBlockType;
		// The block's type and last flag in its first byte, then its length in the other three.
		const std::uint64_t length = Core::LoadBigEndian(block.subspan(1), kFlacBlockHeaderBytes - 1);
		at += kFlacBlockHeaderBytes;
		if (type == kFlacInvalidBlock || (first && (type != 0 || length != kFlacStreamInfoBytes)))
			return "a FLAC file whose metadata does not begin with its stream info";
		if (length > fileSize - at)
			return std::format("a FLAC file with a metadata block of {} bytes past its end", length);
		at += length;
		if ((header & kFlacLastBlock) != 0)
			return std::nullopt;
	}
}


std::optional<std::string> Mp3Problem(OpenFile &file)
{
	const std::uint64_t fileSize = file.Size();
	std::uint64_t at = 0;
	const std::span<const std::byte> tag =
	    file.Bytes(0, static_cast<std::size_t>(std::min<std::uint64_t>(fileSize, kId3HeaderBytes)));
	if (HasTag(tag, 0, "ID3"))
	{
		if (tag.size() < kId3HeaderBytes)
			return "an MP3 file cut short in its tag";
		std::uint64_t size = 0;
		for (std::size_t index = kId3SizeAt; index < kId3HeaderBytes; ++index)
		{
			if ((ByteAt(tag, index) & kId3SizeHigh) != 0)
				return "an MP3 file whose tag's size is not one";
			size = (size << kId3SizeBits) | ByteAt(tag, index);
		}
		at = kId3HeaderBytes + size +
		     ((ByteAt(tag, kId3FlagsAt) & kId3Footer) != 0 ? kId3HeaderBytes : 0);
	}
	if (at > fileSize || fileSize - at < kMp3FrameHeaderBytes)
		return "an MP3 file with no frame after its tag";
	const std::span<const std::byte> frame = file.Bytes(at, kMp3FrameHeaderBytes);
	const std::uint32_t second = ByteAt(frame, 1);
	const std::uint32_t third = ByteAt(frame, 2);
	if (ByteAt(frame, 0) != kMp3SyncByte || (second & kMp3Sync) != kMp3Sync ||
	    ((second >> kMp3VersionShift) & kMp3TwoBits) == kMp3ReservedVersion ||
	    ((second >> kMp3LayerShift) & kMp3TwoBits) == kMp3ReservedLayer ||
	    (third >> kMp3BitrateShift) == kMp3BadBitrate ||
	    ((third >> kMp3RateShift) & kMp3TwoBits) == kMp3ReservedRate)
		return "an MP3 file whose first frame's header is not one";
	return std::nullopt;
}


// What is wrong with a sound file before miniaudio reads it, or nothing: its size, and, by its first
// bytes, the container's header and the lengths it declares, which must lie within the file. The
// one check of a sound's bytes the engine makes; miniaudio's decoders read the rest. Throws as
// OpenFile::Bytes does.
// Its first page, and the length its last ones say: the decoder takes that from the last whole page,
// which begins within the longest a page may be of the end, so within a read-ahead.
std::optional<std::string> OggProblem(OpenFile &file)
{
	const std::uint64_t fileSize = file.Size();
	if (fileSize < kVorbisHeaderAt + kVorbisHeaderBytes)
		return "an Ogg file cut short in its first page";
	const std::span<const std::byte> page = file.Bytes(0, kVorbisHeaderAt + kVorbisHeaderBytes);
	const std::span<const std::byte> header = page.subspan(kVorbisHeaderAt);
	if (HasTag(header, 0, "OpusHead"))
		return "an Ogg file of Opus, not Vorbis";
	if (ByteAt(page, kOggSegmentsAt) != 1 || ByteAt(page, kOggHeaderBytes) != kVorbisHeaderBytes ||
	    !HasTag(header, 0, "\x01vorbis"))
		return "an Ogg file that does not begin with Vorbis";
	const std::uint32_t channels = ByteAt(header, kVorbisChannelsAt);
	const std::uint64_t rate = Core::LoadLittleEndian(header.subspan(kVorbisRateAt), 4);
	const std::uint32_t shortBlock = ByteAt(header, kVorbisBlocksAt) & kVorbisShortBlock;
	const std::uint32_t longBlock = ByteAt(header, kVorbisBlocksAt) >> kVorbisLongBlockShift;
	if (Core::LoadLittleEndian(header.subspan(kVorbisVersionAt), 4) != 0 || channels == 0 ||
	    rate < kLeastOggRate || rate > kMostOggRate || shortBlock < kVorbisLeastBlock ||
	    longBlock < shortBlock || longBlock > kVorbisMostBlock)
		return "an Ogg file whose Vorbis header is not one";

	const std::uint64_t serial = Core::LoadLittleEndian(page.subspan(kOggSerialAt), 4);
	const std::size_t tailBytes =
	    static_cast<std::size_t>(std::min<std::uint64_t>(fileSize, kReadAheadBytes));
	const std::span<const std::byte> tail = file.Bytes(fileSize - tailBytes, tailBytes);
	for (std::size_t at = 0; at + kOggHeaderBytes <= tail.size(); ++at)
	{
		if (!HasTag(tail, at, "OggS"))
			continue;
		if (Core::LoadLittleEndian(tail.subspan(at + kOggSerialAt), 4) != serial)
			return "an Ogg file of more than one stream";
		const std::uint64_t frames = Core::LoadLittleEndian(tail.subspan(at + kOggGranuleAt), 8);
		if (frames == kOggNoGranule)
			continue;
		// A packet is a byte at the least, and gives half a long block at the most.
		if (frames > fileSize << (longBlock - 1))
			return std::format("an Ogg file that claims {} frames, more than it can hold", frames);
		if (frames * channels * kMixRate / rate > kMaxOggSamples)
			return std::format("an Ogg file of {} frames, more than are played", frames);
	}
	return std::nullopt;
}


std::optional<std::string> SoundProblem(OpenFile &file)
{
	if (file.Size() > kMaxSoundBytes)
		return std::format("{} bytes, more than the {} a sound may be", file.Size(), kMaxSoundBytes);
	const std::span<const std::byte> magic =
	    file.Bytes(0, static_cast<std::size_t>(std::min<std::uint64_t>(file.Size(), kChunkIdBytes)));
	if (HasTag(magic, 0, "RIFF"))
		return WavProblem(file);
	if (HasTag(magic, 0, "fLaC"))
		return FlacProblem(file);
	if (HasTag(magic, 0, "ID3") || (!magic.empty() && ByteAt(magic, 0) == kMp3SyncByte))
		return Mp3Problem(file);
	if (HasTag(magic, 0, "OggS"))
		return OggProblem(file);
	return "not a WAV, FLAC, MP3 or Ogg Vorbis file";
}


ma_result OnOpen(ma_vfs *pVfs, const char *pPath, ma_uint32 openMode, ma_vfs_file *pFile)
{
	if (pFile == nullptr || (openMode & MA_OPEN_MODE_WRITE) != 0)
		return MA_INVALID_ARGS;
	const auto &bridge = *static_cast<VfsBridge *>(pVfs);
	if (!Vfs::FileSystem::IsValidPath(pPath))
		return MA_INVALID_FILE;

	// Nothing is thrown into miniaudio, which is C.
	try
	{
		const std::optional<Vfs::FileInfo> info = bridge.pFiles->Find(pPath);
		if (!info)
			return MA_DOES_NOT_EXIST;
		auto pOpen = std::make_unique<OpenFile>(*bridge.pFiles, pPath, *info);
		if (const std::optional<std::string> problem = SoundProblem(*pOpen))
		{
			LogInCallback(Core::Severity::Warning, "'{}' is refused: {}", pPath, *problem);
			return MA_INVALID_FILE;
		}

		// miniaudio holds the file by an opaque pointer until it closes it, which takes it back.
		*pFile = pOpen.release();
		return MA_SUCCESS;
	}
	catch (const std::exception &error)
	{
		LogInCallback(Core::Severity::Warning, "'{}' cannot be read: {}", pPath, error.what());
		return MA_IO_ERROR;
	}
}


ma_result OnOpenWide(
    ma_vfs * /*unused*/, const wchar_t * /*unused*/, ma_uint32 /*unused*/, ma_vfs_file * /*unused*/)
{
	return MA_NOT_IMPLEMENTED;
}


ma_result OnClose(ma_vfs * /*unused*/, ma_vfs_file file)
{
	std::unique_ptr<OpenFile>{static_cast<OpenFile *>(file)}.reset();
	return MA_SUCCESS;
}


ma_result OnRead(ma_vfs *pVfs, ma_vfs_file file, void *pDestination, size_t size, size_t *pRead)
{
	OpenFile &open = FileOf(file);
	const auto count =
	    static_cast<std::size_t>(std::min<std::uint64_t>(size, open.Size() - open.Cursor()));
	std::size_t done = 0;
	ma_result result = count == 0 && size > 0 ? MA_AT_END : MA_SUCCESS;
	try
	{
		while (done < count)
		{
			const std::span<const std::byte> bytes =
			    open.Bytes(open.Cursor(), std::min(count - done, kReadAheadBytes));
			std::memcpy(static_cast<std::byte *>(pDestination) + done, bytes.data(), bytes.size());
			done += bytes.size();
			open.MoveTo(open.Cursor() + bytes.size());
		}
	}
	catch (const std::exception &error)
	{
		if (open.FirstFailure())
		{
			static_cast<VfsBridge *>(pVfs)->pProblems->fetch_add(1, std::memory_order_relaxed);
			LogInCallback(
			    Core::Severity::Warning, "'{}' cannot be read: {}", open.Path(), error.what());
		}
		result = MA_IO_ERROR;
	}
	if (pRead != nullptr)
		*pRead = done;
	return result;
}


ma_result OnWrite(
    ma_vfs * /*unused*/, ma_vfs_file /*unused*/, const void * /*unused*/, size_t /*unused*/,
    size_t * /*unused*/)
{
	return MA_NOT_IMPLEMENTED;
}


ma_result OnSeek(ma_vfs * /*unused*/, ma_vfs_file file, ma_int64 offset, ma_seek_origin origin)
{
	OpenFile &open = FileOf(file);
	const auto size = static_cast<ma_int64>(open.Size());
	const ma_int64 base = origin == ma_seek_origin_start     ? 0
	                      : origin == ma_seek_origin_current ? static_cast<ma_int64>(open.Cursor())
	                                                         : size;
	const ma_int64 target = base + offset;
	if (target < 0 || target > size)
		return MA_BAD_SEEK;
	open.MoveTo(static_cast<std::uint64_t>(target));
	return MA_SUCCESS;
}


ma_result OnTell(ma_vfs * /*unused*/, ma_vfs_file file, ma_int64 *pCursor)
{
	*pCursor = static_cast<ma_int64>(FileOf(file).Cursor());
	return MA_SUCCESS;
}


ma_result OnInfo(ma_vfs * /*unused*/, ma_vfs_file file, ma_file_info *pInfo)
{
	pInfo->sizeInBytes = FileOf(file).Size();
	return MA_SUCCESS;
}


void Check(ma_result result, std::string_view what)
{
	if (result != MA_SUCCESS)
		throw std::runtime_error(
		    std::string("Audio: ") + std::string(what) + ": " + ma_result_description(result));
}
} // namespace


ma_allocation_callbacks &MiniaudioAllocator()
{
	static constinit ma_allocation_callbacks allocation{};
	return allocation;
}

namespace Detail
{
struct StreamRelease
{
	void operator()(ma_resource_manager_data_source *pStream) const
	{
		const std::unique_ptr<ma_resource_manager_data_source> pOwned{pStream};
		ma_resource_manager_data_source_uninit(pOwned.get());
	}
};

// A playlist's piece, opened on miniaudio's job thread ahead of its turn.
using Stream = std::unique_ptr<ma_resource_manager_data_source, StreamRelease>;

// A StreamFeed as miniaudio's data source, which miniaudio reads through its base, the first member.
struct FeedSource
{
	ma_data_source_base base{};
	std::shared_ptr<StreamFeed> pFeed;
	ma_uint32 channels{0};
	ma_uint32 sampleRate{0};

	static ma_result OnRead(ma_data_source *pSource, void *pOut, ma_uint64 frames, ma_uint64 *pRead)
	{
		const auto &self = *static_cast<FeedSource *>(pSource);
		self.pFeed->Read(
		    {static_cast<float *>(pOut), static_cast<std::size_t>(frames) * self.channels});
		*pRead = frames;
		return MA_SUCCESS;
	}


	static ma_result OnSeek(ma_data_source *, ma_uint64)
	{
		return MA_NOT_IMPLEMENTED;
	}


	static ma_result OnFormat(
	    ma_data_source *pSource, ma_format *pFormat, ma_uint32 *pChannels, ma_uint32 *pSampleRate,
	    ma_channel *pChannelMap, size_t channelMapCapacity)
	{
		const auto &self = *static_cast<FeedSource *>(pSource);
		*pFormat = ma_format_f32;
		*pChannels = self.channels;
		*pSampleRate = self.sampleRate;
		if (pChannelMap != nullptr)
			ma_channel_map_init_standard(
			    ma_standard_channel_map_default, pChannelMap, channelMapCapacity, self.channels);
		return MA_SUCCESS;
	}


	// A feed has no length and no place in one: it plays what it is given until it is stopped.
	static ma_result OnCursor(ma_data_source *, ma_uint64 *pCursor)
	{
		*pCursor = 0;
		return MA_NOT_IMPLEMENTED;
	}


	static ma_result OnLength(ma_data_source *, ma_uint64 *pLength)
	{
		*pLength = 0;
		return MA_NOT_IMPLEMENTED;
	}
};

constexpr ma_data_source_vtable kFeedTable{
    FeedSource::OnRead,
    FeedSource::OnSeek,
    FeedSource::OnFormat,
    FeedSource::OnCursor,
    FeedSource::OnLength,
    nullptr,
    0};

struct FeedRelease
{
	void operator()(FeedSource *pSource) const
	{
		const std::unique_ptr<FeedSource> pOwned{pSource};
		ma_data_source_uninit(&pOwned->base);
	}
};

using Feed = std::unique_ptr<FeedSource, FeedRelease>;

// What makes a sound quieter and duller, between it and its bus, or between a bus and master:
// miniaudio's node, through its base, the first member. miniaudio's own low-pass is set by writing the
// coefficients its mix reads, unguarded, so this is one number, set on the main thread and eased to on
// the mix's.
struct MuffleNode
{
	ma_node_base base{};
	const ma_allocation_callbacks *pAllocation{nullptr};
	std::atomic<float> target{0.0f};

	// How loud its way lets it be heard beside what its distance and its muffle leave of it: not what
	// it sends, which is of its own room.
	std::atomic<float> way{1.0f};

	// What its second output sends to a room: how loud beside the sound as it is before its distance
	// has lowered it, how muffled, and whether the mix has eased that to none, so that it can be
	// detached without a click.
	std::atomic<float> send{0.0f};
	std::atomic<float> sendMuffle{0.0f};
	std::atomic<bool> sendsNothing{true};

	// How many metres of air the sound comes through.
	std::atomic<float> metres{0.0f};

	// Whether it is heard by the ears there are, with headphones on; and which way it is from them.
	std::atomic<bool> byEars{false};
	std::array<std::atomic<float>, 3> toward{};

	// An echo it comes back by, written ahead into its line: how loud, as send is, and in how many
	// frames. The rest is the mix thread's: how loud now, and the frames it is held at and goes to,
	// which are crossed between so that no step is heard, crossed being how far.
	struct Echo
	{
		std::atomic<float> level{0.0f};
		std::atomic<std::uint32_t> delay{0};
		float now{0.0f};
		std::uint32_t held{0};
		std::uint32_t next{0};
		std::uint32_t crossed{0};
	};
	std::array<Echo, kEchoesHeard> echoes;

	// The voice its first reflections are of, whether it writes in it, and whether the mix has eased it
	// out of that, so that it can be given another. How much of it is written now is the mix thread's.
	std::atomic<std::size_t> voice{0};
	std::atomic<bool> reflects{false};
	std::atomic<bool> reflectsNothing{true};
	float reflected{0.0f};

	// What of it goes into the structure it is fixed to, and into the helmet it is within: how loud, as
	// send is; and, the mix thread's, how loud now and how muffled.
	struct Modal
	{
		std::atomic<float> level{0.0f};
		float now{0.0f};
		MuffleFilter filter;


		bool Idle() const
		{
			return now == 0.0f && level.load(std::memory_order_relaxed) == 0.0f;
		}
	};
	Modal fixed;
	Modal within;

	// Set before the sound starts: what lowers the sound by its distance, null for one of none, and how
	// far a rule has its bus down, null for no rules. The mix thread's to read.
	const ma_gainer *pDistance{nullptr};
	const float *pDucked{nullptr};
	const std::atomic<const Acoustics::AirLosses *> *ppAir{nullptr};
	const std::atomic<const Acoustics::Ears *> *ppEars{nullptr};
	EchoNode *pEchoes{nullptr};
	ReflectionNode *pReflections{nullptr};
	ModesNode *pStructure{nullptr};
	ModesNode *pHelmet{nullptr};

	// The mix thread's: how muffled it is, what its way lets by and what it sends, now. The first mix
	// takes the targets at once. The last the distance let through is 0 for not known.
	bool mixed{false};
	Acoustics::AirFilter air;
	MuffleFilter heard;
	MuffleFilter rung;
	MuffleFilter givenBack;
	PassedGain passed;
	Acoustics::EarFilter ears;
	float sent{0.0f};
	float let{0.0f};

	// The same on the mean of the two speakers' gains, which is what their mean has of a mono sound.
	float letMean{0.0f};

	// How far on the engine's clock it has been mixed.
	std::uint64_t mixedTo{0};

	// The second output, as far as it is known to be silent, so that one nobody reads is not written
	// again and again.
	std::span<const float> silent;


	static void OnProcess(
	    ma_node *pNode, const float **ppIn, ma_uint32 *pFramesIn, float **ppOut, ma_uint32 *pFramesOut)
	{
		auto &self = *static_cast<MuffleNode *>(pNode);
		const ma_uint32 frames = std::min(*pFramesIn, *pFramesOut);
		*pFramesIn = frames;
		*pFramesOut = frames;
		if (frames == 0)
			return;
		const std::span<const float> in{ppIn[0], std::size_t{frames} * kMixChannels};
		const float to = self.target.load(std::memory_order_relaxed);
		const float ducked = self.pDucked != nullptr ? *self.pDucked : 1.0f;
		if (!std::exchange(self.mixed, true))
		{
			self.sent = self.send.load(std::memory_order_relaxed) * ducked;
			self.heard.amount = to;
			self.passed.now = self.way.load(std::memory_order_relaxed);
			self.rung.amount = self.sendMuffle.load(std::memory_order_relaxed);
			for (Echo &echo : self.echoes)
				echo.now = echo.level.load(std::memory_order_relaxed) * ducked;
			self.reflected = self.reflects.load(std::memory_order_acquire) ? ducked : 0.0f;
			self.givenBack.amount = self.rung.amount;
			for (Modal *pModal : {&self.fixed, &self.within})
			{
				pModal->now = pModal->level.load(std::memory_order_relaxed) * ducked;
				pModal->filter.amount = self.rung.amount;
			}
		}
		const Acoustics::AirLosses *pLosses =
		    self.ppAir != nullptr ? self.ppAir->load(std::memory_order_acquire) : nullptr;
		const std::span<float> out{ppOut[0], in.size()};
		if (pLosses != nullptr || !self.air.Idle())
		{
			self.air.Process(in, out, pLosses, self.metres.load(std::memory_order_relaxed));
			self.heard.Process(out, out, to);
		}
		else
			self.heard.Process(in, out, to);
		self.passed.Process(out, self.way.load(std::memory_order_relaxed));
		self.ears.Process(
		    out,
		    self.byEars.load(std::memory_order_acquire) ? self.ppEars->load(std::memory_order_acquire)
		                                                : nullptr,
		    {self.toward[0].load(std::memory_order_relaxed),
		     self.toward[1].load(std::memory_order_relaxed),
		     self.toward[2].load(std::memory_order_relaxed)});

		// The distance's gain is undone in what rings and comes back, as it went over these frames, and
		// not by what the main thread takes it for: a sound that comes near at a cut would ring as loud
		// as it was far off.
		const float sends = self.send.load(std::memory_order_relaxed) * ducked;
		const bool echoes = std::ranges::any_of(
		    self.echoes, [](const Echo &echo)
		    { return echo.now != 0.0f || echo.level.load(std::memory_order_relaxed) != 0.0f; });
		const bool rings = self.sent != 0.0f || sends != 0.0f;
		const float reflects = self.reflects.load(std::memory_order_acquire) ? ducked : 0.0f;
		const bool reflected = self.reflected != 0.0f || reflects != 0.0f;
		const bool modal = !self.fixed.Idle() || !self.within.Idle();
		const float meanBefore = self.letMean;
		self.letMean = 0.0f;
		const float letNow = echoes || rings || reflected || modal ? self.LetThrough() : 0.0f;
		const float letBefore = self.let > 0.0f ? self.let : letNow;
		self.let = letNow;
		self.Send(in, {ppOut[1], in.size()}, sends, letBefore);
		if (!echoes && !reflected && !modal)
			return;
		const std::uint64_t begin = std::max(self.mixedTo, self.pEchoes->Now());
		self.mixedTo = begin + frames;
		if (echoes)
			self.Answer(in, begin, ducked, letBefore);
		const float mean = meanBefore > 0.0f ? meanBefore : self.letMean;
		if (reflected)
		{
			self.Write(
			    in, reflects, mean, self.reflected, self.givenBack,
			    [&self, begin, into = self.voice.load(std::memory_order_relaxed)](
			        std::size_t from, std::span<const float> dulled, float before, float after)
			    { self.pReflections->Add(into, begin + from, dulled, before, after); });
			self.reflectsNothing.store(
			    self.reflected == 0.0f && reflects == 0.0f, std::memory_order_release);
		}
		if (modal)
			for (const auto &[pModal, pInto] :
			     {std::pair{&self.fixed, self.pStructure}, std::pair{&self.within, self.pHelmet}})
				if (!pModal->Idle())
					self.Write(
					    in, pModal->level.load(std::memory_order_relaxed) * ducked, mean, pModal->now,
					    pModal->filter,
					    [begin, pInto](
					        std::size_t from, std::span<const float> dulled, float before, float after)
					    { pInto->Add(begin + from, dulled, before, after); });
	}


	// Gives the sound to what it is heard by beside itself, block by block, each from its frame on and
	// with the gain that undoes its distance: eased in and out by now, and muffled by what is given.
	template <typename Add>
	void Write(
	    std::span<const float> in, float to, float meanBefore, float &now, MuffleFilter &filter,
	    const Add &add) const
	{
		const float muffled = sendMuffle.load(std::memory_order_relaxed);
		const float meanStep = (letMean - meanBefore) / static_cast<float>(in.size());
		constexpr std::size_t kBlockFrames = 128;
		std::array<float, kBlockFrames * kMixChannels> dulled;
		for (std::size_t from = 0; from < in.size(); from += dulled.size())
		{
			const std::span<const float> block =
			    in.subspan(from, std::min(dulled.size(), in.size() - from));
			const std::span<float> out = std::span{dulled}.first(block.size());
			filter.Process(block, out, muffled);
			const float most = kPassStep * static_cast<float>(block.size() / kMixChannels);
			const float before = now / (meanBefore + meanStep * static_cast<float>(from));
			now = std::clamp(to, now - most, now + most);
			const float after = now / (meanBefore + meanStep * static_cast<float>(from + block.size()));
			add(from / kMixChannels, out, before, after);
		}
	}


	void Send(std::span<const float> in, std::span<float> out, float to, float letBefore)
	{
		if (sent == 0.0f && to == 0.0f)
		{
			if (silent.data() != out.data() || silent.size() < out.size())
			{
				std::ranges::fill(out, 0.0f);
				silent = out;
			}
			sendsNothing.store(true, std::memory_order_relaxed);
			return;
		}
		silent = {};
		sendsNothing.store(false, std::memory_order_relaxed);
		if (const float muffled = sendMuffle.load(std::memory_order_relaxed); !rung.Clear(muffled))
		{
			rung.Process(in, out, muffled);
			in = out;
		}

		if (sent == to && let == letBefore)
		{
			const float gain = to / let;
			for (std::size_t sample = 0; sample < out.size(); ++sample)
				out[sample] = in[sample] * gain;
			return;
		}
		const float step = (let - letBefore) * kMixChannels / static_cast<float>(out.size());
		float through = letBefore;
		for (std::size_t frame = 0; frame < out.size(); frame += kMixChannels)
		{
			sent += kSendEase * (to - sent);
			through += step;
			for (std::size_t channel = 0; channel < kMixChannels; ++channel)
				out[frame + channel] = in[frame + channel] * sent / through;
		}
		if (std::abs(to - sent) < kLeastSend)
			sent = to;
	}


	// Writes the sound ahead into each echo it comes back by.
	void Answer(std::span<const float> in, std::uint64_t begin, float ducked, float letBefore)
	{
		const std::size_t frames = in.size() / kMixChannels;
		for (std::size_t index = 0; index < echoes.size(); ++index)
		{
			Echo &echo = echoes[index];
			const float to = echo.level.load(std::memory_order_relaxed) * ducked;
			const std::uint32_t delay = echo.delay.load(std::memory_order_relaxed);
			if (echo.now == 0.0f || echo.held == 0)
			{
				if (to == 0.0f && echo.now == 0.0f)
					continue;
				echo.held = echo.next = delay;
			}
			if (echo.next == echo.held && AbsDifference(delay, echo.held) > kEchoStepFrames)
			{
				echo.next = delay;
				echo.crossed = 0;
			}
			const float before = echo.now / letBefore;
			echo.now = to + (echo.now - to) * std::pow(1.0f - kSendEase, static_cast<float>(frames));
			if (std::abs(to - echo.now) < kLeastSend)
				echo.now = to;
			const float after = echo.now / let;
			if (echo.next == echo.held)
			{
				pEchoes->Add(index, begin + echo.held, in, before, after);
				continue;
			}
			const float shareBefore = static_cast<float>(echo.crossed) / kEchoCrossFrames;
			echo.crossed =
			    std::min(echo.crossed + static_cast<std::uint32_t>(frames), kEchoCrossFrames);
			const float share = static_cast<float>(echo.crossed) / kEchoCrossFrames;
			pEchoes->Add(
			    index, begin + echo.held, in, before * (1.0f - shareBefore), after * (1.0f - share));
			pEchoes->Add(index, begin + echo.next, in, before * shareBefore, after * share);
			if (echo.crossed == kEchoCrossFrames)
				echo.held = echo.next;
		}
	}


	// How much of the sound its distance lets through at the end of these frames, on the mean of the
	// two speakers' power, and letMean.
	float LetThrough()
	{
		if (pDistance == nullptr)
		{
			letMean = 1.0f;
			return 1.0f;
		}
		const ma_gainer &gainer = *pDistance;
		const ma_uint32 smooth = gainer.config.smoothTimeInFrames;
		const float along =
		    gainer.t >= smooth ? 1.0f : static_cast<float>(gainer.t) / static_cast<float>(smooth);
		float power = 0.0f;
		float sum = 0.0f;
		for (std::size_t channel = 0; channel < kMixChannels; ++channel)
		{
			const float gain = std::lerp(gainer.pOldGains[channel], gainer.pNewGains[channel], along);
			power += gain * gain;
			sum += gain;
		}
		letMean = std::max(sum / kMixChannels, kLeastLet);
		return std::max(std::sqrt(power / kMixChannels), kLeastLet);
	}
};

// Its second output, what it sends to a room, is attached for a sound that rings in one alone.
constexpr ma_node_vtable kMuffleTable{MuffleNode::OnProcess, nullptr, 1, 2, 0};

struct MuffleRelease
{
	void operator()(MuffleNode *pNode) const
	{
		const std::unique_ptr<MuffleNode> pOwned{pNode};
		ma_node_uninit(&pOwned->base, pOwned->pAllocation);
	}
};

using Muffle = std::unique_ptr<MuffleNode, MuffleRelease>;

// How a sound comes from another room: which way, how far and how muffled it is heard to be, and how
// loud beside what those leave of it; and the door it comes by, for what stands before that.
struct Way
{
	glm::dvec3 toward{0.0};
	float metres{0.0f};
	float muffle{0.0f};
	float level{1.0f};
	std::optional<glm::dvec3> door;

	// How much of it is by doors, and the rest through the wall.
	float byDoors{0.0f};
};

struct Source
{
	// miniaudio keeps pointers into a sound, so each has an address of its own.
	std::unique_ptr<ma_sound> pSound;

	// What a playlist's piece or a fed sound plays from, released after the sound that reads it.
	Stream pStream;
	Feed pFeed;

	// Music that goes by a clock, what it says of itself, and what it was last told, as of which of its
	// frames.
	std::shared_ptr<ClockedMusic> pClocked;
	MusicPiece piece;
	MusicCourse course;
	double toldAt{0.0};

	// A positioned sound's, between it and its bus.
	Muffle pMuffle;
	std::uint32_t generation{1};
	Bus bus{Bus::Master};

	// The file, empty for a sound of none; whether it is a line (AudioSystem::Worded); its marks.
	std::string path;
	bool line{false};
	bool loops{false};
	std::vector<double> marks;
	Words words;
	bool positioned{false};
	glm::dvec3 position{0.0};
	Falloff falloff;
	std::optional<glm::dvec3> velocity;
	float volume{1.0f};
	float pitch{1.0f};
	float doppler{1.0f};

	// How muffled it was set to be; how muffled something before it makes it, whether something is, and
	// the round of asking it was last asked in, 0 for not yet.
	float muffle{0.0f};
	float occlusion{0.0f};
	bool occluded{false};
	std::uint64_t round{0};
	entt::entity emitter{entt::null};

	// How it comes from another room, as it was last asked, none for straight; and what the wall
	// between is of.
	std::optional<Way> way;
	SurfaceSound wall;

	// How much of it rings in a room it was set to; the ring it is attached to, and the id of the room
	// that was, 0 for none.
	float roomShare{1.0f};
	std::optional<std::size_t> ring;
	std::uint64_t room{0};

	// How much of its place is in a room, and whether an echo comes back of it.
	float within{0.0f};
	bool echoes{false};

	// The voice its first reflections are of, and whether this Update found it loud enough for one.
	std::optional<std::size_t> voice;
	bool reflected{false};

	// Whether it can rest: out of the mix while it cannot be heard, and back where it would have been.
	// What is streamed cannot, having no place to go back to. Whether it does, and when it will on the
	// mixer's clock, if it is still not heard.
	bool rests{false};
	bool resting{false};
	std::optional<ma_uint64> restsAt;

	// Its file's frames, and the loudest sample from each kLoudnessFrames of them to the end.
	ma_uint64 length{0};
	std::shared_ptr<const std::vector<float>> pLoudest;

	// The frame of its file it is at, laps counted on, by the mixer's clock as it was last asked, when
	// it began by that clock, and by how much its own clock has been behind since it last rested.
	double cursor{0.0};
	ma_uint64 countedTo{0};
	ma_uint64 startedAt{0};
	std::int64_t behind{0};

	// While it waits to begin, when it is to: startedAt is then when that is by the mixer's clock, or
	// kNever.
	std::optional<Due> due;

	// How much it matters, in decibels and as a gain (AudioSystem::SetMatters).
	float matters{0.0f};
	float weight{1.0f};

	// Its rank, none for no place, and the one it is given in this Update; how loud it was found; what
	// its rank lets through of it now; and when it last changed rank.
	std::optional<std::size_t> rank;
	std::optional<std::size_t> given;
	float loudness{0.0f};
	float let{1.0f};
	std::optional<ma_uint64> changedAt;

	// Whether no Update has seen it yet, and whether it may have any place at once, whenever it last
	// changed: as it starts, is heard again, or is raised.
	bool fresh{false};
	bool excused{false};
	bool unheard{false};

	// What it is fixed to, and how much of it goes into that; and whether it is the wearer's own.
	entt::entity structure{entt::null};
	float fixed{0.0f};
	bool inHelmet{false};
};

class AudioState
{
  public:
	AudioState() = default;


	// Starts miniaudio, or throws std::runtime_error at the stage that fails. Each stage made is
	// recorded as it is, so the destructor releases what a failed start made.
	void Init(const Vfs::FileSystem &files, const AudioOptions &options)
	{
		m_vfs.pFiles = &files;
		m_vfs.pProblems = &m_problems;
		m_vfs.callbacks = {OnOpen, OnOpenWide, OnClose, OnRead, OnWrite, OnSeek, OnTell, OnInfo};

		const ma_allocation_callbacks allocation = MiniaudioAllocator();
		Check(ma_log_init(&allocation, &m_log), "the log");
		m_logMade = true;
		Check(ma_log_register_callback(&m_log, ma_log_callback_init(OnLog, this)), "the log");

		// Decoded to the mixer's own format and rate, once, rather than converted as it mixes.
		ma_resource_manager_config resources = ma_resource_manager_config_init();
		resources.allocationCallbacks = allocation;
		resources.pLog = &m_log;
		resources.pVFS = &m_vfs;
		resources.decodedFormat = ma_format_f32;
		resources.decodedChannels = 0;
		resources.decodedSampleRate = kMixRate;

		// With no device, nothing mixes until Mix asks, so the jobs that decode a streamed sound's
		// next page run there, on the caller's thread, and the output is the same every run.
		const bool device = options.output != Output::None;
		if (!device)
		{
			resources.jobThreadCount = 0;
			resources.flags = MA_RESOURCE_MANAGER_FLAG_NO_THREADING;
		}
		Check(ma_resource_manager_init(&resources, &m_resources), "the resource manager");
		m_resourcesMade = true;

		Output output = options.output;
		if (output == Output::Jack)
		{
			try
			{
				m_pJack = std::make_unique<JackClient>();
			}
			catch (const std::runtime_error &error)
			{
				Core::Log(
				    Core::Severity::Warning, kAudio,
				    "No JACK ({}); playing to the machine's own device", error.what());
				output = Output::Device;
			}
		}

		ma_engine_config engine = ma_engine_config_init();
		engine.allocationCallbacks = allocation;
		engine.pResourceManager = &m_resources;
		engine.pLog = &m_log;
		engine.channels = kMixChannels;
		engine.sampleRate = kMixRate;
		engine.listenerCount = 1;
		engine.noDevice = device && !m_pJack ? MA_FALSE : MA_TRUE;
		engine.defaultVolumeSmoothTimeInPCMFrames = kVolumeEaseFrames;
		engine.pitchResampling = PitchResampler();
		engine.dataCallback = OnDevice;
		engine.pProcessUserData = &m_clock;
		const ma_backend null = ma_backend_null;
		if (output == Output::Null)
		{
			Check(ma_context_init(&null, 1, nullptr, &m_context), "the null backend");
			m_contextMade = true;
			engine.pContext = &m_context;
		}
		ma_result result = ma_engine_init(&engine, &m_engine);
		if (result != MA_SUCCESS && output == Output::Device)
		{
			// A context whose backend loaded can still find no device to open (a session with no
			// sound server, a runner with no sound card), and miniaudio does not try the next
			// backend then. The null backend plays to nowhere, at the device's pace.
			Core::Log(
			    Core::Severity::Warning, kAudio, "No playback device ({}); playing to none",
			    ma_result_description(result));
			Check(ma_context_init(&null, 1, nullptr, &m_context), "the null backend");
			m_contextMade = true;
			engine.pContext = &m_context;
			result = ma_engine_init(&engine, &m_engine);
		}
		Check(result, "the mixer");
		m_engineMade = true;
		m_device = device;
		m_sampleRate = ma_engine_get_sample_rate(&m_engine);
		m_rankSets = options.soundRanks;
		m_pieces = options.pieces;
		m_surfaces = options.surfaces;
		m_helmets = options.helmets;

		for (const Bus bus : kBuses)
		{
			ma_node *pMaster = &m_buses[BusIndex(Bus::Master)];
			ma_node *pInto = m_pDuck              ? static_cast<ma_node *>(m_pDuck.get())
			                 : bus == Bus::Master ? ma_engine_get_endpoint(&m_engine)
			                                      : pMaster;
			const auto input = static_cast<ma_uint32>(m_pDuck ? BusIndex(bus) : 0);
			MakeBus(bus, pInto, input);
			if (bus != Bus::Master)
				continue;
			if (!options.duckRules.empty())
				Check(DuckNode::Make(m_engine, options.duckRules, pMaster, m_pDuck), "the duck rules");

			// The first to play into master, or the last into the rules, and so, as miniaudio reads the
			// last attached first, the last read: a sound's two outputs are then read in one order, and
			// what it sends is of this buffer and not of the one before.
			ma_node *pAround = m_pDuck ? static_cast<ma_node *>(m_pDuck.get()) : pMaster;
			const auto around = static_cast<ma_uint32>(m_pDuck ? DuckNode::kRoomsInput : 0);
			Check(RoomNode::Make(m_engine, pAround, around, m_shell, m_pRooms), "the rooms");
			Check(
			    EchoNode::Make(m_engine, pAround, around, m_losses, m_shell, m_pEchoes), "the echoes");
			Check(
			    ReflectionNode::Make(m_engine, pAround, around, m_shell, m_pReflections),
			    "the reflections");
			Check(ModesNode::Make(m_engine, pAround, around, &m_shell, m_pStructure), "the structure");
			Check(ModesNode::Make(m_engine, pAround, around, nullptr, m_pHelmetNode), "the helmet");
		}
		if (m_device)
			Core::Log(
			    Core::Severity::Info, kAudio, "Playing through {} at {} Hz",
			    m_pJack ? "JACK"
			            : ma_get_backend_name(ma_engine_get_device(&m_engine)->pContext->backend),
			    m_sampleRate);

		// Slot 0 is the empty handle's.
		m_sources.emplace_back();
		if (m_pJack)
			m_pJack->Play([this](const JackClient::Block &block) { OnJack(block); });
	}


	~AudioState()
	{
		// First, as all below is what it mixes. The live input's ports are its own.
		CloseLive();
		m_pJack.reset();
		for (Source &source : m_sources)
			LetGo(source);
		m_pNext.reset();
		for (ma_sound_group *pGroup : std::views::reverse(m_groups))
			ma_sound_group_uninit(pGroup);
		for (Muffle &pMuffle : m_busMuffles)
			pMuffle.reset();
		m_pHelmetNode.reset();
		m_pStructure.reset();
		m_pReflections.reset();
		m_pEchoes.reset();
		m_pRooms.reset();
		m_pDuck.reset();
		if (m_engineMade)
			ma_engine_uninit(&m_engine);
		if (m_contextMade)
			ma_context_uninit(&m_context);
		if (m_resourcesMade)
			ma_resource_manager_uninit(&m_resources);
		if (m_logMade)
			ma_log_uninit(&m_log);
	}


	// miniaudio's own callback, and what the clock goes by.
	static void OnDevice(ma_device *pDevice, void *pOut, const void *, ma_uint32 frames)
	{
		auto *pEngine = static_cast<ma_engine *>(pDevice->pUserData);
		auto &clock = *static_cast<MixClock *>(pEngine->pProcessUserData);
		clock.Begin(ma_engine_get_time_in_pcm_frames(pEngine), MixClock::Clock::now());
		ma_engine_read_pcm_frames(pEngine, pOut, frames, nullptr);
		clock.End();
	}


	// The same for JACK's.
	void OnJack(const JackClient::Block &block)
	{
		m_clock.Begin(ma_engine_get_time_in_pcm_frames(&m_engine), block.at);
		for (std::size_t from = 0; from < block.left.size(); from += kMixChunkFrames)
		{
			const std::size_t frames = std::min(kMixChunkFrames, block.left.size() - from);
			if (LiveInputNode *pLive = m_live.load())
				pLive->TakeJack(block, from, frames);
			ma_engine_read_pcm_frames(&m_engine, m_chunk.data(), frames, nullptr);
			for (std::size_t frame = 0; frame < frames; ++frame)
			{
				block.left[from + frame] = m_chunk[frame * kMixChannels];
				block.right[from + frame] = m_chunk[frame * kMixChannels + 1];
			}
		}
		m_clock.End();
	}


	// Let go once no block that is being mixed has it.
	void CloseLive()
	{
		m_live.store(nullptr);
		m_clock.Between([] { return 0; });
		m_pLive.reset();
	}


	// How many frames of a sound have been mixed, or would have been. By the node's clock, not the
	// sound's cursor, which the mix thread writes unguarded. At rest that stands, and the mixer's goes
	// on.
	std::int64_t PlayedFrames(const Source &source) const
	{
		return source.resting
		           ? static_cast<std::int64_t>(
		                 ma_engine_get_time_in_pcm_frames(&m_engine) - source.startedAt)
		           : static_cast<std::int64_t>(ma_sound_get_time_in_pcm_frames(source.pSound.get())) +
		                 source.behind;
	}


	AudioState(const AudioState &) = delete;


	AudioState &operator=(const AudioState &) = delete;


	using Groups = std::array<ma_sound_group, kBuses.size()>;
	using Muffles = std::array<Muffle, kBuses.size()>;


	// A bus's group and the muffle after it, playing into the node given, by its input of that index.
	void MakeBus(Bus bus, ma_node *pInto, ma_uint32 input)
	{
		Muffle &pMuffle = m_busMuffles[BusIndex(bus)];
		ma_sound_group &made = m_buses[BusIndex(bus)];
		Check(MakeMuffle(pMuffle), "a bus");
		Check(ma_node_attach_output_bus(pMuffle.get(), 0, pInto, input), "a bus");
		ma_sound_group_config group = ma_sound_group_config_init_2(&m_engine);
		group.pInitialAttachment = pMuffle.get();
		Check(ma_sound_group_init_ex(&m_engine, &group, &made), "a bus");
		m_groups.push_back(&made);
	}


	// A muffle, clear, that plays into nothing yet.
	ma_result MakeMuffle(Muffle &pMuffle)
	{
		auto pNode = std::make_unique<MuffleNode>();
		pNode->pAllocation = &m_engine.allocationCallbacks;
		ma_node_config config = ma_node_config_init();
		config.vtable = &kMuffleTable;
		constexpr std::array outputs{kMixChannels, kMixChannels};
		config.pInputChannels = &kMixChannels;
		config.pOutputChannels = outputs.data();
		const ma_result result = ma_node_init(
		    ma_engine_get_node_graph(&m_engine), &config, pNode->pAllocation, &pNode->base);
		if (result != MA_SUCCESS)
			return result;
		pMuffle.reset(pNode.release());
		return result;
	}


	// A sound's own muffle, with all it reads and writes as it mixes.
	ma_result MakeMuffleOf(Source &source)
	{
		const ma_result result = MakeMuffle(source.pMuffle);
		if (result != MA_SUCCESS)
			return result;
		MuffleNode &muffle = *source.pMuffle;
		muffle.pEchoes = m_pEchoes.get();
		muffle.pReflections = m_pReflections.get();
		muffle.pStructure = m_pStructure.get();
		muffle.pHelmet = m_pHelmetNode.get();
		if (m_pDuck && source.bus != Bus::Master)
			muffle.pDucked = &m_pDuck->SendOf(source.bus);
		return result;
	}


	// The frames of a fade of that many seconds: none for a negative or NaN duration, and at most
	// kMaxFadeFrames, so no duration converts out of the integer's range.
	ma_uint64 Frames(float seconds) const
	{
		if (std::isnan(seconds) || seconds <= 0.0f)
			return 0;
		const double frames = static_cast<double>(seconds) * static_cast<double>(m_sampleRate);
		return frames >= static_cast<double>(kMaxFadeFrames) ? kMaxFadeFrames
		                                                     : static_cast<ma_uint64>(frames);
	}


	// Cuts every piece still fading out.
	void CutFading()
	{
		for (const SourceHandle handle : m_fadingOut)
			if (Find(handle) != nullptr)
				Release(handle.index);
		m_fadingOut.clear();
	}


	// The music playing, and every piece still fading out, fade out over that many frames, then stop
	// and are released; none cuts them all, so a cut is silence whatever fades were under way.
	void StopMusic(ma_uint64 fadeFrames)
	{
		std::erase_if(m_fadingOut, [this](SourceHandle handle) { return Find(handle) == nullptr; });
		if (Source *pSource = Find(m_music))
		{
			ma_sound_stop_with_fade_in_pcm_frames(pSource->pSound.get(), fadeFrames);
			m_fadingOut.push_back(m_music);
		}
		m_music = {};
		if (fadeFrames == 0)
			CutFading();
	}


	// Not asked its length, which an MP3 with no frame count in its header is read through to find,
	// every frame, before the sound is made: only a playlist's crossfade needs it.
	SourceHandle StartMusic(
	    std::string_view virtualPath, bool loop, ma_uint64 fadeFrames,
	    std::shared_ptr<MusicStretcher> pStretcher)
	{
		if (const auto piece = m_pieces.find(virtualPath); piece != m_pieces.end())
			return FadeInto(StartClocked(piece->second, loop, std::move(pStretcher)), fadeFrames);
		return FadeInto(
		    Start(
		        virtualPath, Bus::Music,
		        MA_SOUND_FLAG_STREAM | MA_SOUND_FLAG_NO_SPATIALIZATION | MA_SOUND_FLAG_UNKNOWN_LENGTH,
		        loop),
		    fadeFrames);
	}


	// A piece that says its tempo, decoded whole on the job thread as it plays, since a clock may send
	// it anywhere at once, and for an MP3 that is to read all before it. Silent until it is told where
	// it is, once there is a clock.
	// shortcut: 23 MB of memory a minute, 32-bit; as 16-bit, or a page at a time, once a game's are
	// long.
	SourceHandle StartClocked(
	    const MusicPiece &piece, bool loop, std::shared_ptr<MusicStretcher> pStretcher)
	{
		auto pFile = std::make_unique<ma_resource_manager_data_source>();
		ma_result result = ma_resource_manager_data_source_init(
		    &m_resources, piece.sound.c_str(),
		    MA_RESOURCE_MANAGER_DATA_SOURCE_FLAG_DECODE | MA_RESOURCE_MANAGER_DATA_SOURCE_FLAG_ASYNC |
		        MA_RESOURCE_MANAGER_DATA_SOURCE_FLAG_WAIT_INIT,
		    nullptr, pFile.get());
		Stream pStream;
		ma_uint32 channels = 0;
		if (result == MA_SUCCESS)
		{
			pStream.reset(pFile.release());
			result =
			    ma_data_source_get_data_format(pStream.get(), nullptr, &channels, nullptr, nullptr, 0);
		}
		if (result == MA_SUCCESS && channels > kMixChannels)
			result = MA_INVALID_ARGS;
		if (result != MA_SUCCESS)
		{
			Refuse(piece.sound, result);
			return {};
		}
		auto pClocked = std::make_shared<ClockedMusic>(*pStream, channels, loop, std::move(pStretcher));
		const SourceHandle handle =
		    StartFeed(pClocked, Bus::Music, MA_SOUND_FLAG_NO_SPATIALIZATION | MA_SOUND_FLAG_NO_PITCH);
		Source *pSource = Find(handle);
		if (pSource == nullptr)
			return {};
		pSource->path = piece.sound;
		pSource->loops = loop;
		pSource->pStream = std::move(pStream);
		pSource->pClocked = std::move(pClocked);
		pSource->piece = piece;
		pSource->course = {.lines = {{{.speed = 1.0}}}, .count = 1};
		if (m_hasClock)
			pSource->course.count = 0;
		pSource->pClocked->Go(pSource->course);
		return handle;
	}


	// Tells music where to be from its next frame on, by the clock or, with none, by its own tempo.
	void Lead(Source &source, const Time::MusicClock *pClock)
	{
		const auto [frame, mixed] = m_clock.Between(
		    [&]
		    {
			    return std::pair{
			        static_cast<double>(PlayedFrames(source)),
			        static_cast<double>(ma_engine_get_time_in_pcm_frames(&m_engine))};
		    });
		MusicCourse course{.leaps = source.course.leaps};
		const MusicLine *pWas = source.course.LineAt(frame);
		const auto add = [&](const MusicLine &line) { course.lines[course.count++] = line; };
		if (pClock == nullptr)
			add({.from = frame, .at = pWas != nullptr ? pWas->At(frame) : 0.0, .speed = 1.0});
		else
		{
			// Until the next change there is to be, and after it.
			const MixClock::Clock::time_point heard = m_clock.TimeOf(mixed) + OutputDelay();
			const auto from = [&](MixClock::Clock::time_point time)
			{
				if (const std::optional<double> place = pClock->PlaceAt(time))
					add(
					    {.from = frame + std::chrono::duration<double>{time - heard}.count() * kMixRate,
					     .at = (source.piece.firstBeat +
					            *place * kSecondsPerMinute / source.piece.tempo) *
					           kMixRate,
					     .speed = pClock->TempoAt(time) / source.piece.tempo});
			};
			from(heard);
			if (const auto next = pClock->ChangeAfter(heard))
				from(*next);
		}

		// Further than another tempo since it was last told would have it be, it is another place.
		if (const MusicLine *pNow = course.LineAt(frame); pNow != nullptr && pWas != nullptr)
		{
			const double grown = std::abs(pNow->speed - pWas->speed) * (frame - source.toldAt);
			if (std::abs(pNow->At(frame) - pWas->At(frame)) > kLeapFrames + grown)
				++course.leaps;
		}
		source.course = course;
		source.toldAt = frame;
		source.pClocked->Go(course);
	}


	std::chrono::steady_clock::duration OutputDelay() const
	{
		return m_pJack ? m_pJack->OutputDelay() : std::chrono::steady_clock::duration{0};
	}


	// Whether music that goes by a clock is done: at its end, or its file found to be no good.
	bool ClockedOver(const Source &source)
	{
		if (!source.pClocked)
			return false;
		const ma_result result = ma_resource_manager_data_source_result(source.pStream.get());
		if (result == MA_SUCCESS || result == MA_BUSY)
			return source.pClocked->Over();
		Refuse(source.path, result);
		return true;
	}


	// The music playing fades out over that many frames as next fades in; none cuts. An empty next,
	// a piece that could not be played, changes nothing: the music playing plays on as it was.
	SourceHandle FadeInto(SourceHandle next, ma_uint64 fadeFrames)
	{
		if (next == SourceHandle{})
			return {};
		StopMusic(fadeFrames);
		m_music = next;
		if (Source *pSource = Find(m_music))
		{
			if (fadeFrames > 0)
				ma_sound_set_fade_in_pcm_frames(pSource->pSound.get(), 0.0f, 1.0f, fadeFrames);
			ma_sound_start(pSource->pSound.get());
		}
		return m_music;
	}


	static ma_uint64 LengthOf(const Source &source)
	{
		ma_uint64 length = 0;
		ma_sound_get_length_in_pcm_frames(source.pSound.get(), &length);
		return length;
	}


	// Ends the playlist, letting go of the piece opened for it.
	void EndPlaylist()
	{
		m_playlist.clear();
		m_pNext.reset();
	}


	// Whether the next piece is open, dropping from the list each that cannot be. It is opened on
	// miniaudio's job thread, as the piece before it starts, since finding its length can mean
	// reading all of it; with wait, as the list starts, before this returns.
	bool NextReady(bool wait)
	{
		while (!m_playlist.empty())
		{
			m_nextPiece %= m_playlist.size();
			const std::string &path = m_playlist[m_nextPiece];
			ma_result result = MA_SUCCESS;
			if (!m_pNext)
			{
				const ma_uint32 async = wait ? 0 : MA_RESOURCE_MANAGER_DATA_SOURCE_FLAG_ASYNC;
				auto pStream = std::make_unique<ma_resource_manager_data_source>();
				result = ma_resource_manager_data_source_init(
				    &m_resources, path.c_str(), MA_RESOURCE_MANAGER_DATA_SOURCE_FLAG_STREAM | async,
				    nullptr, pStream.get());
				if (result == MA_SUCCESS)
					m_pNext.reset(pStream.release());
			}
			if (m_pNext)
				result = ma_resource_manager_data_source_result(m_pNext.get());
			if (result == MA_BUSY)
				return false;
			if (result == MA_SUCCESS)
				return true;
			Refuse(path, result);
			m_pNext.reset();
			m_playlist.erase(m_playlist.begin() + static_cast<std::ptrdiff_t>(m_nextPiece));
		}
		return false;
	}


	// Starts the next piece once the one playing is within the crossfade of its end, or has ended, and
	// the next is open: one still opening starts when it is. A piece whose length the decoder does not
	// know is played to its end. The crossfade is at most half of each of the two pieces and at most
	// what the one playing has left (an update that comes late leaves less than the crossfade), so a
	// short piece still plays before the next begins, rather than each frame starting another, and no
	// more than two pieces sound at once. As the list starts, its first piece is waited for and goes
	// over whatever music is playing, which fades out as it fades in. Returns whether a piece started.
	bool AdvancePlaylist(bool start = false)
	{
		if (!NextReady(start))
			return false;
		ma_uint64 fade = m_crossfadeFrames;
		if (const Source *pSource = start ? nullptr : Find(m_music))
		{
			ma_uint64 cursor = 0;
			ma_sound_get_cursor_in_pcm_frames(pSource->pSound.get(), &cursor);
			const ma_uint64 length = LengthOf(*pSource);
			fade = std::min(fade, length / 2);
			if (length == 0 || cursor + fade < length)
				return false;
			fade = std::min(fade, length - std::min(cursor, length));
		}
		ma_uint64 length = 0;
		ma_resource_manager_data_source_get_length_in_pcm_frames(m_pNext.get(), &length);
		if (length > 0)
			fade = std::min(fade, length / 2);

		auto pSound = std::make_unique<ma_sound>();
		const ma_result result = ma_sound_init_from_data_source(
		    &m_engine, m_pNext.get(), MA_SOUND_FLAG_NO_SPATIALIZATION, &m_buses[BusIndex(Bus::Music)],
		    pSound.get());
		if (result != MA_SUCCESS)
		{
			Refuse(m_playlist[m_nextPiece], result);
			m_pNext.reset();
			m_playlist.erase(m_playlist.begin() + static_cast<std::ptrdiff_t>(m_nextPiece));
			return false;
		}
		FadeInto(Keep(std::move(pSound), std::move(m_pNext), Bus::Music, false), fade);
		++m_nextPiece;
		NextReady(false);
		return true;
	}


	SourceHandle Start(std::string_view virtualPath, Bus bus, ma_uint32 flags, bool loop)
	{
		const std::string path(virtualPath);
		auto pSound = std::make_unique<ma_sound>();
		const ma_result result = ma_sound_init_from_file(
		    &m_engine, path.c_str(), flags, &m_buses[BusIndex(bus)], nullptr, pSound.get());
		if (result != MA_SUCCESS)
		{
			Refuse(virtualPath, result);
			return {};
		}
		const SourceHandle handle = Keep(std::move(pSound), {}, bus, loop);
		Source &source = m_sources[handle.index];
		source.path = path;
		source.loops = loop;
		source.line = bus == Bus::Voice && !loop;
		if (source.line)
			source.marks = MarksOf(path);
		return handle;
	}


	// A line's marks, from a file miniaudio has opened and so found sound.
	std::vector<double> MarksOf(const std::string &path) const
	{
		std::vector<double> marks;
		try
		{
			const std::optional<Vfs::FileInfo> info = m_vfs.pFiles->Find(path);
			if (info && info->size >= kRiffHeaderBytes)
			{
				OpenFile file{*m_vfs.pFiles, path, *info};
				if (HasTag(file.Bytes(0, kRiffHeaderBytes), 0, "RIFF"))
					(void)WavProblem(file, &marks);
			}
		}
		catch (const std::exception &error)
		{
			// The line plays from what was read of it before; it is timed without them.
			Core::Log(Core::Severity::Warning, kAudio, "The marks of '{}': {}", path, error.what());
		}
		return marks;
	}


	void Refuse(std::string_view virtualPath, ma_result result)
	{
		++m_counters.failed;
		Core::Log(
		    Core::Severity::Warning, kAudio, "Cannot play {}: {}", virtualPath,
		    ma_result_description(result));
	}


	// A sound fed as it plays, not yet started; an empty handle, logged and counted, for one that
	// cannot be.
	SourceHandle StartFeed(std::shared_ptr<StreamFeed> pFeed, Bus bus, ma_uint32 flags = 0)
	{
		const std::uint32_t channels = pFeed->Channels();
		const std::uint32_t sampleRate = pFeed->SampleRate();
		if (channels == 0 || channels > kMixChannels || sampleRate == 0)
		{
			Refuse("a fed sound", MA_INVALID_ARGS);
			return {};
		}
		Feed pSource{new FeedSource};
		pSource->pFeed = std::move(pFeed);
		pSource->channels = channels;
		pSource->sampleRate = sampleRate;
		ma_data_source_config config = ma_data_source_config_init();
		config.vtable = &kFeedTable;
		ma_result result = ma_data_source_init(&config, &pSource->base);
		auto pSound = std::make_unique<ma_sound>();
		if (result == MA_SUCCESS)
			result = ma_sound_init_from_data_source(
			    &m_engine, &pSource->base, flags, &m_buses[BusIndex(bus)], pSound.get());
		if (result != MA_SUCCESS)
		{
			Refuse("a fed sound", result);
			return {};
		}
		const SourceHandle handle = Keep(std::move(pSound), {}, bus, false);
		m_sources[handle.index].pFeed = std::move(pSource);
		return handle;
	}


	// A slot for a sound made, and for the stream it plays from, if it has its own.
	SourceHandle Keep(std::unique_ptr<ma_sound> pSound, Stream pStream, Bus bus, bool loop)
	{
		ma_sound_set_looping(pSound.get(), loop ? MA_TRUE : MA_FALSE);

		// Doppler's shift is worked out here, in double and bounded, and is part of the pitch (Place).
		ma_sound_set_doppler_factor(pSound.get(), 0.0f);

		std::uint32_t index = 0;
		if (!m_free.empty())
		{
			index = m_free.back();
			m_free.pop_back();
		}
		else
		{
			index = static_cast<std::uint32_t>(m_sources.size());
			m_sources.emplace_back();
		}
		Source &source = m_sources[index];
		const std::uint32_t generation = source.generation;
		source = Source{};
		source.generation = generation;
		source.pSound = std::move(pSound);
		source.pStream = std::move(pStream);
		source.bus = bus;
		++m_counters.started[BusIndex(bus)];
		return {index, source.generation};
	}


	Source *Find(SourceHandle handle)
	{
		if (handle.index == 0 || handle.index >= m_sources.size())
			return nullptr;
		Source &source = m_sources[handle.index];
		return source.pSound && source.generation == handle.generation ? &source : nullptr;
	}


	const Source *Find(SourceHandle handle) const
	{
		return const_cast<AudioState *>(this)->Find(handle);
	}


	// The muffle before the sound, whose gains it reads.
	static void LetGo(Source &source)
	{
		source.pMuffle.reset();
		if (source.pSound)
			ma_sound_uninit(source.pSound.get());
		source.pSound.reset();
		source.pClocked.reset();
		source.due.reset();
		source.pStream.reset();
		source.pFeed.reset();
	}


	void Release(std::uint32_t index)
	{
		Source &source = m_sources[index];
		if (m_music == SourceHandle{index, source.generation})
			m_music = {};
		if (std::exchange(source.ring, std::nullopt))
			--m_counters.ringing;
		if (std::exchange(source.echoes, false))
			--m_counters.echoing;
		LeaveVoice(source);
		if (std::exchange(source.resting, false))
			--m_counters.resting;
		LetGo(source);
		source.generation = Core::NextGeneration(source.generation);
		m_free.push_back(index);
	}


	// In the listener's axes, so miniaudio's listener is never changed: the device's thread reads its
	// world up, a plain vector, as it mixes.
	void Place(Source &source)
	{
		const glm::vec3 relative = RelativeOf(source);
		ma_sound_set_position(source.pSound.get(), relative.x, relative.y, relative.z);
		ApplyVolume(source);
		ma_sound_set_pitch(source.pSound.get(), PitchOf(source));
		source.pMuffle->metres.store(DistanceOf(source), std::memory_order_relaxed);
		HearByEars(source, relative);
		ApplyMuffle(source);
		SendToRooms(source);
		SendToEchoes(source);
		SendToModes(source);
	}


	// Has a sound heard by the ears, with headphones on, from where it comes. The wearer's own within
	// their helmet has no side.
	void HearByEars(const Source &source, const glm::vec3 &relative) const
	{
		MuffleNode &muffle = *source.pMuffle;
		if (!ByEars(source))
		{
			muffle.byEars.store(false, std::memory_order_relaxed);
			return;
		}
		const Acoustics::Toward toward = TowardOf(relative);
		muffle.toward[0].store(toward.right, std::memory_order_relaxed);
		muffle.toward[1].store(toward.up, std::memory_order_relaxed);
		muffle.toward[2].store(toward.ahead, std::memory_order_relaxed);
		muffle.byEars.store(true, std::memory_order_release);
	}


	bool ByEars(const Source &source) const
	{
		return m_headphones && !WithinHelmet(source);
	}


	static Acoustics::Toward TowardOf(const glm::vec3 &relative)
	{
		const float metres = glm::length(relative);
		const glm::vec3 toward =
		    metres > kWithinHead
		        ? relative / metres * Share((metres - kWithinHead) / (kBesideHead - kWithinHead))
		        : glm::vec3{0.0f};
		return {toward.x, toward.y, -toward.z};
	}


	// How much louder than from ahead miniaudio has a sound on the mean of the two speakers, which is
	// what the ears are given: the far one keeps a fifth of what is wholly at the side.
	static float PanOf(const glm::vec3 &relative)
	{
		constexpr float kFarSpeaker = 0.2f;
		const float metres = glm::length(relative);
		const float aside = metres > 0.0f ? std::abs(relative.x) / metres : 0.0f;
		return 0.5f * (1.0f + aside) + std::max(0.5f * (1.0f - aside), kFarSpeaker);
	}


	// Whether a sound is heard within the helmet worn.
	bool WithinHelmet(const Source &source) const
	{
		return source.inHelmet && m_pHelmet != nullptr;
	}


	// How loud beside itself, as it is close to, a sound is heard by the structure about the listener.
	float ByStructure(const Source &source) const
	{
		return m_structure && source.structure == m_structure->entity
		           ? source.fixed * m_structure->share * m_structure->pSound->amount
		           : 0.0f;
	}


	// What the mix makes of a sound as it comes to the listener: how muffled it is, and how much its
	// way lets by of it. One in the structure about them is not silenced itself past its farthest,
	// since that has it from here, so the way does that.
	void ApplyMuffle(Source &source) const
	{
		if (!source.pMuffle || !source.positioned)
			return;
		float muffled = source.muffle;
		float level = 1.0f;
		if (!WithinHelmet(source))
		{
			muffled = std::max(
			    {muffled, source.occluded ? source.occlusion : 0.0f,
			     source.way ? source.way->muffle : 0.0f, ShellMuffle()});
			level = (source.way ? source.way->level : 1.0f) * ShellGain();
		}
		if (ByStructure(source) > 0.0f)
			level *= TaperAt(source, DistanceOf(source));
		if (ByEars(source))
			level /= PanOf(RelativeOf(source));
		source.pMuffle->target.store(muffled, std::memory_order_relaxed);
		source.pMuffle->way.store(level, std::memory_order_relaxed);
	}


	float ShellMuffle() const
	{
		return m_shell.muffle.load(std::memory_order_relaxed);
	}


	float ShellGain() const
	{
		return m_shell.gain.load(std::memory_order_relaxed);
	}


	// Has the structure about the listener and the helmet they wear heard, or fade as they go.
	void HearModes()
	{
		m_structureHears = m_pStructure->Hear(
		    m_structure
		        ? std::optional{ModesNode::Wanted{
		              entt::to_integral(m_structure->entity), m_structure->pSound->below,
		              m_structure->pSound->modes, m_structure->share * m_structure->pSound->amount}}
		        : std::nullopt);
		m_helmetHears = m_pHelmetNode->Hear(
		    m_pHelmet != nullptr ? std::optional{ModesNode::Wanted{
		                               m_helmetWorn, 0.0f, m_pHelmet->modes, m_pHelmet->amount}}
		                         : std::nullopt);
	}


	// Gives a sound to the structure it is fixed to, where that is the one heard, and the wearer's own
	// to the helmet they wear.
	void SendToModes(Source &source) const
	{
		const float volume = source.resting ? 0.0f : BusVolumeOf(source);
		source.pMuffle->fixed.level.store(
		    m_structureHears && ByStructure(source) > 0.0f ? source.fixed * volume : 0.0f,
		    std::memory_order_relaxed);
		source.pMuffle->within.level.store(
		    m_helmetHears && WithinHelmet(source) ? volume : 0.0f, std::memory_order_relaxed);
		source.pMuffle->sendMuffle.store(SendMuffleOf(source), std::memory_order_relaxed);
	}


	float BusVolumeOf(const Source &source) const
	{
		return source.bus == Bus::Master ? 1.0f : VolumeOf(source.bus);
	}


	// How muffled what a sound sends elsewhere is: as a game has it or its bus, and not by what stands
	// before it.
	float SendMuffleOf(const Source &source) const
	{
		return source.bus == Bus::Master ? source.muffle
		                                 : std::max(source.muffle, MuffleOf(source.bus));
	}


	// Where a sound is heard from, in the listener's axes.
	glm::vec3 RelativeOf(const Source &source) const
	{
		if (!source.way)
			return glm::vec3{m_listenerInverse * (source.position - m_listenerPosition)};

		// Between two doors it is less to each side than either, and what that leaves is ahead or
		// behind: the mix is of two sides alone.
		glm::dvec3 toward = m_listenerInverse * source.way->toward;
		const double ahead = 1.0 - toward.x * toward.x - toward.y * toward.y;
		toward.z = std::copysign(std::sqrt(std::max(ahead, 0.0)), toward.z);
		return glm::vec3{toward * double{source.way->metres}};
	}


	// Finds how a sound comes to the listener, by doors or through the wall. One at rest has its turn,
	// as its ring has.
	void FindWay(Source &source) const
	{
		if (!m_soundWays || !source.positioned || !RingAsked(source))
			return;
		if (WithinHelmet(source))
		{
			source.way.reset();
			return;
		}
		const std::optional<SoundWay> found = m_soundWays(source.position);
		if (!found)
		{
			source.way.reset();
			return;
		}
		const glm::dvec3 to = source.position - m_listenerPosition;
		const double straight = glm::length(to);
		const glm::dvec3 side = straight > 0.0 ? to / straight : to;
		if (!found->carried)
		{
			source.way =
			    Way{.toward = side, .metres = static_cast<float>(straight), .level = 0.0f, .door = {}};
			return;
		}
		const float turn = std::min(
		    static_cast<float>(found->turn / (std::numbers::pi / 2.0)) * kMufflePerRightAngle,
		    kMostTurnMuffle);
		const double byDoor = double{FallAt(source, static_cast<float>(found->metres))} * found->open *
		                      double{MuffledGain(turn)};

		// None of it where the door is open and the straight line goes through.
		const double between = std::max(std::min(found->turn / kPastWall, 1.0), 1.0 - found->open);
		const double byWall = double{FallAt(source, static_cast<float>(straight))} * between *
		                      Amplitude(-double{source.wall.wallDecibels});
		const double share =
		    byDoor > 0.0 ? 1.0 / (1.0 + std::pow(byWall / byDoor, kLouderCounts)) : 0.0;
		Way &way = source.way.emplace();
		way.toward = glm::mix(side, found->toward, share);
		way.metres = static_cast<float>(std::lerp(straight, found->metres, share));
		way.muffle = std::lerp(source.wall.wallMuffle, turn, static_cast<float>(share));
		const double alone = double{FallAt(source, way.metres)} * double{MuffledGain(way.muffle)};
		way.level = alone > 0.0 ? static_cast<float>(std::hypot(byDoor, byWall) / alone) : 0.0f;
		if (found->open > 0.0)
			way.door = found->door;
		way.byDoors = static_cast<float>(share);
	}


	// The pitch a sound is heard at, Doppler's shift in it.
	float PitchOf(const Source &source) const
	{
		if (!source.positioned || !source.velocity || !m_listenerVelocity)
			return source.pitch;
		return source.pitch *
		       DopplerPitch(
		           source.position - m_listenerPosition, *source.velocity - *m_listenerVelocity,
		           static_cast<double>(source.doppler) * static_cast<double>(m_dopplerFactor));
	}


	// How much of itself a positioned sound has kept where the listener is: by its distance, the
	// mixer's own falloff, the inverse model's, and what is over it past the farthest; and by its way
	// from another room, as it is heard, its dullness in it; and through the helmet worn. Or by the
	// structure about them, where that is louder.
	float FallOf(const Source &source) const
	{
		if (WithinHelmet(source))
			return FallAt(source, DistanceOf(source));
		return std::max(FallThroughAir(source), ByStructure(source)) * ShellGain();
	}


	// But for the helmet's quiet, which is the structure's too.
	float FallThroughAir(const Source &source) const
	{
		const float level = source.way ? source.way->level : 1.0f;
		const float muffled = source.way ? source.way->muffle : 0.0f;
		return FallAt(source, DistanceOf(source)) * level *
		       MuffledGain(std::max(muffled, ShellMuffle()));
	}


	static float FallAt(const Source &source, float distance)
	{
		const float nearest = source.falloff.minDistance;
		const float past = std::clamp(distance, nearest, FarthestOf(source)) - nearest;
		return TaperAt(source, distance) *
		       (past > 0.0f ? nearest / (nearest + source.falloff.rolloff * past) : 1.0f);
	}


	// Past the farthest the mixer holds what a sound has fallen to however far off it is: over the next
	// kGonePast of that distance it goes smoothly to none.
	static float TaperAt(const Source &source, float distance)
	{
		const float farthest = FarthestOf(source);
		if (distance <= farthest)
			return 1.0f;
		const float past = std::min((distance - farthest) / (farthest * kGonePast), 1.0f);
		return 1.0f - past * past * (3.0f - 2.0f * past);
	}


	// Gives the mixer a sound's volume, and for one with a position what it does not fall by itself.
	// One about to rest is silenced itself, not by its bus alone: what the bus's nodes held of it would
	// be let out when they next mix.
	void ApplyVolume(Source &source) const
	{
		float volume = source.resting || source.restsAt ? 0.0f : source.volume * source.let;
		if (source.positioned && !(ByStructure(source) > 0.0f))
			volume *= TaperAt(source, DistanceOf(source));
		ma_sound_set_volume(source.pSound.get(), volume);
	}


	// By the way it takes.
	float DistanceOf(const Source &source) const
	{
		return source.way ? source.way->metres
		                  : static_cast<float>(glm::distance(source.position, m_listenerPosition));
	}


	static float FarthestOf(const Source &source)
	{
		return std::max(source.falloff.minDistance, source.falloff.maxDistance);
	}


	// The loudest sample from each kLoudnessFrames of a sound's file to its end, shared by every play
	// of it as its decoded frames are, and let go with them. Null for a file not decoded in one piece,
	// one whose length its decoder does not know.
	std::shared_ptr<const std::vector<float>> LoudestOf(const Source &source)
	{
		std::weak_ptr<const std::vector<float>> &shared = m_loudest[source.path];
		if (auto pLoudest = shared.lock())
			return pLoudest;
		const ma_resource_manager_data_supply &data =
		    source.pSound->pResourceManagerDataSource->backend.buffer.pNode->data;
		if (data.type != ma_resource_manager_data_supply_type_decoded ||
		    data.backend.decoded.format != ma_format_f32)
			return nullptr;
		const std::span samples{
		    static_cast<const float *>(data.backend.decoded.pData),
		    data.backend.decoded.decodedFrameCount * data.backend.decoded.channels};
		const std::size_t block = kLoudnessFrames * data.backend.decoded.channels;
		std::vector<float> loudest((samples.size() + block - 1) / block);
		float after = 0.0f;
		for (std::size_t index = loudest.size(); index-- > 0;)
		{
			for (const float sample :
			     samples.subspan(index * block, std::min(block, samples.size() - index * block)))
				after = std::max(after, std::abs(sample));
			loudest[index] = after;
		}
		auto pLoudest = std::make_shared<const std::vector<float>>(std::move(loudest));
		shared = pLoudest;
		return pLoudest;
	}


	// Starts a sound made and placed, or puts it at rest where it cannot be heard as it starts, or
	// until the next Update has given it a place; or has it wait until it is due.
	void Begin(Source &source, const std::optional<Due> &due = {})
	{
		FollowRanks();
		source.length = LengthOf(source);
		if (due)
		{
			source.due = due;
			source.startedAt = kNever;
			ma_sound_set_start_time_in_pcm_frames(source.pSound.get(), kNever);
			ma_sound_start(source.pSound.get());
			SetDue(source, nullptr);
			return;
		}
		source.rests = !source.pFeed && source.length > 0;
		if (source.rests)
		{
			source.pLoudest = LoudestOf(source);
			source.startedAt = source.countedTo = ma_engine_get_time_in_pcm_frames(&m_engine);
			source.fresh = source.excused = HasRanks(source);
			if (source.fresh || LoudnessOf(source).unheard)
				Rest(source);
		}
		ma_sound_start(source.pSound.get());
	}


	// Has a sound that waits begin when it is due as things are now: never, for a place that the
	// music's clock, null for none, is not going to. One that is late begins at once, or is let go.
	void SetDue(Source &source, const Time::MusicClock *pClock)
	{
		const ma_uint64 now = ma_engine_get_time_in_pcm_frames(&m_engine);
		if (source.startedAt < now + kSettledFrames)
			return;
		std::optional<MixClock::Clock::time_point> time;
		bool late = false;
		if (const auto *pTime = std::get_if<MixClock::Clock::time_point>(&source.due->at))
			time = *pTime;
		else if (const double place = std::get<double>(source.due->at); pClock != nullptr)
		{
			time = pClock->TimeOf(place);
			late = !time &&
			       pClock->PlaceAt(m_clock.TimeOf(static_cast<double>(now)) + OutputDelay()) > place;
		}
		const std::int64_t frame =
		    time ? std::llround(m_clock.FrameAt(*time - OutputDelay())) : std::int64_t{0};
		late = late || (time && frame < static_cast<std::int64_t>(now));
		if (late && source.due->dropsLate)
			return Release(static_cast<std::uint32_t>(&source - m_sources.data()));
		const ma_uint64 was = std::exchange(
		    source.startedAt, late   ? now
		                      : time ? static_cast<ma_uint64>(frame)
		                             : kNever);
		ma_sound_set_start_time_in_pcm_frames(source.pSound.get(), source.startedAt);

		// Held up for so long just now that the mix has come to it where it was, it has begun.
		if (was < ma_engine_get_time_in_pcm_frames(&m_engine))
		{
			source.startedAt = was;
			ma_sound_set_start_time_in_pcm_frames(source.pSound.get(), was);
		}
	}


	// Whether a sound is still waiting to begin. One that has begun since it was last asked is from
	// then on as any other, and as if it had been heard all along.
	bool Waits(Source &source)
	{
		if (!source.due || ma_engine_get_time_in_pcm_frames(&m_engine) <= source.startedAt)
			return source.due.has_value();
		source.due.reset();
		source.rests = source.length > 0;
		if (source.rests)
			source.pLoudest = LoudestOf(source);
		source.countedTo = source.startedAt;
		if (HasRanks(source))
		{
			source.rank = 0;
			source.excused = true;
		}
		return false;
	}


	// Has one that was at rest as it began, for what was known of it by then, begin now if it can be
	// heard after all: from its first sample, and so with its attack.
	void BeginAgain(Source &source)
	{
		if (!source.resting || !source.rests || HasRanks(source) ||
		    ma_sound_get_time_in_pcm_frames(source.pSound.get()) != 0)
			return;
		BeginNow(source);
		RestOrWake(source);
	}


	// How loud a sound is close to at its loudest from here to its end, or in its lap, at the volumes
	// it, its bus and master are set to.
	float CloseTo(const Source &source) const
	{
		float gain = source.volume * VolumeOf(Bus::Master);
		if (source.bus != Bus::Master)
			gain *= VolumeOf(source.bus);
		if (source.pLoudest)
		{
			// From the block before, since the clock may be a buffer ahead of what has been mixed.
			const auto block = static_cast<std::size_t>(source.cursor) / kLoudnessFrames;
			const std::size_t from = source.loops || block == 0 ? 0 : block - 1;
			gain *= from < source.pLoudest->size() ? (*source.pLoudest)[from] : 0.0f;
		}
		return gain;
	}


	struct Loudness
	{
		float gain{0.0f};
		bool unheard{false};
	};


	// How loud a sound is where the listener is, by CloseTo, so one that is quiet now and swells later
	// is as loud as it will be; and whether nothing of that can be heard. Its ring, which can be louder
	// than it is itself, counts for that as itself.
	Loudness LoudnessOf(const Source &source, bool withRing = true) const
	{
		const float gain = CloseTo(source);
		const float loudness = source.positioned && gain > 0.0f ? gain * FallOf(source) : gain;
		if (loudness >= kFaintestMixed)
			return {loudness, false};
		if (!source.positioned || gain < kFaintestMixed || !withRing)
			return {loudness, true};
		const Ringing ringing = RingingOf(source);
		return {loudness, gain * ringing.level * ringing.heard < kFaintestMixed};
	}


	float MuffleOf(Bus bus) const
	{
		return m_busMuffles[BusIndex(bus)]->target.load(std::memory_order_relaxed);
	}


	float VolumeOf(Bus bus) const
	{
		return ma_sound_group_get_volume(&m_buses[BusIndex(bus)]);
	}


	// Carries where a sound is in its file on to now, playing or at rest.
	void CountOn(Source &source)
	{
		const ma_uint64 now = ma_engine_get_time_in_pcm_frames(&m_engine);
		const ma_uint64 frames = now - std::exchange(source.countedTo, now);
		source.cursor += static_cast<double>(frames) * static_cast<double>(PitchOf(source));
	}


	// Whether a sound at rest would have ended by now.
	static bool Over(const Source &source)
	{
		return !source.loops && source.cursor >= static_cast<double>(source.length);
	}


	// Where a sound leaves for its bus.
	static ma_node *LastOf(const Source &source)
	{
		return source.pMuffle ? static_cast<ma_node *>(source.pMuffle.get()) : source.pSound.get();
	}


	// Puts a muffle between a flat sound and its bus, by which what it gives the helmet is taken. One
	// that cannot be made leaves the sound as it was.
	void GiveMuffle(Source &source)
	{
		ma_result result = MakeMuffleOf(source);
		if (result == MA_SUCCESS)
			result = ma_node_attach_output_bus(source.pSound.get(), 0, source.pMuffle.get(), 0);
		if (result == MA_SUCCESS && !source.resting)
			result =
			    ma_node_attach_output_bus(source.pMuffle.get(), 0, &m_buses[BusIndex(source.bus)], 0);
		if (result != MA_SUCCESS)
			Refuse("a sound within the helmet", result);
	}


	// Takes a sound out of the mix, which it then costs nothing: detached, it is not so much as passed
	// over. The mix reads nothing of it once that returns, so where it had got to can be asked.
	void Rest(Source &source)
	{
		// Fails for no node and bus there are.
		const ma_result result = ma_node_detach_output_bus(LastOf(source), 0);
		JETTISON_ASSERT(result == MA_SUCCESS);
		if (result != MA_SUCCESS)
			return;
		source.resting = true;
		source.restsAt.reset();
		++m_counters.resting;
		if (source.positioned)
		{
			SendToRooms(source);
			SendToEchoes(source);
		}
		if (source.pMuffle)
			SendToModes(source);

		// Less what the mixer had read of the file and not yet played, which may have been a lap's end.
		ma_uint64 cursor = 0;
		ma_sound_get_cursor_in_pcm_frames(source.pSound.get(), &cursor);
		const ma_uint64 ahead = source.pSound->processingCacheFramesRemaining;
		source.cursor =
		    static_cast<double>(cursor < ahead ? cursor + source.length - ahead : cursor - ahead);

		// Asked again, as the mix may have gone on until it was detached.
		source.countedTo = ma_engine_get_time_in_pcm_frames(&m_engine);
	}


	// Puts a sound back in the mix where it would have been.
	void Wake(Source &source)
	{
		ma_sound *pSound = source.pSound.get();
		const auto from =
		    static_cast<ma_uint64>(std::fmod(source.cursor, static_cast<double>(source.length)));

		// One mixed before eases up from silence. One that never was takes its gain at once, which from
		// the middle of the sound would click.
		if (from > 0 && ma_sound_get_time_in_pcm_frames(pSound) == 0)
			ma_sound_set_fade_in_pcm_frames(pSound, 0.0f, 1.0f, kVolumeEaseFrames);

		// What the mixer had read ahead is of where it was. The mix sets the sound's clock to where it
		// seeks to: set here too, so it is right until then.
		pSound->processingCacheFramesRemaining = 0;
		ma_sound_seek_to_pcm_frame(pSound, from);
		ma_node_set_time(pSound, from);
		source.behind = static_cast<std::int64_t>(source.countedTo - source.startedAt) -
		                static_cast<std::int64_t>(from);
		source.resting = false;
		--m_counters.resting;
		if (source.positioned)
			Place(source);
		else
			ApplyVolume(source);
		const ma_result result =
		    ma_node_attach_output_bus(LastOf(source), 0, &m_buses[BusIndex(source.bus)], 0);
		JETTISON_ASSERT(result == MA_SUCCESS);
	}


	// Whether a sound's ring is asked after in this Update: one at rest has its turn.
	bool RingAsked(const Source &source) const
	{
		const auto index = static_cast<std::size_t>(&source - m_sources.data());
		return !source.resting || m_roomsChanged || index % kRingTurns == m_updates % kRingTurns;
	}


	// Whether the ranks hold for a sound: not one that cannot rest, having no place to come back to,
	// nor one that fades out as it is stopped.
	bool HasRanks(const Source &source) const
	{
		return HasRanks(source, m_ranks);
	}


	static bool HasRanks(const Source &source, const SoundRanks &ranks)
	{
		return source.rests && !ranks.ranks.empty() &&
		       std::ranges::find(ranks.buses, source.bus) != ranks.buses.end();
	}


	std::string_view RanksWanted() const
	{
		return m_askedRanks ? *m_askedRanks : m_levelRanks;
	}


	// Puts in force the set that is wanted, where it is not yet. Every sound goes on from what is heard
	// of it now, and the next RankSounds gives out the places anew.
	void FollowRanks()
	{
		if (RanksWanted() == m_ranksInForce)
			return;
		m_ranksInForce = RanksWanted();
		const auto found = m_rankSets.find(m_ranksInForce);
		const SoundRanks before =
		    std::exchange(m_ranks, found != m_rankSets.end() ? found->second : SoundRanks{});
		m_ranksChanged = true;
		m_keep = static_cast<float>(Amplitude(double{m_ranks.keepDecibels}));
		m_lets.clear();
		for (const SoundRank &rank : m_ranks.ranks)
			m_lets.push_back(static_cast<float>(Amplitude(-double{rank.decibels})));
		if (!m_ranks.ranks.empty())
			m_rankEase = m_ranks.easeSeconds * static_cast<float>(m_sampleRate);
		for (Source &source : m_sources)
		{
			if (!source.pSound)
				continue;
			const bool was = HasRanks(source, before);
			if (HasRanks(source))
			{
				// One with a place still has one, if only the last; one not ranked was heard in full.
				if (was && source.rank)
					source.rank = std::min(*source.rank, m_ranks.ranks.size() - 1);
				else if (!was && !source.resting && !source.restsAt)
				{
					source.rank = 0;
					source.excused = false;
				}
			}
			else if (was)
				LeaveRanks(source);
		}
	}


	// A sound the ranks hold for no more: one that was left out comes back up from nothing, one that
	// only could not be heard is heard when it can be, and one not yet begun begins.
	void LeaveRanks(Source &source)
	{
		source.rank.reset();
		if (std::exchange(source.fresh, false))
		{
			BeginNow(source);
			RestOrWake(source);
		}
		else if (source.unheard)
			source.let = 1.0f;
		else if (source.resting)
			source.let = 0.0f;
	}


	// It begins now and not when it was asked for, so what was mixed since takes nothing of it.
	void BeginNow(Source &source) const
	{
		source.cursor = 0.0;
		source.startedAt = source.countedTo = ma_engine_get_time_in_pcm_frames(&m_engine);
	}


	// Eases a sound that ranks held for, and do no more, to all of itself.
	void EaseBack(Source &source) const
	{
		if (source.let >= 1.0f)
			return;
		source.let = std::min(source.let + m_rankStep, 1.0f);
		ApplyVolume(source);
	}


	// Gives the ranks' places to what matters most, eases each sound to what its rank lets through of
	// it, and rests those with no place. What cannot be heard asks for none, unless there is so much of
	// it that together it can be.
	void RankSounds()
	{
		FollowRanks();
		const bool changed = std::exchange(m_ranksChanged, false);
		const ma_uint64 now = ma_engine_get_time_in_pcm_frames(&m_engine);
		const ma_uint64 frames = now - std::exchange(m_rankedTo, now);
		m_rankStep = static_cast<float>(frames) / m_rankEase;
		if (m_ranks.ranks.empty())
			return;
		m_candidates.clear();
		m_crowd.clear();
		float crowd = 0.0f;
		for (Source &source : m_sources)
		{
			if (!source.pSound || !HasRanks(source))
				continue;
			if (std::exchange(source.fresh, false))
				BeginNow(source);
			else
				CountOn(source);
			const bool ringAsked = RingAsked(source);
			const Loudness loudness = LoudnessOf(source, ringAsked);
			source.loudness = loudness.gain;
			source.unheard = loudness.unheard;
			source.given.reset();
			Candidate candidate{
			    source.loudness * source.weight, 0.0f, source.rank.value_or(m_ranks.ranks.size()),
			    ChangedLately(source, now) && !source.excused && !changed, &source};
			if (!source.unheard)
			{
				m_candidates.push_back(candidate);
				continue;
			}

			// One silent of itself, as an engine that is off, may be back at once whatever the rest do.
			source.excused = source.excused || (ringAsked && source.loudness == 0.0f);
			candidate.order = source.loudness * (source.rank ? m_keep : 1.0f);
			crowd += source.loudness * source.loudness;
			m_crowd.push_back(candidate);
		}
		if (crowd > kFaintestMixed * kFaintestMixed)
			AddCrowd();
		else
			for (const Candidate &candidate : m_crowd)
				candidate.pSource->excused =
				    candidate.pSource->excused || RingAsked(*candidate.pSource);
		GivePlaces();
		for (Source &source : m_sources)
			if (source.pSound && HasRanks(source))
				TakeRank(source, now, frames, changed);
		for (const Candidate &candidate : m_candidates)
			candidate.pSource->excused = false;
	}


	static bool ChangedLately(const Source &source, ma_uint64 now)
	{
		return source.changedAt && now - *source.changedAt < kRankHoldFrames;
	}


	// Of the sounds that cannot be heard one by one, lets go of the quietest that together still cannot
	// be, and has the others ask for places too.
	void AddCrowd()
	{
		std::ranges::sort(m_crowd, Before);
		float gone = 0.0f;
		for (const Candidate &candidate : std::views::reverse(m_crowd))
		{
			gone += candidate.order * candidate.order;
			if (gone > kFaintestMixed * kFaintestMixed)
				m_candidates.push_back(candidate);
		}
	}


	// Rank by rank, the places to those that matter most of the sounds left. One with a place as good
	// counts for more, so that two much alike do not take turns.
	void GivePlaces()
	{
		std::span<Candidate> left{m_candidates};
		for (std::size_t rank = 0; rank < m_ranks.ranks.size() && !left.empty(); ++rank)
		{
			for (Candidate &candidate : left)
			{
				candidate.order = candidate.importance * (candidate.rank <= rank ? m_keep : 1.0f);
				if (candidate.held && candidate.rank > rank)
					candidate.order = kNotYet;
			}
			const std::size_t places = std::min<std::size_t>(left.size(), m_ranks.ranks[rank].places);
			std::ranges::partial_sort(left, left.begin() + static_cast<std::ptrdiff_t>(places), Before);
			std::size_t taken = 0;
			for (; taken < places && left[taken].order != kNotYet; ++taken)
				left[taken].pSource->given = rank;
			left = left.subspan(taken);
		}
	}


	// One step of a sound's way to the rank it is given. What a change of set moves is no change of its
	// own.
	void TakeRank(Source &source, ma_uint64 now, ma_uint64 frames, bool setChanged)
	{
		if (setChanged)
			source.rank = source.given;
		else if (source.given != source.rank)
		{
			const bool falls = source.rank && (!source.given || *source.given > *source.rank);
			source.changedAt = source.excused && !falls ? std::nullopt : std::optional{now};
			source.rank = source.given;
		}
		const float to = source.rank ? m_lets[*source.rank] : 0.0f;
		if (source.resting)
		{
			if (!source.rank || Over(source))
				return;
			source.let = 0.0f;
			Wake(source);
		}
		if (source.rank)
		{
			source.restsAt.reset();
			source.let =
			    source.excused ? to : std::clamp(to, source.let - m_rankStep, source.let + m_rankStep);
		}
		else
		{
			// Silent soon enough to be out of the mix by the ease's end.
			const float step =
			    static_cast<float>(frames) / (m_rankEase - static_cast<float>(kUnheardFrames));
			source.let = source.unheard ? 0.0f : std::max(source.let - step, 0.0f);
			if (source.let == 0.0f && !source.restsAt)
				source.restsAt = now + kUnheardFrames;
			else if (source.restsAt && now >= *source.restsAt)
			{
				Rest(source);
				return;
			}
		}
		ApplyVolume(source);
	}


	// Silences a sound that cannot be heard, puts it at rest once it is silent, and brings one back
	// that can be heard again.
	void RestOrWake(Source &source)
	{
		CountOn(source);
		const bool unheard = LoudnessOf(source, RingAsked(source)).unheard;
		if (source.resting)
		{
			if (!unheard && !Over(source))
				Wake(source);
			return;
		}
		if (unheard == source.restsAt.has_value())
		{
			if (unheard && source.countedTo >= *source.restsAt)
				Rest(source);
			return;
		}
		source.restsAt = unheard ? std::optional{source.countedTo + kUnheardFrames} : std::nullopt;
		ApplyVolume(source);
	}


	// How a positioned sound rings: how loud it is sent to its room beside itself, unlowered by its
	// distance; how loud that room is heard, at the rooms' volume; the ring that is the room's, none
	// while it waits for one or there is no room; and the room's id.
	struct Ringing
	{
		float level{0.0f};
		float heard{0.0f};
		std::optional<std::size_t> ring;
		std::uint64_t room{0};
		float within{0.0f};

		// What of the sound is left over its way within the room.
		float fall{0.0f};
	};


	// The ring falls by the square root of what the sound itself does over the way it goes within the
	// room, so far off it is mostly ring. One that can barely be heard sends less, down to none, and is
	// detached, so the rooms are given what is heard and no more, however many play.
	Ringing RingingOf(const Source &source) const
	{
		if (m_heard.empty() || source.roomShare <= 0.0f || WithinHelmet(source))
			return {};
		const std::optional<RoomWay> way =
		    m_ways ? m_ways(source.position, source.room)
		           : std::optional{RoomWay{.metres = double{DistanceOf(source)}}};
		if (!way || way->room >= m_heard.size())
			return {};
		const Heard &room = m_heard[way->room];
		const float fall = FallAt(source, static_cast<float>(way->metres));
		const float heard = source.volume * fall * way->gain * room.gain;
		if (heard <= kFaintestHeard)
			return {0.0f, 0.0f, std::nullopt, 0, way->within};
		return {
		    source.roomShare * way->gain * std::sqrt(fall) * Share(heard / kFaintestHeard - 1.0f),
		    room.gain * m_roomsVolume,
		    room.ring,
		    room.id,
		    way->within,
		    fall};
	}


	// A sound rings in one room. One that comes to be in another is let go by the first, eased to
	// silence there, before it is given to the next, so neither clicks.
	void SendToRooms(Source &source)
	{
		const Ringing ringing = source.resting ? Ringing{} : RingingOf(source);
		const std::optional<std::size_t> into = ringing.level > 0.0f ? ringing.ring : std::nullopt;
		source.within = ringing.within;
		MuffleNode &muffle = *source.pMuffle;
		const float volume = BusVolumeOf(source);
		const float sends =
		    ringing.level * volume * std::sqrt(1.0f - AimReflections(source, ringing, volume));
		muffle.send.store(
		    into && (!source.ring || source.ring == into) ? sends : 0.0f, std::memory_order_relaxed);
		if (source.ring && source.ring != into)
		{
			if (!source.resting && !muffle.sendsNothing.load(std::memory_order_relaxed))
				return;
			const ma_result result = ma_node_detach_output_bus(&muffle.base, 1);

			// Neither this nor attaching fails for a node and a bus there are.
			JETTISON_ASSERT(result == MA_SUCCESS);
			if (result != MA_SUCCESS)
				return;
			source.ring.reset();
			--m_counters.ringing;
			muffle.send.store(into ? sends : 0.0f, std::memory_order_relaxed);
		}
		source.room = into ? ringing.room : 0;
		if (!into || source.ring)
			return;
		const ma_result result =
		    ma_node_attach_output_bus(&muffle.base, 1, m_pRooms.get(), static_cast<ma_uint32>(*into));
		JETTISON_ASSERT(result == MA_SUCCESS);
		if (result != MA_SUCCESS)
			return;
		source.ring = into;
		++m_counters.ringing;
	}


	// Gives the loudest sounds in the listener's room a voice each for what its walls give back of
	// them. One that has a voice keeps it until another is louder by kReflectedKept, and one that has
	// lost it is eased out of it before it may have another.
	void ChooseReflected()
	{
		m_reflectable.clear();
		if (m_walls && m_mostReflected > 0)
			for (Source &source : m_sources)
			{
				if (!source.pSound || source.due || !source.ring || source.resting ||
				    !(source.within > 0.0f) || source.room != m_walls->room)
					continue;
				const Loudness loudness = LoudnessOf(source, false);
				if (!loudness.unheard)
					m_reflectable.push_back(
					    {.order = loudness.gain * (source.voice ? kReflectedKept : 1.0f),
					     .pSource = &source});
			}
		const std::size_t places = std::min(m_reflectable.size(), m_mostReflected);
		std::ranges::partial_sort(
		    m_reflectable, m_reflectable.begin() + static_cast<std::ptrdiff_t>(places), Before);
		for (const Candidate &candidate : std::span{m_reflectable}.first(places))
			candidate.pSource->reflected = true;
		for (Source &source : m_sources)
		{
			const bool reflected = std::exchange(source.reflected, false);
			if (!reflected)
				LeaveVoice(source);
			else if (!source.voice && source.pMuffle->reflectsNothing.load(std::memory_order_acquire))
			{
				source.voice = m_pReflections->Take();
				m_counters.reflected += source.voice ? 1 : 0;
			}
		}
		m_pReflections->Settle();
	}


	void LeaveVoice(Source &source)
	{
		if (!source.voice)
			return;
		source.pMuffle->reflects.store(false, std::memory_order_relaxed);
		m_pReflections->Leave(*std::exchange(source.voice, std::nullopt));
		--m_counters.reflected;
	}


	// Aims what each wall gives back of a sound that has a voice for it: from its image behind the
	// wall, as loud beside it as that is further off, and as the room is heard to ring. Returns what
	// share of the energy of its ring that is.
	float AimReflections(const Source &source, const Ringing &ringing, float volume)
	{
		if (!source.voice)
			return 0.0f;
		ReflectionNode::Each aims;
		const float energy =
		    m_walls && ringing.room == m_walls->room ? Images(source, ringing, aims) : 0;
		const float level =
		    ringing.level * ringing.heard * volume *
		    (energy > 0.0f ? m_walls->amount * std::sqrt(std::min(kMostGiven / energy, 1.0f)) : 0.0f);
		for (Acoustics::Reflection &aim : aims)
			for (float &side : aim.sides)
				side *= level;
		m_pReflections->Aim(*source.voice, aims);
		source.pMuffle->voice.store(*source.voice, std::memory_order_relaxed);
		source.pMuffle->reflects.store(true, std::memory_order_release);
		return std::min(energy, kMostGiven);
	}


	// What each wall gives back of a sound beside its ring, the ring being 1, and the energy of it all
	// beside the ring's.
	float Images(const Source &source, const Ringing &ringing, ReflectionNode::Each &aims) const
	{
		using Acoustics::Reflections;
		const RoomWalls &walls = m_walls->walls;
		const glm::dvec3 heard = (m_listenerPosition - walls.middle) * walls.axes;
		const glm::dvec3 sound = (source.position - walls.middle) * walls.axes;
		const double straight = glm::distance(heard, sound);
		const float whole = std::sqrt(ringing.fall) * ringing.within * m_walls->share;
		float energy = 0.0f;
		std::array<Acoustics::Toward, Reflections::kWalls> toward{};
		for (std::size_t wall = 0; wall < Reflections::kWalls; ++wall)
		{
			const auto axis = static_cast<glm::length_t>(wall / 2);
			const double way = wall % 2 == 0 ? -1.0 : 1.0;
			const double before = walls.half[axis] - way * sound[axis];
			const Acoustics::Absorption &absorbs = walls.absorbs[wall];
			if (!(before > 0.0) || !(way * heard[axis] < walls.half[axis]) || !(absorbs.middle < 1.0f))
				continue;
			glm::dvec3 to = sound - heard;
			to[axis] += 2.0 * way * before;
			const double metres = glm::length(to);
			Acoustics::Reflection &aim = aims[wall];
			aim.delay =
			    static_cast<float>((metres - straight) / m_speedOfSound * kMixRate) + kBusFrames;
			aim.low = std::sqrt((1.0f - absorbs.low) / (1.0f - absorbs.middle));
			aim.high = std::sqrt((1.0f - absorbs.high) / (1.0f - absorbs.middle));
			const auto nearer = static_cast<float>(
			    std::max(straight, kNearestStraight) / std::max(metres, kNearestStraight));
			const float level = whole * std::sqrt(1.0f - absorbs.middle) * nearer *
			                    Share((1.0f - aim.delay / Reflections::kMostDelay) / kFarReflection);
			const glm::dvec3 from = m_listenerInverse * (walls.axes * to);
			toward[wall] = TowardOf(glm::vec3{from});
			aim.sides = SidesOf(metres > 0.0 ? from.x / metres : 0.0);
			for (std::size_t channel = 0; channel < kMixChannels; ++channel)
			{
				aim.sides[channel] *= level;
				for (std::size_t other = 0; other <= wall; ++other)
					energy += (other == wall ? 0.5f : 1.0f) * aim.sides[channel] *
					          aims[other].sides[channel] *
					          Share(1.0f - std::abs(aim.delay - aims[other].delay) / kTogetherFrames);
			}
		}
		for (std::size_t wall = 0; wall < Reflections::kWalls; ++wall)
			GiveToEars(toward[wall], aims[wall], aims[Reflections::kWalls + wall]);
		return energy;
	}


	// Parts what a wall gives back in two with headphones on, one for each ear, by when and how loud it
	// hears that side. With none the second waits, silent, where the first is.
	void GiveToEars(
	    const Acoustics::Toward &toward, Acoustics::Reflection &left,
	    Acoustics::Reflection &right) const
	{
		right = left;
		right.sides = {};
		if (!m_headphones || left.sides == right.sides)
			return;
		const float level = std::hypot(left.sides[0], left.sides[1]) / std::numbers::sqrt2_v<float>;
		const auto rough = m_pEars->RoughlyFrom(toward);
		for (std::size_t ear = 0; ear < kMixChannels; ++ear)
		{
			Acoustics::Reflection &aim = ear == 0 ? left : right;
			const auto &[low, middle, high] = rough[ear].bands;
			aim.delay += rough[ear].delay;
			aim.sides = {};
			aim.sides[ear] = level * middle;
			aim.low *= low / middle;
			aim.high *= high / middle;
		}
	}


	// Reads the head's file and has it heard. False, with a warning in the log, where there is none.
	bool WearHead(const Head &head)
	{
		if (m_pEars && head == m_worn)
			return true;
		const std::string file = std::format("{}{}.bin", kEarsDirectory, head.name);
		std::unique_ptr<const Acoustics::Ears> pEars;
		try
		{
			const std::optional<std::vector<std::byte>> bytes = m_vfs.pFiles->Read(file);
			if (!bytes)
				throw std::runtime_error("there is no such file");
			pEars = std::make_unique<const Acoustics::Ears>(*bytes, head.fit);
		}
		catch (const std::exception &error)
		{
			Core::Log(
			    Core::Severity::Warning, kAudio, "Headphones are left as they were: {}: {}", file,
			    error.what());
			return false;
		}

		// The mix may still be at a buffer that began with the ears before.
		const ma_uint64 now = ma_engine_get_time_in_pcm_frames(&m_engine);
		std::erase_if(
		    m_pastEars, [now](const auto &past) { return now > past.second + kUnheardFrames; });
		if (m_pEars)
			m_pastEars.emplace_back(std::move(m_pEars), now);
		m_pEars = std::move(pEars);
		m_ears.store(m_pEars.get(), std::memory_order_release);
		m_worn = head;
		return true;
	}


	// By the way from the sound's image behind each face, which is as far as by the face itself.
	void SendToEchoes(Source &source)
	{
		const float volume = source.volume * BusVolumeOf(source);
		const float open = WithinHelmet(source)
		                       ? 0.0f
		                       : m_open * (1.0f - source.within) * source.roomShare * m_roomsVolume;
		bool any = false;
		for (std::size_t index = 0; index < m_faces.size(); ++index)
		{
			const EchoFace &face = m_faces[index];
			MuffleNode::Echo &echo = source.pMuffle->echoes[index];
			const double before = glm::dot(source.position - face.point, face.normal);
			float level = 0.0f;
			if (m_air && !source.resting && before > 0.0 && face.strength * open > 0.0f)
			{
				const glm::dvec3 image = source.position - 2.0 * before * face.normal;
				const double metres = glm::distance(image, m_listenerPosition);
				const double longer = metres - glm::distance(source.position, m_listenerPosition);
				const float heard =
				    face.strength * open * FallAt(source, static_cast<float>(metres)) *
				    Share(
				        static_cast<float>(
				            (longer - kLeastEchoMetres) / (kFullEchoMetres - kLeastEchoMetres)));
				level = kEchoLevel * heard * Share(volume * heard / kFaintestEcho - 1.0f);
				if (level > 0.0f)
					echo.delay.store(
					    std::clamp(
					        static_cast<std::uint32_t>(longer / m_speedOfSound * kMixRate),
					        EchoNode::kLeastDelay, EchoNode::kMostDelay),
					    std::memory_order_relaxed);
			}
			any = any || level > 0.0f;
			echo.level.store(level * BusVolumeOf(source), std::memory_order_relaxed);
		}
		if (std::exchange(source.echoes, any) != any)
			m_counters.echoing = any ? m_counters.echoing + 1 : m_counters.echoing - 1;
	}


	void SetAir(const std::optional<Acoustics::AirState> &air)
	{
		// The mix may still be at a buffer that began with the losses before.
		const ma_uint64 now = ma_engine_get_time_in_pcm_frames(&m_engine);
		std::erase_if(
		    m_pastLosses, [now](const auto &past) { return now > past.second + kUnheardFrames; });
		if (air == m_air)
			return;
		m_air = air;
		if (m_pLosses)
			m_pastLosses.emplace_back(std::move(m_pLosses), now);
		m_pLosses = air ? std::make_unique<const Acoustics::AirLosses>(*air) : nullptr;
		m_losses.store(m_pLosses.get(), std::memory_order_release);
		m_speedOfSound = air ? Acoustics::SpeedOfSound(*air) : kSpeedOfSound;
		m_pEchoes->Run(air.has_value());
	}


	void SetEchoes(std::span<const EchoFace> faces)
	{
		m_faces = {};
		std::ranges::copy(faces.first(std::min(faces.size(), m_faces.size())), m_faces.begin());
		for (std::size_t index = 0; index < m_faces.size(); ++index)
		{
			if (m_faces[index].strength == 0.0f)
				continue;
			const glm::dvec3 to = m_listenerInverse * (m_faces[index].point - m_listenerPosition);
			const double metres = std::max(glm::length(to), 1.0);
			const std::array<float, kMixChannels> sides = SidesOf(to.x / metres);
			m_pEchoes->Aim(index, sides[0], sides[1], static_cast<float>(2.0 * metres));
		}
	}


	void SetRooms(std::span<const HeardRoom> rooms)
	{
		float within = 0.0f;
		m_walls.reset();
		for (const HeardRoom &room : rooms)
		{
			within += room.share;
			if (room.walls && room.share > (m_walls ? m_walls->share : 0.0f))
				m_walls = {room.id, room.share, room.sound.amount, *room.walls};
		}
		m_open = 1.0f - Share(within);
		m_wanted.clear();
		for (const HeardRoom &room : rooms)
			m_wanted.push_back({room.name, room.id, room.sound, LevelsOf(room)});
		std::swap(m_heard, m_heardBefore);
		m_heard.clear();
		if (!m_pRooms->Hear(m_wanted) || m_roomsVolume == 0.0f)
			return;
		for (const HeardRoom &room : rooms)
		{
			const Heard &heard = m_heard.emplace_back(
			    room.id, room.Gain(), room.sound.amount, m_pRooms->RingOf(room.name, room.id));
			const auto before = std::ranges::find(m_heardBefore, room.id, &Heard::id);
			m_roomsChanged =
			    m_roomsChanged || before == m_heardBefore.end() || before->ring != heard.ring;
		}
	}


	// How a room's ring is let out to the two speakers: all about the listener from within it, and from
	// its door, the more so the less of the way round that takes up.
	RoomNode::Levels LevelsOf(const HeardRoom &room) const
	{
		const float gain = room.Gain() * m_roomsVolume;
		const float about = std::clamp(room.around, 0.0f, 1.0f);
		const auto to = glm::vec3{m_listenerInverse * (room.from - m_listenerPosition)};
		const float distance = glm::length(to);
		if (about == 1.0f || distance == 0.0f)
			return {gain, 0.0f, 0.0f, gain};
		const float turn = (to.x / distance + 1.0f) * std::numbers::pi_v<float> / 4.0f;
		const float beside = std::sqrt(1.0f - about);
		const float left = beside * std::cos(turn);
		const float right = beside * std::sin(turn);
		RoomNode::Levels levels{std::sqrt(about) + left, left, right, std::sqrt(about) + right};

		// As strong in all as it is from within, the two having nothing in common.
		float power = 0.0f;
		for (const float level : levels)
			power += level * level;
		for (float &level : levels)
			level *= gain * std::sqrt(2.0f / power);
		return levels;
	}


	// Asks what stands before the next few sounds: those asked in the fewest rounds, and of them the
	// nearest, so each is asked once before any is again, and a new one before all. One from another
	// room is asked in one round of the wall, and in the next of what is before its door.
	void AskObstructions()
	{
		if (!m_obstructed)
			return;
		m_asked.clear();
		std::uint64_t latest = 0;
		for (Source &source : m_sources)
			if (source.pSound && source.positioned && (source.occlusion > 0.0f || source.way) &&
			    !source.resting)
			{
				latest = std::max(latest, source.round);
				m_asked.push_back(
				    {source.round, glm::distance(source.position, m_listenerPosition), &source});
			}
		const auto last = m_asked.begin() +
		                  static_cast<std::ptrdiff_t>(std::min(m_asked.size(), kObstructionsAnUpdate));
		std::ranges::partial_sort(
		    m_asked, last, {},
		    [](const Asked &asked) { return std::pair{asked.round, asked.distance}; });
		for (const Asked &asked : std::span{m_asked.begin(), last})
		{
			Source &source = *asked.pSource;
			const bool ofWall =
			    source.way && (source.occlusion == 0.0f || !source.way->door || source.round % 2 == 0);
			source.round = std::max(source.round + 1, latest);
			++m_counters.obstructionsAsked;
			const std::optional<std::string_view> met = m_obstructed(
			    m_listenerPosition, source.way && !ofWall ? *source.way->door : source.position,
			    source.emitter);
			if (ofWall)
			{
				const auto surface = m_surfaces.find(met.value_or(std::string_view{}));
				source.wall = surface != m_surfaces.end() ? surface->second : SurfaceSound{};
				continue;
			}
			source.occluded = met.has_value();
			ApplyMuffle(source);
		}
	}


	static void OnLog(void *pUserData, ma_uint32 level, const char *pMessage)
	{
		auto &state = *static_cast<AudioState *>(pUserData);
		std::string_view message(pMessage);
		while (!message.empty() && (message.back() == '\n' || message.back() == '\r'))
			message.remove_suffix(1);

		// miniaudio's info is a device's details, line by line: debug here, with one line of the
		// engine's own at info saying what plays through what.
		Core::Severity severity = Core::Severity::Debug;
		if (level == MA_LOG_LEVEL_ERROR)
			severity = Core::Severity::Error;
		else if (level == MA_LOG_LEVEL_WARNING)
			severity = Core::Severity::Warning;
		if (severity >= Core::Severity::Warning)
			state.m_problems.fetch_add(1, std::memory_order_relaxed);
		LogInCallback(severity, "{}", message);
	}

	VfsBridge m_vfs;
	ma_log m_log{};
	ma_resource_manager m_resources{};
	ma_context m_context{};
	MixClock m_clock{kMixRate};

	// The machine's JACK, where that is the output, and what it mixes to before the sides are parted.
	std::unique_ptr<JackClient> m_pJack;
	std::array<float, kMixChunkFrames * kMixChannels> m_chunk{};

	// What comes in, and the same for whoever mixes, once it is whole; and how loud it is to be.
	LiveInputNode::Handle m_pLive;
	std::atomic<LiveInputNode *> m_live{nullptr};
	std::atomic<float> m_liveVolume{0.0f};
	ma_engine m_engine{};
	Groups m_buses{};

	// Each bus's, between it and master, or master and the output.
	Muffles m_busMuffles;

	// Every group made, in the order made.
	std::vector<ma_sound_group *> m_groups;

	// Between the buses under master and master, with rules; null without.
	DuckNode::Handle m_pDuck;

	// Into the rules, or master, and stopped while no room is heard.
	RoomNode::Handle m_pRooms;
	float m_roomsVolume{1.0f};
	RoomWays m_ways;
	SoundWays m_soundWays;
	std::map<std::string, SurfaceSound, std::less<>> m_surfaces;

	// The rooms last set, in their order: which each is, how loud it is heard, how loud it rings of
	// itself, and its ring.
	struct Heard
	{
		std::uint64_t id{0};
		float gain{0.0f};
		float amount{0.0f};
		std::optional<std::size_t> ring;
	};
	std::vector<Heard> m_heard;
	std::vector<Heard> m_heardBefore;

	// Whether one has come since the last Update, and how many of those there have been.
	bool m_roomsChanged{false};
	std::size_t m_updates{0};
	std::vector<RoomNode::Wanted> m_wanted;

	// The air, what it takes, which the mix reads, and the losses it may be reading still, each with
	// when it was put aside.
	std::optional<Acoustics::AirState> m_air;
	std::unique_ptr<const Acoustics::AirLosses> m_pLosses;
	std::atomic<const Acoustics::AirLosses *> m_losses{nullptr};
	std::vector<std::pair<std::unique_ptr<const Acoustics::AirLosses>, ma_uint64>> m_pastLosses;
	double m_speedOfSound{kSpeedOfSound};

	// Beside the rooms' node, stopped with no air; the faces it answers for, and how much of the
	// listener's place is out of doors.
	EchoNode::Handle m_pEchoes;
	std::array<EchoFace, kEchoesHeard> m_faces{};
	float m_open{1.0f};

	// Beside them, stopped while nothing is reflected; the walls about the listener, whose room it is,
	// how much of that they are in and how loud it rings; and how many sounds are at most.
	ReflectionNode::Handle m_pReflections;
	struct Walls
	{
		std::uint64_t room{0};
		float share{0.0f};
		float amount{0.0f};
		RoomWalls walls;
	};
	std::optional<Walls> m_walls;
	std::size_t m_mostReflected{kMostReflected};

	// Beside them too, each stopped while it has nothing to sound with: the structure about the
	// listener, and the helmet they wear, with which of those there are it is, from 1, 0 for none. And
	// whether each takes what is given it, which one that comes after another does once that is gone.
	Shell m_shell;
	ModesNode::Handle m_pStructure;
	std::optional<HeardStructure> m_structure;
	bool m_structureHears{false};
	ModesNode::Handle m_pHelmetNode;
	HelmetSounds m_helmets;
	const HelmetSound *m_pHelmet{nullptr};
	std::uint64_t m_helmetWorn{0};
	bool m_helmetHears{false};

	// The ears headphones are heard by, once they have been asked for, and whose they are; the head
	// there is to be, and whether they are on.
	std::unique_ptr<const Acoustics::Ears> m_pEars;
	std::atomic<const Acoustics::Ears *> m_ears{nullptr};
	std::vector<std::pair<std::unique_ptr<const Acoustics::Ears>, ma_uint64>> m_pastEars;
	Head m_worn;
	Head m_head;
	bool m_headphones{false};
	bool m_logMade{false};
	bool m_resourcesMade{false};
	bool m_contextMade{false};
	bool m_engineMade{false};
	bool m_device{false};
	std::uint32_t m_sampleRate{0};

	std::vector<Source> m_sources;
	std::vector<std::uint32_t> m_free;

	// LoudestOf's, by path, for as long as a sound that plays it holds them.
	std::unordered_map<std::string, std::weak_ptr<const std::vector<float>>> m_loudest;
	SourceHandle m_music;
	MusicPieces m_pieces;
	bool m_hasClock{false};

	// Pieces fading out under a stop time, no longer the music: a cut must reach them too.
	std::vector<SourceHandle> m_fadingOut;
	std::vector<std::string> m_playlist;
	std::size_t m_nextPiece{0};

	// The playlist's next piece, opening or open: reset by ~AudioState, before the resource manager.
	Stream m_pNext;
	ma_uint64 m_crossfadeFrames{0};
	glm::dvec3 m_listenerPosition{0.0};
	glm::dquat m_listenerInverse{1.0, 0.0, 0.0, 0.0};
	std::optional<glm::dvec3> m_listenerVelocity;
	float m_dopplerFactor{1.0f};

	struct Asked
	{
		std::uint64_t round;
		double distance;
		Source *pSource;
	};
	Obstructed m_obstructed;

	// The sets of ranks there are; the level's, and what is asked for over it; the one in force, and
	// whether it has come to be since the places were last given.
	SoundRankSets m_rankSets;
	std::string m_levelRanks{kNoRanks};
	std::optional<std::string> m_askedRanks;
	std::string m_ranksInForce{kNoRanks};
	bool m_ranksChanged{false};

	// The ranks in force, how much more one with a place counts, what each lets through of a sound, how
	// long their ease is, which outlasts them, and what share of it the last Update was; and the
	// mixer's clock as they were last given.
	SoundRanks m_ranks;
	float m_keep{1.0f};
	std::vector<float> m_lets;
	float m_rankEase{1.0f};
	float m_rankStep{0.0f};
	ma_uint64 m_rankedTo{0};

	// A sound that asks for a place: how loud it is and matters, what it is ordered by, its rank, past
	// the last for none, and whether it changed too lately to rise.
	struct Candidate
	{
		float importance{0.0f};
		float order{0.0f};
		std::size_t rank{0};
		bool held{false};
		Source *pSource{nullptr};
	};

	// The order of one that may not have the place.
	static constexpr float kNotYet = -1.0f;


	// Of two alike the one in the lower slot, which is the same one every run.
	static bool Before(const Candidate &a, const Candidate &b)
	{
		return a.order != b.order ? a.order > b.order : a.pSource < b.pSource;
	}


	// Kept for their storage, as is the next.
	std::vector<Candidate> m_candidates;
	std::vector<Candidate> m_crowd;
	std::vector<Candidate> m_reflectable;
	std::vector<Asked> m_asked;
	AudioCounters m_counters;

	// miniaudio logs from its own threads too.
	std::atomic<std::size_t> m_problems{0};
};
} // namespace Detail


std::string_view BusName(Bus bus)
{
	RegisterTypes();
	return Reflect::EnumName(bus);
}


std::optional<Bus> BusFromName(std::string_view name)
{
	for (const Bus bus : kBuses)
		if (BusName(bus) == name)
			return bus;
	return std::nullopt;
}


AudioSystem::AudioSystem(const Vfs::FileSystem &files, const AudioOptions &options)
    : m_pState(std::make_unique<Detail::AudioState>())
{
	// Made first, so a start that throws part of the way is unwound by its destructor.
	m_pState->Init(files, options);
}


AudioSystem::~AudioSystem() = default;


void AudioSystem::SetBusVolume(Bus bus, float volume)
{
	const float linear = std::clamp(volume, 0.0f, kMostVolume);
	ma_sound_group_set_volume(&m_pState->m_buses[BusIndex(bus)], linear);
}


void AudioSystem::SetBusMuffle(Bus bus, float amount)
{
	m_pState->m_busMuffles[BusIndex(bus)]->target.store(Share(amount), std::memory_order_relaxed);
}


float AudioSystem::BusVolume(Bus bus) const
{
	return ma_sound_group_get_volume(&m_pState->m_buses[BusIndex(bus)]);
}


SourceHandle AudioSystem::Play(
    std::string_view virtualPath, Bus bus, const glm::dvec3 &position, bool loop,
    const Falloff &falloff, float volume, float fadeSeconds, const std::optional<Due> &due)
{
	return StartPlaced(
	    m_pState->Start(virtualPath, bus, MA_SOUND_FLAG_DECODE, loop), bus, position, falloff, volume,
	    fadeSeconds, due);
}


SourceHandle AudioSystem::PlayStream(
    std::shared_ptr<StreamFeed> pFeed, Bus bus, const glm::dvec3 &position, const Falloff &falloff,
    float volume)
{
	return StartPlaced(
	    m_pState->StartFeed(std::move(pFeed), bus), bus, position, falloff, volume, 0.0f);
}


SourceHandle AudioSystem::StartPlaced(
    SourceHandle handle, Bus bus, const glm::dvec3 &position, const Falloff &falloff, float volume,
    float fadeSeconds, const std::optional<Due> &due)
{
	Detail::Source *pSource = m_pState->Find(handle);
	if (pSource == nullptr)
		return handle;
	ma_sound *pSound = pSource->pSound.get();
	const auto works = [&](ma_result result)
	{
		if (result == MA_SUCCESS)
			return true;
		m_pState->Refuse("a positioned sound", result);
		m_pState->Release(handle.index);
		return false;
	};
	if (!works(m_pState->MakeMuffleOf(*pSource)) ||
	    !works(ma_node_attach_output_bus(pSound, 0, pSource->pMuffle.get(), 0)))
		return {};
	pSource->pMuffle->pDistance = &pSound->engineNode.spatializer.gainer;
	pSource->pMuffle->ppAir = &m_pState->m_losses;
	pSource->pMuffle->ppEars = &m_pState->m_ears;
	ma_sound_set_positioning(pSound, ma_positioning_relative);
	ma_sound_set_attenuation_model(pSound, ma_attenuation_model_inverse);
	pSource->falloff = falloff;
	ma_sound_set_min_distance(pSound, falloff.minDistance);
	ma_sound_set_max_distance(pSound, falloff.maxDistance);
	ma_sound_set_rolloff(pSound, falloff.rolloff);
	pSource->positioned = true;
	pSource->position = position;

	// Placed and at its volume before it starts, so its first frames are mixed so.
	SetVolume(handle, volume);
	m_pState->FindWay(*pSource);
	m_pState->Place(*pSource);

	// Only now, as the mix calls a node from when it plays into something.
	if (!works(
	        ma_node_attach_output_bus(pSource->pMuffle.get(), 0, &m_pState->m_buses[BusIndex(bus)], 0)))
		return {};
	if (const ma_uint64 fade = m_pState->Frames(fadeSeconds); fade > 0)
		ma_sound_set_fade_in_pcm_frames(pSound, 0.0f, 1.0f, fade);
	m_pState->Begin(*pSource, due);
	return IsPlaying(handle) ? handle : SourceHandle{};
}


SourceHandle AudioSystem::PlayFlat(
    std::string_view virtualPath, Bus bus, bool loop, float volume, const std::optional<Due> &due)
{
	const SourceHandle handle =
	    m_pState->Start(virtualPath, bus, MA_SOUND_FLAG_DECODE | MA_SOUND_FLAG_NO_SPATIALIZATION, loop);
	SetVolume(handle, volume);
	if (Detail::Source *pSource = m_pState->Find(handle))
		m_pState->Begin(*pSource, due);
	return IsPlaying(handle) ? handle : SourceHandle{};
}


SourceHandle AudioSystem::PlayMusic(
    std::string_view virtualPath, bool loop, float fadeSeconds,
    std::shared_ptr<MusicStretcher> pStretcher)
{
	if (pStretcher)
		if (const auto [given, made] = pStretcher->Behind();
		    std::max(given, made) > MusicStretcher::kMostBehind)
			throw std::invalid_argument{"music is stretched by what is further behind than is kept"};
	m_pState->EndPlaylist();
	return m_pState->StartMusic(
	    virtualPath, loop, m_pState->Frames(fadeSeconds), std::move(pStretcher));
}


void AudioSystem::PlayPlaylist(std::vector<std::string> pieces, float crossfadeSeconds)
{
	m_pState->EndPlaylist();
	m_pState->m_playlist = std::move(pieces);
	m_pState->m_nextPiece = 0;
	m_pState->m_crossfadeFrames = m_pState->Frames(crossfadeSeconds);
	m_pState->CutFading();
	if (!m_pState->AdvancePlaylist(true))
		m_pState->StopMusic(m_pState->m_crossfadeFrames);
}


void AudioSystem::StopMusic(float fadeSeconds)
{
	m_pState->EndPlaylist();
	m_pState->StopMusic(m_pState->Frames(fadeSeconds));
}


SourceHandle AudioSystem::Music() const
{
	return m_pState->m_music;
}


void AudioSystem::SetMusicClock(const Time::MusicClock *pClock)
{
	if (pClock == nullptr && !std::exchange(m_pState->m_hasClock, false))
		return;
	m_pState->m_hasClock = pClock != nullptr;
	for (Detail::Source &source : m_pState->m_sources)
		if (source.pClocked)
			m_pState->Lead(source, pClock);
		else if (m_pState->Waits(source) && std::holds_alternative<double>(source.due->at))
			m_pState->SetDue(source, pClock);
}


void AudioSystem::Stop(SourceHandle source, float fadeSeconds)
{
	Detail::Source *pSource = m_pState->Find(source);
	if (pSource == nullptr)
		return;
	const ma_uint64 fade = m_pState->Frames(fadeSeconds);
	if (fade == 0 || pSource->resting || m_pState->Waits(*pSource))
	{
		m_pState->Release(source.index);
		return;
	}

	// Let go of by the Update after it has stopped.
	pSource->rests = false;
	ma_sound_stop_with_fade_in_pcm_frames(pSource->pSound.get(), fade);
}


void AudioSystem::SetPosition(SourceHandle source, const glm::dvec3 &position)
{
	if (Detail::Source *pSource = m_pState->Find(source); pSource && pSource->positioned)
		pSource->position = position;
}


void AudioSystem::SetVolume(SourceHandle source, float volume)
{
	Detail::Source *pSource = m_pState->Find(source);
	if (pSource == nullptr)
		return;
	pSource->volume = volume > 0.0f ? volume : 0.0f;
	m_pState->ApplyVolume(*pSource);
	if (pSource->rests && !m_pState->HasRanks(*pSource))
		m_pState->RestOrWake(*pSource);
}


void AudioSystem::SetPitch(SourceHandle source, float pitch)
{
	Detail::Source *pSource = m_pState->Find(source);
	if (pSource == nullptr || std::isnan(pitch))
		return;
	m_pState->CountOn(*pSource);
	pSource->pitch = std::clamp(pitch, kMinPitch, kMaxPitch);
	if (!pSource->positioned)
		ma_sound_set_pitch(pSource->pSound.get(), pSource->pitch);
}


void AudioSystem::SetVelocity(SourceHandle source, const std::optional<glm::dvec3> &velocity)
{
	if (Detail::Source *pSource = m_pState->Find(source))
		pSource->velocity = velocity;
}


void AudioSystem::SetDoppler(SourceHandle source, float factor)
{
	if (Detail::Source *pSource = m_pState->Find(source))
		pSource->doppler = std::max(factor, 0.0f);
}


void AudioSystem::SetDopplerFactor(float factor)
{
	m_pState->m_dopplerFactor = std::max(factor, 0.0f);
}


void AudioSystem::SetMuffle(SourceHandle source, float amount)
{
	if (Detail::Source *pSource = m_pState->Find(source))
	{
		pSource->muffle = Share(amount);
		m_pState->ApplyMuffle(*pSource);
	}
}


void AudioSystem::SetOcclusion(SourceHandle source, float strength, entt::entity emitter)
{
	if (Detail::Source *pSource = m_pState->Find(source))
	{
		pSource->occlusion = Share(strength);
		pSource->emitter = emitter;
		m_pState->ApplyMuffle(*pSource);
	}
}


void AudioSystem::SetRooms(std::span<const HeardRoom> rooms)
{
	m_pState->SetRooms(rooms);
}


void AudioSystem::SetAir(const std::optional<Acoustics::AirState> &air)
{
	m_pState->SetAir(air);
}


void AudioSystem::SetEchoes(std::span<const EchoFace> faces)
{
	m_pState->SetEchoes(faces);
}


void AudioSystem::SetRoomWays(RoomWays ways)
{
	m_pState->m_ways = std::move(ways);
}


void AudioSystem::SetSoundWays(SoundWays ways)
{
	m_pState->m_soundWays = std::move(ways);
	for (Detail::Source &source : m_pState->m_sources)
		source.way.reset();
}


void AudioSystem::SetRoomsVolume(float volume)
{
	m_pState->m_roomsVolume = std::clamp(volume, 0.0f, kMostVolume);
}


float AudioSystem::RoomsVolume() const
{
	return m_pState->m_roomsVolume;
}


void AudioSystem::SetReflected(std::size_t sounds)
{
	m_pState->m_mostReflected = std::min(sounds, kMostReflected);
}


std::size_t AudioSystem::Reflected() const
{
	return m_pState->m_mostReflected;
}


void AudioSystem::SetHeadphones(bool on)
{
	if (!on || m_pState->WearHead(m_pState->m_head))
		m_pState->m_headphones = on;
}


bool AudioSystem::Headphones() const
{
	return m_pState->m_headphones;
}


void AudioSystem::SetHead(const Head &head)
{
	if (std::ranges::find(kHeads, head.name) == kHeads.end())
		throw std::invalid_argument{std::format("there is no head '{}'", head.name)};
	using namespace Acoustics;
	const Head within{
	    head.name,
	    {std::max(kLeastFit.size, std::min(kMostFit.size, head.fit.size)),
	     std::max(kLeastFit.shadow, std::min(kMostFit.shadow, head.fit.shadow))}};
	if (!m_pState->m_headphones || m_pState->WearHead(within))
		m_pState->m_head = within;
}


const Head &AudioSystem::HeardByHead() const
{
	return m_pState->m_head;
}


void AudioSystem::SetRoomShare(SourceHandle source, float share)
{
	Detail::Source *pSource = m_pState->Find(source);
	if (pSource == nullptr || !pSource->positioned || pSource->roomShare == Share(share))
		return;
	pSource->roomShare = Share(share);
	m_pState->SendToRooms(*pSource);
}


void AudioSystem::SetFixed(SourceHandle source, entt::entity structure, float share)
{
	if (Detail::Source *pSource = m_pState->Find(source); pSource && pSource->positioned)
	{
		const bool comes = pSource->fixed == 0.0f && Share(share) > 0.0f;
		pSource->structure = structure;
		pSource->fixed = Share(share);
		if (comes)
			m_pState->BeginAgain(*pSource);
	}
}


void AudioSystem::SetStructure(const std::optional<HeardStructure> &structure)
{
	m_pState->m_structure = structure;
}


void AudioSystem::SetHelmet(std::string_view name)
{
	const HelmetSounds &helmets = m_pState->m_helmets;
	const auto found = helmets.find(name);
	if (!name.empty() && found == helmets.end())
		throw std::invalid_argument(std::format("{} has no '{}'", kHelmetDirectory, name));
	const bool worn = found != helmets.end();
	m_pState->m_pHelmet = worn ? &found->second : nullptr;
	m_pState->m_helmetWorn =
	    worn ? static_cast<std::uint64_t>(std::distance(helmets.begin(), found)) + 1 : 0;
	m_pState->m_shell.muffle.store(worn ? found->second.shellMuffle : 0.0f, std::memory_order_relaxed);
	m_pState->m_shell.gain.store(
	    worn ? static_cast<float>(Amplitude(-double{found->second.shellDecibels})) : 1.0f,
	    std::memory_order_relaxed);
}


std::string_view AudioSystem::Helmet() const
{
	for (const auto &[name, helmet] : m_pState->m_helmets)
		if (&helmet == m_pState->m_pHelmet)
			return name;
	return {};
}


void AudioSystem::DefineHelmet(std::string_view name, const HelmetSound &helmet)
{
	if (const std::string problem = ProblemOf(helmet); !problem.empty())
		throw std::invalid_argument(std::format("{}/{}: {}", kHelmetDirectory, name, problem));
	const std::string worn{Helmet()};
	m_pState->m_helmets.insert_or_assign(std::string{name}, helmet);
	SetHelmet(worn);
}


void AudioSystem::SetInHelmet(SourceHandle source, bool within)
{
	Detail::Source *pSource = m_pState->Find(source);
	if (pSource == nullptr || pSource->inHelmet == within)
		return;
	pSource->inHelmet = within;
	if (!within)
		return;
	if (!pSource->pMuffle)
		m_pState->GiveMuffle(*pSource);
	m_pState->FindWay(*pSource);
	m_pState->BeginAgain(*pSource);
}


void AudioSystem::SetMatters(SourceHandle source, float decibels)
{
	Detail::Source *pSource = m_pState->Find(source);
	if (pSource == nullptr || std::isnan(decibels))
		return;
	const float matters = std::clamp(decibels, -kMostMatters, kMostMatters);
	if (matters == pSource->matters)
		return;
	pSource->excused = pSource->excused || matters > pSource->matters;
	pSource->matters = matters;
	pSource->weight = static_cast<float>(Amplitude(double{matters}));
}


void AudioSystem::SetLevelRanks(std::string_view set)
{
	const bool known = set == kNoRanks || m_pState->m_rankSets.contains(set);
	if (!known)
		Core::Log(
		    Core::Severity::Warning, kAudio, "The level names the sound ranks '{}', which {} has not",
		    set, kSoundRanksDirectory);
	m_pState->m_levelRanks = known ? set : kNoRanks;
	m_pState->m_askedRanks.reset();
}


void AudioSystem::AskForRanks(std::string_view set)
{
	if (set != kNoRanks && !m_pState->m_rankSets.contains(set))
		throw std::invalid_argument(std::format("{} has no '{}'", kSoundRanksDirectory, set));
	m_pState->m_askedRanks = set;
}


void AudioSystem::LetGoOfRanks()
{
	m_pState->m_askedRanks.reset();
}


std::string_view AudioSystem::RanksInForce() const
{
	return m_pState->RanksWanted();
}


std::vector<RankedSound> AudioSystem::Ranked() const
{
	std::vector<RankedSound> ranked;
	for (std::uint32_t index = 1; index < m_pState->m_sources.size(); ++index)
	{
		const Detail::Source &source = m_pState->m_sources[index];
		if (!source.pSound || !m_pState->HasRanks(source))
			continue;
		RankedSound &sound = ranked.emplace_back(
		    SourceHandle{index, source.generation}, source.path, source.rank, !source.resting,
		    static_cast<float>(kDecibelsADecade) * std::log10(source.loudness), source.matters);
		if (source.positioned)
			sound.metres = m_pState->DistanceOf(source);
	}
	const std::size_t none = m_pState->m_ranks.ranks.size();
	std::ranges::stable_sort(
	    ranked, {}, [&](const RankedSound &sound)
	    { return std::pair{sound.rank.value_or(none), -(sound.decibels + sound.matters)}; });
	return ranked;
}


std::vector<HeardSound> AudioSystem::Heard() const
{
	const auto decibels = [](float gain)
	{ return static_cast<float>(kDecibelsADecade) * std::log10(std::max(gain, kFaintestMixed)); };
	std::vector<HeardSound> heard;
	for (std::uint32_t index = 1; index < m_pState->m_sources.size(); ++index)
	{
		const Detail::Source &source = m_pState->m_sources[index];
		if (!source.pSound || source.due || !source.positioned || source.resting)
			continue;
		const Detail::AudioState::Ringing ringing = m_pState->RingingOf(source);
		const auto room =
		    std::ranges::find(m_pState->m_heard, ringing.room, &Detail::AudioState::Heard::id);
		const float amount = room != m_pState->m_heard.end() ? room->amount : 0.0f;
		const float gain = m_pState->LoudnessOf(source, false).gain;
		const float rings =
		    m_pState->CloseTo(source) * ringing.level * ringing.heard * amount * m_pState->ShellGain();
		if (std::max(gain, rings) < kFaintestMixed)
			continue;
		SoundPath by = SoundPath::Straight;
		if (m_pState->ByStructure(source) > 0.0f &&
		    m_pState->ByStructure(source) >= m_pState->FallThroughAir(source))
			by = SoundPath::Structure;
		else if (source.way)
			by = source.way->byDoors >= 0.5f ? SoundPath::Doors : SoundPath::Wall;
		heard.push_back(
		    {.source = SourceHandle{index, source.generation},
		     .path = source.path,
		     .position = source.position,
		     .by = by,
		     .door = source.way ? source.way->door : std::nullopt,
		     .metres = m_pState->DistanceOf(source),
		     .decibels = decibels(gain),
		     .ringDecibels = decibels(rings)});
	}
	std::ranges::stable_sort(
	    heard, std::greater{},
	    [](const HeardSound &sound) { return std::max(sound.decibels, sound.ringDecibels); });
	return heard;
}


void AudioSystem::SetSurface(std::string_view name, const SurfaceSound &surface)
{
	m_pState->m_surfaces.insert_or_assign(std::string{name}, surface);
}


void AudioSystem::SetObstruction(Obstructed obstructed)
{
	m_pState->m_obstructed = std::move(obstructed);
	if (m_pState->m_obstructed)
		return;
	for (Detail::Source &source : m_pState->m_sources)
	{
		source.occluded = false;
		m_pState->ApplyMuffle(source);
	}
}


bool AudioSystem::IsPlaying(SourceHandle source) const
{
	return m_pState->Find(source) != nullptr;
}


double AudioSystem::PlayPosition(SourceHandle source) const
{
	const Detail::Source *pSource = m_pState->Find(source);
	if (pSource == nullptr)
		return 0.0;
	return static_cast<double>(m_pState->PlayedFrames(*pSource)) / m_pState->m_sampleRate;
}


double AudioSystem::PlayPositionAt(
    SourceHandle source, std::chrono::steady_clock::time_point time) const
{
	const Detail::Source *pSource = m_pState->Find(source);
	if (pSource == nullptr || (pSource->due && pSource->startedAt == kNever))
		return 0.0;
	if (pSource->due)
		return (m_pState->m_clock.FrameAt(time) - static_cast<double>(pSource->startedAt)) /
		       m_pState->m_sampleRate;

	// Both of one moment: while a block is mixed the sound's own clock is ahead of the mixer's.
	const double began = m_pState->m_clock.Between(
	    [&]
	    {
		    return static_cast<double>(ma_engine_get_time_in_pcm_frames(&m_pState->m_engine)) -
		           static_cast<double>(m_pState->PlayedFrames(*pSource));
	    });
	return (m_pState->m_clock.FrameAt(time) - began) / m_pState->m_sampleRate;
}


void AudioSystem::SetWords(SourceHandle source, Words words)
{
	if (Detail::Source *pSource = m_pState->Find(source))
		pSource->words = std::move(words);
}


bool AudioSystem::CanBeHeard(SourceHandle source) const
{
	const Detail::Source *pSource = m_pState->Find(source);
	if (pSource == nullptr)
		return false;
	return pSource->volume * (pSource->positioned ? m_pState->FallOf(*pSource) : 1.0f) >=
	       kFaintestHeard;
}


std::vector<WordedSound> AudioSystem::Worded() const
{
	std::vector<WordedSound> worded;
	for (std::uint32_t index = 1; index < m_pState->m_sources.size(); ++index)
	{
		const Detail::Source &source = m_pState->m_sources[index];
		const SourceHandle handle{index, source.generation};
		if (!source.pSound || source.due || (!source.line && source.words.caption.empty()) ||
		    !CanBeHeard(handle))
			continue;

		// Heard at another pitch, it goes at another rate than the clock's.
		WordedSound &sound = worded.emplace_back();
		sound.source = handle;
		sound.path = source.path;
		sound.pWords = &source.words;
		sound.loops = source.loops;
		sound.at = PlayPosition(handle) * static_cast<double>(source.pitch);
		sound.length = static_cast<double>(Detail::AudioState::LengthOf(source)) /
		               ma_engine_get_sample_rate(&m_pState->m_engine);
		sound.marks = source.marks;
		if (source.positioned)
			sound.position = source.position;
	}
	return worded;
}


float AudioSystem::FadeVolume(SourceHandle source) const
{
	// miniaudio's getter reads the fader the mix thread writes, unsynchronised.
	if (m_pState->m_device)
		throw std::logic_error("Audio: FadeVolume is for a system with no device, whose mix is idle");
	const Detail::Source *pSource = m_pState->Find(source);
	return pSource != nullptr ? ma_sound_get_current_fade_volume(pSource->pSound.get()) : 0.0f;
}


std::size_t AudioSystem::Playing() const
{
	return static_cast<std::size_t>(std::ranges::count_if(
	    m_pState->m_sources, [](const Detail::Source &s) { return s.pSound != nullptr; }));
}


void AudioSystem::SetListener(
    const glm::dvec3 &position, const glm::dquat &orientation,
    const std::optional<glm::dvec3> &velocity)
{
	m_pState->m_listenerPosition = position;
	m_pState->m_listenerInverse = glm::inverse(orientation);
	m_pState->m_listenerVelocity = velocity;
}


std::vector<std::string> AudioSystem::LivePorts() const
{
	return m_pState->m_pJack ? m_pState->m_pJack->Inputs() : std::vector<std::string>{};
}


void AudioSystem::OpenLive(
    std::span<const LiveChannel> channels, std::shared_ptr<LiveListener> pListener)
{
	CloseLive();
	if (channels.empty())
		return;
	Detail::AudioState &state = *m_pState;
	if (state.m_device && !state.m_pJack)
	{
		Core::Log(
		    Core::Severity::Warning, kAudio, "'{}' is not listened to: only JACK brings sound in",
		    channels.front().port);
		return;
	}
	const ma_result result = LiveInputNode::Make(
	    state.m_engine, channels, std::move(pListener), state.m_liveVolume, state.m_pJack.get(),
	    &state.m_buses[BusIndex(Bus::Master)], state.m_pLive);
	if (result != MA_SUCCESS)
	{
		state.m_pLive.reset();
		state.Refuse("what comes in", result);
		return;
	}
	state.m_live.store(state.m_pLive.get());
}


void AudioSystem::CloseLive()
{
	m_pState->CloseLive();
}


std::vector<LiveInputState> AudioSystem::Live() const
{
	std::vector<LiveInputState> inputs;
	if (m_pState->m_pLive)
		for (const std::unique_ptr<JackClient::Port> &pPort : m_pState->m_pLive->Ports())
			inputs.push_back({pPort->Other(), pPort->Joined(), pPort->Delay()});
	return inputs;
}


void AudioSystem::SetLiveVolume(float volume)
{
	m_pState->m_liveVolume.store(std::clamp(volume, 0.0f, kMostVolume), std::memory_order_relaxed);
}


float AudioSystem::LiveVolume() const
{
	return m_pState->m_liveVolume.load(std::memory_order_relaxed);
}


void AudioSystem::FeedLive(std::span<const float> interleaved)
{
	if (m_pState->m_device)
		throw std::logic_error("Audio: FeedLive is for a system with no device; JACK brings its own");
	if (m_pState->m_pLive)
		m_pState->m_pLive->Feed(interleaved);
}


std::chrono::steady_clock::duration AudioSystem::OutputDelay() const
{
	return m_pState->OutputDelay();
}


void AudioSystem::Update()
{
	std::vector<Detail::Source> &sources = m_pState->m_sources;
	m_pState->HearModes();
	for (Detail::Source &source : sources)
		if (m_pState->Waits(source) && !std::holds_alternative<double>(source.due->at))
			m_pState->SetDue(source, nullptr);
	for (Detail::Source &source : sources)
		if (source.pSound)
			m_pState->FindWay(source);
	m_pState->RankSounds();
	m_pState->ChooseReflected();
	for (std::uint32_t index = 1; index < sources.size(); ++index)
	{
		Detail::Source &source = sources[index];
		if (!source.pSound)
			continue;
		if (source.rests && !m_pState->HasRanks(source))
		{
			m_pState->EaseBack(source);
			m_pState->RestOrWake(source);
		}

		if (source.due)
		{
			if (source.positioned)
				m_pState->Place(source);
			continue;
		}

		// A looping sound is never at its end; one that ended, or would have by now at rest, or that
		// faded out and stopped, is let go, so its handle names nothing.
		if (source.resting ? Detail::AudioState::Over(source)
		                   : ma_sound_at_end(source.pSound.get()) != MA_FALSE ||
		                         ma_sound_is_playing(source.pSound.get()) == MA_FALSE ||
		                         m_pState->ClockedOver(source))
		{
			m_pState->Release(index);
			continue;
		}
		if (source.positioned && !source.resting)
			m_pState->Place(source);
		else if (source.pMuffle && !source.resting)
			m_pState->SendToModes(source);
	}
	++m_pState->m_updates;
	m_pState->m_counters.clockSpread = m_pState->m_clock.Spread();
	const Detail::Source *pMusic = m_pState->Find(m_pState->m_music);
	m_pState->m_counters.musicLate =
	    pMusic != nullptr && pMusic->pClocked ? pMusic->pClocked->Late() : 0.0;
	if (m_pState->m_pJack)
	{
		m_pState->m_pJack->Update();
		m_pState->m_counters.dropped = m_pState->m_pJack->Dropped();
	}
	m_pState->m_roomsChanged = false;
	m_pState->AskObstructions();
	if (!m_pState->m_playlist.empty())
		m_pState->AdvancePlaylist();
}


std::size_t AudioSystem::Mix(std::span<float> interleaved)
{
	if (m_pState->m_device)
		throw std::logic_error("Audio: Mix is for a system with no device; the device mixes its own");
	const std::size_t frames = interleaved.size() / kMixChannels;
	std::size_t written = 0;
	while (written < frames)
	{
		while (ma_resource_manager_process_next_job(&m_pState->m_resources) == MA_SUCCESS) {}
		const std::size_t chunk = std::min(kMixChunkFrames, frames - written);
		if (m_pState->m_pLive)
			m_pState->m_pLive->TakeFed(
			    std::chrono::steady_clock::time_point{
			        std::chrono::round<std::chrono::steady_clock::duration>(
			            std::chrono::duration<double>{
			                static_cast<double>(ma_engine_get_time_in_pcm_frames(&m_pState->m_engine)) /
			                kMixRate})},
			    chunk);
		ma_uint64 read = 0;
		ma_engine_read_pcm_frames(
		    &m_pState->m_engine, interleaved.data() + written * kMixChannels, chunk, &read);

		// The engine mixes silence when nothing plays, so it always fills what it was asked for.
		written += static_cast<std::size_t>(read);
		if (read == 0)
			break;
	}
	return written;
}


const AudioCounters &AudioSystem::Counters() const
{
	return m_pState->m_counters;
}


std::size_t AudioSystem::Problems() const
{
	return m_pState->m_problems.load(std::memory_order_relaxed) + m_pState->m_counters.failed;
}
} // namespace Jettison::Audio
