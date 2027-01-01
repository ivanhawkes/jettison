#include <jettison/video/Film.h>

#include <dav1d/dav1d.h>
#include <nestegg/nestegg.h>
#include <opus.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <deque>
#include <exception>
#include <format>
#include <limits>
#include <mutex>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include <jettison/core/Log.h>
#include <jettison/platform/Cores.h>
#include <jettison/vfs/FileSystem.h>

namespace Jettison::Video
{
namespace
{
constexpr Core::Category kVideo{"video"};

// Opus decodes at 48 kHz whatever its source was (RFC 7845, 5.1), and a packet holds at most 120 ms
// of it (RFC 6716, 3.2.1).
constexpr std::uint32_t kSoundRate = 48000;
constexpr int kMaxOpusFrames = 5760;
constexpr std::uint32_t kMaxSoundChannels = 2;
constexpr std::int64_t kNanosecondsPerSecond = 1'000'000'000;
constexpr double kSecondsPerNanosecond = 1e-9;

// How far past its declared duration a packet's time may be: a last picture's length, which a second
// covers at any rate a film is shown at.
constexpr std::int64_t kTimeSlack = kNanosecondsPerSecond;

// Pictures decoded ahead of the clock while the sound needs none decoded: four at 30 a second is
// 133 ms, past a frame's hitch. The most queued, at 3 MB each at 1080p, bounds what a file whose sound
// lies far ahead of its pictures makes it hold.
constexpr std::size_t kPicturesAhead = 4;
constexpr std::size_t kMaxQueuedPictures = 32;

// Sound decoded ahead of the clock, in frames: below the low mark decoding goes on whatever pictures
// are queued, and past the most it waits.
constexpr std::int64_t kSoundLowFrames = kSoundRate / 4;
constexpr std::int64_t kSoundMostFrames = kSoundRate;

// The sound decoded before a sound clock first moves, after a start or a seek, so its first frames
// are not lost to silence for want of decoding.
constexpr std::int64_t kPrimeFrames = kSoundRate / 10;

// The file is read in windows of this, each one ranged read through the VFS: a few packets of a
// 1080p film.
constexpr std::uint64_t kReadWindow = 256 * Core::kKibibyte;

// dav1d's threads for one film: four decode 1080p at 273 pictures a second on the 3900X (FFmpeg's
// dav1d, measured 2026-12-13), nine times what 30 a second needs.
constexpr int kDecodeThreads = 4;

// How long a fixed-step run's Update waits for the picture due before it logs and shows what it has.
constexpr std::chrono::seconds kPictureWait{10};

// Before every picture of a film.
constexpr std::int64_t kNonePassed = std::numeric_limits<std::int64_t>::min();

// How early a picture is shown, half of WebM's usual millisecond: a file's times are rounded to it, so
// picture k of a 30-a-second film is due at k / 30 s give or take that, and a clock stepped by 1 / 30 s
// would otherwise find every third one late and pass over it.
constexpr std::int64_t kDueSlack = 500'000;

// A picture of a height up to this whose colour is unspecified is taken as standard definition's,
// BT.601; a taller one as BT.709.
constexpr int kStandardHeight = 576;

// The longest message nestegg's log is kept to, the last before a failure saying why.
constexpr std::size_t kLogLine = 256;

// OpusHead, an Opus track's codec data (RFC 7845, 5.1): its magic, its size with mapping family 0,
// and where its fields are.
constexpr std::string_view kOpusHeadMagic = "OpusHead";
constexpr std::size_t kOpusHeadSize = 19;
constexpr std::size_t kOpusHeadChannels = 9;
constexpr std::size_t kOpusHeadPreSkip = 10;
constexpr std::size_t kOpusHeadFamily = 18;
constexpr unsigned kBitsPerByte = 8;

thread_local std::string t_nesteggMessage;


void OnNesteggLog(nestegg *, unsigned int severity, const char *format, ...)
{
	if (severity < NESTEGG_LOG_ERROR)
		return;
	std::array<char, kLogLine> line{};
	va_list arguments;
	va_start(arguments, format);
	// Its failure would leave the message empty, which is all it is for.
	static_cast<void>(std::vsnprintf(line.data(), line.size(), format, arguments));
	va_end(arguments);
	t_nesteggMessage = line.data();
}


std::string_view CodecName(int codec)
{
	switch (codec)
	{
		case NESTEGG_CODEC_VP8: return "VP8";
		case NESTEGG_CODEC_VP9: return "VP9";
		case NESTEGG_CODEC_VORBIS: return "Vorbis";
		case NESTEGG_CODEC_OPUS: return "Opus";
		case NESTEGG_CODEC_AV1: return "AV1";
		default: return "a codec WebM does not name";
	}
}


std::int64_t SoundFrames(std::int64_t nanoseconds)
{
	return nanoseconds * kSoundRate / kNanosecondsPerSecond;
}


// Exactly, as 10^9 / 48000 is 62500 / 3, so a picture due at a sound frame is shown at it.
std::int64_t SoundNanoseconds(std::int64_t frames)
{
	constexpr std::int64_t kNumerator = 62500;
	constexpr std::int64_t kDenominator = 3;
	static_assert(kNanosecondsPerSecond * kDenominator == kNumerator * kSoundRate);
	return frames * kNumerator / kDenominator;
}


// The file a range at a time, as nestegg reads it.
class Reader
{
  public:
	Reader(const Vfs::FileSystem &files, std::string path, Vfs::FileInfo info)
	    : m_files{files}, m_path{std::move(path)}, m_info{info}
	{
	}


