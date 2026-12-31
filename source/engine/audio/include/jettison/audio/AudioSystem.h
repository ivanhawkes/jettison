#pragma once

#include <entt/entt.hpp>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include <jettison/acoustics/Air.h>
#include <jettison/acoustics/Ears.h>
#include <jettison/acoustics/Linings.h>
#include <jettison/acoustics/Modes.h>
#include <jettison/acoustics/Reflections.h>
#include <jettison/acoustics/Reverb.h>
#include <jettison/audio/Echoes.h>
#include <jettison/audio/LiveInput.h>
#include <jettison/core/Handle.h>

namespace Jettison::Time
{
class MusicClock;
}

namespace Jettison::Vfs
{
class FileSystem;
}

namespace Jettison::Audio
{
// A mixer bus. Every sound plays on one, under Master: a bus's volume scales everything on it, and
// Master's everything.
enum class Bus : std::uint8_t
{
	Master,
	Music,
	Effects,
	Ui,
	Voice
};
inline constexpr std::array kBuses{Bus::Master, Bus::Music, Bus::Effects, Bus::Ui, Bus::Voice};

// "master", "music", "effects", "ui", "voice": the names a sound file, the settings and the console
// use, the one table Audio.Bus is registered with Reflect by.
std::string_view BusName(Bus bus);

std::optional<Bus> BusFromName(std::string_view name);

// A sound playing; a handle to one that ended names nothing.
using SourceHandle = Core::Handle<struct SourceTag>;

// How a positioned sound falls off with distance, in metres: full volume within minDistance, then
// as minDistance / (minDistance + rolloff * (distance - minDistance)) to maxDistance, and from there
// smoothly to nothing over a quarter as far again.
struct Falloff
{
	float minDistance{100.0f};
	float maxDistance{20000.0f};
	float rolloff{1.0f};

	bool operator==(const Falloff &) const = default;
};

// When a sound that is given ahead is heard (AudioSystem::Play, PlayFlat), OutputDelay counted: at a
// time by the steady clock, or at a place in the music, in crotchets, whenever the music's clock has it
// there (AudioSystem::SetMusicClock).
struct Due
{
	std::variant<std::chrono::steady_clock::time_point, double> at;

	// Whether one that is late, given so or passed as the clock jumps, is let go unheard, and not
	// played at once.
	bool dropsLate{false};
};

// The mixer's rate, in frames a second, which every sound is decoded to once: what desktop devices
// run at.
inline constexpr std::uint32_t kMixRate = Acoustics::kRate;

// The mix is stereo.
inline constexpr std::uint32_t kMixChannels = Acoustics::kChannels;

enum class Output : std::uint8_t
{
	// The machine's playback device; miniaudio's null backend when it has none (a session with no
	// sound server, a runner with no sound card), which is said in the log.
	Device,
	// The machine's JACK, a jackd's or PipeWire's, as the default card's; Device where there is none,
	// or it runs at another rate than kMixRate, which is said in the log.
	Jack,
	// miniaudio's null backend: a device that plays to nowhere, at the pace a sound card would, so
	// sounds start and end as they would be heard. Headless runs use it, and touch no sound system.
	Null,
	// No device: nothing is heard, and the output is mixed only when Mix asks for it, on the
	// caller's thread, the same every run. The tests run so, and the shell's unheard fixed-step runs.
	None
};

// Buses that give way while another is heard: music under speech. A definition (audio/DuckRules.h).
struct DuckRule
{
	Bus listen{Bus::Voice};
	std::vector<Bus> lower;

	// How far they go down.
	float decibels{12.0f};

	// How far the rooms' rings go down, their tails with them, so that what is said stays clear.
	float ring{0.0f};

	// How loud the bus listened to is when it counts as heard, a peak in decibels of full scale (0), at
	// the volume the player has the bus at, whatever master is at.
	float thresholdDecibels{-40.0f};

	// How long they take to go all the way down; how long they stay there once the bus is quiet, which
	// is what keeps them down between words; and how long they take to come all the way back.
	float attackSeconds{0.15f};
	float holdSeconds{0.6f};
	float releaseSeconds{1.0f};
};

// A rank of sounds: how many it has places for, and how far they go down, their rings with them.
struct SoundRank
{
	std::uint32_t places{0};
	float decibels{0.0f};
};

// Of the sounds on some buses that could be heard at once, what matters most: the first rank's places
// go to those that matter most, the next's to the next, and what is past the last is left out of the
// mix (AudioSystem::Update). A definition (audio/SoundRanks.h): a set with a name, one of which is in
// force at a time, or none.
struct SoundRanks
{
	std::vector<Bus> buses;
	std::vector<SoundRank> ranks;

	// How much louder one with a place counts than one that comes for it.
	float keepDecibels{3.0f};

	// How long a sound takes to ease from none to all of itself, and within which one left out is gone.
	float easeSeconds{0.3f};
};

// The sets of ranks there are, by name.
using SoundRankSets = std::map<std::string, SoundRanks, std::less<>>;

// A piece of music that says its tempo, and so can go by a clock (AudioSystem::SetMusicClock): a
// definition (audio/MusicPieces.h).
struct MusicPiece
{
	std::string sound;

