#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>

#include <jettison/audio/AudioSystem.h>
#include <jettison/core/Bytes.h>
#include <jettison/render/Screen.h>

namespace Jettison::Vfs
{
class FileSystem;
}

namespace Jettison::Video
{
// The largest picture a film may have each way: a screen's, which a larger one could not show finer.
inline constexpr std::uint32_t kMaxPictureSize = Render::kMaxScreenSize;

// The longest film: four hours, past any briefing or advertisement.
inline constexpr double kMaxFilmSeconds = 4.0 * 60.0 * 60.0;

// The most tracks a film's file may declare, read or not: a picture, a sound, and room for the
// subtitles and second languages a converted film may carry.
inline constexpr std::uint32_t kMaxFilmTracks = 8;

// The largest packet, a picture's or a sound's: a 1080p key picture at a high rate is a megabyte or
// two. nestegg allocates a packet as its file declares it, up to 256 MiB, before this is checked.
inline constexpr std::uint64_t kMaxPacketBytes = 8 * Core::kMebibyte;

// What a film's file is checked against as it opens (docs/video.md, "Untrusted files"): a tighter
// limit refuses more; a looser one than these is the caller's to justify.
struct FilmLimits
{
	std::uint32_t maxWidth{kMaxPictureSize};
	std::uint32_t maxHeight{kMaxPictureSize};
	double maxSeconds{kMaxFilmSeconds};
	std::uint32_t maxTracks{kMaxFilmTracks};
	std::uint64_t maxPacketBytes{kMaxPacketBytes};
};

// What a film's time is taken from (docs/video.md, "The clock").
enum class FilmClock : std::uint8_t
{
	// Its sound as the mixer plays it (Film::Sound, played by Audio::AudioSystem::PlayStream), which
	// moves on as the mixer reads it: pictures are shown by the sound heard.
	Sound,

	// The seconds Update is given: a film with no sound, or one in a capture.
	Presentation
};

struct FilmOptions
{
	bool loop{false};

	// Where it starts, in seconds.
	double from{0.0};
	FilmClock clock{FilmClock::Presentation};

	// Update waits for the picture due, so the same picture is shown at the same time in every run: a
	// fixed-step run's. Others show the newest picture decoded and go on.
	bool waitForPictures{false};
	FilmLimits limits;
};

enum class FilmState : std::uint8_t
{
	Playing,
	Paused,

	// Played to its end, and not looping: its last picture stays.
	Ended,

	// Stopped by its file (Film::Failure): its last picture stays.
	Failed
};

// A film (docs/video.md): AV1 pictures and Opus sound in a WebM file, read through the VFS a range
// at a time and decoded on a thread of its own a little ahead of its clock, the pictures by dav1d
// on threads of its own. Presentation only: nothing of it is saved, hashed or read by the
// simulation.
//
// The file is untrusted, as a mod may hold it: its tracks, sizes, length and packets are checked
// against FilmLimits before anything is allocated for them, and one refused or stopped says why.
//
// Main thread only, but for its sound's feed, which the mixer reads.
class Film
{
  public:
	// Opens the film and checks it, and starts decoding from options.from. Throws
	// std::runtime_error naming the file and why it is refused: missing, not WebM, compressed in its
	// pack, or past a limit, of no AV1 picture track, of a second one, or of sound not Opus.
	Film(const Vfs::FileSystem &files, std::string_view virtualPath, const FilmOptions &options = {});

	// Stops the decoding.
	~Film();

	Film(const Film &) = delete;

	Film &operator=(const Film &) = delete;

	std::uint32_t Width() const;

	std::uint32_t Height() const;

	// In seconds, as the file declares it.
	double Duration() const;

	bool HasSound() const;

	// Its sound, for the mixer to play (Audio::AudioSystem::PlayStream): 48 kHz, its own channels.
	// Silence where nothing is due, so it plays as long as the film does. Null for a film with none.
	std::shared_ptr<Audio::StreamFeed> Sound() const;

	// The clock it was given, or the presentation's for a film of no sound, which a sound clock is.
	FilmClock Clock() const;

	// From now on the presentation's clock, from where the sound's was: for a film whose sound the
	// mixer would not play.
	void UsePresentationClock();

	// Once a frame: the presentation clock moved on by seconds unless paused, and the newest picture
	// due by the clock taken, those before it dropped.
	void Update(double seconds);

	// The picture due, held until the next Update; null before the first.
	const Render::Picture *Picture() const;

	// The pictures shown so far, counting each new one once: what a screen's revision follows.
	std::uint64_t PicturesShown() const;

	// Pictures decoded and passed over, their time gone before the clock reached them.
	std::uint64_t PicturesDropped() const;

	// The clock, in seconds from the film's start: within its duration for one that loops.
	double Time() const;

	void Pause();

	void Resume();

	// Plays on from there, in seconds within its duration: from the key picture before it, the
	// pictures and sound before it decoded and passed over.
	void Seek(double seconds);

	// Whether its screen is seen. One no one sees decodes no picture, and catches up from the next
	// key picture when seen again; its sound plays on.
	void SetSeen(bool seen);

	FilmState State() const;

	// Why a film failed, naming the file; empty for one that has not.
	std::string Failure() const;

  private:
	struct Playback;
	std::unique_ptr<Playback> m_pPlayback;
};
} // namespace Jettison::Video