	std::uint64_t Size() const
	{
		return m_info.size;
	}


	// What was read, up to length: 0 at the file's end, -1 when it cannot be read, the reason in
	// Failure.
	std::int64_t Read(void *pBuffer, std::size_t length)
	{
		if (m_position >= m_info.size)
			return 0;
		if (m_position < m_windowStart || m_position >= m_windowStart + m_window.size())
		{
			const std::uint64_t size = std::min(kReadWindow, m_info.size - m_position);
			try
			{
				std::optional<std::vector<std::byte>> bytes =
				    m_files.ReadRangeOf(m_info, m_path, m_position, size);
				if (!bytes || bytes->size() != size)
				{
					m_failure = "the file changed as it played";
					return -1;
				}
				m_window = std::move(*bytes);
			}
			catch (const std::exception &error)
			{
				m_failure = error.what();
				return -1;
			}
			m_windowStart = m_position;
		}
		const std::uint64_t offset = m_position - m_windowStart;
		const auto take =
		    static_cast<std::size_t>(std::min<std::uint64_t>(length, m_window.size() - offset));
		std::memcpy(pBuffer, m_window.data() + offset, take);
		m_position += take;
		return static_cast<std::int64_t>(take);
	}


	int Seek(std::int64_t offset, int whence)
	{
		std::int64_t base = 0;
		if (whence == NESTEGG_SEEK_CUR)
			base = static_cast<std::int64_t>(m_position);
		else if (whence == NESTEGG_SEEK_END)
			base = static_cast<std::int64_t>(m_info.size);
		if ((offset > 0 && base > std::numeric_limits<std::int64_t>::max() - offset) ||
		    base + offset < 0 || static_cast<std::uint64_t>(base + offset) > m_info.size)
			return -1;
		m_position = static_cast<std::uint64_t>(base + offset);
		return 0;
	}


	std::int64_t Tell() const
	{
		return static_cast<std::int64_t>(m_position);
	}


	void Rewind()
	{
		m_position = 0;
	}


	const std::string &Failure() const
	{
		return m_failure;
	}

  private:
	const Vfs::FileSystem &m_files;
	std::string m_path;
	Vfs::FileInfo m_info;
	std::uint64_t m_position{0};
	std::uint64_t m_windowStart{0};
	std::vector<std::byte> m_window;
	std::string m_failure;
};


// nestegg's reading of the file, opened again from its start for each loop.
class Demuxer
{
  public:
	explicit Demuxer(Reader reader) : m_reader{std::move(reader)}
	{
	}


	~Demuxer()
	{
		Close();
	}


	Demuxer(const Demuxer &) = delete;

	Demuxer &operator=(const Demuxer &) = delete;


	// Reads the file's head, to its first cluster; the reason it cannot when it cannot.
	std::optional<std::string> Open()
	{
		Close();
		m_reader.Rewind();
		nestegg_io io{};
		io.read = [](void *pBuffer, std::size_t length, void *pUser)
		{ return static_cast<Reader *>(pUser)->Read(pBuffer, length); };
		io.seek = [](std::int64_t offset, int whence, void *pUser)
		{ return static_cast<Reader *>(pUser)->Seek(offset, whence); };
		io.tell = [](void *pUser) { return static_cast<Reader *>(pUser)->Tell(); };
		io.userdata = &m_reader;
		t_nesteggMessage.clear();
		if (nestegg_init(&m_pContext, io, OnNesteggLog, static_cast<std::int64_t>(m_reader.Size())) !=
		    0)
		{
			m_pContext = nullptr;
			return Why();
		}
		return std::nullopt;
	}


	// What the last failure was, from the reader or from nestegg.
	std::string Why() const
	{
		if (!m_reader.Failure().empty())
			return m_reader.Failure();
		return t_nesteggMessage.empty() ? std::string{"it is cut off or damaged"} : t_nesteggMessage;
	}


	nestegg *Context() const
	{
		return m_pContext;
	}

  private:
	void Close()
	{
		if (m_pContext != nullptr)
			nestegg_destroy(m_pContext);
		m_pContext = nullptr;
	}