	// Crotchets a minute, the same all through; and how many seconds into the file the first is, which
	// is place 0 of the clock's.
	double tempo{0.0};
	double firstBeat{0.0};
};

// Those there are, by their sounds.
using MusicPieces = std::map<std::string, MusicPiece, std::less<>>;

// What a level or a game asks for by name to have no ranks, whatever is in force.
inline constexpr std::string_view kNoRanks = "none";

// The heads headphones may be heard by, each a file in kEarsDirectory of the engine's own assets, with
// ".bin" after its name: a dummy's, and three people's by how large they are.
inline constexpr std::array<std::string_view, 4> kHeads{"dummy", "small", "middle", "large"};
inline constexpr std::string_view kEarsDirectory = "audio/ears/";

// Whose head and ears those with headphones on hear by, one of kHeads, and how they are made to fit.
struct Head
{
	std::string name{kHeads.front()};
	Acoustics::EarFit fit;

	bool operator==(const Head &) const = default;
};

// The most a sound is said to matter, or not to (AudioSystem::SetMatters), in decibels: past all that
// can be heard, whatever its volume.
inline constexpr float kMostMatters = 120.0f;

// How a room sounds: a definition (audio/Rooms.h).
using RoomSound = Acoustics::RoomSound;

// The most rooms heard at once: the one the listener is in, and what comes through a door or two.
inline constexpr std::size_t kRoomsHeard = 3;

// The most sounds whose first reflections from the walls about the listener are heard, each by itself.
inline constexpr std::size_t kMostReflected = 8;

// The walls about the listener: the box they are in, by its middle, its axes and how far it goes along
// each; and what its sides take of a sound, by -x, +x, -y, +y, -z and +z, all of it for one that stands
// open.
struct RoomWalls
{
	glm::dvec3 middle{0.0};
	glm::dmat3 axes{1.0};
	glm::dvec3 half{0.0};
	std::array<Acoustics::Absorption, Acoustics::Reflections::kWalls> absorbs{};
};

// A room as it is heard from where the listener is (Rooms::At).
struct HeardRoom
{
	// Its definition's name.
	std::string_view name;
	RoomSound sound;

	// How much of it the listener is in, from 0 to 1.
	float share{0.0f};

	// Tells it from another of the same definition.
	std::uint64_t id{0};

	// How loud its ring is through a door, from 0 to 1, a linear gain, the louder of the two being
	// heard; where that door is; and how much of the way round the listener the ring comes from, 1
	// being all about.
	float through{0.0f};
	glm::dvec3 from{0.0};
	float around{1.0f};

	// Its walls about the listener, for one they are in; none for a place that has none.
	std::optional<RoomWalls> walls{};

	// How loud it is heard, beside its amount and the rooms' volume.
	float Gain() const;
};

// What a structure carries of the sounds fixed to it, to whoever is in one of its rooms: a definition
// (audio/Structures.h).
struct StructureSound
{
	// How loud, beside the sound as it is close to: a linear gain.
	float amount{0.5f};

	// What it carries as it is, in hertz: over that it is dull, by 12 dB an octave.
	float below{250.0f};

	// The pitches it rings at of itself.
	std::vector<Acoustics::Mode> modes;

	bool operator==(const StructureSound &) const = default;
};

// The structure about the listener (Rooms::Structure): the entity it is, how much of the listener is
// in its rooms, from 0 to 1, and how it sounds, good until the rooms are gone.
struct HeardStructure
{
	entt::entity entity{entt::null};
	float share{0.0f};
	const StructureSound *pSound{nullptr};
};

// A helmet the listener wears, as it is heard from within: a definition (audio/Structures.h).
struct HelmetSound
{
	// What its shell takes of all that is outside it: how much quieter, in decibels, and how muffled,
	// from 0 to 1, which takes up to 8 decibels more.
	float shellDecibels{6.0f};
	float shellMuffle{0.8f};

	// How the space within answers the wearer's own voice: how loud, a linear gain, and at which
	// pitches. It is too small for echoes, so those are all it has.
	float amount{0.5f};
	std::vector<Acoustics::Mode> modes;

	bool operator==(const HelmetSound &) const = default;
};

// The helmets there are to wear, by name.
using HelmetSounds = std::map<std::string, HelmetSound, std::less<>>;

// How a sound gets into a room that is heard: the room's place among them, how much of the sound does,
// from 0 to 1, a linear gain, and how many metres it goes within the room to where the listener hears
// the room from.
struct RoomWay
{
	std::size_t room{0};
	float gain{1.0f};
	double metres{0.0};

	// How much of the sound's place is in the room, and so not out of doors, from 0 to 1.
	float within{0.0f};
};

// How a sound in another room than the listener's comes to them: by doors, and through the wall.
struct SoundWay
{
	// From the listener to where it is heard from, the last door: a unit vector, but shorter where it
	// comes by two doors alike, which is between them. By no door, the sound's own side.
	glm::dvec3 toward{0.0};

	// How long the way is, and by how much it turns in all, in radians.
	double metres{0.0};
	double turn{0.0};

	// How far open the doors on it are, together, from 0, for none or a shut one, to 1. One is as open
	// as it could be to whoever stands in it.
	double open{0.0};

	// Where in the last door it comes by, and a little in from the frame: what stands before that
	// stands before the sound.
	glm::dvec3 door{0.0};

	// Whether there is anything to carry it at all, air or a wall: not where only a vacuum lies
	// between. The rest then says nothing.
	bool carried{true};
};

// Finds how a sound at a place comes to the listener (Rooms::WayOf): none for one in the same room,
// which comes straight.
using SoundWays = std::function<std::optional<SoundWay>(const glm::dvec3 &sound)>;

// What a wall of a surface lets through (Physics::SurfaceOf names it), and what it takes of what sounds
// before it: a definition (audio/SurfaceSounds.h). As it starts, one no definition is of: a partition
// of bricks.
struct SurfaceSound
{
	// How much quieter a sound is behind it, in decibels, and how muffled, from 0 to 1.
	float wallDecibels{30.0f};
	float wallMuffle{1.0f};

	// For a room that is lined with it (RoomDefinition).
	Acoustics::Absorption absorbs;

	bool operator==(const SurfaceSound &) const = default;
};

// Finds a sound's room from its place and the id of the room it was in before, 0 for none, which it
// keeps between two that are much alike. None for a sound that rings in none of them.
using RoomWays = std::function<std::optional<RoomWay>(const glm::dvec3 &sound, std::uint64_t before)>;

struct AudioOptions
{
	Output output{Output::Device};

	// For as long as the system lives, as DuckRules reads them. A bus is lowered by the deepest of
	// those lowering it, apart from its volume, which BusVolume gives as it was set. With none the mix
	// is left as it is, to the bit.
	std::vector<DuckRule> duckRules{};

	// The sets there are to choose from, as SoundRankSetsOf reads them. None is in force until it is
	// asked for (AudioSystem::SetLevelRanks, AskForRanks), and until then every sound is mixed as it
	// is, to the bit.
	SoundRankSets soundRanks{};

	// As MusicPiecesOf reads them. Music that none is of is played as it is and goes by no clock.
	MusicPieces pieces{};

	// By the surface's name, as SurfaceSoundsOf reads them.
	std::map<std::string, SurfaceSound, std::less<>> surfaces{};

	// The helmets there are to choose from, as HelmetSoundsOf reads them. None is worn until
	// AudioSystem::SetHelmet.
	HelmetSounds helmets{};
};

// Counts since the system was made but where one says otherwise, for the tests and the smoke test.
struct AudioCounters
{
	// Sounds started, by bus (indexed by Bus).
	std::array<std::uint64_t, kBuses.size()> started{};

	// Sounds that could not be played: a file missing or one miniaudio cannot decode.
	std::uint64_t failed{0};

	// Times what stands before a sound, or its door, was asked (SetObstruction): a ray each, in the
	// shell.
	std::uint64_t obstructionsAsked{0};

	// Sounds that ring in a room now (SetRooms).
	std::size_t ringing{0};

	// Sounds that an echo comes back of now (SetEchoes).
	std::size_t echoing{0};

	// Sounds whose first reflections are heard by themselves now (SetReflected).
	std::size_t reflected{0};

	// Sounds playing that cannot be heard, or that the ranks have no place for, and so are left out of
	// the mix (Update).
	std::size_t resting{0};

	// How far from its time a block of the device's comes, in seconds, on the mean of the last few
	// seconds' as of the last Update: what PlayPositionAt's clock evens out. 0 with no device.
	double clockSpread{0.0};

	// How late the music that goes by a clock is by that, in seconds, less than 0 for early, as of the
	// last Update: 0 for none (SetMusicClock).
	double musicLate{0.0};

	// Times JACK went on without the mixer, whose block, and what came in with it, was then lost, as of
	// the last Update. As a card comes into use or its block changes there may be one or two.
	std::uint64_t dropped{0};
};

// What a sound says, for whoever reads it (AudioSystem::SetWords), each a key of the string tables.
struct Words
{
	// What it is, "[A door closes]": empty for a line, whose text goes by its file's name, and for a
	// sound that needs none.
	std::string caption;

	// Who says it, or their name as it is.
	std::string speaker;
};

// A sound with words, as it plays (AudioSystem::Worded): what it refers to is good until the next call
// that starts, stops or updates a sound.
struct WordedSound
{
	SourceHandle source;
	std::string_view path;
	const Words *pWords{nullptr};
	bool loops{false};

	// How much of it has been heard, how long it is, 0 for not known, and where its file marks it.
	double at{0.0};
	double length{0.0};
	std::span<const double> marks;

	// Where it is, for a positioned sound.
	std::optional<glm::dvec3> position;
};

// A sound that the ranks hold for (AudioSystem::Ranked).
struct RankedSound
{
	SourceHandle source;
	std::string_view path;

	// Its rank, 0 the first; none for one with no place. And whether it is mixed, which one that has
	// lost its place is until it has eased out.
	std::optional<std::size_t> rank;
	bool mixed{false};