	Reader m_reader;
	nestegg *m_pContext{nullptr};
};


struct PacketRelease
{
	void operator()(nestegg_packet *pPacket) const
	{
		nestegg_free_packet(pPacket);
	}
};

using Packet = std::unique_ptr<nestegg_packet, PacketRelease>;


// What the file was found to hold as it opened.
struct Format
{
	unsigned int pictureTrack{0};
	std::optional<unsigned int> soundTrack;
	std::uint32_t width{0};
	std::uint32_t height{0};
	std::uint32_t channels{0};
	std::int64_t preSkipFrames{0};
	std::int64_t durationNanoseconds{0};
	bool cues{false};
};


Format Check(nestegg *pContext, const FilmLimits &limits)
{
	const auto refuse = [](std::string why) -> Format { throw std::runtime_error(why); };
	Format format;
	std::uint64_t duration = 0;
	if (nestegg_duration(pContext, &duration) != 0 || duration == 0)
		refuse("it does not say how long it is");
	if (static_cast<double>(duration) * kSecondsPerNanosecond > limits.maxSeconds)
		refuse(
		    std::format(
		        "it is {:.0f} s long, past the {:.0f} s a film may be",
		        static_cast<double>(duration) * kSecondsPerNanosecond, limits.maxSeconds));
	format.durationNanoseconds = static_cast<std::int64_t>(duration);

	unsigned int tracks = 0;
	if (nestegg_track_count(pContext, &tracks) != 0)
		refuse("its tracks cannot be read");
	if (tracks > limits.maxTracks)
		refuse(std::format("it has {} tracks, past the {} a film may have", tracks, limits.maxTracks));
	bool picture = false;
	for (unsigned int track = 0; track < tracks; ++track)
	{
		const int type = nestegg_track_type(pContext, track);
		const int codec = nestegg_track_codec_id(pContext, track);
		if (type == NESTEGG_TRACK_VIDEO)
		{
			if (picture)
				refuse("it has more than one picture track");
			if (codec != NESTEGG_CODEC_AV1)
				refuse(std::format("its pictures are {}, not AV1", CodecName(codec)));
			if (nestegg_track_encoding(pContext, track) == NESTEGG_ENCODING_ENCRYPTION)
				refuse("its pictures are encrypted");
			nestegg_video_params params{};
			if (nestegg_track_video_params(pContext, track, &params) != 0)
				refuse("its pictures' size cannot be read");
			if (params.width == 0 || params.height == 0 || params.width > limits.maxWidth ||
			    params.height > limits.maxHeight)
				refuse(
				    std::format(
				        "its pictures are {} x {}, not within {} x {}", params.width, params.height,
				        limits.maxWidth, limits.maxHeight));
			picture = true;
			format.pictureTrack = track;
			format.width = params.width;
			format.height = params.height;
		}
		else if (type == NESTEGG_TRACK_AUDIO && !format.soundTrack)
		{
			// A converted film may carry a second language: the first sound track plays.
			if (codec != NESTEGG_CODEC_OPUS)
				refuse(std::format("its sound is {}, not Opus", CodecName(codec)));
			if (nestegg_track_encoding(pContext, track) == NESTEGG_ENCODING_ENCRYPTION)
				refuse("its sound is encrypted");
			unsigned char *pHead = nullptr;
			std::size_t length = 0;
			if (nestegg_track_codec_data(pContext, track, 0, &pHead, &length) != 0 ||
			    length < kOpusHeadSize ||
			    std::memcmp(pHead, kOpusHeadMagic.data(), kOpusHeadMagic.size()) != 0)
				refuse("its sound has no Opus header");
			const std::uint32_t channels = pHead[kOpusHeadChannels];
			if (channels == 0 || channels > kMaxSoundChannels)
				refuse(std::format("its sound has {} channels; one or two play", channels));
			if (pHead[kOpusHeadFamily] != 0)
				refuse(
				    std::format(
				        "its sound's channel mapping is family {}, not 0", pHead[kOpusHeadFamily]));
			format.soundTrack = track;
			format.channels = channels;
			format.preSkipFrames =
			    pHead[kOpusHeadPreSkip] | (pHead[kOpusHeadPreSkip + 1] << kBitsPerByte);
		}
	}
	if (!picture)
		refuse("it has no picture track");
	format.cues = nestegg_has_cues(pContext) == 1;
	return format;
}


// One of dav1d's pictures, held until it is let go.
class Decoded
{
  public:
	Decoded() = default;


	Decoded(const Dav1dPicture &picture, Render::ColourMatrix matrix, bool fullRange)
	    : m_picture{picture}, m_time{picture.m.timestamp}
	{
		m_view.width = static_cast<std::uint32_t>(picture.p.w);
		m_view.height = static_cast<std::uint32_t>(picture.p.h);
		for (std::size_t plane = 0; plane < m_view.planes.size(); ++plane)
		{
			m_view.planes[plane] = static_cast<const std::uint8_t *>(picture.data[plane]);
			m_view.strides[plane] = static_cast<std::uint32_t>(picture.stride[plane == 0 ? 0 : 1]);
		}
		m_view.matrix = matrix;
		m_view.fullRange = fullRange;
	}


	Decoded(Decoded &&other) noexcept
	    : m_picture{std::exchange(other.m_picture, {})}, m_time{other.m_time}, m_view{other.m_view}
	{
	}