	// How loud it is where the listener is, in decibels of full scale (0), and how much it matters over
	// that; and how many metres off it is, for a positioned one.
	float decibels{0.0f};
	float matters{0.0f};
	std::optional<float> metres;
};

// By which way most of a sound is heard: with nothing between, by open doors, through a wall, or by the
// structure about the listener.
enum class SoundPath : std::uint8_t
{
	Straight,
	Doors,
	Wall,
	Structure
};

// A placed sound that is heard now (AudioSystem::Heard).
struct HeardSound
{
	SourceHandle source;
	std::string_view path;
	glm::dvec3 position{0.0};
	SoundPath by{SoundPath::Straight};

	// Where in the last door on its way it comes by, for one in another room with a door open.
	std::optional<glm::dvec3> door;

	// How long its way is; and how loud it is itself where the listener is, and what it rings, in
	// decibels of full scale (0), each by the loudest there is of it.
	float metres{0.0f};
	float decibels{0.0f};
	float ringDecibels{0.0f};
};

// The most sounds asked about in an Update, whatever the number playing (SetObstruction).
inline constexpr std::size_t kObstructionsAnUpdate = 4;

// What stands between the listener and a sound, both in the frame, other than the body of the entity
// the sound comes from, null for none said: the surface it is of, empty where that is not said, or none
// for nothing. The world's own answer, a ray through its bodies in the shell (App::Obstruction), so
// audio knows nothing of physics. The name is read before anything else is called.
using Obstructed = std::function<std::optional<std::string_view>(
    const glm::dvec3 &listener, const glm::dvec3 &sound, entt::entity emitter)>;

// What a streamed sound plays (AudioSystem::PlayStream), fed as it plays: a film's sound. Read on
// miniaudio's mixing thread, which it must not hold up.
class StreamFeed
{
  public:
	virtual ~StreamFeed() = default;

	// 1 or 2, and the rate in frames a second: the same as long as it plays.
	virtual std::uint32_t Channels() const = 0;

	virtual std::uint32_t SampleRate() const = 0;

	// Fills all of the span, interleaved float, Channels() to a frame: silence where it has nothing to
	// play yet, so the sound never ends of itself.
	virtual void Read(std::span<float> interleaved) = 0;
};

// A game's own way of having music at another tempo, in place of the engine's, which moves its pitch
// (AudioSystem::PlayMusic). It is used where the clock's tempo is more than half a hundredth off the
// piece's own; nearer than that the engine's is not heard. Samples are interleaved, of kMixChannels at
// kMixRate. All but Behind is called on the thread that mixes, in real time, as LiveListener is: it may
// not allocate, lock, wait for anything or throw.
class MusicStretcher
{
  public:
	virtual ~MusicStretcher() = default;

	// Its delay, in frames, kMostBehind of each at most: how much further on in the piece it is given
	// than what it makes of that then, and how much later than that what it makes comes out. The engine
	// is as much ahead, so that nothing is heard late. Asked once, as the piece begins.
	struct Delay
	{
		std::size_t given{0};
		std::size_t made{0};
	};
	static constexpr std::size_t kMostBehind = 8192;
	virtual Delay Behind() const = 0;

	// It begins anew, with nothing of what it had. Before are the kLeadIn frames of the piece that come
	// before the first it is given next, and speed how many of those it is about to be given for each
	// it makes. What it makes first, as long as its delay, is not heard.
	static constexpr std::size_t kLeadIn = 8192;
	virtual void Begin(std::span<const float> before, double speed) = 0;

	// Fills made, 64 frames at most, with what the piece's next frames, given, come to in that time:
	// how many those are is the speed that is wanted, and changes from one call to the next.
	virtual void Make(std::span<const float> given, std::span<float> made) = 0;
};

// An input that is listened to (AudioSystem::Live).
struct LiveInputState
{
	// By JACK's name.
	std::string port;

	// Whether its card is there.
	bool joined{false};

	// How long what is played takes from the socket to the block it comes in, as JACK reports it:
	// LiveBlock::caught has it taken off already.
	std::chrono::steady_clock::duration delay{0};
};

namespace Detail
{
class AudioState;
}

// The game's sound (docs/audio.md): miniaudio behind an engine interface, so nothing
// above it includes miniaudio. Sounds are read through the VFS, so a mod's mount replaces one by
// shadowing its file; miniaudio decodes WAV, FLAC, MP3 and Ogg Vorbis.
//
// Positions are in the system frame in double precision, as the presentation world's are, and the
// listener is too. Each Update places every positioned source relative to the listener, in its axes,
// in float, with the listener at the origin: audio is listener-relative as rendering is
// camera-relative, so a platform a hundred million kilometres from the primary is placed as precisely
// as one beside it. miniaudio's listener is never changed, since its mix reads it unguarded.
//
// Main thread only; miniaudio, or JACK, mixes on a thread of its own and miniaudio decodes streamed
// music on another.
// Its messages go to the log under the "audio" category, and the warnings and errors among them are
// counted (Problems), which the smoke test holds at none.
class AudioSystem
{
  public:
	// Throws std::runtime_error when miniaudio cannot start, having released what it made. The file
	// system outlives it.
	explicit AudioSystem(const Vfs::FileSystem &files, const AudioOptions &options = {});