	Decoded &operator=(Decoded &&other) noexcept
	{
		if (this != &other)
		{
			Release();
			m_picture = std::exchange(other.m_picture, {});
			m_time = other.m_time;
			m_view = other.m_view;
		}
		return *this;
	}


	Decoded(const Decoded &) = delete;

	Decoded &operator=(const Decoded &) = delete;


	~Decoded()
	{
		Release();
	}


	// On the film's timeline, in nanoseconds.
	std::int64_t Time() const
	{
		return m_time;
	}


	const Render::Picture &View() const
	{
		return m_view;
	}

  private:
	void Release()
	{
		if (m_picture.ref != nullptr)
			dav1d_picture_unref(&m_picture);
	}

	Dav1dPicture m_picture{};
	std::int64_t m_time{0};
	Render::Picture m_view;
};


// A stretch of decoded sound from a frame of the film's timeline, interleaved.
struct SoundChunk
{
	std::int64_t start{0};
	std::vector<float> samples;
};


// What the main thread, the decoding thread and the mixer share, under its mutex. The mixer's feed
// holds it too, so it lasts as long as either.
struct Shared
{
	std::mutex mutex;

	// The decoding thread waits on wake; a fixed-step Update on decoded.
	std::condition_variable wake;
	std::condition_variable decoded;
	std::uint32_t channels{0};
	std::deque<Decoded> pictures;
	std::deque<SoundChunk> sound;

	// The clock, in sound frames on the film's timeline, which runs on through its loops; and the
	// frame after the last decoded.
	std::int64_t soundAt{0};
	std::int64_t soundEnd{0};
	bool primed{false};
	bool paused{false};
	bool seen{true};
	bool stopping{false};

	// The last picture passed over unread, on the film's timeline: none due by then is still to come.
	// None passed over after a start or a seek.
	std::int64_t passedTo{kNonePassed};

	// Decoding reached the end of a film that does not loop.
	bool ended{false};
	std::optional<double> seekTo;

	// Rises with each seek, so what a decode under way for the one before gives is dropped.
	std::uint64_t generation{0};
	std::string failure;


	void DropSoundBefore(std::int64_t frame)
	{
		while (!sound.empty() && sound.front().start + static_cast<std::int64_t>(
		                                                   sound.front().samples.size() / channels) <=
		                             frame)
			sound.pop_front();
	}
};


class Feed final : public Audio::StreamFeed
{
  public:
	explicit Feed(std::shared_ptr<Shared> pShared) : m_pShared{std::move(pShared)}
	{
	}


	std::uint32_t Channels() const override
	{
		return m_pShared->channels;
	}


	std::uint32_t SampleRate() const override
	{
		return kSoundRate;
	}


	void Read(std::span<float> interleaved) override
	{
		std::ranges::fill(interleaved, 0.0f);
		Shared &shared = *m_pShared;
		const std::lock_guard lock{shared.mutex};
		if (shared.paused || !shared.primed)
			return;
		const std::int64_t channels = shared.channels;
		const std::int64_t frames = static_cast<std::int64_t>(interleaved.size()) / channels;
		const std::int64_t from = shared.soundAt;
		for (const SoundChunk &chunk : shared.sound)
		{
			const std::int64_t end =
			    chunk.start + static_cast<std::int64_t>(chunk.samples.size()) / channels;
			const std::int64_t first = std::max(chunk.start, from);
			const std::int64_t last = std::min(end, from + frames);
			if (first >= last)
				continue;
			std::copy(
			    chunk.samples.begin() + (first - chunk.start) * channels,
			    chunk.samples.begin() + (last - chunk.start) * channels,
			    interleaved.begin() + (first - from) * channels);
		}
		shared.soundAt += frames;
		shared.DropSoundBefore(shared.soundAt);
		shared.wake.notify_one();
	}

  private:
	std::shared_ptr<Shared> m_pShared;
};
} // namespace

struct Film::Playback
{
	Playback(
	    const Vfs::FileSystem &files, std::string path, Vfs::FileInfo info, const FilmOptions &options)
	    : path{path}, options{options}, demuxer{Reader{files, std::move(path), info}}
	{
	}


	~Playback()
	{
		{
			const std::lock_guard lock{pShared->mutex};
			pShared->stopping = true;
		}
		pShared->wake.notify_all();
		if (thread.joinable())
			thread.join();

		// dav1d's pictures go back to its pool before it is closed; the feed may hold the rest of the
		// shared state a while longer.
		current.reset();
		preroll.reset();
		{
			const std::lock_guard lock{pShared->mutex};
			pShared->pictures.clear();
		}
		if (pDecoder != nullptr)
			dav1d_close(&pDecoder);
		if (pSoundDecoder != nullptr)
			opus_decoder_destroy(pSoundDecoder);
	}


	Playback(const Playback &) = delete;

	Playback &operator=(const Playback &) = delete;