	~AudioSystem();

	AudioSystem(const AudioSystem &) = delete;

	AudioSystem &operator=(const AudioSystem &) = delete;

	// Linear gain, from 0; 1 is as the sound was made. Clamped to [0, 4]. The bus eases to it over
	// 50 ms as it mixes, so muting and unmuting do not click: a bus with nothing playing on it eases
	// under the next sound to start, and one that has never mixed takes the volume at once.
	void SetBusVolume(Bus bus, float volume);

	// Everything on the bus made quieter and duller, from 0, as it was made, to 1, as wholly muffled as
	// a sound with something before it (SetOcclusion), over whatever its own sounds are: eased over
	// 250 ms. A game's, such as a wall's about the player; a helmet is SetHelmet.
	void SetBusMuffle(Bus bus, float amount);

	// The volume the bus was last set to, which it may still be easing to.
	float BusVolume(Bus bus) const;

	// A sound at a position, falling off with its distance from the listener; once, or looping until
	// Stop. Decoded whole as it starts, and shared by every play of it at once; let go when the last
	// one ends. A positioned sound should be mono: miniaudio places a stereo one's channels about the
	// point. It starts at the volume, SetVolume's, faded in from silence over fadeSeconds. An empty
	// handle (index 0) when the sound could not be played, which is logged and counted.
	//
	// With a due it is given ahead, and its first sample is the mix's at that time, to the sample,
	// whatever the blocks and frames. Until then it waits: its handle names it, all that is set of it
	// holds, and Stop takes it back. One for a place moves as the music's clock does, by a tempo, a
	// jump or a stop, up to 50 ms before it is due, and waits for as long as that clock is not going
	// there. An empty handle too for one that is late and drops.
	SourceHandle Play(
	    std::string_view virtualPath, Bus bus, const glm::dvec3 &position, bool loop = false,
	    const Falloff &falloff = {}, float volume = 1.0f, float fadeSeconds = 0.0f,
	    const std::optional<Due> &due = {});

	// A sound with no position, heard alike wherever the listener is: the UI's.
	SourceHandle PlayFlat(
	    std::string_view virtualPath, Bus bus, bool loop = false, float volume = 1.0f,
	    const std::optional<Due> &due = {});

	// A sound fed as it plays, at a position as Play's is, until Stop: held until then, and read on
	// miniaudio's mixing thread. An empty handle, logged and counted, for a feed of no channels, more
	// than two or no rate, or one miniaudio cannot play.
	SourceHandle PlayStream(
	    std::shared_ptr<StreamFeed> pFeed, Bus bus, const glm::dvec3 &position,
	    const Falloff &falloff = {}, float volume = 1.0f);

	// Music, streamed: decoded a little at a time as it plays, never whole but for a piece that says
	// its tempo (AudioOptions::pieces), on the music bus with no position. One piece at a time: a
	// second fades in over fadeSeconds while the first fades out over the same time and is then
	// released; 0 cuts, and so does a negative or NaN duration. A fade is at most 2^32 - 1 frames,
	// about 25 hours at 48 kHz. Ends a playlist. A piece that cannot be played leaves the music playing
	// as it was.
	// The stretcher, kept as long as the piece plays, is for one that goes by a clock (SetMusicClock),
	// and unused by any other; throws std::invalid_argument for one more than kMostBehind behind.
	SourceHandle PlayMusic(
	    std::string_view virtualPath, bool loop = true, float fadeSeconds = 0.0f,
	    std::shared_ptr<MusicStretcher> pStretcher = nullptr);

	// The pieces one after another, in turn, the last followed by the first; each fades into the next
	// over crossfadeSeconds as it nears its end. The first fades in at once, as the music playing, if
	// any, fades out; a piece still fading out from before that is cut. The crossfade is at most half
	// of either piece and what the piece playing has left, so no more than two sound at once. A piece
	// that cannot be played is dropped from the list, and a list of none that can fades the music out.
	// Ended by PlayMusic or StopMusic.
	void PlayPlaylist(std::vector<std::string> pieces, float crossfadeSeconds);

	// Fades the music out over fadeSeconds, then releases it; 0 cuts, pieces still fading out from an
	// earlier call too. Ends a playlist.
	void StopMusic(float fadeSeconds = 0.0f);

	// The piece playing now, not one fading out: an empty handle once the music has ended or is
	// stopped.
	SourceHandle Music() const;

	// The clock that music goes by from now on, whoever leads it: said once a frame, as what the clock
	// says of the time to come may change. A piece PlayMusic was given that says its tempo
	// (AudioOptions::pieces) is heard at the clock's place, OutputDelay counted, at the clock's tempo,
	// its pitch going with its speed as a tape's does, or as the game's own MusicStretcher has it.
	// It jumps, and falls silent, only as the clock does; what little it is off by it takes up. It is
	// silent while the clock has no place or stands, and at less than a quarter of its own tempo or
	// more than four times it. With null, as the system starts, it goes on from where it is at its own
	// tempo. A playlist's pieces go by no clock. What is due at a place (Due) goes by the same clock,
	// whatever music plays, and with null waits.
	//
	// The clock is not one set from where the same piece is (PlayPositionAt): it would lead itself.
	void SetMusicClock(const Time::MusicClock *pClock);

	// All of these do nothing for a handle that names nothing. Stop cuts the sound, or fades it out
	// over fadeSeconds and lets go of it then.
	void Stop(SourceHandle source, float fadeSeconds = 0.0f);

	void SetPosition(SourceHandle source, const glm::dvec3 &position);

	// Linear gain on the sound itself, under its bus's; from 0. Eased as a bus's is, so a change does
	// not click. One left at 0 rests (Update), and plays on at once when it is given a volume again.
	void SetVolume(SourceHandle source, float volume);

	// How fast it plays, and so its pitch: 1 as it was made, 2 an octave up; held to an eighth to
	// eight. Doppler's shift is over it. A positioned sound's is heard from the next Update. Nothing to
	// music that says its tempo.
	void SetPitch(SourceHandle source, float pitch);

	// How fast a positioned sound moves in the frame, in metres a second, for Doppler: its pitch is
	// shifted by how fast it and the listener close on one another along the line between them, by an
	// octave at most. None, as it starts, and there is no shift; nor is there without the listener's
	// (SetListener). Never worked out from the positions, so none of their jumps is heard as speed.
	void SetVelocity(SourceHandle source, const std::optional<glm::dvec3> &velocity);

	// What the closing speed is scaled by, for one sound or for all: 1 as it is in air, 0 for no shift.
	void SetDoppler(SourceHandle source, float factor);

	void SetDopplerFactor(float factor);

	// A positioned sound made quieter and duller, as SetBusMuffle has it, whatever stands before it.
	void SetMuffle(SourceHandle source, float amount);

	// How muffled a positioned sound is while something stands between it and the listener
	// (SetObstruction), from 0, as it starts, never asked about, to 1; and the entity it comes from,
	// whose own body does not stand before it.
	void SetOcclusion(SourceHandle source, float strength, entt::entity emitter = entt::null);

	// The rooms heard from where the listener is, the loudest first (Rooms::At), of which the first
	// kRoomsHeard are. Set once a frame. A room's sound is what it was when the room was first heard;
	// it is let go once it is not, over 50 ms, whatever the listener does, a cut or a teleport
	// included. One more room waits for that. With none the mix is left as it is, to the bit.
	void SetRooms(std::span<const HeardRoom> rooms);

	// What says which of those rooms a sound rings in (Rooms::WayFrom): one, on its bus, by its own
	// muffle and none of what stands before it, since its ring comes round that. With none, as the
	// system starts, each rings in the first. Called on the main thread, as a sound is placed and in
	// Update.
	void SetRoomWays(RoomWays ways);

	// What says how a sound in another room than the listener's comes to them (Rooms::WayOf): from the
	// door it comes by, as far off as its way is long, and duller the more that turns; or through the
	// wall, by what the wall is of, where that is louder. With none, as the system starts, each comes
	// straight. Called on the main thread, as a sound is placed and in Update, one at rest in its turn.
	void SetSoundWays(SoundWays ways);

	// The air every positioned sound comes through, which takes its highs by how far off it is; none,
	// as the system starts and as in a vacuum, takes nothing. A sound within some metres is as it was.
	void SetAir(const std::optional<Acoustics::AirState> &air);

	// What answers out of doors (Echoes::Look), once a frame after SetRooms. A sound loud enough comes
	// back from each, from its side, as late as its way is longer and as dull as the air makes it, on
	// its bus, as loud as the rooms' volume has it and by its share of the room (SetRoomShare). Nothing
	// does where the listener or the sound is in a room, nor with no air.
	void SetEchoes(std::span<const EchoFace> faces);

	// How loud the rooms' rings are over what their definitions say, from the next SetRooms: 1, as it
	// starts, and 0 for no rings, which cost nothing. Clamped to [0, 4].
	void SetRoomsVolume(float volume);

	float RoomsVolume() const;

	// How many sounds' first reflections are heard, the loudest in the room the listener is in, from
	// the next Update: kMostReflected, as it starts, and at most; fewer for a slow machine, and 0 for
	// none, which cost nothing. Each of the walls gives back a sound as late as its way by there is
	// longer, from its side and by what it takes of it. What they are given a sound's ring does
	// without, so that the place is as loud with them as without.
	void SetReflected(std::size_t sounds);

	std::size_t Reflected() const;

	// Has each positioned sound come to the two ears as a head has it, from its own side, from ahead or
	// behind, above or below, for whoever listens with headphones; on speakers it colours the sound.
	// From the next Update, with no click, and off as it starts, when the mix is as it is without, to
	// the bit. A flat sound, the wearer's own in their helmet, and what comes from no one side, the
	// rooms' rings and the structure, are left as they are; so are the echoes, each to its side by
	// loudness alone. The walls' first reflections come to each ear as late and as loud, by lows,
	// middle and highs, as from their side. The first time on reads the head's file: where that is
	// missing or damaged they stay off, and the log is given a warning, as a player's setting stops no
	// game.
	void SetHeadphones(bool on);