	void Run()
	{
		Platform::NameThread("film");
		std::unique_lock lock{pShared->mutex};
		while (!pShared->stopping)
		{
			Shared &shared = *pShared;
			if (shared.seekTo)
			{
				const double to = *shared.seekTo;
				shared.seekTo.reset();
				const std::uint64_t generation = shared.generation;
				lock.unlock();
				std::string failure = SeekDecoding(to);
				lock.lock();
				if (!failure.empty())
					Fail(failure, generation);
				continue;
			}
			if (shared.ended || !shared.failure.empty() || !WantsMore())
			{
				shared.wake.wait(lock);
				continue;
			}
			const std::uint64_t generation = shared.generation;
			const bool seen = shared.seen;
			lock.unlock();
			std::string failure = Step(generation, seen);
			lock.lock();
			if (!failure.empty())
				Fail(failure, generation);
		}
	}


	// Under the lock.
	bool WantsMore() const
	{
		const Shared &shared = *pShared;
		const std::int64_t buffered = shared.soundEnd - shared.soundAt;
		const bool sound = format.soundTrack.has_value();
		if ((sound && buffered >= kSoundMostFrames) || shared.pictures.size() >= kMaxQueuedPictures)
			return false;
		const bool picturesEnough = !shared.seen || shared.pictures.size() >= kPicturesAhead;
		return !picturesEnough || (sound && buffered < kSoundLowFrames);
	}


	// Under the lock.
	void Fail(const std::string &why, std::uint64_t generation)
	{
		Shared &shared = *pShared;
		if (generation != shared.generation || !shared.failure.empty())
			return;
		shared.failure = std::format("Film {}: {}", path, why);
		shared.primed = true;
		shared.decoded.notify_all();
	}


	// One packet read and decoded; why it cannot be, when it cannot.
	std::string Step(std::uint64_t generation, bool seen)
	{
		nestegg_packet *pRaw = nullptr;
		const int read = nestegg_read_packet(demuxer.Context(), &pRaw);
		if (read < 0)
			return std::format(
			    "it is cut off or damaged after {:.3f} s: {}",
			    static_cast<double>(lastTime) * kSecondsPerNanosecond, demuxer.Why());
		if (read == 0)
			return AtEnd(generation);
		const Packet packet{pRaw};
		unsigned int track = 0;
		std::uint64_t time = 0;
		unsigned int count = 0;
		if (nestegg_packet_track(packet.get(), &track) != 0 ||
		    nestegg_packet_tstamp(packet.get(), &time) != 0 ||
		    nestegg_packet_count(packet.get(), &count) != 0)
			return "a packet of it cannot be read";
		if (time > static_cast<std::uint64_t>(format.durationNanoseconds + kTimeSlack))
			return std::format(
			    "a packet is at {:.3f} s, past its length of {:.3f} s",
			    static_cast<double>(time) * kSecondsPerNanosecond,
			    static_cast<double>(format.durationNanoseconds) * kSecondsPerNanosecond);
		lastTime = static_cast<std::int64_t>(time);
		const std::int64_t timeline = loopOffset + static_cast<std::int64_t>(time);
		const bool pictures = track == format.pictureTrack;
		if (!pictures && track != format.soundTrack)
			return {};
		if (pictures && !seen)
			needKey = true;
		if (pictures && needKey)
		{
			if (!seen || nestegg_packet_has_keyframe(packet.get()) == NESTEGG_PACKET_HAS_KEYFRAME_FALSE)
			{
				PassOver(timeline, generation);
				return {};
			}
			dav1d_flush(pDecoder);
			needKey = false;
		}
		std::int64_t soundOffset = 0;
		for (unsigned int item = 0; item < count; ++item)
		{
			unsigned char *pData = nullptr;
			std::size_t length = 0;
			if (nestegg_packet_data(packet.get(), item, &pData, &length) != 0)
				return "a packet of it cannot be read";
			if (length > options.limits.maxPacketBytes)
				return std::format(
				    "a packet of {} bytes is past the {} a film's may be", length,
				    options.limits.maxPacketBytes);
			std::string failure = pictures
			                          ? SendPicture(pData, length, timeline, generation)
			                          : SendSound(pData, length, timeline, soundOffset, generation);
			if (!failure.empty())
				return failure;
		}
		return {};
	}


	void PassOver(std::int64_t timeline, std::uint64_t generation)
	{
		const std::lock_guard lock{pShared->mutex};
		if (generation != pShared->generation)
			return;
		pShared->passedTo = timeline;
		pShared->decoded.notify_all();
	}


	std::string SendPicture(
	    const unsigned char *pData, std::size_t length, std::int64_t timeline, std::uint64_t generation)
	{
		Dav1dData data{};
		std::uint8_t *pCopy = dav1d_data_create(&data, length);
		if (pCopy == nullptr)
			return "its picture data cannot be held";
		std::memcpy(pCopy, pData, length);
		data.m.timestamp = timeline;
		while (data.sz > 0)
		{
			const int sent = dav1d_send_data(pDecoder, &data);
			if (sent < 0 && sent != DAV1D_ERR(EAGAIN))
			{
				dav1d_data_unref(&data);
				return std::format("its pictures cannot be decoded (dav1d's error {})", -sent);
			}
			std::string failure = TakePictures(generation);
			if (!failure.empty())
			{
				dav1d_data_unref(&data);
				return failure;
			}
		}
		return {};
	}


	std::string TakePictures(std::uint64_t generation)
	{
		for (;;)
		{
			Dav1dPicture picture{};
			const int got = dav1d_get_picture(pDecoder, &picture);
			if (got == DAV1D_ERR(EAGAIN))
				return {};
			if (got < 0)
				return std::format("its pictures cannot be decoded (dav1d's error {})", -got);
			std::string failure = Take(picture, generation);
			if (!failure.empty())
				return failure;
		}
	}


	// Each picture checked against the file's word for it, and queued, or kept as the last before
	// where a seek is to.
	std::string Take(const Dav1dPicture &picture, std::uint64_t generation)
	{
		const Dav1dSequenceHeader &sequence = *picture.seq_hdr;
		Render::ColourMatrix matrix = Render::ColourMatrix::Bt709;
		switch (sequence.mtrx)
		{
			case DAV1D_MC_BT709: break;
			case DAV1D_MC_BT470BG:
			case DAV1D_MC_BT601: matrix = Render::ColourMatrix::Bt601; break;
			case DAV1D_MC_UNKNOWN:
				matrix = picture.p.h <= kStandardHeight ? Render::ColourMatrix::Bt601
				                                        : Render::ColourMatrix::Bt709;
				break;
			default:
			{
				Dav1dPicture refused = picture;
				dav1d_picture_unref(&refused);
				return std::format(
				    "its colour is matrix {} (ITU-T H.273); BT.709 and BT.601 play",
				    static_cast<int>(sequence.mtrx));
			}
		}
		Decoded decoded{picture, matrix, sequence.color_range != 0};
		if (picture.p.layout != DAV1D_PIXEL_LAYOUT_I420 ||
		    static_cast<unsigned>(picture.p.bpc) != kBitsPerByte)
			return std::format(
			    "its pictures are {}-bit, {}; 8-bit 4:2:0 plays", picture.p.bpc,
			    picture.p.layout == DAV1D_PIXEL_LAYOUT_I420 ? "4:2:0" : "not 4:2:0");
		if (static_cast<std::uint32_t>(picture.p.w) != format.width ||
		    static_cast<std::uint32_t>(picture.p.h) != format.height)
			return std::format(
			    "a picture is {} x {} where the file says {} x {}", picture.p.w, picture.p.h,
			    format.width, format.height);

		const std::lock_guard lock{pShared->mutex};
		Shared &shared = *pShared;
		if (generation != shared.generation || !shared.seen)
			return {};
		if (picture.m.timestamp < seekTarget)
		{
			preroll = std::move(decoded);
			return {};
		}
		if (preroll)
		{
			shared.pictures.push_back(std::move(*preroll));
			preroll.reset();
		}
		shared.pictures.push_back(std::move(decoded));
		shared.decoded.notify_all();
		return {};
	}


	std::string SendSound(
	    const unsigned char *pData, std::size_t length, std::int64_t timeline, std::int64_t &offset,
	    std::uint64_t generation)
	{
		soundOut.resize(static_cast<std::size_t>(kMaxOpusFrames) * format.channels);
		const int frames = opus_decode_float(
		    pSoundDecoder, pData, static_cast<opus_int32>(length), soundOut.data(), kMaxOpusFrames, 0);
		if (frames < 0)
			return std::format("its sound cannot be decoded: {}", opus_strerror(frames));
		const std::int64_t start = SoundFrames(timeline) - format.preSkipFrames + offset;
		offset += frames;

		const std::lock_guard lock{pShared->mutex};
		Shared &shared = *pShared;
		if (generation != shared.generation)
			return {};
		const std::int64_t end = start + frames;
		const std::int64_t first = std::max({start, shared.soundEnd, shared.soundAt});
		if (first >= end)
			return {};
		const auto channels = static_cast<std::int64_t>(format.channels);
		shared.sound.push_back(
		    {first,
		     {soundOut.begin() + (first - start) * channels, soundOut.begin() + frames * channels}});
		shared.soundEnd = end;
		if (shared.soundEnd - shared.soundAt >= kPrimeFrames)
			shared.primed = true;
		return {};
	}


	// The pictures still in dav1d, then the start again for a film that loops, or the end.
	std::string AtEnd(std::uint64_t generation)
	{
		std::string failure = TakePictures(generation);
		if (!failure.empty())
			return failure;
		if (options.loop)
		{
			if (std::optional<std::string> why = demuxer.Open())
				return "it cannot be read again from its start: " + *why;
			loopOffset += format.durationNanoseconds;
			needKey = false;
			ResetSound();
			return {};
		}
		const std::lock_guard lock{pShared->mutex};
		if (generation == pShared->generation)
		{
			pShared->ended = true;
			pShared->primed = true;
			pShared->decoded.notify_all();
		}
		return {};
	}