	bool Headphones() const;

	// Whose head that is by, heard at once where they are on, with no click; the first of kHeads as
	// it was measured, as it starts. The fit is brought within the least and the most there are. Throws
	// std::invalid_argument for a name that is none; where its file is missing or damaged the log is
	// given a warning and the head is as it was.
	void SetHead(const Head &head);

	const Head &HeardByHead() const;

	// How much of a positioned sound rings in the room, from 0 to 1, as it starts: 0 for one heard
	// by radio, say, or within a helmet. A flat sound rings in none.
	void SetRoomShare(SourceHandle source, float share);

	// What a positioned sound is fixed to, as a motor is bolted to a frame, and how much of it goes
	// into that, from 0, as it starts, to 1. While the listener is in that structure (SetStructure) it
	// is heard by it too, beside what comes through the air: dull, as loud on both sides and wherever
	// in it either is, through no wall and by no echo.
	void SetFixed(SourceHandle source, entt::entity structure, float share);

	// The structure about the listener, once a frame after SetRooms; none, as the system starts. One
	// that comes in another's place is heard once that has faded out, 50 ms.
	void SetStructure(const std::optional<HeardStructure> &structure);

	// The helmet the listener wears from the next Update, by the name of its definition, or empty for
	// none, as the system starts: what is outside it, every positioned sound and all that comes of
	// them, is heard through its shell. A flat sound is not, so a radio or a menu is as it was. Worn
	// until it is taken off, whatever scene loads. Throws std::invalid_argument for a name there is no
	// helmet of, and changes nothing.
	void SetHelmet(std::string_view name);

	// Empty for none.
	std::string_view Helmet() const;

	// Puts a helmet in the place of the one of that name, or beside the rest, heard at once if it is
	// worn: for a tool that tunes it as it is heard. Throws std::invalid_argument, changing nothing,
	// for one HelmetSoundsOf would refuse.
	void DefineHelmet(std::string_view name, const HelmetSound &helmet);

	// Whether a sound is the wearer's own, their voice or their breath, flat or not: while a helmet is
	// worn it is heard within it, through no shell and in no room or echo, whatever air there is, and
	// the space in there answers it. With none worn it is heard as any other.
	void SetInHelmet(SourceHandle source, bool within);

	// How much a sound matters to play, in decibels over how loud it is, held to kMostMatters either
	// way: 0, as it starts. Where more sounds than the ranks in force have places for
	// (SetLevelRanks), the loudest and those that matter most have them. One it is raised
	// for has its place in the next Update, whatever it had before.
	void SetMatters(SourceHandle source, float decibels);

	// The set of ranks that is a level's own, by name: in force whenever nothing is asked for over it.
	// Said once as the level loads, with kNoRanks for one that names none, and lets go of what was
	// asked for in the level before. A name no set has is logged and is none.
	void SetLevelRanks(std::string_view set);

	// Puts another set in force over the level's, or none (kNoRanks), in place of any asked for before:
	// for a part of the play, until LetGoOfRanks or the next level. Throws std::invalid_argument for a
	// name no set has, and changes nothing.
	//
	// One set gives way to another from the next Play or Update, over the new one's easeSeconds, or the
	// old one's where there is no new one. A sound keeps its place where the new set has one for it.
	// One on a bus only the new set names comes to it as from the first rank; one on a bus only the old
	// one names is ranked no more, and is heard in full again, from where it would have been.
	void AskForRanks(std::string_view set);

	// Gives way to the level's set again. Nothing where none was asked for.
	void LetGoOfRanks();

	// The name of the set in force, kNoRanks for none.
	std::string_view RanksInForce() const;

	// The sounds the ranks hold for, by rank, what matters most first, and those with no place last: as
	// the last Update had them. None without ranks.
	std::vector<RankedSound> Ranked() const;

	// The placed sounds that are heard, the loudest first: as the last Update had them.
	std::vector<HeardSound> Heard() const;

	// What a wall of a surface lets by from now on, in place of what AudioOptions::surfaces said: for a
	// tool that tunes it as it is heard. The numbers are one its definition could have.
	void SetSurface(std::string_view name, const SurfaceSound &surface);

	// What says whether something stands before a sound; none, as the system starts, and nothing does.
	// Each Update asks it kObstructionsAnUpdate times at most, about the sounds playing that have an
	// occlusion or come from another room: every one in turn, the nearest first. Of one from another
	// room it is asked by turns what the wall between is of, and what stands before the door. Called on
	// the main thread, from Update alone.
	void SetObstruction(Obstructed obstructed);

	bool IsPlaying(SourceHandle source) const;

	// How much of the sound has been mixed, in seconds of output, a looping one's laps counted on, or
	// would have been but that it could not be heard (Update): its play position. It stands while
	// nothing mixes, so what follows it keeps with what is heard through a late start or a stall. 0 for
	// a handle that names nothing.
	double PlayPosition(SourceHandle source) const;