	// Reading from the key picture at or before seconds, with what comes before seconds passed over.
	std::string SeekDecoding(double seconds)
	{
		const auto target = static_cast<std::int64_t>(seconds * kNanosecondsPerSecond);
		loopOffset = 0;
		seekTarget = target;
		preroll.reset();
		bool sought = false;
		if (target > 0 && format.cues)
			sought =
			    nestegg_track_seek(
			        demuxer.Context(), format.pictureTrack, static_cast<std::uint64_t>(target)) == 0;
		if (!sought && opened)
			if (std::optional<std::string> why = demuxer.Open())
				return "it cannot be read again from its start: " + *why;
		opened = true;
		dav1d_flush(pDecoder);
		ResetSound();
		needKey = target > 0;
		return {};
	}


	void ResetSound()
	{
		// A reset of a decoder that was made cannot fail (opus_decoder_ctl's OPUS_RESET_STATE).
		if (pSoundDecoder != nullptr)
			static_cast<void>(opus_decoder_ctl(pSoundDecoder, OPUS_RESET_STATE));
	}

	std::string path;
	FilmOptions options;
	Demuxer demuxer;
	Format format;
	std::shared_ptr<Shared> pShared{std::make_shared<Shared>()};

	// The decoding thread's own.
	Dav1dContext *pDecoder{nullptr};
	OpusDecoder *pSoundDecoder{nullptr};
	std::int64_t loopOffset{0};
	std::int64_t seekTarget{0};
	std::int64_t lastTime{0};
	bool needKey{false};
	bool opened{false};
	std::optional<Decoded> preroll;
	std::vector<float> soundOut;

	// The main thread's own.
	double clock{0.0};
	std::optional<Decoded> current;
	std::uint64_t shown{0};
	std::uint64_t dropped{0};
	bool reportedWait{false};