	// The same as it was, or will be if the sound goes on or begins as it is to, at a time: where in
	// the music a note was struck (Input::MidiMessage::at), to a part of a sample and not to a block.
	// Less than 0 for a time before the sound began. It is what was being mixed then: what was heard
	// then was mixed earlier, by as long as the device holds it, which is the same from one note to the
	// next. With no device the mixer began with the clock: a time is the seconds of output mixed since
	// its epoch.
	double PlayPositionAt(SourceHandle source, std::chrono::steady_clock::time_point time) const;

	// What the sound says. A line needs none: one that plays once on the voice bus is one.
	void SetWords(SourceHandle source, Words words);

	// The sounds with words playing now, in the order of their slots: those given a caption, and the
	// lines on the voice bus. Not one too far from the listener, or too quiet of itself, to be heard;
	// one whose bus the player has turned down is there, as it is for whoever cannot hear it.
	std::vector<WordedSound> Worded() const;

	// Whether a sound, at its own volume and its distance from the listener, is loud enough to be
	// heard.
	bool CanBeHeard(SourceHandle source) const;

	// The volume a sound's fade is at, from 0 to 1, rising as it fades in and falling as it fades out:
	// 1 with none, 0 for a handle that names nothing. Throws std::logic_error with a device, whose
	// mix thread writes the fade as this would read it; with none, it is the volume at the last Mix.
	float FadeVolume(SourceHandle source) const;

	// Sounds playing now, music included.
	std::size_t Playing() const;

	// Where the player hears from: the camera, as a rotation from the listener's frame (looking
	// down -Z with +Y up, as a camera does) to the system frame. Heard from the next Update, or Play,
	// which places the sources relative to it. Its velocity in the frame, in metres a second, is for
	// Doppler (SetVelocity); none, and no sound is shifted.
	void SetListener(
	    const glm::dvec3 &position, const glm::dquat &orientation,
	    const std::optional<glm::dvec3> &velocity = std::nullopt);

	// The inputs there are to listen to, by name, the default card's first: by Output::Jack, and none
	// without.
	std::vector<std::string> LivePorts() const;

	// Listens to these from now on, in place of any before: an instrument, a microphone, or several.
	// Each block of theirs is given to the listener, who is kept until CloseLive, and what it makes of
	// them is heard in the block they came in, as loud as SetLiveVolume says. A port not there is
	// waited for, with a warning, and taken up again whenever its card comes back. With Output::None
	// they come by FeedLive, whatever they are called, and with any other output but Jack not at all,
	// with a warning.
	void OpenLive(
	    std::span<const LiveChannel> channels, std::shared_ptr<LiveListener> pListener = nullptr);

	// Neither Hear nor Treat is called once this returns.
	void CloseLive();

	// Those that are open by JACK, in their order; what is fed has no port.
	std::vector<LiveInputState> Live() const;

	// How loud what comes in is heard, under Master's volume and by no duck rule: 0 as the system
	// starts, not at all, since a microphone heard by speakers howls. Eased as a bus's is, and kept
	// from one opening to the next. Clamped to [0, 4].
	void SetLiveVolume(float volume);

	float LiveVolume() const;

	// With Output::None, what is to come in by what is open, after what was fed before: a test's, or a
	// performance's that was recorded. Interleaved by channel, taken as Mix mixes, a frame for each of
	// output and silence once it is out. Throws std::logic_error with a device, as Mix does.
	void FeedLive(std::span<const float> interleaved);

	// How long what is mixed takes to the card's socket, as JACK reports it, and 0 for not known, by
	// any other output. Where in a sound the player heard they were at a time is PlayPositionAt(sound,
	// time - OutputDelay()).
	std::chrono::steady_clock::duration OutputDelay() const;

	// Once a frame, after the presentation phase has moved the sources and the listener: places the
	// positioned sources relative to the listener, asks what stands before them (SetObstruction), lets
	// go of the ones that ended or faded out, and starts a playlist's next piece when the one playing
	// nears its end. A sound that cannot be heard, whether for its volume, its bus's, its distance or
	// how little is left in its file, rests: it is left out of the mix and costs it nothing, ends when
	// it would have, and is back where it would have been in the first Update in which it can be heard.
	// Music and what is fed (PlayStream) are always mixed. With ranks, a sound on their buses has its
	// place from here, and one that starts is not mixed before the Update after its Play.
	void Update();

	// With no device, mixes the next frames of output into the buffer, interleaved stereo float, and
	// returns how many frames it wrote. Throws std::logic_error with a device, which mixes on its own.
	std::size_t Mix(std::span<float> interleaved);

	const AudioCounters &Counters() const;

	std::size_t Problems() const;

  private:
	// A sound made and not yet started, placed and at its volume, then started: the handle as given.
	SourceHandle StartPlaced(
	    SourceHandle handle, Bus bus, const glm::dvec3 &position, const Falloff &falloff, float volume,
	    float fadeSeconds, const std::optional<Due> &due = {});

	std::unique_ptr<Detail::AudioState> m_pState;
};
} // namespace Jettison::Audio