	std::thread thread;
};


Film::Film(const Vfs::FileSystem &files, std::string_view virtualPath, const FilmOptions &options)
{
	const std::string path{virtualPath};
	const auto refuse = [&](std::string_view why)
	{ throw std::runtime_error(std::format("Film {}: {}", path, why)); };
	std::optional<Vfs::FileInfo> info = files.Find(path);
	if (!info)
		refuse("there is no such file");
	if (info->compressed)
		refuse(
		    "it is compressed in its pack; a film is stored as it is "
		    "(Vfs::PackOptions::storedSuffixes)");
	m_pPlayback = std::make_unique<Playback>(files, path, *info, options);
	Playback &playback = *m_pPlayback;
	if (std::optional<std::string> why = playback.demuxer.Open())
		refuse("it is not a WebM file that can be read: " + *why);
	try
	{
		playback.format = Check(playback.demuxer.Context(), options.limits);
	}
	catch (const std::runtime_error &error)
	{
		refuse(error.what());
	}
	if (options.from < 0.0 ||
	    options.from * kNanosecondsPerSecond > static_cast<double>(playback.format.durationNanoseconds))
		refuse(std::format("it cannot start at {} s, outside its {:.3f} s", options.from, Duration()));

	Dav1dSettings settings{};
	dav1d_default_settings(&settings);
	settings.n_threads = kDecodeThreads;
	settings.frame_size_limit = options.limits.maxWidth * options.limits.maxHeight;
	settings.all_layers = 0;
	settings.logger.callback = nullptr;
	if (dav1d_open(&playback.pDecoder, &settings) != 0)
		refuse("its picture decoder cannot start");
	if (playback.format.soundTrack)
	{
		int error = OPUS_OK;
		playback.pSoundDecoder =
		    opus_decoder_create(kSoundRate, static_cast<int>(playback.format.channels), &error);
		if (error != OPUS_OK)
			refuse(std::format("its sound decoder cannot start: {}", opus_strerror(error)));
	}

	if (!playback.format.soundTrack)
		playback.options.clock = FilmClock::Presentation;
	Shared &shared = *playback.pShared;
	shared.channels = playback.format.channels;
	playback.clock = options.from;
	shared.soundAt = shared.soundEnd =
	    SoundFrames(static_cast<std::int64_t>(options.from * kNanosecondsPerSecond));
	shared.seekTo = options.from;
	playback.thread = std::thread{[&playback] { playback.Run(); }};
}


Film::~Film() = default;


std::uint32_t Film::Width() const
{
	return m_pPlayback->format.width;
}


std::uint32_t Film::Height() const
{
	return m_pPlayback->format.height;
}


double Film::Duration() const
{
	return static_cast<double>(m_pPlayback->format.durationNanoseconds) * kSecondsPerNanosecond;
}


bool Film::HasSound() const
{
	return m_pPlayback->format.soundTrack.has_value();
}


std::shared_ptr<Audio::StreamFeed> Film::Sound() const
{
	if (!HasSound())
		return nullptr;
	return std::make_shared<Feed>(m_pPlayback->pShared);
}


FilmClock Film::Clock() const
{
	return m_pPlayback->options.clock;
}


void Film::UsePresentationClock()
{
	Playback &playback = *m_pPlayback;
	const std::lock_guard lock{playback.pShared->mutex};
	playback.options.clock = FilmClock::Presentation;
	playback.clock = static_cast<double>(playback.pShared->soundAt) / kSoundRate;
}


void Film::Update(double seconds)
{
	Playback &playback = *m_pPlayback;
	Shared &shared = *playback.pShared;
	std::unique_lock lock{shared.mutex};
	if (playback.options.clock == FilmClock::Presentation)
	{
		if (!shared.paused)
			playback.clock += seconds;
		shared.soundAt = std::llround(playback.clock * kSoundRate);
		shared.DropSoundBefore(shared.soundAt);
	}
	else
		playback.clock = static_cast<double>(shared.soundAt) / kSoundRate;
	const std::int64_t now = playback.options.clock == FilmClock::Sound
	                             ? SoundNanoseconds(shared.soundAt)
	                             : std::llround(playback.clock * kNanosecondsPerSecond);

	std::uint64_t popped = 0;
	const auto popDue = [&]
	{
		while (!shared.pictures.empty() && shared.pictures.front().Time() <= now + kDueSlack)
		{
			playback.current = std::move(shared.pictures.front());
			shared.pictures.pop_front();
			++popped;
		}
	};
	popDue();
	if (playback.options.waitForPictures && shared.seen)
	{
		const auto deadline = std::chrono::steady_clock::now() + kPictureWait;
		// Once the picture due has been passed over the last one holds: the next may lie past a full
		// second of sound, which this very wait would keep from being played and so from making room.
		while (shared.pictures.empty() && shared.passedTo <= now + kDueSlack && !shared.ended &&
		       shared.failure.empty())
		{
			// It sleeps on a full queue, which was emptied just now.
			shared.wake.notify_one();
			if (shared.decoded.wait_until(lock, deadline) == std::cv_status::timeout)
			{
				if (!std::exchange(playback.reportedWait, true))
					Core::Log(
					    Core::Severity::Warning, kVideo,
					    "Film {}: no picture due at {:.3f} s after {} s", playback.path, playback.clock,
					    kPictureWait.count());
				break;
			}
			popDue();
		}
	}
	if (popped > 0)
	{
		++playback.shown;
		playback.dropped += popped - 1;
	}
	lock.unlock();
	shared.wake.notify_one();
}


const Render::Picture *Film::Picture() const
{
	return m_pPlayback->current ? &m_pPlayback->current->View() : nullptr;
}


std::uint64_t Film::PicturesShown() const
{
	return m_pPlayback->shown;
}


std::uint64_t Film::PicturesDropped() const
{
	return m_pPlayback->dropped;
}


double Film::Time() const
{
	// In whole nanoseconds, so the time a loop starts again is 0, not the duration less a rounding.
	const std::int64_t duration = m_pPlayback->format.durationNanoseconds;
	const std::int64_t clock = std::llround(m_pPlayback->clock * kNanosecondsPerSecond);
	const std::int64_t time = m_pPlayback->options.loop ? clock % duration : std::min(clock, duration);
	return static_cast<double>(time) * kSecondsPerNanosecond;
}


void Film::Pause()
{
	const std::lock_guard lock{m_pPlayback->pShared->mutex};
	m_pPlayback->pShared->paused = true;
}


void Film::Resume()
{
	const std::lock_guard lock{m_pPlayback->pShared->mutex};
	m_pPlayback->pShared->paused = false;
}


void Film::Seek(double seconds)
{
	Playback &playback = *m_pPlayback;
	const double to = std::clamp(seconds, 0.0, Duration());
	Shared &shared = *playback.pShared;
	{
		const std::lock_guard lock{shared.mutex};
		++shared.generation;
		shared.pictures.clear();
		shared.sound.clear();
		shared.soundAt = shared.soundEnd =
		    SoundFrames(static_cast<std::int64_t>(to * kNanosecondsPerSecond));
		shared.primed = false;
		shared.ended = false;
		shared.passedTo = kNonePassed;
		shared.seekTo = to;
		playback.clock = to;
	}
	shared.wake.notify_one();
}


void Film::SetSeen(bool seen)
{
	Shared &shared = *m_pPlayback->pShared;
	{
		const std::lock_guard lock{shared.mutex};
		if (shared.seen == seen)
			return;
		shared.seen = seen;
		if (!seen)
			shared.pictures.clear();
	}
	shared.wake.notify_one();
}


FilmState Film::State() const
{
	const Playback &playback = *m_pPlayback;
	const Shared &shared = *playback.pShared;
	const std::lock_guard lock{playback.pShared->mutex};
	if (!shared.failure.empty())
		return FilmState::Failed;
	if (shared.ended && shared.pictures.empty() && shared.soundAt >= shared.soundEnd)
		return FilmState::Ended;
	return shared.paused ? FilmState::Paused : FilmState::Playing;
}


std::string Film::Failure() const
{
	const std::lock_guard lock{m_pPlayback->pShared->mutex};
	return m_pPlayback->pShared->failure;
}
} // namespace Jettison::Video
