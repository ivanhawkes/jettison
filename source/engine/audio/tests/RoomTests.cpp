#include <jettison/animation/RigLoader.h>
#include <jettison/audio/AudioSystem.h>
#include <jettison/audio/DrivenSounds.h>
#include <jettison/audio/EventSounds.h>
#include <jettison/audio/Rooms.h>
#include <jettison/audio/SoundSources.h>
#include <jettison/audio/Structures.h>
#include <jettison/audio/SurfaceSounds.h>
#include <jettison/jobs/IoWorker.h>
#include <jettison/resource/ResourceManager.h>
#include <jettison/scene/Components.h>
#include <jettison/scene/Scene.h>
#include <jettison/scene/SceneSystems.h>
#include <jettison/sim/DefinitionRegistry.h>
#include <jettison/test/Checks.h>
#include <jettison/test/LogCapture.h>
#include <jettison/test/Scratch.h>
#include <jettison/vfs/FileSystem.h>

#include <doctest/doctest.h>

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <numbers>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

using namespace Jettison;
using Audio::AudioSystem;
using Audio::Bus;
using Audio::HeardRoom;
using Audio::RoomSound;

namespace
{
constexpr double kRate = Audio::kMixRate;

// A frame's sound at 60 a second.
constexpr std::size_t kFrame = 800;

constexpr Audio::Falloff kNear{.minDistance = 1.0f, .maxDistance = 1000.0f};

constexpr RoomSound kCabin{.seconds = 0.25f, .bright = 0.35f, .amount = 1.0f, .across = 1.9f};
constexpr RoomSound kTunnel{.seconds = 2.2f, .bright = 0.45f, .amount = 1.0f, .across = 5.3f};
constexpr RoomSound kHangar{.seconds = 4.0f, .bright = 0.4f, .amount = 1.0f, .across = 20.0f};

// A mono sound worked out as it plays, by its frame.
class Feed : public Audio::StreamFeed
{
  public:
	explicit Feed(std::function<float(std::uint64_t)> sample) : m_sample{std::move(sample)}
	{
	}


	std::uint32_t Channels() const override
	{
		return 1;
	}


	std::uint32_t SampleRate() const override
	{
		return Audio::kMixRate;
	}


	void Read(std::span<float> interleaved) override
	{
		for (float &sample : interleaved)
			sample = m_sample(m_frame++);
	}

  private:
	std::function<float(std::uint64_t)> m_sample;
	std::uint64_t m_frame{0};
};


std::shared_ptr<Feed> Click()
{
	return std::make_shared<Feed>([](std::uint64_t frame) { return frame == 0 ? 1.0f : 0.0f; });
}


std::shared_ptr<Feed> Tone(double hertz)
{
	return std::make_shared<Feed>(
	    [hertz](std::uint64_t frame)
	    {
		    return static_cast<float>(
		        0.2 * std::sin(2.0 * std::numbers::pi * hertz * static_cast<double>(frame) / kRate));
	    });
}


// No files are played here.
struct System
{
	explicit System(
	    std::vector<Audio::DuckRule> rules = {},
	    std::map<std::string, Audio::SurfaceSound, std::less<>> surfaces = {})
	    : audio{
	          files,
	          {.output = Audio::Output::None,
	           .duckRules = std::move(rules),
	           .surfaces = std::move(surfaces)}}
	{
		audio.SetListener(glm::dvec3{0.0}, glm::dquat{1.0, 0.0, 0.0, 0.0});
	}


	// What is mixed over that many frames of 60 a second, each after what is done before it.
	std::vector<float> Hear(int frames, const std::function<void(int)> &before = {})
	{
		std::vector<float> heard(Audio::kMixChannels * kFrame * static_cast<std::size_t>(frames));
		for (int frame = 0; frame < frames; ++frame)
		{
			if (before)
				before(frame);
			audio.Update();
			REQUIRE(
			    audio.Mix(
			        std::span{heard}.subspan(
			            Audio::kMixChannels * kFrame * static_cast<std::size_t>(frame),
			            Audio::kMixChannels * kFrame)) == kFrame);
		}
		return heard;
	}

	Vfs::FileSystem files;
	AudioSystem audio;
};


// What a click rings in a room, its own sound taken away.
std::vector<float> RingOf(const RoomSound &sound, int frames)
{
	const auto play = [&](bool room)
	{
		System system;
		if (room)
			system.audio.SetRooms(std::array{HeardRoom{"room", sound, 1.0f}});
		system.audio.PlayStream(Click(), Bus::Effects, glm::dvec3{0.0}, kNear);
		return system.Hear(frames);
	};
	std::vector<float> heard = play(true);
	const std::vector<float> dry = play(false);
	for (std::size_t at = 0; at < heard.size(); ++at)
		heard[at] -= dry[at];
	return heard;
}


double Energy(std::span<const float> samples)
{
	double energy = 0.0;
	for (const float sample : samples)
		energy += double{sample} * double{sample};
	return energy;
}


float Loudest(std::span<const float> samples)
{
	float loudest = 0.0f;
	for (const float sample : samples)
		loudest = std::max(loudest, std::abs(sample));
	return loudest;
}


// The greatest second difference of either channel: a step is one as high as itself, and a low tone's
// is next to none.
float Roughest(std::span<const float> samples)
{
	float roughest = 0.0f;
	for (std::size_t at = 4; at < samples.size(); ++at)
		roughest = std::max(roughest, std::abs(samples[at] - 2.0f * samples[at - 2] + samples[at - 4]));
	return roughest;
}


// How long the left channel takes to fall by 60 dB about a pitch, from how it falls from 5 to 25 dB
// down: through a band-pass a third of an octave or so wide, then what energy is left from each moment
// on.
double DecayAt(const std::vector<float> &samples, double hertz)
{
	const double turn = 2.0 * std::numbers::pi * hertz / kRate;
	const double width = std::sin(turn) / (2.0 * 4.0);
	std::vector<double> left(samples.size() / 2);
	std::array<double, 4> past{};
	for (std::size_t at = 0; at < left.size(); ++at)
	{
		const double in = double{samples[2 * at]};
		const double out =
		    (width * (in - past[1]) + 2.0 * std::cos(turn) * past[2] - (1.0 - width) * past[3]) /
		    (1.0 + width);
		past = {in, past[0], out, past[2]};
		left[at] = out * out;
	}
	for (std::size_t at = left.size() - 1; at-- > 0;)
		left[at] += left[at + 1];
	const auto fallenTo = [&](double decibels)
	{
		const double level = left.front() * std::pow(10.0, decibels / 10.0);
		return static_cast<double>(
		    std::ranges::find_if(left, [&](double v) { return v < level; }) - left.begin());
	};
	return 3.0 * (fallenTo(-25.0) - fallenTo(-5.0)) / kRate;
}


std::size_t FirstHeard(const std::vector<float> &samples)
{
	return static_cast<std::size_t>(
	           std::ranges::find_if(samples, [](float s) { return std::abs(s) > 1e-6f; }) -
	           samples.begin()) /
	       2;
}


// The rooms that some files define.
Audio::Rooms RoomsIn(
    const Vfs::FileSystem &files, const Resource::ResourceManager *pResources = nullptr)
{
	Audio::RegisterRooms();
	Audio::RegisterSurfaceSounds();
	Audio::RegisterStructures();
	Sim::DefinitionRegistry definitions{files};
	definitions.Load<Audio::RoomDefinition>(
	    Audio::kRoomDirectory, Serialise::FormatVersion{Audio::kRoomVersion});
	definitions.Load<Audio::SurfaceSound>(
	    Audio::kSurfaceSoundDirectory, Serialise::FormatVersion{Audio::kSurfaceSoundVersion});
	definitions.Load<Audio::StructureSound>(
	    Audio::kStructureDirectory, Serialise::FormatVersion{Audio::kStructureVersion});
	return Audio::Rooms{definitions, pResources};
}


// The rooms of definitions written for a test.
Audio::Rooms RoomsOf(
    const std::vector<std::pair<std::string, std::string>> &files,
    const Resource::ResourceManager *pResources = nullptr,
    const std::vector<std::pair<std::string, std::string>> &surfaces = {})
{
	const Test::Scratch scratch{"room-tests"};
	Vfs::FileSystem mounted;
	mounted.AddMount({"scratch", scratch.Directory(), false});
	for (const auto &[name, text] : files)
		scratch.Put("defs/rooms/" + name + ".yaml", "version: 1\n" + text);
	for (const auto &[name, text] : surfaces)
		scratch.Put("defs/surfaces/" + name + ".yaml", "version: 1\n" + text);
	return RoomsIn(mounted, pResources);
}


entt::entity Box(
    entt::registry &scene, const std::string &sound, const glm::dvec3 &middle, const glm::dvec3 &half,
    float edge = 1.0f, const glm::dmat4 &ship = glm::dmat4{1.0})
{
	const entt::entity entity = scene.create();
	scene.emplace<Scene::RoomComponent>(entity, sound, edge);
	scene.emplace<Scene::WorldTransformComponent>(entity).matrix =
	    glm::scale(glm::translate(ship, middle), half);
	return entity;
}


float ShareOf(std::span<const HeardRoom> rooms, std::string_view name)
{
	const auto found = std::ranges::find(rooms, name, &HeardRoom::name);
	return found != rooms.end() ? found->share : 0.0f;
}


float ThroughOf(std::span<const HeardRoom> rooms, std::string_view name)
{
	const auto found = std::ranges::find(rooms, name, &HeardRoom::name);
	return found != rooms.end() ? found->through : 0.0f;
}


// The box of a door, 0.2 m through, in the ship.
entt::entity Door(
    entt::registry &scene, const glm::dvec3 &middle, const glm::dvec3 &half,
    const glm::dmat4 &ship = glm::dmat4{1.0})
{
	const entt::entity entity = scene.create();
	scene.emplace<Scene::DoorComponent>(entity);
	scene.emplace<Scene::WorldTransformComponent>(entity).matrix =
	    glm::scale(glm::translate(ship, middle), half);
	return entity;
}


void Open(entt::registry &scene, entt::entity entity, float open, const std::string &door = {})
{
	scene.get_or_emplace<Scene::DoorsComponent>(entity).open[door] = open;
}


// A system that hears a scene's rooms from a place, as the shell has it.
struct Listener
{
	Listener(
	    Audio::Rooms &heardRooms, const entt::registry &heardScene,
	    std::vector<Audio::DuckRule> rules = {},
	    std::map<std::string, Audio::SurfaceSound, std::less<>> surfaces = {})
	    : system{std::move(rules), std::move(surfaces)}, rooms{heardRooms}, scene{heardScene}
	{
		system.audio.SetRoomWays([this](const glm::dvec3 &sound, std::uint64_t before)
		                         { return rooms.WayFrom(sound, before); });
	}


	void HearByDoors()
	{
		system.audio.SetSoundWays([this](const glm::dvec3 &sound) { return rooms.WayOf(sound); });
	}


	void Stand(const glm::dvec3 &place)
	{
		system.audio.SetListener(place, glm::dquat{1.0, 0.0, 0.0, 0.0});
		system.audio.SetRooms(rooms.At(scene, place));
	}


	std::vector<float> Hear(int frames, const glm::dvec3 &place)
	{
		return system.Hear(frames, [&](int) { Stand(place); });
	}

	System system;
	Audio::Rooms &rooms;
	const entt::registry &scene;
};


// The ring of a click in the scene's rooms, its own sound taken away.
std::vector<float> RingFrom(
    Audio::Rooms &rooms, const entt::registry &scene, const glm::dvec3 &sound,
    const glm::dvec3 &listener)
{
	Listener heard{rooms, scene};
	heard.Stand(listener);
	heard.system.audio.PlayStream(Click(), Bus::Effects, sound, kNear);
	std::vector<float> ring = heard.Hear(180, listener);
	System dry;
	dry.audio.SetListener(listener, glm::dquat{1.0, 0.0, 0.0, 0.0});
	dry.audio.PlayStream(Click(), Bus::Effects, sound, kNear);
	const std::vector<float> without = dry.Hear(180);
	for (std::size_t at = 0; at < ring.size(); ++at)
		ring[at] -= without[at];
	return ring;
}


double Decibels(double energy)
{
	return 10.0 * std::log10(energy);
}


// What an opening of an area lets out, or in, so far from it.
double LawDecibels(double area, double metres)
{
	return Decibels(area / (area + 8.0 * std::numbers::pi * metres * metres));
}


// How strongly a frequency sounds, as the amplitude of a sine.
double Level(std::span<const float> samples, double hertz)
{
	double real = 0.0;
	double imaginary = 0.0;
	for (std::size_t at = 0; at < samples.size(); at += 2)
	{
		const double phase = std::numbers::pi * hertz * static_cast<double>(at) / kRate;
		real += double{samples[at]} * std::cos(phase);
		imaginary += double{samples[at]} * std::sin(phase);
	}
	return 4.0 * std::hypot(real, imaginary) / static_cast<double>(samples.size());
}


const std::vector<std::pair<std::string, std::string>> kHall{
    {"hall", "seconds: 1.5\n"}, {"cabin", "seconds: 0.3\n"}, {"shop", "seconds: 0.8\n"}};
} // namespace


TEST_CASE("Rooms: a click rings as long as the room says, its highs less, and first when its walls are")
{
	for (const RoomSound &room : {kCabin, kTunnel, kHangar})
	{
		CAPTURE(room.seconds);
		const std::vector<float> ring = RingOf(room, static_cast<int>(room.seconds * 90.0f) + 30);
		CHECK(DecayAt(ring, 500.0) == doctest::Approx(double{room.seconds}).epsilon(0.12));
		CHECK(
		    DecayAt(ring, 5000.0) == doctest::Approx(double{room.seconds * room.bright}).epsilon(0.15));

		// The shortest way there and back is a little under one crossing, but for the smallest rooms.
		const double first = static_cast<double>(FirstHeard(ring)) / kRate;
		CHECK(first > std::max(0.6 * double{room.across} / 343.0, 0.003));
		CHECK(first < std::max(0.8 * double{room.across} / 343.0, 0.005));

		// As loud on one speaker, the two summed, as on two.
		double summed = 0.0;
		for (std::size_t at = 0; at < ring.size(); at += 2)
			summed += std::pow(double{ring[at]} + double{ring[at + 1]}, 2.0);
		CHECK(summed / Energy(ring) == doctest::Approx(1.0).epsilon(0.25));

		// And over, not dying away for good in numbers too small to hear.
		System system;
		system.audio.SetRooms(std::array{HeardRoom{"room", room, 1.0f}});
		system.audio.PlayStream(Click(), Bus::Effects, glm::dvec3{0.0}, kNear);
		system.Hear(static_cast<int>(room.seconds * 180.0f));
		CHECK(Loudest(system.Hear(1)) == 0.0f);
	}
}


TEST_CASE(
    "Rooms: a far sound is mostly ring, a radio's and a flat one's none, and a muted bus is silent")
{
	const auto heard = [](const std::function<Audio::SourceHandle(AudioSystem &)> &play, bool room)
	{
		System system;
		if (room)
			system.audio.SetRooms(std::array{HeardRoom{"tunnel", kTunnel, 1.0f}});
		(void)play(system.audio);
		return system.Hear(60);
	};
	const auto at = [](double distance, Bus bus = Bus::Effects)
	{
		return [=](AudioSystem &audio)
		{ return audio.PlayStream(Click(), bus, {0.0, 0.0, -distance}, kNear); };
	};
	const auto ringShare = [&](double distance)
	{
		const double dry = Energy(heard(at(distance), false));
		return Energy(heard(at(distance), true)) / dry;
	};

	// The ring falls by the root of what the sound does: ten times as far, ten times as much of it.
	CHECK((ringShare(10.0) - 1.0) / (ringShare(1.0) - 1.0) == doctest::Approx(10.0).epsilon(0.1));
	for (const Bus bus : {Bus::Master, Bus::Voice, Bus::Effects})
		CHECK(Energy(heard(at(1.0, bus), true)) > 1.2 * Energy(heard(at(1.0, bus), false)));

	const auto radio = [&](AudioSystem &audio)
	{
		const Audio::SourceHandle source = at(1.0)(audio);
		audio.SetRoomShare(source, 0.0f);
		return source;
	};
	CHECK(heard(radio, true) == heard(at(1.0), false));

	// Muted, muffled and lowered as its bus is.
	const auto muted = [&](AudioSystem &audio)
	{
		audio.SetBusVolume(Bus::Effects, 0.0f);
		return at(1.0)(audio);
	};
	CHECK(Loudest(heard(muted, true)) == 0.0f);
	const auto level = [&](const std::vector<Audio::DuckRule> &rules, float muffle, bool room)
	{
		System system{rules};
		system.audio.SetBusMuffle(Bus::Effects, muffle);
		if (room)
			system.audio.SetRooms(std::array{HeardRoom{"tunnel", kTunnel, 1.0f}});
		system.audio.PlayStream(Tone(300.0), Bus::Effects, glm::dvec3{0.0}, kNear);
		system.audio.PlayStream(Tone(300.0), Bus::Voice, {0.0, 0.0, -90.0}, kNear);
		system.Hear(180);
		return Energy(system.Hear(30));
	};
	const std::vector<Audio::DuckRule> rules{
	    {.lower = {Bus::Effects}, .decibels = 20.0f, .thresholdDecibels = -80.0f}};
	const double open = level({}, 0.0f, true) / level({}, 0.0f, false);
	CHECK(level(rules, 0.0f, true) / level(rules, 0.0f, false) < 2.0 * open);
	CHECK(level({}, 1.0f, true) < 0.4 * level({}, 0.0f, true));

	System system;
	system.audio.SetRooms(std::array{HeardRoom{"tunnel", kTunnel, 1.0f}});
	CHECK(system.audio.Counters().ringing == 0);
}


TEST_CASE("Rooms: the rings are as loud as the rooms' volume says, and at none cost nothing")
{
	const auto heard = [](float volume, bool room)
	{
		System system;
		system.audio.SetRoomsVolume(volume);
		if (room)
			system.audio.SetRooms(std::array{HeardRoom{"tunnel", kTunnel, 1.0f}});
		system.audio.PlayStream(Click(), Bus::Effects, glm::dvec3{0.0}, kNear);
		return system.Hear(60);
	};
	const double dry = Energy(heard(1.0f, false));
	const double full = Energy(heard(1.0f, true)) - dry;
	CHECK(full > 0.1 * dry);
	CHECK(Energy(heard(0.5f, true)) - dry == doctest::Approx(0.25 * full).epsilon(0.05));
	CHECK(heard(0.0f, true) == heard(1.0f, false));

	System system;
	CHECK(system.audio.RoomsVolume() == 1.0f);
	system.audio.SetRoomsVolume(9.0f);
	CHECK(system.audio.RoomsVolume() == 4.0f);
}


TEST_CASE("Rooms: only the sounds that can be heard ring, and with no room none do")
{
	System system;
	std::vector<Audio::SourceHandle> sources;
	for (int index = 0; index < 1000; ++index)
		sources.push_back(system.audio.PlayStream(
		    Tone(300.0), Bus::Effects, {0.0, 0.0, index < 40 ? -2.0 : -900.0}, kNear));
	system.Hear(1);
	CHECK(system.audio.Counters().ringing == 0);
	const auto inside = [&](int)
	{ system.audio.SetRooms(std::array{HeardRoom{"hangar", kHangar, 1.0f}}); };
	system.Hear(5, inside);
	CHECK(system.audio.Counters().ringing == 40);

	// One that is stopped, and one that comes to be too far, are let go.
	system.audio.Stop(sources[0]);
	system.audio.SetPosition(sources[1], {0.0, 0.0, -900.0});
	system.Hear(20, inside);
	CHECK(system.audio.Counters().ringing == 38);
	system.Hear(20, [&](int) { system.audio.SetRooms({}); });
	CHECK(system.audio.Counters().ringing == 0);
}


TEST_CASE("Rooms: a mix that has left its rooms is, to the bit, one that was never in any")
{
	const auto after = [](bool room, const std::vector<Audio::DuckRule> &rules)
	{
		System system{rules};
		system.audio.PlayStream(Tone(300.0), Bus::Effects, {1.0, 0.0, -2.0}, kNear);
		system.audio.PlayStream(Tone(200.0), Bus::Voice, {-1.0, 0.0, -2.0}, kNear);
		system.Hear(
		    60, [&](int)
		    { system.audio.SetRooms(std::array{HeardRoom{"cabin", kCabin, room ? 1.0f : 0.0f}}); });
		system.Hear(30, [&](int) { system.audio.SetRooms({}); });
		return system.Hear(30);
	};
	CHECK(after(true, {}) == after(false, {}));
	const std::vector<Audio::DuckRule> rules{{.lower = {Bus::Effects}}};
	CHECK(after(true, rules) == after(false, rules));
}


TEST_CASE("Rooms: a cut leaves no ring behind it, though both reverbs were ringing")
{
	System system;
	const std::array before{HeardRoom{"hangar", kHangar, 0.5f}, HeardRoom{"tunnel", kTunnel, 0.5f}};
	const std::array now{HeardRoom{"cabin", kCabin, 1.0f}};
	const Audio::SourceHandle tone =
	    system.audio.PlayStream(Tone(300.0), Bus::Effects, glm::dvec3{0.0}, kNear);
	system.Hear(120, [&](int) { system.audio.SetRooms(before); });
	system.audio.Stop(tone);
	CHECK(Loudest(system.Hear(1, [&](int) { system.audio.SetRooms(before); })) > 0.05f);

	// Three frames are the 50 ms it takes, and the next has nothing left.
	system.Hear(4, [&](int) { system.audio.SetRooms(now); });
	CHECK(Loudest(system.Hear(1, [&](int) { system.audio.SetRooms(now); })) == 0.0f);

	// The room cut to has its reverb by then.
	system.audio.PlayStream(Click(), Bus::Effects, glm::dvec3{0.0}, kNear);
	const std::vector<float> heard = system.Hear(6, [&](int) { system.audio.SetRooms(now); });
	CHECK(Energy(std::span{heard}.subspan(200)) > 0.1);
}


TEST_CASE("Rooms: two boxes of a size share a doorway evenly, whichever is first, in a turning ship")
{
	Audio::Rooms rooms =
	    RoomsOf({{"bow", "seconds: 2\n"}, {"stern", "seconds: 1\n"}, {"hold", "seconds: 1\n"}});
	for (const bool bowFirst : {true, false})
		for (int turn = 0; turn < 40; ++turn)
		{
			CAPTURE(bowFirst);
			CAPTURE(turn);
			const glm::dmat4 ship = glm::rotate(
			    glm::translate(glm::dmat4{1.0}, glm::dvec3{4.0e7, 0.0, 1.0e7}), 0.37 * turn,
			    glm::normalize(glm::dvec3{1.0, 2.0, 3.0}));
			entt::registry scene;
			const auto bow = [&] { Box(scene, "bow", {-5.0, 0.0, 0.0}, {5.0, 1.5, 2.0}, 1.0f, ship); };
			if (bowFirst)
				bow();
			Box(scene, "stern", {5.0, 0.0, 0.0}, {5.0, 1.5, 2.0}, 1.0f, ship);
			if (!bowFirst)
				bow();
			float last = 1.0f;
			for (double x = -2.0; x <= 2.0; x += 0.02)
			{
				CAPTURE(x);
				const auto at = [&](double along)
				{ return rooms.At(scene, glm::dvec3{ship * glm::dvec4{along, 0.0, 0.0, 1.0}}); };
				const float share = ShareOf(at(x), "bow");
				CHECK(share + ShareOf(at(x), "stern") == doctest::Approx(1.0f));
				CHECK(share == doctest::Approx(ShareOf(at(-x), "stern")).epsilon(0.001));
				CHECK(share <= last + 1e-5f);
				CHECK(last - share < 0.025f);
				last = share;
			}
			CHECK(last == 0.0f);
			CHECK(ShareOf(rooms.At(scene, glm::dvec3{ship[3]}), "bow") == doctest::Approx(0.5f));
		}

	// Heard, the way through has neither a dip nor a click.
	entt::registry scene;
	Box(scene, "bow", {-5.0, 0.0, 0.0}, {5.0, 1.5, 2.0});
	Box(scene, "stern", {5.0, 0.0, 0.0}, {5.0, 1.5, 2.0});
	System system;
	const auto walk = [&](double x)
	{
		const std::span<const HeardRoom> heard = rooms.At(scene, {x, 0.0, 0.0});
		system.audio.SetRooms(heard);
	};
	system.audio.PlayStream(Tone(200.0), Bus::Effects, glm::dvec3{0.0}, kNear);
	system.Hear(180, [&](int) { walk(-3.0); });
	const float steady = Roughest(system.Hear(30, [&](int) { walk(-3.0); }));
	const std::vector<float> through = system.Hear(180, [&](int frame) { walk(-2.0 + frame / 45.0); });

	// A held note's ring swells and sinks by some decibels as the ring's matrix turns.
	CHECK(Roughest(through) < 2.5f * steady);
}


TEST_CASE("Rooms: the smallest box has a place first, and boxes of one sound are one room")
{
	Audio::Rooms rooms =
	    RoomsOf({{"cabin", "seconds: 1\n"}, {"hangar", "seconds: 1\n"}, {"tunnel", "seconds: 1\n"}});
	entt::registry scene;
	Box(scene, "hangar", {0.0, 0.0, 0.0}, {30.0, 10.0, 20.0}, 4.0f);
	Box(scene, "cabin", {0.0, 0.0, 0.0}, {2.0, 1.0, 1.0});
	const auto at = [&](double x) { return rooms.At(scene, {x, 0.0, 0.0}); };
	CHECK(ShareOf(at(1.9), "cabin") == 1.0f);
	CHECK(ShareOf(at(1.9), "hangar") == 0.0f);
	CHECK(ShareOf(at(2.25), "cabin") == doctest::Approx(0.75f));
	CHECK(ShareOf(at(2.25), "hangar") == doctest::Approx(0.25f));
	CHECK(at(2.25).front().name == "cabin");
	CHECK(ShareOf(at(3.1), "hangar") == 1.0f);

	// Out through its mouth, and into space, which is no room.
	CHECK(ShareOf(at(33.0), "hangar") == doctest::Approx(0.25f));
	CHECK(at(34.1).empty());

	// A tunnel with a bend in it, of two boxes that cross.
	Box(scene, "tunnel", {0.0, 0.0, 100.0}, {2.0, 2.0, 10.0});
	Box(scene, "tunnel", {3.0, 0.0, 112.0}, {8.0, 2.0, 3.0});
	for (double z = 91.0; z < 114.0; z += 0.5)
	{
		CAPTURE(z);
		const std::span<const HeardRoom> heard = rooms.At(scene, {0.0, 0.0, z});
		REQUIRE(heard.size() == 1);
		CHECK(heard.front().share == doctest::Approx(1.0f));
	}
}


TEST_CASE("Rooms: a room no room can be is refused, naming its file, and a box of none is no room")
{
	const auto refusal = [](const std::string &text)
	{ return Test::Refusal([&] { RoomsOf({{"bad", text}}); }); };
	for (const char *text :
	     {"seconds: 0\n", "seconds: 1000\n", "seconds: .nan\n", "bright: 0\n", "bright: 1.5\n",
	      "low: 0\n", "low: 5\n", "amount: -1\n", "amount: .inf\n", "across: 0\n", "across: .nan\n"})
	{
		CAPTURE(text);
		CHECK(refusal(text).starts_with("defs/rooms/bad: "));
	}
	CHECK(refusal("seconds: 1000\n") == "defs/rooms/bad: rings for 1000 seconds, not 0.05 to 30");
	CHECK(
	    refusal("walls: stoen\n") ==
	    "defs/rooms/bad: is lined with 'stoen', which defs/surfaces has not");

	// The longest and the shortest, the dullest and the brightest, are still a ring that ends.
	for (const RoomSound &room :
	     {RoomSound{.seconds = 30.0f, .bright = 1.0f, .amount = 4.0f, .across = 200.0f},
	      RoomSound{.seconds = 0.05f, .bright = 0.05f, .amount = 4.0f, .across = 0.5f},
	      RoomSound{.seconds = 30.0f, .bright = 0.05f, .low = 4.0f, .amount = 4.0f, .across = 0.5f}})
	{
		const std::vector<float> ring = RingOf(room, 120);
		CHECK(std::isfinite(Energy(ring)));
		CHECK(Loudest(ring) > 0.0f);
		CHECK(Loudest(ring) <= 4.0f);
	}

	// A sound that is no number for a moment is not one for good in the ring.
	System system;
	system.audio.SetRooms(std::array{HeardRoom{"cabin", kCabin, 1.0f}});
	system.audio.PlayStream(
	    std::make_shared<Feed>([](std::uint64_t frame)
	                           { return frame == 0   ? std::nanf("")
		                                : frame == 1 ? 1e38f
		                                             : 0.0f; }),
	    Bus::Effects, glm::dvec3{0.0}, kNear);
	system.Hear(60);
	system.audio.PlayStream(Click(), Bus::Effects, glm::dvec3{0.0}, kNear);
	const std::vector<float> after = system.Hear(10);
	CHECK(std::isfinite(Energy(after)));

	Audio::Rooms rooms = RoomsOf({{"cabin", "seconds: 1\n"}});
	entt::registry scene;
	Box(scene, "cabin", {0.0, 0.0, 0.0}, {0.0, 1.0, 1.0});
	Box(scene, "cabin", {0.0, 0.0, 0.0}, {std::nan(""), 1.0, 1.0});
	Box(scene, "lounge", {0.0, 0.0, 0.0}, {1.0, 1.0, 1.0});
	Test::LogCapture log;
	CHECK(rooms.At(scene, glm::dvec3{0.0}).empty());
	CHECK(rooms.At(scene, glm::dvec3{0.0}).empty());
	CHECK(log.Messages().size() == 1);
	CHECK(log.Contains("lounge"));
	Box(scene, "cabin", {0.0, 0.0, 0.0}, {1.0, 1.0, 1.0});
	CHECK(rooms.At(scene, glm::dvec3{std::nan("")}).empty());
	CHECK(rooms.At(scene, glm::dvec3{0.0}).size() == 1);
}


TEST_CASE("Rooms: what a definition leaves out is worked out from the boxes and what they are of")
{
	const std::vector<std::pair<std::string, std::string>> surfaces{
	    {"stone", "absorbs: {low: 0.02, middle: 0.04, high: 0.08}\n"},
	    {"moss", "absorbs: {low: 0.2, middle: 0.3, high: 0.5}\n"},
	    {"plain", "wallDecibels: 20\n"}};
	const auto heardIn =
	    [&](const std::string &text, const std::function<void(entt::registry &)> &place)
	{
		Audio::Rooms rooms = RoomsOf({{"hall", text}}, nullptr, surfaces);
		entt::registry scene;
		place(scene);
		const std::span<const HeardRoom> heard = rooms.At(scene, glm::dvec3{0.0});
		REQUIRE(heard.size() == 1);
		return heard.front().sound;
	};
	const auto box = [](entt::registry &scene) { Box(scene, "hall", {}, {10.0, 3.0, 5.0}); };
	const auto lined = [](double walls, double floor, double ceiling, double open = 0.0)
	{
		constexpr Acoustics::Absorption kStone{0.02f, 0.04f, 0.08f};
		constexpr Acoustics::Absorption kMoss{0.2f, 0.3f, 0.5f};
		return Acoustics::SoundOf(
		    1200.0, std::array{
		                Acoustics::Lining{360.0 - open, walls > 0.0 ? kMoss : kStone},
		                Acoustics::Lining{200.0, floor > 0.0 ? kMoss : kStone},
		                Acoustics::Lining{200.0, ceiling > 0.0 ? kMoss : kStone},
		                Acoustics::Lining{open, {1.0f, 1.0f, 1.0f}}});
	};
	const auto same = [](const RoomSound &a, const RoomSound &b, double within = 1e-5)
	{
		CHECK(a.seconds == doctest::Approx(b.seconds).epsilon(within));
		CHECK(a.bright == doctest::Approx(b.bright).epsilon(within));
		CHECK(a.low == doctest::Approx(b.low).epsilon(within));
		CHECK(a.across == doctest::Approx(b.across).epsilon(within));
	};

	// One word is enough, and none is an ordinary room's. A floor or a ceiling can be of another.
	const RoomSound stone = heardIn("walls: stone\n", box);
	same(stone, lined(0, 0, 0));
	same(heardIn("walls: stone\nfloor: moss\n", box), lined(0, 1, 0));
	same(heardIn("walls: stone\nceiling: moss\n", box), lined(0, 0, 1));
	same(heardIn("walls: moss\nfloor: stone\nceiling: stone\n", box), lined(1, 0, 0));
	const RoomSound ordinary = Acoustics::SoundOf(1200.0, std::array{Acoustics::Lining{760.0, {}}});
	same(heardIn("amount: 0.4\n", box), ordinary);
	same(heardIn("walls: plain\n", box), ordinary);

	// What is written wins, to the bit, and the rest goes by what is worked out.
	const RoomSound written =
	    heardIn("walls: moss\nseconds: 2.2\nbright: 0.45\nlow: 1.2\namount: 0.5\nacross: 5.3\n", box);
	CHECK(written.seconds == 2.2f);
	CHECK(written.bright == 0.45f);
	CHECK(written.low == 1.2f);
	CHECK(written.amount == 0.5f);
	CHECK(written.across == 5.3f);
	const RoomSound some = heardIn("walls: stone\nseconds: 2.2\n", box);
	CHECK(some.seconds == 2.2f);
	CHECK(some.bright == stone.bright);
	CHECK(some.across == stone.across);

	// A side that stands open lets all of it out.
	same(
	    heardIn(
	        "walls: stone\n",
	        [](entt::registry &scene)
	        {
		        scene.get<Scene::RoomComponent>(Box(scene, "hall", {}, {10.0, 3.0, 5.0})).mouths = {
		            "-x"};
	        }),
	    lined(0, 0, 0, 60.0));

	// Halved, with the halves drawn a little apart or one into the other, in a turned ship far out, it
	// is the same room: there is no wall between them.
	const glm::dmat4 ship = glm::rotate(
	    glm::translate(glm::dmat4{1.0}, glm::dvec3{4e7, -2e7, 1e7}), 0.7,
	    glm::normalize(glm::dvec3{1.0, 2.0, 3.0}));
	for (const double apart : {-4.0, 0.0, 0.3})
	{
		CAPTURE(apart);
		Audio::Rooms rooms = RoomsOf({{"hall", "walls: stone\nfloor: moss\n"}}, nullptr, surfaces);
		entt::registry scene;
		Box(scene, "hall", {-5.0 - apart / 4.0, 0.0, 0.0}, {5.0 - apart / 4.0, 3.0, 5.0}, 1.0f, ship);
		Box(scene, "hall", {5.0 + apart / 4.0, 0.0, 0.0}, {5.0 - apart / 4.0, 3.0, 5.0}, 1.0f, ship);
		const std::span<const HeardRoom> heard = rooms.At(scene, glm::dvec3{ship[3]});
		REQUIRE(heard.size() == 1);
		same(heard.front().sound, lined(0, 1, 0), 0.05);
	}
}


TEST_CASE("Rooms: a room's numbers are worked out again only as its boxes change, each room by its own")
{
	Audio::Rooms rooms = RoomsOf({{"hall", "amount: 0.4\n"}});
	entt::registry scene;
	const entt::entity small = Box(scene, "hall", {}, {2.0, 1.5, 2.0});
	Box(scene, "hall", {50.0, 0.0, 0.0}, {10.0, 5.0, 10.0});
	const auto seconds = [&](double x) { return rooms.At(scene, {x, 0.0, 0.0}).front().sound.seconds; };
	const float before = seconds(0.0);
	CHECK(seconds(50.0) > 2.0f * before);

	// Turned as a ship turns it, it is the same to the bit.
	auto &matrix = scene.get<Scene::WorldTransformComponent>(small).matrix;
	const glm::dmat4 stood = matrix;
	for (int step = 0; step < 50; ++step)
	{
		matrix = glm::rotate(glm::dmat4{1.0}, 0.1 * step, glm::dvec3{0.0, 1.0, 0.0}) * stood;
		REQUIRE(seconds(0.0) == before);
	}

	// Nor is it worked out for so little that nobody would hear it.
	matrix = glm::scale(stood, glm::dvec3{1.005, 1.0, 1.0});
	CHECK(seconds(0.0) == before);
	matrix = glm::scale(stood, glm::dvec3{1.5, 1.0, 1.0});
	CHECK(seconds(0.0) > 1.1f * before);
	matrix = stood;

	// Another box that meets it makes it larger, and with that gone it is as it was.
	const entt::entity more = Box(scene, "hall", {0.0, 0.0, 8.0}, {6.0, 3.0, 6.0});
	CHECK(seconds(0.0) > 1.2f * before);
	scene.destroy(more);
	CHECK(seconds(0.0) == doctest::Approx(before).epsilon(0.02));
}


TEST_CASE("Rooms: rooms come and go as the device mixes")
{
	Vfs::FileSystem files;
	AudioSystem audio{
	    files, {.output = Audio::Output::Null, .duckRules = {{.lower = {Bus::Effects}, .ring = 6.0f}}}};
	std::size_t into = 0;
	audio.SetRoomWays([&](const glm::dvec3 &, std::uint64_t)
	                  { return std::optional{Audio::RoomWay{.room = into, .gain = 0.5f}}; });
	audio.PlayStream(Tone(900.0), Bus::Voice, {0.0, 0.0, -1.0}, kNear);
	for (int index = 0; index < 8; ++index)
		audio.PlayStream(Tone(200.0 + index), Bus::Effects, {0.0, 0.0, -1.0 - index}, kNear);
	const std::array rooms{
	    HeardRoom{"cabin", kCabin, 0.5f}, HeardRoom{"tunnel", kTunnel, 0.5f},
	    HeardRoom{"hangar", kHangar, 1.0f}};
	for (std::size_t frame = 0; frame < 60; ++frame)
	{
		audio.SetRooms(std::span{rooms}.first(frame / 5 % 4));
		into = frame / 7 % 3;
		audio.Update();
		std::this_thread::sleep_for(std::chrono::milliseconds{5});
	}
	CHECK(audio.Problems() == 0);
}


TEST_CASE("Rooms: a ring is heard through a mouth by its area and how far off, and a shot rings within")
{
	Audio::Rooms rooms = RoomsOf(kHall);
	entt::registry scene;
	const entt::entity hall = Box(scene, "hall", glm::dvec3{0.0}, {10.0, 5.0, 5.0});
	scene.get<Scene::RoomComponent>(hall).mouths = {"+x"};
	const double within = Energy(RingFrom(rooms, scene, {8.0, 0.0, 0.0}, {9.9, 0.0, 0.0}));
	REQUIRE(within > 0.0);
	for (const double metres : {1.0, 10.0, 50.0})
	{
		CAPTURE(metres);
		const glm::dvec3 outside{10.0 + metres, 0.0, 0.0};
		const std::vector<float> heard = RingFrom(rooms, scene, {8.0, 0.0, 0.0}, outside);
		CHECK(std::abs(Decibels(Energy(heard) / within) - LawDecibels(100.0, metres)) < 2.0);

		// The same way in.
		const std::vector<float> shot = RingFrom(rooms, scene, outside, {9.9, 0.0, 0.0});
		CHECK(std::abs(Decibels(Energy(shot) / within) - LawDecibels(100.0, metres)) < 2.0);
	}

	// From the side the mouth is on: to the left of one who looks along -Z.
	const std::vector<float> beside = RingFrom(rooms, scene, {8.0, 0.0, 0.0}, {30.0, 0.0, 0.0});
	double left = 0.0;
	double right = 0.0;
	for (std::size_t at = 0; at < beside.size(); at += 2)
	{
		left += std::pow(double{beside[at]}, 2.0);
		right += std::pow(double{beside[at + 1]}, 2.0);
	}
	CHECK(left > 10.0 * right);

	// A wall that has no mouth lets nothing through, and half of a door is half its area.
	scene.get<Scene::RoomComponent>(hall).mouths.clear();
	CHECK(rooms.At(scene, {20.0, 0.0, 0.0}).empty());
	const entt::entity door = Door(scene, {10.0, 0.0, 0.0}, {0.1, 2.0, 1.0});
	const auto through = [&] { return double{ThroughOf(rooms.At(scene, {15.1, 0.0, 0.0}), "hall")}; };
	CHECK(2.0 * Decibels(through()) == doctest::Approx(LawDecibels(8.0, 5.0)));
	Open(scene, door, 0.5f);
	CHECK(2.0 * Decibels(through()) == doctest::Approx(LawDecibels(4.0, 5.0)));
	Open(scene, door, 0.0f);
	CHECK(through() == 0.0);
}


TEST_CASE("Rooms: a door shut and opened, and a walk out through it, take a ring away with no step")
{
	Audio::Rooms rooms = RoomsOf(kHall);
	entt::registry scene;
	Box(scene, "hall", glm::dvec3{0.0}, {10.0, 3.0, 5.0});
	const entt::entity door = Door(scene, {10.0, 0.0, 0.0}, {0.1, 2.0, 2.0});
	Listener heard{rooms, scene};
	const glm::dvec3 outside{13.0, 0.0, 0.0};
	heard.Stand(outside);
	heard.system.audio.PlayStream(Tone(200.0), Bus::Effects, {8.0, 0.0, 0.0}, kNear);
	heard.Hear(180, outside);
	const float steady = Roughest(heard.Hear(60, outside));
	Open(scene, door, 0.0f);
	CHECK(Roughest(heard.Hear(30, outside)) < 2.5f * steady);
	CHECK(heard.system.audio.Counters().ringing == 0);
	Open(scene, door, 1.0f);
	CHECK(Roughest(heard.Hear(60, outside)) < 2.5f * steady);
	CHECK(heard.system.audio.Counters().ringing == 1);

	// Out from beside the sound, at 3 m a second.
	const glm::dvec3 inside{8.0, 0.0, 0.0};
	heard.Hear(180, inside);
	const float loudest = Roughest(heard.Hear(60, inside));
	const std::vector<float> walk = heard.system.Hear(
	    240, [&](int frame) { heard.Stand(inside + glm::dvec3{frame / 20.0, 0.0, 0.0}); });
	CHECK(Roughest(walk) < 2.5f * loudest);
}


TEST_CASE(
    "Rooms: two cabins alike are two rooms, and a sound that goes from one to the other rings there")
{
	Audio::Rooms rooms = RoomsOf(kHall);
	entt::registry scene;
	Box(scene, "cabin", {-10.0, 0.0, 0.0}, {2.0, 1.0, 2.0});
	Box(scene, "cabin", {10.0, 0.0, 0.0}, {2.0, 1.0, 2.0});
	const std::span<const HeardRoom> apart = rooms.At(scene, {-10.0, 0.0, 0.0});
	REQUIRE(apart.size() == 1);
	const std::uint64_t left = apart.front().id;
	CHECK(rooms.WayFrom({-9.0, 0.0, 0.0}, 0).has_value());
	CHECK(!rooms.WayFrom({10.0, 0.0, 0.0}, 0).has_value());
	REQUIRE(rooms.At(scene, {10.0, 0.0, 0.0}).size() == 1);
	CHECK(rooms.At(scene, {10.0, 0.0, 0.0}).front().id != left);

	// Side by side, with a shop between that both open on.
	Box(scene, "shop", {0.0, 0.0, 0.0}, {7.9, 1.0, 2.0});
	Door(scene, {-8.0, 0.0, 0.0}, {0.1, 1.0, 1.0});
	Door(scene, {8.0, 0.0, 0.0}, {0.1, 1.0, 1.0});
	const std::span<const HeardRoom> all = rooms.At(scene, {-6.0, 0.0, 0.0});
	REQUIRE(all.size() == 3);
	CHECK(all.front().name == "shop");
	Listener heard{rooms, scene};
	const glm::dvec3 middle{0.0};
	heard.Stand(middle);
	const Audio::SourceHandle tone =
	    heard.system.audio.PlayStream(Tone(200.0), Bus::Effects, {-11.0, 0.0, 0.0}, kNear);
	heard.Hear(120, middle);
	const float steady = Roughest(heard.Hear(60, middle));
	const std::vector<float> across = heard.system.Hear(
	    240,
	    [&](int frame)
	    {
		    heard.system.audio.SetPosition(tone, {-11.0 + frame / 11.0, 0.0, 0.0});
		    heard.Stand(middle);
		    CHECK(heard.system.audio.Counters().ringing <= 1);
	    });

	// It passes the listener, who hears it itself at its loudest there.
	System dry;
	const Audio::SourceHandle alone =
	    dry.audio.PlayStream(Tone(200.0), Bus::Effects, {-11.0, 0.0, 0.0}, kNear);
	dry.Hear(180);
	const float passing = Roughest(dry.Hear(
	    240, [&](int frame) { dry.audio.SetPosition(alone, {-11.0 + frame / 11.0, 0.0, 0.0}); }));
	CHECK(Roughest(across) < 2.5f * std::max(steady, passing));
	CHECK(heard.system.audio.Counters().ringing == 1);
}


TEST_CASE("Rooms: a turning ship's doors go with it, and a ship docked opens on the other")
{
	Audio::Rooms rooms = RoomsOf(kHall);
	const auto frame = [](int turn, double along)
	{
		return glm::translate(
		    glm::rotate(
		        glm::translate(glm::dmat4{1.0}, glm::dvec3{4.0e7, 0.0, 1.0e7}), 0.37 * turn,
		        glm::normalize(glm::dvec3{1.0, 2.0, 3.0})),
		    glm::dvec3{along, 0.0, 0.0});
	};
	const auto at = [](const glm::dmat4 &ship, double along)
	{ return glm::dvec3{ship * glm::dvec4{along, 0.0, 0.0, 1.0}}; };
	for (int turn = 0; turn < 20; ++turn)
	{
		CAPTURE(turn);

		// A cabin whose hatch is on its +x side, and a shop whose hatch is on its -x side.
		const auto scene = [&](double gap)
		{
			entt::registry made;
			const glm::dmat4 ship = frame(turn, 0.0);
			const glm::dmat4 station = frame(turn, 2.4 + gap);
			Box(made, "cabin", glm::dvec3{0.0}, {2.0, 1.0, 2.0}, 0.1f, ship);
			Door(made, {2.1, 0.0, 0.0}, {0.1, 0.8, 0.8}, ship);
			Box(made, "shop", {4.0, 0.0, 0.0}, {4.0, 2.0, 4.0}, 0.1f, station);
			Door(made, {-0.1, 0.0, 0.0}, {0.1, 0.8, 0.8}, station);
			return made;
		};
		const glm::dmat4 ship = frame(turn, 0.0);
		const entt::registry docked = scene(0.0);
		const std::span<const HeardRoom> heard = rooms.At(docked, at(ship, 0.0));
		REQUIRE(heard.size() == 2);
		CHECK(heard[0].name == "cabin");
		CHECK(
		    double{heard[1].through} == doctest::Approx(std::pow(10.0, LawDecibels(2.56, 2.0) / 20.0)));
		CHECK(rooms.WayFrom(at(ship, 6.0), 0)->room == 1);

		// Apart, each hatch opens on what is between them, and the shop is two doors off.
		const entt::registry apart = scene(20.0);
		CHECK(rooms.At(apart, at(ship, 0.0)).size() == 1);
		CHECK(ThroughOf(rooms.At(apart, at(ship, 12.0)), "cabin") > 0.0f);
		CHECK(ThroughOf(rooms.At(apart, at(ship, 12.0)), "shop") > 0.0f);
	}
}


TEST_CASE("Rooms: three are heard, and one is kept until another is 3 dB louder")
{
	Audio::Rooms rooms = RoomsOf(
	    {{"a", "seconds: 1\n"}, {"b", "seconds: 1\n"}, {"c", "seconds: 1\n"}, {"d", "seconds: 1\n"}});
	entt::registry scene;
	const std::array<glm::dvec3, 4> ways{
	    glm::dvec3{1.0, 0.0, 0.0}, {-1.0, 0.0, 0.0}, {0.0, 0.0, 1.0}, {0.0, 0.0, -1.0}};
	for (std::size_t way = 0; way < ways.size(); ++way)
	{
		const entt::entity room =
		    Box(scene, std::string(1, static_cast<char>('a' + way)), 20.0 * ways[way], {2.0, 2.0, 2.0});
		scene.get<Scene::RoomComponent>(room).mouths = {"+x", "-x", "+z", "-z"};
	}
	const auto heardAt = [&](double x)
	{
		std::string names;
		for (const HeardRoom &room : rooms.At(scene, {x, 0.0, 0.0}))
			names += room.name;
		std::ranges::sort(names);
		return names;
	};
	CHECK(heardAt(5.0) == "acd");
	for (double x = 5.0; x > -1.5; x -= 0.1)
		REQUIRE(heardAt(x) == "acd");
	CHECK(heardAt(-12.0) == "bcd");
}


TEST_CASE("Rooms: a bus's volume and its rules reach what its sounds ring, and a rule lowers it once")
{
	Audio::Rooms rooms = RoomsOf(kHall);
	entt::registry scene;
	Box(scene, "hall", glm::dvec3{0.0}, {10.0, 3.0, 5.0});
	const glm::dvec3 middle{0.0};
	for (const Bus bus : {Bus::Effects, Bus::Voice})
	{
		Listener heard{rooms, scene};
		heard.system.audio.SetBusVolume(bus, 0.0f);
		heard.Stand(middle);
		heard.system.audio.PlayStream(Tone(300.0), bus, {2.0, 0.0, 0.0}, kNear);
		CHECK(Loudest(heard.Hear(60, middle)) == 0.0f);

		// Up and down again: no step, and the last of the ring dies away.
		heard.system.audio.SetBusVolume(bus, 1.0f);
		heard.Hear(180, middle);
		const float steady = Roughest(heard.Hear(60, middle));
		heard.system.audio.SetBusVolume(bus, 0.0f);
		CHECK(Roughest(heard.Hear(60, middle)) < 2.5f * steady);
		heard.Hear(180, middle);
		CHECK(Loudest(heard.Hear(30, middle)) < 1e-4f);
	}

	// An effect and a voice by their pitches, the ring alone, with a rule and without.
	const auto ringOf = [&](const std::vector<Audio::DuckRule> &rules, bool speaks)
	{
		const auto play = [&](bool room)
		{
			Listener heard{rooms, scene, rules};
			const auto stand = [&](int)
			{
				if (room)
					heard.Stand(middle);
			};
			stand(0);
			heard.system.audio.PlayStream(Tone(300.0), Bus::Effects, {2.0, 0.0, 0.0}, kNear);
			if (speaks)
				heard.system.audio.PlayStream(Tone(900.0), Bus::Voice, {2.0, 0.0, 0.0}, kNear);
			heard.system.Hear(240, stand);
			return heard.system.Hear(30, stand);
		};
		std::vector<float> ring = play(true);
		const std::vector<float> dry = play(false);
		for (std::size_t at = 0; at < ring.size(); ++at)
			ring[at] -= dry[at];
		return ring;
	};
	const auto down = [&](const std::vector<Audio::DuckRule> &rules, double hertz)
	{ return 20.0 * std::log10(Level(ringOf(rules, true), hertz) / Level(ringOf({}, true), hertz)); };
	const std::vector<Audio::DuckRule> both{{.lower = {Bus::Effects}, .decibels = 12.0f, .ring = 6.0f}};
	CHECK(down(both, 300.0) == doctest::Approx(-12.0).epsilon(0.02));
	CHECK(down(both, 900.0) == doctest::Approx(-6.0).epsilon(0.02));
	const std::vector<Audio::DuckRule> bus{{.lower = {Bus::Effects}, .decibels = 12.0f}};
	CHECK(down(bus, 300.0) == doctest::Approx(-12.0).epsilon(0.02));
	CHECK(std::abs(down(bus, 900.0)) < 0.1);

	// And with nobody speaking the rule does nothing.
	CHECK(ringOf(both, false) == ringOf({}, false));
}


TEST_CASE("Rooms: a model's empties are its rooms and doors, a door opened by its name")
{
	const Test::Scratch scratch{"room-model-tests"};
	scratch.Put("models/pod.gltf", R"({"asset": {"version": "2.0"},
		"cameras": [{"type": "perspective", "perspective": {"yfov": 1, "znear": 0.1}}],
		"nodes": [{"name": "pod", "camera": 0, "children": [1, 2, 3]},
			{"name": "room-cabin", "scale": [2, 1, 2]},
			{"name": "room-hall", "translation": [12.2, 0, 0], "scale": [10, 3, 5]},
			{"name": "door-hatch.001", "translation": [2.1, 0, 0], "scale": [0.1, 0.8, 0.8]}],
		"scenes": [{"nodes": [0]}], "scene": 0})");
	Vfs::FileSystem files;
	files.AddMount({"scratch", scratch.Directory(), false});
	Jobs::IoWorker worker;
	Resource::ResourceManager resources{files, worker, {.hotReload = false, .pollInterval = {}}};
	Animation::RegisterRigLoader(resources);
	Audio::Rooms rooms = RoomsOf(kHall, &resources);
	entt::registry scene;
	const entt::entity pod = scene.create();
	scene.emplace<Scene::WorldTransformComponent>(pod).matrix =
	    glm::translate(glm::dmat4{1.0}, glm::dvec3{0.0, 50.0, 0.0});
	scene.emplace<Scene::RigComponent>(pod, resources.Load<Animation::Rig>("models/pod.gltf"));
	Open(scene, pod, 1.0f, "hatch");
	Open(scene, pod, 1.0f, "hold");
	Test::LogCapture log;
	const glm::dvec3 cabin{0.0, 50.0, 0.0};

	// Nothing is known, and so nothing is said, of a model that still loads.
	CHECK(rooms.At(scene, cabin).empty());
	CHECK(log.Messages().empty());
	worker.WaitIdle();
	resources.Update();
	CHECK(ShareOf(rooms.At(scene, cabin), "cabin") == 1.0f);
	CHECK(ThroughOf(rooms.At(scene, cabin), "hall") > 0.0f);
	Open(scene, pod, 0.0f, "hatch");
	CHECK(rooms.At(scene, cabin).size() == 1);

	// A door the model has not is said once.
	CHECK(log.Messages().size() == 1);
	CHECK(log.Contains("hold"));

	// Among thousands of other models one more is found within a few frames, and gone in the next.
	scene.destroy(pod);
	CHECK(rooms.At(scene, cabin).empty());
	for (int model = 0; model < 3000; ++model)
		scene.emplace<Scene::RigComponent>(scene.create());
	const entt::entity late = scene.create();
	scene.emplace<Scene::WorldTransformComponent>(late).matrix =
	    glm::translate(glm::dmat4{1.0}, glm::dvec3{0.0, 50.0, 0.0});
	scene.emplace<Scene::RigComponent>(late, resources.Load<Animation::Rig>("models/pod.gltf"));
	for (int frame = 0; frame < 8; ++frame)
		rooms.At(scene, cabin);
	CHECK(ShareOf(rooms.At(scene, cabin), "cabin") == 1.0f);
	scene.destroy(late);
	CHECK(rooms.At(scene, cabin).empty());
}


namespace
{
// Two rooms of 10 by 3 by 10 m with a wall of 0.2 m between and a door in it, 0.9 m wide and 2.2 high,
// 3 m along from the middle; in a ship that may be anywhere.
struct TwoRooms
{
	explicit TwoRooms(const glm::dmat4 &at = glm::dmat4{1.0}) : ship{at}
	{
		Box(scene, "hall", {-5.0, 0.0, 0.0}, {5.0, 1.5, 5.0}, 1.0f, ship);
		Box(scene, "shop", {5.2, 0.0, 0.0}, {5.0, 1.5, 5.0}, 1.0f, ship);
		door = Door(scene, kDoor, {0.2, 1.1, 0.45}, ship);
	}


	glm::dvec3 At(const glm::dvec3 &place) const
	{
		return glm::dvec3{ship * glm::dvec4{place, 1.0}};
	}

	static constexpr glm::dvec3 kDoor{0.1, -0.4, 3.0};
	glm::dmat4 ship;
	entt::registry scene;
	entt::entity door{entt::null};
};


// Another door in that wall, 3 m along the other way.
constexpr glm::dvec3 kOtherDoor{0.1, -0.4, -3.0};


// How a sound is heard, one that comes straight as itself.
Audio::SoundWay HeardFrom(
    Audio::Rooms &rooms, const entt::registry &scene, const glm::dvec3 &sound,
    const glm::dvec3 &listener)
{
	(void)rooms.At(scene, listener);
	const glm::dvec3 to = sound - listener;
	return rooms.WayOf(sound).value_or(
	    Audio::SoundWay{.toward = glm::normalize(to), .metres = glm::length(to), .open = 1.0});
}


double Degrees(const glm::dvec3 &a, const glm::dvec3 &b)
{
	return glm::degrees(std::atan2(glm::length(glm::cross(a, b)), glm::dot(a, b)));
}


// The most each number of a sound's way changes in a millimetre as the sound and the listener go each
// along a line, in step.
struct Steps
{
	double metres{0.0};
	double toward{0.0};
	double turn{0.0};
	double open{0.0};
};


Steps Walk(
    Audio::Rooms &rooms, const TwoRooms &place, const std::array<glm::dvec3, 2> &sound,
    const std::array<glm::dvec3, 2> &listener)
{
	const double metres =
	    std::max(glm::distance(sound[0], sound[1]), glm::distance(listener[0], listener[1]));
	const int count = static_cast<int>(metres * 1000.0);
	Steps most;
	std::optional<Audio::SoundWay> before;
	for (int step = 0; step <= count; ++step)
	{
		const double along = static_cast<double>(step) / count;
		const Audio::SoundWay way = HeardFrom(
		    rooms, place.scene, place.At(glm::mix(sound[0], sound[1], along)),
		    place.At(glm::mix(listener[0], listener[1], along)));
		if (before)
		{
			most.metres = std::max(most.metres, std::abs(way.metres - before->metres));
			most.toward = std::max(most.toward, glm::distance(way.toward, before->toward));
			most.turn = std::max(most.turn, std::abs(way.turn - before->turn));
			most.open = std::max(most.open, std::abs(way.open - before->open));
		}
		before = way;
	}
	return most;
}
} // namespace


TEST_CASE("Ways: a voice in the next room comes from the door within 5 degrees, by its whole way")
{
	Audio::Rooms rooms = RoomsOf(kHall);
	const TwoRooms place;
	const glm::dvec3 sound{-4.0, 0.0, -3.0};
	for (const glm::dvec3 &listener :
	     {glm::dvec3{0.5, 0.0, -4.0},
	      {3.0, 0.0, -3.0},
	      {8.0, 0.0, -1.0},
	      {2.0, 0.3, 4.5},
	      {9.0, -0.5, 4.0}})
	{
		CAPTURE(listener.x);
		CAPTURE(listener.z);
		const Audio::SoundWay way = HeardFrom(rooms, place.scene, sound, listener);

		// To the nearest of the door, and to its middle from where that is no wider than so.
		const glm::dvec3 door = TwoRooms::kDoor - listener;
		const double wide = glm::degrees(std::atan(0.45 / glm::length(door)));
		CHECK(Degrees({way.toward.x, 0.0, way.toward.z}, {door.x, 0.0, door.z}) < std::max(5.0, wide));
		CHECK(glm::length(way.toward) == doctest::Approx(1.0));
		CHECK(way.metres > glm::distance(sound, listener));
		CHECK(way.open == 1.0);

		// By the near edge of the door, on foot.
		const glm::dvec2 edge{0.1, 2.55};
		const double flat = glm::distance(glm::dvec2{sound.x, sound.z}, edge) +
		                    glm::distance(glm::dvec2{listener.x, listener.z}, edge);
		if (listener.z < 0.0)
			CHECK(way.metres == doctest::Approx(std::hypot(flat, listener.y - sound.y)));
	}

	// In line with the door it is where it is.
	const glm::dvec3 across{-3.0, 0.2, 4.0};
	const glm::dvec3 line{3.2, -0.3, 2.0};
	const Audio::SoundWay straight = HeardFrom(rooms, place.scene, across, line);
	CHECK(straight.metres == doctest::Approx(glm::distance(across, line)));
	CHECK(Degrees(straight.toward, across - line) < 1e-4);
	CHECK(straight.turn < 1e-6);

	// In the mix: it is as strong on both sides for one who faces the door, and is not for one who
	// faces the voice.
	const glm::dvec3 listener{4.0, 0.0, -2.0};
	const auto side = [&](const glm::dvec3 &faced)
	{
		Listener heard{rooms, place.scene};
		heard.HearByDoors();
		heard.system.audio.SetRoomsVolume(0.0f);
		heard.Stand(listener);
		heard.system.audio.PlayStream(Tone(300.0), Bus::Voice, sound, kNear);
		const glm::dvec3 to = faced - listener;
		const glm::dquat facing = glm::angleAxis(std::atan2(-to.x, -to.z), glm::dvec3{0.0, 1.0, 0.0});
		const std::vector<float> mixed = heard.system.Hear(
		    30,
		    [&](int)
		    {
			    heard.Stand(listener);
			    heard.system.audio.SetListener(listener, facing);
		    });
		double left = 0.0;
		double right = 0.0;
		for (std::size_t at = 0; at < mixed.size(); at += 2)
		{
			left = std::max(left, double{std::abs(mixed[at])});
			right = std::max(right, double{std::abs(mixed[at + 1])});
		}
		return glm::degrees(std::asin((right - left) / (right + left)));
	};
	CHECK(std::abs(side(TwoRooms::kDoor)) < 5.0);
	CHECK(std::abs(side(sound)) > 20.0);
}


TEST_CASE("Ways: through several doors the way is the shortest there is")
{
	Audio::Rooms rooms = RoomsOf(kHall);
	entt::registry scene;

	// Four rooms in a row, their doors to one side and the other, at two heights, one of them askew.
	const std::array<const char *, 4> names{"hall", "cabin", "shop", "hall"};
	const std::array<glm::dvec3, 3> middles{
	    glm::dvec3{4.1, 0.0, 2.0}, {8.3, 0.8, -2.0}, {12.5, -0.3, 1.0}};
	for (std::size_t room = 0; room < names.size(); ++room)
		Box(scene, names[room], {2.0 + 4.2 * static_cast<double>(room), 0.0, 0.0}, {2.0, 2.0, 4.0});
	for (const glm::dvec3 &middle : middles)
		Door(scene, middle, {0.2, 0.6, 0.5});
	const auto shortest = [&](const glm::dvec3 &sound, const glm::dvec3 &listener, std::size_t doors)
	{
		// The least to each place of a grid in each door in turn.
		constexpr int kSide = 24;
		std::vector<std::pair<glm::dvec3, double>> last{{sound, 0.0}};
		for (std::size_t door = 0; door < doors; ++door)
		{
			std::vector<std::pair<glm::dvec3, double>> here;
			for (int up = 0; up <= kSide; ++up)
				for (int along = 0; along <= kSide; ++along)
				{
					const glm::dvec3 at =
					    middles[door] +
					    glm::dvec3{0.0, 1.2 * up / kSide - 0.6, 1.0 * along / kSide - 0.5};
					double least = std::numeric_limits<double>::infinity();
					for (const auto &[from, metres] : last)
						least = std::min(least, metres + glm::distance(from, at));
					here.emplace_back(at, least);
				}
			last = std::move(here);
		}
		double least = std::numeric_limits<double>::infinity();
		for (const auto &[from, metres] : last)
			least = std::min(least, metres + glm::distance(from, listener));
		return least;
	};
	for (const glm::dvec3 &sound : {glm::dvec3{1.0, 1.5, -3.0}, {3.5, -1.0, 0.0}, {2.0, 0.0, 3.5}})
		for (std::size_t doors = 1; doors <= 3; ++doors)
			for (const double z : {-3.0, 0.5, 3.0})
			{
				const glm::dvec3 listener{2.5 + 4.2 * static_cast<double>(doors), -1.2, z};
				CAPTURE(doors);
				CAPTURE(z);
				const double least = shortest(sound, listener, doors);
				const double way = HeardFrom(rooms, scene, sound, listener).metres;
				CHECK(way < 1.002 * least);
				CHECK(way > 0.998 * least);

				// The same from the other end.
				CHECK(
				    HeardFrom(rooms, scene, listener, sound).metres ==
				    doctest::Approx(way).epsilon(0.002));
			}
}


TEST_CASE("Ways: no number of a way has a step, wherever either goes and however far open the door is")
{
	Audio::Rooms rooms = RoomsOf(kHall);
	const glm::dmat4 far = glm::rotate(
	    glm::translate(glm::dmat4{1.0}, glm::dvec3{4.0e7, 0.0, 1.0e7}), 0.7,
	    glm::normalize(glm::dvec3{1.0, 2.0, 3.0}));
	for (const bool away : {false, true})
		for (const float open : {1.0f, 0.4f, 0.05f})
			for (const int doors : {1, 2})
			{
				CAPTURE(away);
				CAPTURE(open);
				CAPTURE(doors);
				TwoRooms place{away ? far : glm::dmat4{1.0}};
				Open(place.scene, place.door, open);
				if (doors == 2)
					Door(place.scene, kOtherDoor, {0.2, 1.1, 0.45}, place.ship);
				const glm::dvec3 voice{-3.0, 0.1, -1.0};
				const glm::dvec3 wall{0.6, 0.0, -4.0};
				const glm::dvec3 before{0.6, 0.0, 2.9};
				const glm::dvec3 past{-0.7, 0.0, 3.1};
				const std::array<std::array<glm::dvec3, 2>, 4> listener{
				    {{wall, before},
				     {before, past},
				     {past, {-2.5, 0.0, 0.0}},
				     {glm::dvec3{3.0, 0.0, 4.0}, {3.0, 0.0, -4.0}}}};
				for (std::size_t leg = 0; leg < listener.size(); ++leg)
				{
					CAPTURE(leg);
					const Steps walked = Walk(rooms, place, {voice, voice}, listener[leg]);
					const Steps carried =
					    Walk(rooms, place, listener[leg], {glm::dvec3{4.0, 0.2, 1.0}, {4.0, 0.2, 1.0}});
					for (const Steps &steps : {walked, carried})
					{
						// Nobody gets through one so nearly shut, by which it all goes quicker.
						const double most = open < 0.1f ? 5.0 : 1.0;
						CHECK(steps.metres < 0.005 * most);
						CHECK(steps.toward < 0.03);
						CHECK(steps.turn < 0.03);
						CHECK(steps.open < 0.004 * most);
					}
				}
			}

	// Where one door gives over to the other it does come from the one and then from the other.
	TwoRooms place;
	Door(place.scene, kOtherDoor, {0.2, 1.1, 0.45});
	const glm::dvec3 voice{-3.0, 0.0, 0.0};
	const auto side = [&](double z)
	{ return HeardFrom(rooms, place.scene, voice, {3.0, 0.0, z}).toward; };
	CHECK(Degrees(side(1.0), TwoRooms::kDoor - glm::dvec3{3.0, 0.0, 1.0}) < 15.0);
	CHECK(Degrees(side(-1.0), kOtherDoor - glm::dvec3{3.0, 0.0, -1.0}) < 15.0);
	CHECK(std::abs(side(0.0).z) < 1e-9);
	CHECK(glm::length(side(0.0)) < 0.9);
}


TEST_CASE(
    "Ways: a door that shuts takes a voice to what the wall lets by, and one from the next room on")
{
	Audio::Rooms rooms = RoomsOf(kHall);
	TwoRooms place;
	double last = 1.0;
	const glm::dvec3 voice{-4.0, 0.0, -3.0};
	const glm::dvec3 listener{4.0, 0.0, -2.0};
	for (int step = 0; step <= 100; ++step)
	{
		Open(place.scene, place.door, 1.0f - static_cast<float>(step) / 100.0f);
		const double open = HeardFrom(rooms, place.scene, voice, listener).open;
		REQUIRE(open <= last);
		REQUIRE(open > last - 0.02);
		last = open;
	}
	CHECK(last == 0.0);
	const Audio::SoundWay shut = HeardFrom(rooms, place.scene, voice, listener);
	CHECK(Degrees(shut.toward, voice - listener) < 1e-4);
	CHECK(shut.metres == doctest::Approx(glm::distance(voice, listener)));

	// Through the open a room off, by its mouth, and from a room no door leads to.
	entt::registry scene;
	const entt::entity hall = Box(scene, "hall", glm::dvec3{0.0}, {5.0, 2.0, 5.0});
	const auto way = [&](const glm::dvec3 &sound)
	{
		(void)rooms.At(scene, {20.0, 0.0, 0.0});
		return rooms.WayOf(sound);
	};

	// A room with no door has no walls: it is a place that rings.
	CHECK(!way({0.0, 0.0, 0.0}).has_value());
	scene.get<Scene::RoomComponent>(hall).mouths = {"-x"};
	REQUIRE(way({0.0, 0.0, 0.0}).has_value());
	CHECK(way({0.0, 0.0, 0.0})->metres == doctest::Approx(30.0));
	CHECK(way({0.0, 0.0, 0.0})->turn == doctest::Approx(std::numbers::pi));
	CHECK(!way({0.0, 0.0, 12.0}).has_value());
	scene.get<Scene::RoomComponent>(hall).mouths = {"+x"};
	CHECK(way({0.0, 0.0, 0.0})->metres == doctest::Approx(20.0));
}


TEST_CASE(
    "Ways: a walk through a door, one shut and opened, and a change of door have no step in the mix")
{
	Audio::Rooms rooms = RoomsOf(kHall);
	TwoRooms place;
	const entt::entity other = Door(place.scene, kOtherDoor, {0.2, 1.1, 0.45});
	Listener heard{rooms, place.scene};
	heard.HearByDoors();

	// The rings have tests of their own.
	heard.system.audio.SetRoomsVolume(0.0f);
	const glm::dvec3 voice{-3.0, 0.0, 1.0};
	const glm::dvec3 near{-1.0, 0.0, 2.0};
	heard.Stand(near);
	const Audio::SourceHandle tone =
	    heard.system.audio.PlayStream(Tone(200.0), Bus::Voice, voice, kNear);
	heard.Hear(30, near);
	const float steady = Roughest(heard.Hear(30, near));
	const std::vector<glm::dvec3> path{
	    near, {-0.6, 0.0, 3.0}, {0.8, 0.0, 3.0}, {0.8, 0.0, -2.0}, {2.0, 0.0, 0.0}};
	for (std::size_t leg = 0; leg + 1 < path.size(); ++leg)
	{
		// At 1.5 m a second.
		const int frames = static_cast<int>(40.0 * glm::distance(path[leg], path[leg + 1]));
		CAPTURE(leg);
		CHECK(
		    Roughest(heard.system.Hear(
		        frames, [&](int frame)
		        { heard.Stand(glm::mix(path[leg], path[leg + 1], frame / double(frames))); })) <
		    1.5f * steady);
	}
	const glm::dvec3 stood = path.back();
	Open(place.scene, other, 0.0f);
	const double open = Level(heard.Hear(60, stood), 200.0);
	for (const float to : {0.0f, 1.0f, 0.0f, 0.5f, 1.0f})
	{
		CAPTURE(to);
		Open(place.scene, place.door, to);
		CHECK(Roughest(heard.Hear(30, stood)) < 1.5f * steady);
	}
	Open(place.scene, place.door, 1.0f);

	// The voice is carried through instead.
	CHECK(
	    Roughest(heard.system.Hear(
	        240,
	        [&](int frame)
	        {
		        const double along = frame / 240.0;
		        heard.system.audio.SetPosition(
		            tone, along < 0.5 ? glm::mix(voice, glm::dvec3{0.1, 0.0, 3.0}, 2.0 * along)
		                              : glm::mix(
		                                    glm::dvec3{0.1, 0.0, 3.0}, glm::dvec3{4.0, 0.0, 3.0},
		                                    2.0 * along - 1.0));
		        heard.Stand(stood);
	        })) < 1.5f * steady);

	// Shut in, it is what the wall lets by, 30 dB less than it is straight, from its own side.
	heard.system.audio.SetPosition(tone, voice);
	Open(place.scene, place.door, 0.0f);
	heard.Hear(60, stood);
	const double shut = Level(heard.Hear(60, stood), 200.0);
	System clear;
	clear.audio.SetListener(stood, glm::dquat{1.0, 0.0, 0.0, 0.0});
	clear.audio.PlayStream(Tone(200.0), Bus::Voice, voice, kNear);
	clear.Hear(30);
	CHECK(
	    20.0 * std::log10(shut / Level(clear.Hear(60), 200.0)) == doctest::Approx(-30.0).epsilon(0.03));
	CHECK(open > 5.0 * shut);
}


TEST_CASE("Ways: a wall lets by what its surface does, and a crate before the door muffles the voice")
{
	const Test::Scratch scratch{"surface-tests"};
	Vfs::FileSystem files;
	files.AddMount({"scratch", scratch.Directory(), false});
	const auto loaded = [&](const std::string &text)
	{
		scratch.Put("defs/surfaces/glass.yaml", "version: 1\n" + text);
		Audio::RegisterSurfaceSounds();
		Sim::DefinitionRegistry definitions{files};
		definitions.Load<Audio::SurfaceSound>(
		    Audio::kSurfaceSoundDirectory, Serialise::FormatVersion{Audio::kSurfaceSoundVersion});
		return Audio::SurfaceSoundsOf(definitions);
	};
	CHECK_THROWS_WITH_AS(
	    loaded("wallDecibels: -3\n"),
	    "defs/surfaces/glass: a wall of it takes -3 decibels, not 0 to 120", std::runtime_error);
	CHECK_THROWS_WITH_AS(
	    loaded("wallMuffle: 2\n"), "defs/surfaces/glass: a wall of it muffles by 2, not 0 to 1",
	    std::runtime_error);
	CHECK_THROWS_WITH_AS(
	    loaded("absorbs: {high: 1.5}\n"), "defs/surfaces/glass: absorbs 1.5, not 0 to 1",
	    std::runtime_error);
	const auto surfaces = loaded("wallDecibels: 12\nwallMuffle: 0.25\n");

	Audio::Rooms rooms = RoomsOf(kHall);
	TwoRooms place;
	const glm::dvec3 voice{-3.0, 0.0, 1.0};
	const glm::dvec3 stood{2.0, 0.0, 0.0};
	std::vector<glm::dvec3> asked;
	const auto level = [&](std::string_view wall, bool crate, float occlusion, double hertz)
	{
		Listener heard{rooms, place.scene, {}, surfaces};
		heard.HearByDoors();
		heard.system.audio.SetRoomsVolume(0.0f);
		asked.clear();
		heard.system.audio.SetObstruction(
		    [&](const glm::dvec3 &, const glm::dvec3 &sound,
		        entt::entity) -> std::optional<std::string_view>
		    {
			    asked.push_back(sound);
			    if (sound == voice)
				    return wall;
			    return crate ? std::optional{std::string_view{"wood"}} : std::nullopt;
		    });
		heard.Stand(stood);
		const Audio::SourceHandle source =
		    heard.system.audio.PlayStream(Tone(hertz), Bus::Voice, voice, kNear);
		heard.system.audio.SetOcclusion(source, occlusion);
		heard.Hear(60, stood);
		return 20.0 * std::log10(Level(heard.Hear(30, stood), hertz));
	};

	// By the door the wall hardly counts; a crate is before the door, and not before a voice nothing is
	// asked of.
	CHECK(level("brick", false, 1.0f, 200.0) == doctest::Approx(level("brick", false, 0.0f, 200.0)));
	CHECK(level("brick", true, 1.0f, 3000.0) < level("brick", false, 1.0f, 3000.0) - 4.0);

	// A ray a frame, of the wall and of the door by turns, or of the wall alone.
	CHECK(asked.size() == 90);
	CHECK(std::ranges::count(asked, voice) == 45);
	level("brick", true, 0.0f, 200.0);
	CHECK(std::ranges::count(asked, voice) == 90);

	Open(place.scene, place.door, 0.0f);
	const double brick = level("brick", false, 1.0f, 200.0);
	CHECK(level("glass", false, 1.0f, 200.0) - brick == doctest::Approx(18.0).epsilon(0.03));
	CHECK(level("glass", false, 1.0f, 3000.0) - level("brick", false, 1.0f, 3000.0) > 22.0);
}


TEST_CASE("Ways: where no room has a door the mix is, to the bit, what it is with no ways asked")
{
	Audio::Rooms rooms = RoomsOf(kHall);
	const auto mixed = [&](bool room, bool ways)
	{
		entt::registry scene;
		if (room)
			Box(scene, "hall", {3.0, 0.0, 0.0}, {4.0, 3.0, 5.0});
		Listener heard{rooms, scene};
		if (ways)
			heard.HearByDoors();
		heard.Stand({9.0, 0.0, 0.0});
		std::vector<Audio::SourceHandle> tones;
		for (int tone = 0; tone < 6; ++tone)
			tones.push_back(heard.system.audio.PlayStream(
			    Tone(150.0 + 70.0 * tone), Bus::Effects, {tone * 2.0, 0.0, 1.0}, kNear));
		return heard.system.Hear(
		    120,
		    [&](int frame)
		    {
			    for (std::size_t tone = 0; tone < tones.size(); ++tone)
				    heard.system.audio.SetPosition(
				        tones[tone],
				        {8.0 * std::sin(0.05 * frame + static_cast<double>(tone)), 0.0, 1.0});
			    heard.Stand({9.0 - 0.1 * frame, 0.0, 0.0});
		    });
	};
	for (const bool room : {false, true})
		CHECK(mixed(room, true) == mixed(room, false));
}


TEST_CASE("Ways: sounds and doors move about as a device's thread mixes")
{
	Audio::Rooms rooms = RoomsOf(kHall);
	TwoRooms place;
	Door(place.scene, kOtherDoor, {0.2, 1.1, 0.45});
	const Vfs::FileSystem files;
	AudioSystem audio{files, {.output = Audio::Output::Null}};
	audio.SetRoomWays([&](const glm::dvec3 &sound, std::uint64_t before)
	                  { return rooms.WayFrom(sound, before); });
	audio.SetSoundWays([&](const glm::dvec3 &sound) { return rooms.WayOf(sound); });
	audio.SetObstruction([](const glm::dvec3 &, const glm::dvec3 &sound, entt::entity)
	                     { return sound.x < 0.0 ? std::optional{std::string_view{}} : std::nullopt; });
	std::vector<Audio::SourceHandle> tones;
	for (int frame = 0; frame < 200; ++frame)
	{
		const double turn = frame / 20.0;
		const glm::dvec3 stood{4.0 * std::cos(turn), 0.0, 3.0};
		audio.SetListener(stood, glm::dquat{1.0, 0.0, 0.0, 0.0});
		audio.SetRooms(rooms.At(place.scene, stood));
		if (frame % 20 == 0)
			tones.push_back(audio.PlayStream(Tone(200.0), Bus::Voice, {-3.0, 0.0, 0.0}, kNear));
		for (std::size_t tone = 0; tone < tones.size(); ++tone)
		{
			audio.SetPosition(
			    tones[tone], {4.0 * std::sin(turn + static_cast<double>(tone)), 0.0, 2.9});
			audio.SetOcclusion(tones[tone], 1.0f);
		}
		Open(place.scene, place.door, static_cast<float>(0.5 + 0.5 * std::sin(turn)));
		audio.Update();
		std::this_thread::sleep_for(std::chrono::milliseconds(4));
	}
	CHECK(audio.Problems() == 0);
}


TEST_CASE(
    "Rooms: the test content's corridor and lounge ring as two places, and the door is crossed with no "
    "step")
{
	Vfs::FileSystem content;
	content.AddMount({"content", JETTISON_TEST_CONTENT_DIR, false});
	Jobs::IoWorker worker;
	Resource::ResourceManager resources{content, worker, {.hotReload = false, .pollInterval = {}}};
	Animation::RegisterRigLoader(resources);
	Scene::Scene authored{&resources};
	REQUIRE(authored.Load(content, "scene/two-rooms.yaml"));
	entt::registry &scene = authored.Registry();
	Scene::SceneUpdateSystem{&resources}.Update(scene, 0.0f);
	Audio::Rooms rooms = RoomsIn(content);

	// A clap in each: bare metal rings on, where a carpet and cushions do not.
	const glm::dvec3 corridor{0.0, 1.62, 6.0};
	const glm::dvec3 lounge{-1.5, 1.62, -4.0};
	const glm::dvec3 ahead{0.0, 0.0, -1.5};
	CHECK(ShareOf(rooms.At(scene, corridor), "corridor") == 1.0f);
	CHECK(ShareOf(rooms.At(scene, lounge), "lounge") == 1.0f);
	const double bare = DecayAt(RingFrom(rooms, scene, corridor + ahead, corridor), 1000.0);
	const double cushioned = DecayAt(RingFrom(rooms, scene, lounge + ahead, lounge), 1000.0);
	CHECK(bare == doctest::Approx(1.05).epsilon(0.05));
	CHECK(cushioned == doctest::Approx(0.7).epsilon(0.05));

	// Through the door at a stroll, by the numbers: a millimetre changes none of them by more than a
	// hair.
	const glm::dvec3 voice{0.6, 1.5, 3.0};
	const auto at = [](double along) { return glm::dvec3{0.1, 1.62, along}; };
	double share = 0.0;
	double ring = 0.0;
	double metres = 0.0;
	double toward = 0.0;
	std::array<double, 4> before{};
	std::optional<Audio::SoundWay> wayBefore;
	for (int step = 0; step <= 5000; ++step)
	{
		const glm::dvec3 place = at(2.5 - step / 1000.0);
		const Audio::SoundWay way = HeardFrom(rooms, scene, voice, place);
		const auto heard = rooms.At(scene, place);
		const std::array<double, 4> now{
		    ShareOf(heard, "corridor"), ShareOf(heard, "lounge"), ThroughOf(heard, "corridor"),
		    ThroughOf(heard, "lounge")};
		if (wayBefore)
		{
			share = std::max({share, std::abs(now[0] - before[0]), std::abs(now[1] - before[1])});
			ring = std::max({ring, std::abs(now[2] - before[2]), std::abs(now[3] - before[3])});
			metres = std::max(metres, std::abs(way.metres - wayBefore->metres));
			toward = std::max(toward, glm::distance(way.toward, wayBefore->toward));
		}
		before = now;
		wayBefore = way;
	}
	CHECK(share < 0.002);
	CHECK(ring < 0.002);
	CHECK(metres < 0.0015);
	CHECK(toward < 0.0015);

	// And in the mix, of a low tone in the corridor: nothing clicks.
	Listener walker{rooms, scene};
	walker.HearByDoors();
	const glm::dvec3 beside{0.1, 1.62, 3.0};
	walker.Stand(beside);
	walker.system.audio.PlayStream(Tone(200.0), Bus::Effects, voice, kNear);
	walker.Hear(180, beside);
	const float loudest = Roughest(walker.Hear(60, beside));
	const std::vector<float> walk = walker.system.Hear(
	    300, [&](int frame) { walker.Stand(beside + glm::dvec3{0.0, 0.0, -frame / 50.0}); });
	CHECK(Roughest(walk) < 2.5f * loudest);
}


TEST_CASE("Ways benchmark: 64 sounds in a level of 30 rooms" * doctest::skip())
{
	// Six by five rooms, a door to each neighbour, 49 in all, and one out of doors. No two alike meet
	// by their corners, which would make them one.
	Audio::Rooms rooms = RoomsOf(
	    {{"a", "seconds: 1\n"}, {"b", "seconds: 1\n"}, {"c", "seconds: 1\n"}, {"d", "seconds: 1\n"}});
	entt::registry scene;
	for (int x = 0; x < 6; ++x)
		for (int z = 0; z < 5; ++z)
		{
			const glm::dvec3 middle{5.0 * x, 0.0, 5.0 * z};
			Box(scene, std::string(1, static_cast<char>('a' + x % 2 + 2 * (z % 2))), middle,
			    {2.4, 1.5, 2.4});
			if (x < 5)
				Door(scene, middle + glm::dvec3{2.5, 0.0, 1.0}, {0.2, 1.1, 0.45});
			if (z < 4)
				Door(scene, middle + glm::dvec3{1.0, 0.0, 2.5}, {0.45, 1.1, 0.2});
		}
	Door(scene, {-2.5, 0.0, 0.0}, {0.2, 1.1, 0.45});
	const glm::dvec3 stood{10.5, 0.0, 9.5};
	std::printf("%-28s %10s %14s\n", "", "At us", "64 ways us");
	for (const int where : {0, 1, 2})
	{
		double heard = std::numeric_limits<double>::max();
		double ways = std::numeric_limits<double>::max();
		std::size_t through = 0;
		for (int run = 0; run < 1000; ++run)
		{
			using Clock = std::chrono::steady_clock;
			using Microseconds = std::chrono::duration<double, std::micro>;
			const Clock::time_point begin = Clock::now();
			(void)rooms.At(scene, stood);
			const Clock::time_point found = Clock::now();
			through = 0;
			for (int sound = 0; sound < 64; ++sound)
			{
				const double along = sound + 0.01 * run;
				const glm::dvec3 next{15.0 + 2.0 * std::sin(along), 0.0, 10.0 + 2.0 * std::cos(along)};
				const glm::dvec3 any{
				    12.5 + 14.0 * std::sin(along), 0.0, 10.0 + 11.0 * std::cos(2.3 * along)};
				through += rooms.WayOf(
				                    where == 0   ? stood
				                    : where == 1 ? next
				                                 : any)
				                   .has_value()
				               ? 1
				               : 0;
			}
			const Clock::time_point asked = Clock::now();
			heard = std::min(heard, Microseconds{found - begin}.count());
			ways = std::min(ways, Microseconds{asked - found}.count());
		}
		std::printf(
		    "%-28s %10.1f %14.1f  (%zu by doors)\n",
		    where == 0   ? "in the listener's room"
		    : where == 1 ? "in the next"
		                 : "all over",
		    heard, ways, through);
	}

	// The whole of it: an update and 10 ms of mix, each sound straight and by its way.
	std::printf("%-28s %10s %14s\n", "all over", "update us", "mix 10 ms us");
	for (const bool byDoors : {false, true})
	{
		Listener listener{rooms, scene};
		if (byDoors)
			listener.HearByDoors();
		AudioSystem &audio = listener.system.audio;
		audio.SetRoomsVolume(0.0f);
		listener.Stand(stood);
		std::vector<Audio::SourceHandle> sources;
		for (int sound = 0; sound < 64; ++sound)
			sources.push_back(audio.PlayStream(
			    std::make_shared<Feed>([](std::uint64_t frame)
			                           { return frame % 100 < 50 ? 0.01f : -0.01f; }),
			    Bus::Effects, stood, kNear));
		std::vector<float> buffer(std::size_t{2} * Audio::kMixRate / 100);
		double update = std::numeric_limits<double>::max();
		double mix = std::numeric_limits<double>::max();
		for (int run = 0; run < 1000; ++run)
		{
			using Clock = std::chrono::steady_clock;
			using Microseconds = std::chrono::duration<double, std::micro>;
			for (std::size_t sound = 0; sound < sources.size(); ++sound)
			{
				const double along = static_cast<double>(sound) + 0.01 * run;
				audio.SetPosition(
				    sources[sound],
				    {12.5 + 14.0 * std::sin(along), 0.0, 10.0 + 11.0 * std::cos(2.3 * along)});
			}
			listener.Stand(stood);
			const Clock::time_point begin = Clock::now();
			audio.Update();
			const Clock::time_point updated = Clock::now();
			audio.Mix(buffer);
			const Clock::time_point mixed = Clock::now();
			update = std::min(update, Microseconds{updated - begin}.count());
			mix = std::min(mix, Microseconds{mixed - updated}.count());
		}
		std::printf("%-28s %10.1f %14.1f\n", byDoors ? "  by their ways" : "  straight", update, mix);
	}
}


namespace
{
// A room of plain walls, that take as much of every pitch, with a door out of its far end, which is
// what has it be a room with walls.
struct Walled
{
	explicit Walled(const glm::dvec3 &halfOf, const std::string &definition = "seconds: 1\n")
	    : half{halfOf}, rooms{RoomsOf(
	                        {{"plain", "walls: plain\n" + definition}}, nullptr,
	                        {{"plain", "absorbs: {low: 0.19, middle: 0.19, high: 0.19}\n"}})}
	{
		Box(scene, "plain", glm::dvec3{0.0}, half);
		door = Door(scene, {0.9 * half.x, 0.0, half.z}, {0.1 * half.x, 0.5 * half.y, 0.1});
	}

	glm::dvec3 half;
	Audio::Rooms rooms;
	entt::registry scene;
	entt::entity door{entt::null};
};


// By how many frames each wall's image of a sound is later than it, by -x, +x, -y, +y, -z and +z, and
// from how far off to the right it comes.
struct Image
{
	double frames;
	double metres;
	double right;
};
std::array<Image, 6> ImagesOf(
    const glm::dvec3 &half, const glm::dvec3 &sound, const glm::dvec3 &listener)
{
	std::array<Image, 6> images{};
	for (std::size_t wall = 0; wall < images.size(); ++wall)
	{
		const auto axis = static_cast<glm::length_t>(wall / 2);
		glm::dvec3 image = sound;
		image[axis] = (wall % 2 == 0 ? -2.0 : 2.0) * half[axis] - sound[axis];
		const double metres = glm::distance(image, listener);
		images[wall] = {
		    (metres - glm::distance(sound, listener)) / 343.0 * kRate, metres,
		    (image.x - listener.x) / metres};
	}
	return images;
}


struct Heard
{
	std::vector<float> with;
	std::vector<float> without;
	std::vector<float> dry;
};


// A sound in a room with its first reflections and without them, and with no room.
Heard HeardIn(
    Walled &room, const std::function<std::shared_ptr<Feed>()> &feed, const glm::dvec3 &sound,
    const glm::dvec3 &listener, int frames, const std::vector<Audio::DuckRule> &rules = {},
    const std::function<void(AudioSystem &, Audio::SourceHandle)> &set = {})
{
	const auto mixed = [&](bool rooms, std::size_t most)
	{
		Listener heard{room.rooms, room.scene, rules};
		heard.system.audio.SetReflected(most);
		if (rooms)
			heard.Stand(listener);
		else
			heard.system.audio.SetListener(listener, glm::dquat{1.0, 0.0, 0.0, 0.0});
		const Audio::SourceHandle source =
		    heard.system.audio.PlayStream(feed(), Bus::Effects, sound, kNear);
		if (set)
			set(heard.system.audio, source);
		return rooms ? heard.Hear(frames, listener) : heard.system.Hear(frames);
	};
	return {mixed(true, Audio::kMostReflected), mixed(true, 0), mixed(false, 0)};
}


std::vector<float> Less(std::vector<float> a, const std::vector<float> &b)
{
	for (std::size_t at = 0; at < a.size(); ++at)
		a[at] -= b[at];
	return a;
}
} // namespace


TEST_CASE("Walls: a click comes back from each to the sample, from its side and as far as it goes")
{
	Walled room{{4.0, 1.4, 6.0}};
	const glm::dvec3 listener{-1.1, 0.2, 2.0};
	const glm::dvec3 sound{0.7, -0.35, -1.3};
	const std::vector<Audio::DuckRule> rules{{.lower = {Bus::Effects}}};
	for (const std::vector<Audio::DuckRule> &with : {std::vector<Audio::DuckRule>{}, rules})
	{
		const Heard heard = HeardIn(room, Click, sound, listener, 30, with);
		const std::vector<float> back = Less(heard.with, heard.without);
		const std::size_t first = FirstHeard(heard.dry);
		std::array<double, 6> levels{};
		const std::array<Image, 6> images = ImagesOf(room.half, sound, listener);
		for (std::size_t wall = 0; wall < images.size(); ++wall)
		{
			CAPTURE(wall);
			const double due = static_cast<double>(first) + images[wall].frames;
			double middle = 0.0;
			std::array<double, 2> sides{};
			for (auto frame = static_cast<std::size_t>(due) - 8;
			     frame < static_cast<std::size_t>(due) + 9; ++frame)
				for (std::size_t channel = 0; channel < 2; ++channel)
				{
					const double sample = double{back[2 * frame + channel]};
					if (std::abs(sample) < 0.02 * double{Loudest(back)})
						continue;
					middle += sample * static_cast<double>(frame);
					sides[channel] += sample;
				}
			CHECK(std::abs(middle / (sides[0] + sides[1]) - due) < 0.5);
			levels[wall] = std::hypot(sides[0], sides[1]) * images[wall].metres;
			const double turn = (images[wall].right + 1.0) * std::numbers::pi / 4.0;
			CHECK(std::atan2(sides[1], sides[0]) == doctest::Approx(turn).epsilon(0.03));
		}
		for (const double level : levels)
			CHECK(level == doctest::Approx(levels[0]).epsilon(0.05));
	}
}


TEST_CASE(
    "Walls: a place is as loud with its first reflections as with none, wherever one stands in it")
{
	for (const glm::dvec3 &half :
	     {glm::dvec3{1.2, 1.2, 1.2}, glm::dvec3{2.0, 1.3, 2.5}, glm::dvec3{4.0, 1.5, 6.0},
	      glm::dvec3{12.0, 4.0, 20.0}})
	{
		Walled room{half};
		for (const auto &[sound, listener] :
		     {std::pair{glm::dvec3{0.0}, glm::dvec3{0.0}},
		      std::pair{glm::dvec3{0.0, 0.0, -0.5}, glm::dvec3{0.0, 0.0, 0.5}},
		      std::pair{glm::dvec3{-0.95, 0.1, 0.3}, glm::dvec3{-0.8, 0.0, -0.4}},
		      std::pair{glm::dvec3{0.5, -0.4, 0.8}, glm::dvec3{-0.3, 0.2, -0.7}}})
		{
			const Heard heard = HeardIn(room, Click, sound * half, listener * half, 120);
			const double with = Energy(Less(heard.with, heard.dry));
			const double without = Energy(Less(heard.without, heard.dry));
			const double back = Energy(Less(heard.with, heard.without));
			CAPTURE(half.x);
			CAPTURE(sound.z);
			MESSAGE(
			    "x ", half.x, " z ", sound.z, ": the place by ", Decibels(with / without),
			    " dB, all by ", Decibels(Energy(heard.with) / Energy(heard.without)),
			    "; ring under the sound ", Decibels(without / Energy(heard.dry)), ", what changed ",
			    Decibels(back / Energy(heard.dry)));
			CHECK(std::abs(Decibels(with / without)) < 1.5);
		}
	}
}


TEST_CASE("Walls: of nine sounds the loudest eight are given back, and a louder one takes a place")
{
	Walled room{{6.0, 2.0, 8.0}};
	Listener heard{room.rooms, room.scene};
	AudioSystem &audio = heard.system.audio;
	const glm::dvec3 stood{0.5, 0.0, 1.0};
	std::vector<Audio::SourceHandle> tones;
	for (int tone = 0; tone < 9; ++tone)
		tones.push_back(
		    audio.PlayStream(Tone(200.0), Bus::Effects, {tone * 0.5 - 2.0, 0.0, -1.0}, kNear));
	const auto loud = [&](std::size_t tone, float volume) { audio.SetVolume(tones[tone], volume); };
	for (std::size_t tone = 0; tone < tones.size(); ++tone)
		loud(tone, 0.2f);
	loud(8, 0.05f);
	heard.Hear(120, stood);
	CHECK(audio.Counters().ringing == 9);
	CHECK(audio.Counters().reflected == Audio::kMostReflected);

	// One comes for a place and one loses it, and the last of what has gone is still on its way.
	const auto swap = [&](int frame)
	{
		heard.Stand(stood);
		const bool up = frame / 30 % 2 == 0;
		loud(8, up ? 0.2f : 0.05f);
		loud(3, up ? 0.05f : 0.2f);
	};
	const float swapped = Roughest(heard.system.Hear(240, swap));
	CHECK(audio.Counters().reflected == Audio::kMostReflected);

	// Fewer, none and all again, as a player sets it.
	std::size_t most = 0;
	const float steady = Roughest(heard.Hear(60, stood));
	const std::vector<float> set = heard.system.Hear(
	    240,
	    [&](int frame)
	    {
		    heard.Stand(stood);
		    most = std::array<std::size_t, 4>{2, 0, 8, 5}[static_cast<std::size_t>(frame / 20 % 4)];
		    audio.SetReflected(most);
	    });
	CHECK(audio.Counters().reflected == most);

	// As rough as the volumes make it, and as loud as the tones are together with and without.
	audio.SetReflected(0);
	heard.Hear(120, stood);
	const float bare = Roughest(heard.Hear(60, stood));
	CHECK(Roughest(set) < 1.5f * std::max(steady, bare));
	CHECK(swapped < 1.5f * Roughest(heard.system.Hear(240, swap)));
	for (const Audio::SourceHandle tone : tones)
		audio.Stop(tone);
	heard.Hear(1, stood);
	CHECK(audio.Counters().reflected == 0);
}


TEST_CASE("Walls: a sound that is over still comes back, and one started over it comes back whole")
{
	// A click of a tenth of a millisecond, cut with its sound 17 ms on; from the far wall it comes
	// after 90.
	Walled room{{10.0, 3.0, 16.0}};
	const glm::dvec3 stood{0.0, 0.0, 0.0};
	const glm::dvec3 sound{0.3, 0.0, -0.5};
	const auto clicks = [&](std::size_t most)
	{
		Listener heard{room.rooms, room.scene};
		heard.system.audio.SetReflected(most);
		std::vector<Audio::SourceHandle> gone;
		return heard.system.Hear(
		    40,
		    [&](int frame)
		    {
			    heard.Stand(stood);
			    for (const Audio::SourceHandle source : gone)
				    heard.system.audio.Stop(source);
			    gone.clear();
			    if (frame < 20)
				    gone.push_back(heard.system.audio.PlayStream(Click(), Bus::Effects, sound, kNear));
		    });
	};
	const std::vector<float> back = Less(clicks(8), clicks(0));
	const std::array<Image, 6> images = ImagesOf(room.half, sound, stood);

	// One a frame of the picture, for as long as there are voices: a dozen, each a hall's length.
	for (const std::size_t frame : std::array<std::size_t, 4>{0, 1, 4, 7})
	{
		CAPTURE(frame);
		const auto due = frame * kFrame + 4 + static_cast<std::size_t>(images[4].frames);
		CHECK(Loudest(std::span{back}.subspan(2 * (due - 3), 14)) > 0.005f);
	}
}


TEST_CASE("Walls: no step as one walks or runs by them, turns, is cut elsewhere or goes round a bend")
{
	// Two boxes of one place, about a corner.
	Audio::Rooms rooms = RoomsOf({{"plain", "seconds: 1\n"}});
	entt::registry scene;
	Box(scene, "plain", glm::dvec3{0.0}, {2.0, 1.4, 15.0});
	Box(scene, "plain", {8.0, 0.0, 13.0}, {6.0, 1.4, 2.0});
	Door(scene, {0.0, 0.0, -15.0}, {0.5, 1.0, 0.1});
	const auto roughOf = [&](std::size_t most)
	{
		Listener heard{rooms, scene};
		AudioSystem &audio = heard.system.audio;
		audio.SetReflected(most);
		const glm::dvec3 from{0.8, 0.2, -12.0};
		const Audio::SourceHandle tone =
		    audio.PlayStream(Tone(150.0), Bus::Effects, {-0.5, 0.0, -10.0}, {.minDistance = 40.0f});
		heard.Hear(240, from);
		CHECK(audio.Counters().reflected == (most > 0 ? 1 : 0));
		const auto stand = [&](const glm::dvec3 &place, double turn)
		{
			audio.SetListener(place, glm::angleAxis(turn, glm::dvec3{0.0, 1.0, 0.0}));
			audio.SetRooms(rooms.At(scene, place));
		};
		const auto along = [&](double speed)
		{
			return Roughest(heard.system.Hear(
			    static_cast<int>(60.0 * 24.0 / speed),
			    [&](int frame) { stand(from + glm::dvec3{0.0, 0.0, speed * frame / 60.0}, 0.0); }));
		};
		const float walked = along(1.5);
		const float run = along(10.0);
		const float bend = Roughest(heard.system.Hear(
		    240, [&](int frame) { stand({0.8 + frame / 20.0, 0.2, 12.5}, frame / 60.0); }));
		const float flown = Roughest(heard.system.Hear(
		    240,
		    [&](int frame)
		    {
			    stand(from, 0.0);
			    audio.SetPosition(tone, {1.5 * std::sin(frame / 9.0), 0.0, frame / 12.0 - 8.0});
		    }));
		const float cut = Roughest(heard.system.Hear(
		    120,
		    [&](int frame) { stand(frame / 30 % 2 == 0 ? from : glm::dvec3{-1.0, 0.0, 9.0}, 0.0); }));
		return std::array{walked, run, bend, flown, cut};
	};
	const auto with = roughOf(Audio::kMostReflected);
	const auto without = roughOf(0);
	for (std::size_t way = 0; way < with.size(); ++way)
	{
		CAPTURE(way);
		CHECK(with[way] < 1.5f * without[way]);
	}
}


TEST_CASE("Walls: only what is in the listener's room is given back, by as much of it as is there")
{
	Audio::Rooms rooms = RoomsOf(kHall);
	const glm::dvec3 near{0.0, 0.0, 0.0};
	const glm::dvec3 next{9.0, 0.0, 0.0};
	const auto mixed = [&](std::size_t most, const std::function<void(entt::registry &)> &build,
	                       const glm::dvec3 &sound, std::size_t &reflected, float share = 1.0f)
	{
		entt::registry scene;
		build(scene);
		Listener heard{rooms, scene};
		heard.HearByDoors();
		heard.system.audio.SetReflected(most);
		heard.Stand(near);
		const Audio::SourceHandle source =
		    heard.system.audio.PlayStream(Tone(300.0), Bus::Effects, sound, kNear);
		heard.system.audio.SetRoomShare(source, share);
		const std::vector<float> all = heard.Hear(60, near);
		reflected = heard.system.audio.Counters().reflected;
		return all;
	};
	const auto twoRooms = [](entt::registry &scene)
	{
		Box(scene, "hall", glm::dvec3{0.0}, {5.0, 3.0, 5.0});
		Box(scene, "shop", {10.0, 0.0, 0.0}, {5.0, 3.0, 5.0});
		Door(scene, {5.0, 0.0, 1.0}, {0.2, 1.1, 0.5});
	};

	// With no door a place is taken to have no walls, as a wood has none.
	const auto noDoor = [](entt::registry &scene)
	{ Box(scene, "hall", glm::dvec3{0.0}, {5.0, 3.0, 5.0}); };
	const auto noRoom = [](entt::registry &) {};
	std::size_t with = 0;
	std::size_t without = 0;
	CHECK(mixed(8, twoRooms, next, with) == mixed(0, twoRooms, next, without));
	CHECK(with == 0);
	CHECK(mixed(8, noDoor, {1.0, 0.0, 0.0}, with) == mixed(0, noDoor, {1.0, 0.0, 0.0}, without));
	CHECK(with == 0);
	CHECK(mixed(8, noRoom, {1.0, 0.0, 0.0}, with) == mixed(0, noRoom, {1.0, 0.0, 0.0}, without));
	CHECK(with == 0);
	CHECK(
	    mixed(8, twoRooms, {1.0, 0.0, 0.0}, with, 0.0f) ==
	    mixed(0, twoRooms, {1.0, 0.0, 0.0}, without, 0.0f));
	CHECK(with == 0);
	CHECK(mixed(8, twoRooms, {1.0, 0.0, 0.0}, with) != mixed(0, twoRooms, {1.0, 0.0, 0.0}, without));
	CHECK(with == 1);
	CHECK(without == 0);

	// Carried out through the door, and the listener after it: no step.
	entt::registry scene;
	twoRooms(scene);
	Listener heard{rooms, scene};
	heard.HearByDoors();
	const glm::dvec3 stood{2.0, 0.0, 1.0};
	heard.Stand(stood);
	const Audio::SourceHandle carried =
	    heard.system.audio.PlayStream(Tone(200.0), Bus::Effects, {3.0, 0.0, 1.0}, kNear);
	heard.Hear(180, stood);
	const float steady = Roughest(heard.Hear(60, stood));
	const std::vector<float> out = heard.system.Hear(
	    360,
	    [&](int frame)
	    {
		    heard.Stand(stood + glm::dvec3{std::max(frame - 120, 0) / 60.0, 0.0, 0.0});
		    heard.system.audio.SetPosition(carried, {3.0 + frame / 60.0, 0.0, 1.0});
	    });
	CHECK(Roughest(out) < 1.5f * steady);
}


TEST_CASE("Walls: what stands about the listener is their box, but for its mouths, doors and bends")
{
	Audio::Rooms rooms = RoomsOf(
	    {{"hall", "walls: hard\nfloor: soft\nseconds: 1\n"}}, nullptr,
	    {{"hard", "absorbs: {low: 0.1, middle: 0.2, high: 0.3}\n"},
	     {"soft", "absorbs: {low: 0.4, middle: 0.5, high: 0.6}\n"}});
	entt::registry scene;
	const glm::dmat4 ship = glm::rotate(
	    glm::translate(glm::dmat4{1.0}, glm::dvec3{4.0e7, 0.0, 1.0e7}), 0.7,
	    glm::normalize(glm::dvec3{1.0, 2.0, 3.0}));
	const entt::entity bent = Box(scene, "hall", glm::dvec3{0.0}, {2.0, 1.5, 10.0}, 1.0f, ship);
	scene.get<Scene::RoomComponent>(bent).mouths = {"-z"};
	Box(scene, "hall", {6.0, 0.0, 8.0}, {4.0, 1.5, 2.0}, 1.0f, ship);
	const entt::entity door = Door(scene, {-2.0, 0.0, 0.0}, {0.1, 1.0, 0.5}, ship);
	const auto taken = [&](const glm::dvec3 &place)
	{
		const auto heard = rooms.At(scene, glm::dvec3{ship * glm::dvec4{place, 1.0}});
		REQUIRE(heard.front().walls);
		const Audio::RoomWalls &walls = *heard.front().walls;
		std::array<float, 6> middle{};
		for (std::size_t wall = 0; wall < middle.size(); ++wall)
			middle[wall] = walls.absorbs[wall].middle;
		return middle;
	};
	using Sides = std::array<float, 6>;
	CHECK(taken({0.0, 0.0, -5.0}) == Sides{0.2f, 0.2f, 0.5f, 0.2f, 1.0f, 0.2f});

	// Before the door, and with it shut and half open; and where the bend goes off.
	CHECK(taken({0.0, 0.0, 0.0}) == Sides{1.0f, 0.2f, 0.5f, 0.2f, 1.0f, 0.2f});
	Open(scene, door, 0.0f);
	CHECK(taken({0.0, 0.0, 0.0}) == Sides{0.2f, 0.2f, 0.5f, 0.2f, 1.0f, 0.2f});
	Open(scene, door, 0.5f);
	CHECK(taken({0.0, 0.0, 0.0})[0] == doctest::Approx(0.6f));
	CHECK(taken({0.0, 0.0, 8.0}) == Sides{0.2f, 1.0f, 0.5f, 0.2f, 1.0f, 0.2f});
	const auto heard = rooms.At(scene, glm::dvec3{ship * glm::dvec4{7.0, 0.0, 8.0, 1.0}});
	REQUIRE(heard.front().walls);
	CHECK(heard.front().walls->half.x == doctest::Approx(4.0));
}


TEST_CASE("Walls: no pitch stands out of a place for them, though one stands in the very middle of it")
{
	// How much of a click's sound is a repeat of itself so many frames later, 1 being all of it: what a
	// tin pipe has much of. Summed to one speaker, where it is worst.
	const auto repeats = [](const std::vector<float> &stereo)
	{
		std::vector<double> mono(4800);
		for (std::size_t at = 0; at < mono.size(); ++at)
			mono[at] = double{stereo[2 * at]} + double{stereo[2 * at + 1]};
		const auto by = [&](std::size_t lag)
		{
			double sum = 0.0;
			for (std::size_t at = lag; at < mono.size(); ++at)
				sum += mono[at] * mono[at - lag];
			return sum;
		};
		double most = 0.0;
		for (std::size_t lag = 24; lag < 960; ++lag)
			most = std::max(most, std::abs(by(lag)));
		return most / by(0);
	};
	double worst = 0.0;
	for (const glm::dvec3 &half :
	     {glm::dvec3{1.2, 1.2, 1.2}, glm::dvec3{2.0, 1.3, 2.5}, glm::dvec3{1.5, 1.5, 8.0}})
	{
		Walled room{half};
		for (const double off : {0.0, 0.25, 0.5, 0.8})
		{
			const glm::dvec3 way = glm::dvec3{0.0, 0.0, off} * half;
			worst = std::max(worst, repeats(HeardIn(room, Click, -way, way, 6).with));
		}
	}
	MESSAGE("the most of a click that is a repeat of itself: ", worst);

	// A bare wall by the sound's side would by itself be 0.5.
	CHECK(worst < 0.5);
}


TEST_CASE("Walls: what comes back is as its bus is, muted, muffled or lowered by a rule")
{
	Walled room{{4.0, 1.5, 6.0}};
	const auto back = [&](const std::vector<Audio::DuckRule> &rules, float volume, float muffle)
	{
		const auto mixed = [&](std::size_t most)
		{
			Listener heard{room.rooms, room.scene, rules};
			AudioSystem &audio = heard.system.audio;
			audio.SetReflected(most);
			audio.SetBusVolume(Bus::Effects, volume);
			audio.SetBusMuffle(Bus::Effects, muffle);
			const glm::dvec3 stood{1.0, 0.0, 2.0};
			heard.Stand(stood);
			audio.PlayStream(Tone(3000.0), Bus::Effects, {-1.0, 0.0, 0.0}, kNear);
			const Audio::SourceHandle voice =
			    audio.PlayStream(Tone(700.0), Bus::Voice, {-1.0, 0.0, 0.0}, kNear);
			audio.SetRoomShare(voice, 0.0f);
			heard.Hear(120, stood);
			CHECK(audio.Counters().reflected == (most > 0 && volume > 0.0f ? 1 : 0));
			return heard.Hear(30, stood);
		};
		return Level(Less(mixed(8), mixed(0)), 3000.0);
	};
	const double open = back({}, 1.0f, 0.0f);
	CHECK(open > 0.002);
	CHECK(back({}, 0.0f, 0.0f) == 0.0);
	CHECK(back({}, 0.5f, 0.0f) == doctest::Approx(0.5 * open).epsilon(0.05));
	CHECK(back({}, 1.0f, 1.0f) < 0.2 * open);
	CHECK(
	    back({{.lower = {Bus::Effects}, .decibels = 12.0f, .ring = 6.0f}}, 1.0f, 0.0f) ==
	    doctest::Approx(0.251 * open).epsilon(0.05));
}


TEST_CASE("Walls: sounds come, go and change places, and doors open, as a device's thread mixes")
{
	Audio::Rooms rooms = RoomsOf(kHall);
	TwoRooms place;
	const Vfs::FileSystem files;
	AudioSystem audio{
	    files, {.output = Audio::Output::Null, .duckRules = {{.lower = {Bus::Effects}, .ring = 6.0f}}}};
	audio.SetRoomWays([&](const glm::dvec3 &sound, std::uint64_t before)
	                  { return rooms.WayFrom(sound, before); });
	audio.SetSoundWays([&](const glm::dvec3 &sound) { return rooms.WayOf(sound); });
	std::vector<Audio::SourceHandle> tones;
	std::size_t most = 0;
	for (int frame = 0; frame < 200; ++frame)
	{
		const double turn = frame / 20.0;
		const glm::dvec3 stood{4.0 * std::cos(turn), 0.0, 3.0};
		audio.SetListener(stood, glm::dquat{1.0, 0.0, 0.0, 0.0});
		audio.SetRooms(rooms.At(place.scene, stood));
		tones.push_back(audio.PlayStream(
		    Tone(200.0), frame % 2 == 0 ? Bus::Voice : Bus::Effects,
		    {4.0 * std::sin(turn + frame), 0.0, 2.0}, kNear));
		if (tones.size() > 14)
		{
			audio.Stop(tones.front(), frame % 3 == 0 ? 0.02f : 0.0f);
			tones.erase(tones.begin());
		}
		for (std::size_t tone = 0; tone < tones.size(); ++tone)
			audio.SetPosition(
			    tones[tone], {4.0 * std::sin(turn + static_cast<double>(tone)), 0.0, 2.9});
		audio.SetReflected(static_cast<std::size_t>(frame / 25 % 3 * 4));
		Open(place.scene, place.door, static_cast<float>(0.5 + 0.5 * std::sin(turn)));
		audio.Update();
		most = std::max(most, audio.Counters().reflected);
		std::this_thread::sleep_for(std::chrono::milliseconds(4));
	}
	CHECK(most > 0);
	CHECK(audio.Problems() == 0);
}


TEST_CASE("Walls benchmark: the first reflections of 40 sounds in a room" * doctest::skip())
{
	Walled room{{4.0, 1.5, 6.0}};
	std::printf("%-28s %10s %14s\n", "", "update us", "mix 10 ms us");
	for (const bool walks : {false, true})
		for (const std::size_t most : std::array<std::size_t, 4>{0, 1, 2, 8})
		{
			Listener listener{room.rooms, room.scene};
			AudioSystem &audio = listener.system.audio;
			audio.SetReflected(most);
			const glm::dvec3 stood{1.0, 0.0, -4.0};
			listener.Stand(stood);
			for (int sound = 0; sound < 40; ++sound)
				audio.PlayStream(
				    std::make_shared<Feed>([](std::uint64_t frame)
				                           { return frame % 100 < 50 ? 0.01f : -0.01f; }),
				    Bus::Effects, {std::sin(sound) * 3.0, 0.0, std::cos(sound) * 5.0}, kNear);
			std::vector<float> buffer(std::size_t{2} * Audio::kMixRate / 100);
			double update = std::numeric_limits<double>::max();
			double mix = std::numeric_limits<double>::max();
			for (int run = 0; run < 3000; ++run)
			{
				using Clock = std::chrono::steady_clock;
				using Microseconds = std::chrono::duration<double, std::micro>;
				listener.Stand(stood + glm::dvec3{0.0, 0.0, walks ? 1.5 * run / 600.0 : 0.0});
				const Clock::time_point begin = Clock::now();
				audio.Update();
				const Clock::time_point updated = Clock::now();
				audio.Mix(buffer);
				const Clock::time_point mixed = Clock::now();
				update = std::min(update, Microseconds{updated - begin}.count());
				mix = std::min(mix, Microseconds{mixed - updated}.count());
			}
			std::printf(
			    "%zu given back, %-14s %10.1f %14.1f\n", most, walks ? "walked by" : "stood by", update,
			    mix);
		}
}


namespace
{
const Audio::HelmetSound kHelmet{
    .shellDecibels = 10.0f,
    .shellMuffle = 0.5f,
    .amount = 0.8f,
    .modes = {{.hertz = 600.0f, .seconds = 0.04f}, {.hertz = 1100.0f, .seconds = 0.03f}}};

const Audio::HelmetSound kVisor{
    .shellDecibels = 4.0f, .shellMuffle = 0.1f, .amount = 0.3f, .modes = {}};


// The rooms and the frame of a vessel, 10 m by 6 by 4, with a cabin and a hold and a door between.
Audio::Rooms VesselRooms()
{
	const Test::Scratch scratch{"structure-tests"};
	Vfs::FileSystem mounted;
	mounted.AddMount({"scratch", scratch.Directory(), false});
	scratch.Put("defs/rooms/cabin.yaml", "version: 1\nseconds: 0.3\n");
	scratch.Put("defs/rooms/hold.yaml", "version: 1\nseconds: 0.8\n");
	scratch.Put(
	    "defs/structures/frame.yaml",
	    "version: 1\namount: 0.5\nbelow: 250\n"
	    "modes: [{hertz: 60, seconds: 0.5, decibels: 6}, {hertz: 140, seconds: 0.2}]\n");
	scratch.Put("defs/structures/tin.yaml", "version: 1\namount: 0.4\nbelow: 400\n");
	return RoomsIn(mounted);
}


struct Vessel
{
	explicit Vessel(
	    entt::registry &scene, const glm::dvec3 &at = {}, const std::string &sound = "frame")
	    : structure{scene.create()}
	{
		scene.emplace<Scene::StructureComponent>(structure, sound);
		cabin = Box(scene, "cabin", at, {2.0, 1.5, 2.0});
		hold = Box(scene, "hold", at + glm::dvec3{6.0, 0.0, 0.0}, {4.0, 1.5, 2.0});
		door = Door(scene, at + glm::dvec3{2.0, 0.0, 0.0}, {0.2, 1.0, 0.5});
		for (const entt::entity part : {cabin, hold, door})
			scene.emplace<Scene::ParentComponent>(part, structure);
	}

	entt::entity structure;
	entt::entity cabin{entt::null};
	entt::entity hold{entt::null};
	entt::entity door{entt::null};
};


// What is heard with the scene's rooms and structures about the listener, as the shell has it.
struct Aboard
{
	explicit Aboard(Audio::Rooms &heardRooms, std::vector<Audio::DuckRule> rules = {})
	    : audio{files, {.output = Audio::Output::None, .duckRules = std::move(rules), .helmets = {{"closed", kHelmet}, {"visor", kVisor}}}},
	      rooms{heardRooms}
	{
		files.AddMount({"base", JETTISON_TEST_CONTENT_DIR, false});
		audio.SetRoomWays([this](const glm::dvec3 &sound, std::uint64_t before)
		                  { return rooms.WayFrom(sound, before); });
		audio.SetSoundWays([this](const glm::dvec3 &sound) { return rooms.WayOf(sound); });
		Stand({});
	}


	void Stand(const glm::dvec3 &at)
	{
		audio.SetListener(at, glm::dquat{1.0, 0.0, 0.0, 0.0});
		audio.SetRooms(rooms.At(scene, at));
		audio.SetStructure(rooms.Structure());
	}


	std::vector<float> Hear(int frames, const std::function<void(int)> &before = {})
	{
		std::vector<float> heard(Audio::kMixChannels * kFrame * static_cast<std::size_t>(frames));
		for (int frame = 0; frame < frames; ++frame)
		{
			if (before)
				before(frame);
			audio.Update();
			REQUIRE(
			    audio.Mix(
			        std::span{heard}.subspan(
			            Audio::kMixChannels * kFrame * static_cast<std::size_t>(frame),
			            Audio::kMixChannels * kFrame)) == kFrame);
		}
		return heard;
	}


	// As it is once it has gone on for half a second.
	std::vector<float> Steady()
	{
		Hear(30);
		return Hear(30);
	}

	entt::registry scene;
	Vfs::FileSystem files;
	AudioSystem audio;
	Audio::Rooms &rooms;
};


bool Silent(std::span<const float> samples)
{
	return std::ranges::all_of(samples, [](float sample) { return sample == 0.0f; });
}


// How rough a mix may be, by one that is steady: what an ease's two ends add, a five-hundredth of the
// sound, where a step would add all of it.
float Eased(std::span<const float> steady)
{
	return Roughest(steady) + 0.002f * Loudest(steady);
}


bool SameBothSides(std::span<const float> samples)
{
	for (std::size_t at = 0; at < samples.size(); at += 2)
		if (samples[at] != samples[at + 1])
			return false;
	return true;
}
} // namespace


TEST_CASE("Structures: with a vacuum outside, what is not fixed is silent within, to the bit")
{
	Audio::Rooms rooms = VesselRooms();
	Aboard aboard{rooms};
	const Vessel vessel{aboard.scene};
	aboard.Stand({});
	const Audio::SourceHandle drill =
	    aboard.audio.PlayStream(Tone(100.0), Bus::Effects, {0.0, 3.0, 0.0}, kNear);
	const Audio::SourceHandle shot =
	    aboard.audio.Play("audio/effects/clap.wav", Bus::Effects, {0.0, 2.0, 0.0}, true, kNear);
	CHECK(Silent(aboard.Hear(60)));
	CHECK(!aboard.audio.CanBeHeard(drill));

	// Nor by an open door onto it, nor of what is hard by the wall; and as silent for whoever is out
	// there with it.
	Door(aboard.scene, {-2.0, 0.0, 0.0}, {0.2, 1.0, 0.5});
	aboard.audio.SetPosition(drill, {-2.6, 0.0, 0.0});
	aboard.Stand({});
	CHECK(Silent(aboard.Hear(60)));
	aboard.Stand({0.0, 4.0, 0.0});
	aboard.Hear(30);
	CHECK(Silent(aboard.Hear(30)));

	// Once it is bolted on it is heard; out there no more than before.
	aboard.audio.SetFixed(drill, vessel.structure, 1.0f);
	CHECK(Silent(aboard.Hear(30)));
	aboard.Stand({});
	CHECK(!Silent(aboard.Steady()));
	CHECK(aboard.audio.CanBeHeard(drill));
	CHECK(!aboard.audio.CanBeHeard(shot));

	// And let go, silent again.
	aboard.audio.SetFixed(drill, entt::null, 0.0f);
	aboard.Hear(150);
	CHECK(Silent(aboard.Hear(30)));

	// With air out there both are heard, through the wall and by the door.
	aboard.scene.emplace<Scene::AirComponent>(aboard.scene.create());
	aboard.Stand({});
	CHECK(!Silent(aboard.Steady()));
}


TEST_CASE("Structures: what is fixed is dull and as loud on both sides, wherever it is")
{
	Audio::Rooms rooms = VesselRooms();
	const auto heard =
	    [&](double hertz, const glm::dvec3 &at, const Audio::Falloff &falloff, float share)
	{
		Aboard aboard{rooms};
		const Vessel vessel{aboard.scene};
		aboard.Stand({});
		const Audio::SourceHandle tone =
		    aboard.audio.PlayStream(Tone(hertz), Bus::Effects, at, falloff);
		aboard.audio.SetFixed(tone, vessel.structure, share);
		const std::vector<float> steady = aboard.Steady();
		CHECK(SameBothSides(steady));
		return Level(steady, hertz) / 0.2;
	};
	const glm::dvec3 left{-3.0, 0.0, 0.0};
	const double low = heard(40.0, left, kNear, 1.0f);
	CHECK(low == doctest::Approx(0.5).epsilon(0.35));

	// A mode's own pitch stands out, and what is over the mark falls away.
	CHECK(20.0 * std::log10(heard(60.0, left, kNear, 1.0f) / 0.5) > 5.0);
	CHECK(20.0 * std::log10(heard(2000.0, left, kNear, 1.0f) / 0.5) < -30.0);

	// As loud from the far end and out of its own reach in air, and by half with half of it.
	CHECK(heard(40.0, {40.0, 9.0, 2.0}, kNear, 1.0f) == doctest::Approx(low).epsilon(0.001));
	CHECK(
	    heard(40.0, {40.0, 0.0, 0.0}, {1.0f, 10.0f, 1.0f}, 1.0f) ==
	    doctest::Approx(low).epsilon(0.001));
	CHECK(heard(40.0, left, kNear, 0.5f) == doctest::Approx(0.5 * low).epsilon(0.001));
}


TEST_CASE("Structures: one that nothing is fixed to is, to the bit, none")
{
	Audio::Rooms rooms = VesselRooms();
	const auto mixed = [&](bool said)
	{
		Aboard aboard{rooms, {{.lower = {Bus::Effects}, .ring = 6.0f}}};
		const Vessel vessel{aboard.scene};
		aboard.scene.emplace<Scene::AirComponent>(aboard.scene.create());
		aboard.audio.SetAir(Acoustics::AirState{});
		aboard.audio.PlayStream(Tone(300.0), Bus::Voice, {1.0, 0.0, 0.0}, kNear);
		aboard.audio.PlayStream(Tone(200.0), Bus::Effects, {5.0, 0.0, 1.0}, kNear);
		return aboard.Hear(
		    60,
		    [&](int frame)
		    {
			    aboard.Stand({0.05 * frame, 0.0, 0.0});
			    if (!said)
				    aboard.audio.SetStructure(std::nullopt);
		    });
	};
	CHECK(mixed(true) == mixed(false));
}


TEST_CASE("Structures: from one vessel to another only what comes by open doors is heard")
{
	Audio::Rooms rooms = VesselRooms();
	Aboard aboard{rooms};
	const Vessel vessel{aboard.scene};
	const Vessel other{aboard.scene, {0.0, 0.0, 6.0}, "tin"};
	aboard.Stand({});
	const Audio::SourceHandle tone =
	    aboard.audio.PlayStream(Tone(200.0), Bus::Effects, {0.0, 0.0, 6.0}, kNear);
	CHECK(Silent(aboard.Hear(30)));

	// Fixed to the other, as it is to whoever is in this one.
	aboard.audio.SetFixed(tone, other.structure, 1.0f);
	CHECK(Silent(aboard.Hear(30)));

	// A hatch from the one to the other, then shut.
	const entt::entity hatch = Door(aboard.scene, {0.0, 0.0, 3.0}, {1.4, 1.4, 1.2});
	aboard.Stand({});
	CHECK(!Silent(aboard.Steady()));
	Open(aboard.scene, hatch, 0.0f);
	aboard.Stand({});
	aboard.Hear(120);
	CHECK(Silent(aboard.Hear(30)));

	// In one vessel there is a wall between, which lets a little by.
	Open(aboard.scene, vessel.door, 0.0f);
	aboard.audio.SetPosition(tone, {6.0, 0.0, 0.0});
	aboard.Stand({});
	CHECK(!Silent(aboard.Steady()));

	// Which is which is said by where the listener is.
	CHECK(rooms.Structure()->entity == vessel.structure);
	aboard.Stand({0.0, 0.0, 6.0});
	CHECK(rooms.Structure()->entity == other.structure);
	aboard.Stand({0.0, 5.0, 0.0});
	CHECK(!rooms.Structure().has_value());
}


TEST_CASE(
    "Structures: one of no definition is none, said once, and a definition no thing can be is refused")
{
	Audio::Rooms rooms = VesselRooms();
	entt::registry scene;
	const Vessel vessel{scene, {}, "glass"};
	Test::LogCapture log;
	rooms.At(scene, {});
	rooms.At(scene, {});
	CHECK(!rooms.Structure().has_value());
	CHECK(log.Messages().size() == 1);
	CHECK(log.Contains("glass"));

	const auto refusal = [](const std::string &file, const std::string &text)
	{
		const Test::Scratch scratch{"structure-refusals"};
		Vfs::FileSystem mounted;
		mounted.AddMount({"scratch", scratch.Directory(), false});
		scratch.Put("defs/" + file + ".yaml", "version: 1\n" + text);
		Audio::RegisterStructures();
		return Test::Refusal(
		    [&]
		    {
			    Sim::DefinitionRegistry definitions{mounted};
			    definitions.Load<Audio::StructureSound>(
			        Audio::kStructureDirectory, Serialise::FormatVersion{Audio::kStructureVersion});
			    definitions.Load<Audio::HelmetSound>(
			        Audio::kHelmetDirectory, Serialise::FormatVersion{Audio::kHelmetVersion});
			    Audio::StructureSoundsOf(definitions);
			    Audio::HelmetSoundsOf(definitions);
		    });
	};
	CHECK(refusal("structures/a", "below: 5\n").starts_with("defs/structures/a: carries"));
	CHECK(Test::Contains(refusal("structures/a", "amount: -1\n"), "is heard by -1"));
	CHECK(Test::Contains(refusal("structures/a", "modes: [{hertz: .nan}]\n"), "a mode of nan hertz"));
	CHECK(Test::Contains(refusal("structures/a", "modes: [{seconds: 60}]\n"), "rings for 60 seconds"));
	CHECK(Test::Contains(refusal("structures/a", "modes: [{decibels: 90}]\n"), "of 90 decibels"));
	CHECK(Test::Contains(refusal("structures/a", "modes: [{},{},{},{},{},{},{},{},{}]\n"), "9 modes"));
	CHECK(refusal("helmets/a", "shellDecibels: -3\n").starts_with("defs/helmets/a: has a shell"));
	CHECK(Test::Contains(refusal("helmets/a", "shellMuffle: 2\n"), "muffles by 2"));
}


TEST_CASE("Structures: no step as a sound is fixed and let go, or the listener goes in, out and across")
{
	Audio::Rooms rooms = VesselRooms();
	Aboard aboard{rooms};
	const Vessel vessel{aboard.scene};
	const Vessel other{aboard.scene, {0.0, 0.0, 6.0}, "tin"};
	aboard.Stand({});
	const Audio::SourceHandle tone =
	    aboard.audio.PlayStream(Tone(100.0), Bus::Effects, {0.0, 4.0, 0.0}, kNear);
	const Audio::SourceHandle across =
	    aboard.audio.PlayStream(Tone(100.0), Bus::Effects, {0.0, 4.0, 6.0}, kNear);
	aboard.audio.SetFixed(across, other.structure, 1.0f);
	aboard.audio.SetFixed(tone, vessel.structure, 1.0f);
	const float most = Eased(aboard.Steady());
	CHECK(
	    Roughest(aboard.Hear(
	        240,
	        [&](int frame)
	        {
		        aboard.audio.SetFixed(tone, vessel.structure, frame % 40 < 20 ? 0.0f : 1.0f);
		        const bool out = frame % 60 > 50;
		        aboard.Stand({0.0, out ? 5.0 : 0.0, frame % 120 < 60 ? 0.0 : 6.0});
	        })) < most);

	// One that began before it was known to be fixed is whole, from its first sample.
	const auto clapped = [&](bool late)
	{
		Aboard hears{rooms};
		const Vessel stood{hears.scene};
		hears.Stand({});
		if (!late)
			hears.Hear(3);
		const Audio::SourceHandle clap =
		    hears.audio.Play("audio/effects/clap.wav", Bus::Effects, {0.0, 4.0, 0.0}, false, kNear);
		std::vector<float> between(std::size_t{6} * kFrame);
		if (late)
			REQUIRE(hears.audio.Mix(between) == 3 * kFrame);
		hears.audio.SetFixed(clap, stood.structure, 1.0f);
		return hears.Hear(20);
	};
	CHECK(!Silent(clapped(false)));
	CHECK(clapped(true) == clapped(false));
}


TEST_CASE("Helmet: what is outside comes through its shell, its ring too, and a flat sound as it was")
{
	Audio::Rooms rooms = VesselRooms();
	const auto heard = [&](std::string_view helmet, bool flat, double hertz)
	{
		Aboard aboard{rooms};
		aboard.audio.SetHelmet(helmet);
		CHECK(aboard.audio.Helmet() == helmet);
		const Vessel vessel{aboard.scene};
		aboard.Stand({});
		if (flat)
			aboard.audio.PlayFlat("audio/voice/hail.wav", Bus::Voice);
		else
			aboard.audio.PlayStream(Tone(hertz), Bus::Effects, {1.0, 0.0, 0.0}, kNear);
		return aboard.Steady();
	};
	CHECK(heard("closed", true, 0.0) == heard({}, true, 0.0));

	// The shell's ten decibels, and what half a muffle takes, its dullness apart: the sound, its ring
	// and its first reflections alike.
	const double open = Decibels(Energy(heard({}, false, 50.0)));
	const double shut = Decibels(Energy(heard("closed", false, 50.0)));
	CHECK(open - shut == doctest::Approx(10.0 - 20.0 * std::log10(0.7)).epsilon(0.02));
	const double bright = Decibels(Energy(heard({}, false, 5000.0)));
	const double dull = Decibels(Energy(heard("closed", false, 5000.0)));
	CHECK(bright - dull > open - shut + 1.5);

	System system;
	CHECK_THROWS_AS(system.audio.SetHelmet("closed"), std::invalid_argument);
	CHECK(system.audio.Helmet().empty());
}


TEST_CASE("Helmet: the wearer's own is within it, in no room, whatever is out there, flat or not")
{
	Audio::Rooms rooms = VesselRooms();
	const auto heard =
	    [&](std::string_view helmet, bool own, bool flat, const glm::dvec3 &at, std::size_t &ringing)
	{
		Aboard aboard{rooms};
		const Vessel vessel{aboard.scene};
		aboard.audio.SetHelmet(helmet);
		aboard.Stand(at);
		const Audio::SourceHandle voice =
		    flat ? aboard.audio.PlayFlat("audio/voice/hail.wav", Bus::Voice)
		         : aboard.audio.Play("audio/voice/hail.wav", Bus::Voice, at, false, kNear);
		aboard.audio.SetInHelmet(voice, own);
		std::vector<float> all = aboard.Hear(60);
		ringing = aboard.audio.Counters().ringing;
		return all;
	};
	const glm::dvec3 cabin{0.0};
	const glm::dvec3 outside{0.0, 9.0, 0.0};
	std::size_t ringing = 0;
	const std::vector<float> dry = heard({}, false, true, cabin, ringing);

	// With none worn it is a sound like any other.
	CHECK(heard({}, true, true, cabin, ringing) == dry);
	CHECK(heard({}, true, false, cabin, ringing) == heard({}, false, false, cabin, ringing));
	CHECK(ringing == 1);

	// In a vacuum it is heard with one on alone, and it rings nowhere but there.
	CHECK(Silent(heard({}, true, false, outside, ringing)));
	const std::vector<float> within = heard("closed", true, true, outside, ringing);
	CHECK(ringing == 0);
	const std::vector<float> placed = heard("closed", true, false, cabin, ringing);
	CHECK(ringing == 0);
	CHECK(Decibels(Energy(placed) / Energy(within)) == doctest::Approx(0.0).scale(1.0).epsilon(0.5));

	// What the space adds is at its own pitches, beside a voice that is as it was.
	const std::vector<float> added = Less(within, dry);
	CHECK(SameBothSides(added));
	const double share = Decibels(Energy(added) / Energy(dry));
	CHECK(share > -25.0);
	CHECK(share < -3.0);
}


TEST_CASE("Helmet: no step as it goes on and off, or one goes on in another's place")
{
	Audio::Rooms rooms = VesselRooms();
	Aboard aboard{rooms};
	const Vessel vessel{aboard.scene};
	aboard.Stand({});
	const Audio::SourceHandle pump =
	    aboard.audio.PlayStream(Tone(100.0), Bus::Effects, {1.0, 0.0, 0.0}, kNear);
	aboard.audio.SetFixed(pump, vessel.structure, 1.0f);
	const Audio::SourceHandle voice =
	    aboard.audio.PlayStream(Tone(200.0), Bus::Voice, {0.0, 0.0, -0.5}, kNear);
	aboard.audio.SetInHelmet(voice, true);
	const float most = Eased(aboard.Steady());
	CHECK(
	    Roughest(aboard.Hear(
	        240,
	        [&](int frame)
	        {
		        if (frame % 20 == 0)
			        aboard.audio.SetHelmet(
			            std::array<std::string_view, 4>{
			                "closed", "", "visor", "closed"}[static_cast<std::size_t>(frame / 20 % 4)]);
	        })) < most);

	// Off again, all is to the bit as if it had never been on.
	Aboard never{rooms};
	const Vessel stood{never.scene};
	const auto play = [](Aboard &hears, const Vessel &in, bool wears)
	{
		if (wears)
			hears.audio.SetHelmet("closed");
		hears.Hear(20);
		hears.audio.SetHelmet({});
		hears.Hear(40);
		hears.Stand({});
		const Audio::SourceHandle tone =
		    hears.audio.PlayStream(Tone(150.0), Bus::Effects, {1.0, 0.0, 0.0}, kNear);
		hears.audio.SetFixed(tone, in.structure, 1.0f);
		return hears.Hear(60);
	};
	Aboard once{rooms};
	const Vessel in{once.scene};
	CHECK(play(once, in, true) == play(never, stood, false));
}


TEST_CASE("Structures: a sound says how much of it goes into the one its entity is of, and what is own")
{
	Audio::Rooms rooms = VesselRooms();
	Aboard aboard{rooms};
	const Vessel vessel{aboard.scene};
	const entt::entity engine = aboard.scene.create();
	aboard.scene.emplace<Scene::ParentComponent>(engine, vessel.structure);
	aboard.scene.emplace<Scene::WorldTransformComponent>(engine).matrix[3] = {0.0, 8.0, 0.0, 1.0};
	aboard.Stand({});

	SUBCASE("a sound component")
	{
		Audio::SoundSources sources;
		auto &sound = aboard.scene.emplace<Audio::SoundComponent>(engine);
		sound.sound = "audio/effects/tube-hum.wav";
		sound.falloff = kNear;
		const auto follow = [&](int) { sources.Update(aboard.scene, aboard.audio); };
		CHECK(Silent(aboard.Hear(30, follow)));
		sound.structure = 1.0f;
		CHECK(!Silent(aboard.Hear(30, follow)));
		sound.structure = 0.0f;
		aboard.Hear(120, follow);
		CHECK(Silent(aboard.Hear(30, follow)));
		sound.inHelmet = true;
		aboard.audio.SetHelmet("closed");
		CHECK(!Silent(aboard.Hear(30, follow)));
	}
	SUBCASE("an event's, a loop's and a driven one")
	{
		Audio::RegisterTypes();
		const Test::Scratch scratch{"structure-sounds"};
		Vfs::FileSystem mounted;
		mounted.AddMount({"scratch", scratch.Directory(), false});
		const std::string common = "minDistance: 1\n";
		scratch.Put(
		    "defs/sounds/clunk.yaml",
		    "version: 1\ncue: clunk\nsounds: [audio/effects/clap.wav]\nstructure: 1\n" + common);
		scratch.Put(
		    "defs/sounds/loose.yaml",
		    "version: 1\ncue: loose\nsounds: [audio/effects/clap.wav]\n" + common);
		scratch.Put(
		    "defs/sounds/breath.yaml",
		    "version: 1\nloop: true\nall: [worn]\nsounds: [audio/effects/tube-hum.wav]\n"
		    "inHelmet: true\n");
		scratch.Put(
		    "defs/driven-sounds/pump.yaml",
		    "version: 1\nlayers: [{sound: audio/effects/tube-hum.wav, restVolume: 1}]\n"
		    "structure: 1\n" +
		        common);
		Sim::DefinitionRegistry definitions{mounted};
		definitions.Load<Audio::EventSound>(
		    Audio::kEventSoundDirectory, Serialise::FormatVersion{Audio::kEventSoundVersion});
		definitions.Load<Audio::DrivenSound>(
		    Audio::kDrivenSoundDirectory, Serialise::FormatVersion{Audio::kDrivenSoundVersion});
		Audio::EventSounds events{definitions};
		const auto send = [&](const std::string &name)
		{
			CHECK(
			    events.Answer(
			        name, {.name = name, .entity = engine}, {aboard.audio, aboard.scene, {}}) == 1);
			return aboard.Hear(30);
		};
		CHECK(Silent(send("loose")));
		CHECK(!Silent(send("clunk")));
		aboard.Hear(240);
		CHECK(Silent(aboard.Hear(10)));

		Audio::DrivenSounds driven{definitions};
		aboard.scene.emplace<Audio::DrivenSoundComponent>(engine).sound = "pump";
		CHECK(!Silent(
		    aboard.Hear(30, [&](int) { driven.Update(aboard.scene, aboard.audio, 1.0 / 60.0); })));
	}
}


TEST_CASE("Structures: sounds, structures and helmets change as a device's thread mixes")
{
	Audio::Rooms rooms = VesselRooms();
	entt::registry scene;
	const Vessel vessel{scene};
	const Vessel other{scene, {0.0, 0.0, 6.0}, "tin"};
	Vfs::FileSystem files;
	files.AddMount({"base", JETTISON_TEST_CONTENT_DIR, false});
	AudioSystem audio{
	    files,
	    {.output = Audio::Output::Null,
	     .duckRules = {{.lower = {Bus::Effects}, .ring = 6.0f}},
	     .helmets = {{"closed", kHelmet}, {"visor", kVisor}}}};
	audio.SetRoomWays([&](const glm::dvec3 &sound, std::uint64_t before)
	                  { return rooms.WayFrom(sound, before); });
	audio.SetSoundWays([&](const glm::dvec3 &sound) { return rooms.WayOf(sound); });
	std::vector<Audio::SourceHandle> tones;
	for (int frame = 0; frame < 200; ++frame)
	{
		const glm::dvec3 stood{0.0, frame % 50 < 40 ? 0.0 : 5.0, frame / 30 % 2 == 0 ? 0.0 : 6.0};
		audio.SetListener(stood, glm::dquat{1.0, 0.0, 0.0, 0.0});
		audio.SetRooms(rooms.At(scene, stood));
		audio.SetStructure(rooms.Structure());
		if (frame % 25 == 0)
			audio.SetHelmet(frame % 75 == 0 ? "closed" : frame % 75 == 25 ? "visor" : "");
		const Audio::SourceHandle tone =
		    frame % 3 == 0
		        ? audio.PlayFlat("audio/effects/tube-hum.wav", Bus::Voice, true)
		        : audio.PlayStream(Tone(120.0), Bus::Effects, {0.0, 3.0, 3.0 * (frame % 3)}, kNear);
		audio.SetInHelmet(tone, frame % 3 == 0 || frame % 5 == 0);
		tones.push_back(tone);
		if (tones.size() > 12)
		{
			audio.Stop(tones.front(), frame % 2 == 0 ? 0.02f : 0.0f);
			tones.erase(tones.begin());
		}
		for (std::size_t index = 0; index < tones.size(); ++index)
			audio.SetFixed(
			    tones[index], index % 2 == 0 ? vessel.structure : other.structure,
			    (static_cast<std::size_t>(frame) / 10 + index) % 3 == 0 ? 0.0f : 1.0f);
		audio.Update();
		std::this_thread::sleep_for(std::chrono::milliseconds(4));
	}
	CHECK(audio.Problems() == 0);
}


TEST_CASE("Structures benchmark: 40 sounds of which some are fixed, and a helmet" * doctest::skip())
{
	Audio::Rooms rooms = VesselRooms();
	std::printf("%-28s %10s %14s\n", "", "update us", "mix 10 ms us");
	for (const auto &[fixed, helmet] :
	     {std::pair{0, false}, std::pair{1, false}, std::pair{8, false}, std::pair{40, false},
	      std::pair{0, true}, std::pair{8, true}})
	{
		Aboard aboard{rooms};
		const Vessel vessel{aboard.scene};
		aboard.Stand({});
		aboard.audio.SetReflected(0);
		if (helmet)
			aboard.audio.SetHelmet("closed");
		for (int sound = 0; sound < 40; ++sound)
		{
			const Audio::SourceHandle tone = aboard.audio.PlayStream(
			    std::make_shared<Feed>([](std::uint64_t frame)
			                           { return frame % 100 < 50 ? 0.01f : -0.01f; }),
			    Bus::Effects, {std::sin(sound) * 1.5, 0.0, std::cos(sound) * 1.5}, kNear);
			aboard.audio.SetFixed(tone, vessel.structure, sound < fixed ? 1.0f : 0.0f);
			aboard.audio.SetInHelmet(tone, helmet && sound == 39);
		}
		std::vector<float> buffer(std::size_t{2} * Audio::kMixRate / 100);
		double update = std::numeric_limits<double>::max();
		double mix = std::numeric_limits<double>::max();
		for (int run = 0; run < 3000; ++run)
		{
			using Clock = std::chrono::steady_clock;
			using Microseconds = std::chrono::duration<double, std::micro>;
			const Clock::time_point begin = Clock::now();
			aboard.audio.Update();
			const Clock::time_point updated = Clock::now();
			aboard.audio.Mix(buffer);
			const Clock::time_point mixed = Clock::now();
			update = std::min(update, Microseconds{updated - begin}.count());
			mix = std::min(mix, Microseconds{mixed - updated}.count());
		}
		std::printf(
		    "%2d fixed, %-17s %10.1f %14.1f\n", fixed, helmet ? "a helmet on" : "no helmet", update,
		    mix);
	}
}


TEST_CASE(
    "Tuning: a room changed as it rings is heard as it now is within a tenth of a second, with no step")
{
	const auto stand = [](System &system, const RoomSound &sound)
	{
		return [&system, sound](int)
		{ system.audio.SetRooms(std::array{HeardRoom{"room", sound, 1.0f}}); };
	};

	// Six frames after it is changed, a click rings as in a room that never was another.
	const auto ring = [&](const RoomSound &before)
	{
		System system;
		system.Hear(30, stand(system, before));
		system.Hear(6, stand(system, kHangar));
		system.audio.PlayStream(Click(), Bus::Effects, glm::dvec3{0.0}, kNear);
		const std::vector<float> heard = system.Hear(120, stand(system, kHangar));
		return Energy(std::span{heard}.subspan(static_cast<std::size_t>(kRate) / 2));
	};
	CHECK(ring(kCabin) == doctest::Approx(ring(kHangar)).epsilon(0.25));

	// A slider drawn along gives a new room each frame, and what is heard follows it with no step.
	const auto roughest = [&](bool drawn)
	{
		System system;
		system.audio.PlayStream(Tone(200.0), Bus::Effects, glm::dvec3{0.0}, kNear);
		system.Hear(120, stand(system, kHangar));
		return Roughest(system.Hear(
		    60,
		    [&](int frame)
		    {
			    RoomSound sound = kHangar;
			    if (drawn)
				    sound.seconds -= 0.05f * static_cast<float>(frame);
			    stand(system, sound)(frame);
		    }));
	};
	CHECK(roughest(true) < 2.0f * roughest(false));
}


TEST_CASE("Tuning: a definition is put in another's place, and refused as its file would be")
{
	Audio::Rooms rooms = RoomsOf(
	    {{"hall", "walls: stone\nseconds: 2\n"}}, nullptr,
	    {{"stone", "absorbs: {low: 0.02, middle: 0.04, high: 0.08}\n"},
	     {"moss", "absorbs: {low: 0.2, middle: 0.3, high: 0.5}\n"}});
	entt::registry scene;
	Box(scene, "hall", {}, {10.0, 3.0, 5.0});
	const auto heard = [&] { return rooms.At(scene, glm::dvec3{0.0}).front().sound; };
	CHECK_FALSE(rooms.WorkedOut("hall"));
	CHECK(heard().seconds == 2.0f);
	CHECK(rooms.Definition("cellar") == nullptr);
	REQUIRE(rooms.Definition("hall") != nullptr);
	Audio::RoomDefinition hall = *rooms.Definition("hall");

	// What it would be were nothing written, whatever is.
	const std::optional<RoomSound> stone = rooms.WorkedOut("hall");
	REQUIRE(stone);
	CHECK(stone->seconds != 2.0f);
	hall.seconds.reset();
	rooms.Define("hall", hall);
	CHECK(heard().seconds == stone->seconds);
	hall.walls = "moss";
	rooms.Define("hall", hall);
	CHECK(heard().seconds < 0.5f * stone->seconds);

	const Audio::RoomDefinition kept = hall;
	hall.walls = "stoen";
	CHECK_THROWS_WITH_AS(
	    rooms.Define("hall", hall),
	    "defs/rooms/hall: is lined with 'stoen', which defs/surfaces has not", std::invalid_argument);
	hall = kept;
	hall.seconds = -1.0f;
	CHECK_THROWS_AS(rooms.Define("hall", hall), std::invalid_argument);
	CHECK(*rooms.Definition("hall") == kept);
}


TEST_CASE(
    "Tuning: what is heard says by which way it comes and how loud, and a wall is changed as it is "
    "heard")
{
	Audio::Rooms rooms = RoomsOf(kHall);
	TwoRooms place;
	const glm::dvec3 voice{-3.0, 0.0, 1.0};
	const glm::dvec3 stood{2.0, 0.0, 0.0};
	Listener heard{
	    rooms,
	    place.scene,
	    {},
	    {{"glass", {.wallDecibels = 30.0f, .wallMuffle = 0.0f, .absorbs = {}}}}};
	heard.HearByDoors();
	heard.system.audio.SetObstruction(
	    [&](const glm::dvec3 &, const glm::dvec3 &sound,
	        entt::entity) -> std::optional<std::string_view>
	    { return sound == voice ? std::optional{std::string_view{"glass"}} : std::nullopt; });
	const Audio::SourceHandle source =
	    heard.system.audio.PlayStream(Tone(300.0), Bus::Voice, voice, kNear);
	heard.system.audio.PlayStream(Tone(300.0), Bus::Voice, stood + glm::dvec3{0.0, 0.0, -2.0}, kNear);
	const auto of = [&](const glm::dvec3 &at)
	{
		const std::vector<Audio::HeardSound> all = heard.system.audio.Heard();
		CHECK(all.size() == 2);
		CHECK(std::ranges::is_sorted(all, std::ranges::greater{}, &Audio::HeardSound::decibels));
		const auto found = std::ranges::find(all, at, &Audio::HeardSound::position);
		REQUIRE(found != all.end());
		return *found;
	};

	// The one in the room, two metres off, is 6 dB down for that; the other comes by the door.
	heard.Hear(60, stood);
	const Audio::HeardSound near = of(stood + glm::dvec3{0.0, 0.0, -2.0});
	CHECK(near.by == Audio::SoundPath::Straight);
	CHECK(near.metres == doctest::Approx(2.0));
	CHECK(near.decibels == doctest::Approx(-6.0).epsilon(0.05));
	CHECK(near.ringDecibels > -60.0f);
	CHECK_FALSE(near.door);
	const Audio::HeardSound through = of(voice);
	CHECK(through.source == source);
	CHECK(through.by == Audio::SoundPath::Doors);
	CHECK(through.metres > glm::distance(voice, stood));
	REQUIRE(through.door);
	CHECK(glm::distance(*through.door, TwoRooms::kDoor) < 1.5);

	// With the door shut it comes through the wall, by as much more as that is made to let by.
	Open(place.scene, place.door, 0.0f);
	heard.Hear(60, stood);
	const Audio::HeardSound wall = of(voice);
	CHECK(wall.by == Audio::SoundPath::Wall);
	CHECK(wall.decibels < through.decibels - 10.0f);
	heard.system.audio.SetSurface("glass", {.wallDecibels = 18.0f, .wallMuffle = 0.0f, .absorbs = {}});
	heard.Hear(60, stood);
	CHECK(of(voice).decibels - wall.decibels == doctest::Approx(12.0).epsilon(0.03));
}


TEST_CASE("Tuning: a structure changed as it is heard is heard as it now is, with no step")
{
	const Audio::StructureSound louder{
	    .amount = 1.5f,
	    .below = 400.0f,
	    .modes = {{.hertz = 90.0f, .seconds = 0.4f, .decibels = 8.0f}}};

	// The first second, and the half after that, of one changed at the second's middle, or as it began.
	const auto heard = [&](bool before, bool changes)
	{
		Audio::Rooms rooms = VesselRooms();
		if (before)
			rooms.DefineStructure("frame", louder);
		Aboard aboard{rooms};
		const Vessel vessel{aboard.scene};
		const Audio::SourceHandle pump =
		    aboard.audio.PlayStream(Tone(90.0), Bus::Effects, {1.0, 0.0, 0.0}, kNear);
		aboard.audio.SetFixed(pump, vessel.structure, 1.0f);
		const auto first = aboard.Hear(
		    60,
		    [&](int frame)
		    {
			    if (changes && frame == 30)
				    rooms.DefineStructure("frame", louder);
			    aboard.Stand({});
		    });
		return std::pair{first, aboard.Hear(30)};
	};
	const auto quiet = heard(false, false);
	const auto loud = heard(true, false);
	const auto tuned = heard(false, true);
	CHECK(Energy(quiet.second) < 0.7 * Energy(loud.second));
	CHECK(Energy(tuned.second) == doctest::Approx(Energy(loud.second)).epsilon(0.02));
	CHECK(Roughest(tuned.first) < Eased(loud.second));

	Audio::Rooms rooms = VesselRooms();
	Audio::StructureSound wrong = louder;
	wrong.amount = -1.0f;
	CHECK_THROWS_AS(rooms.DefineStructure("frame", wrong), std::invalid_argument);
}


TEST_CASE("Tuning: a helmet changed as it is worn is heard as it now is, and said to be as loud")
{
	Audio::Rooms rooms = VesselRooms();
	const auto shell = [](float decibels)
	{ return Audio::HelmetSound{.shellDecibels = decibels, .shellMuffle = 0.0f, .modes = {}}; };

	// Half a second, half a second on, of one worn as it is first and as it is then.
	const auto heard = [&](float first, float then, float &ring)
	{
		Aboard aboard{rooms};
		const Vessel vessel{aboard.scene};
		aboard.Stand({});
		aboard.audio.PlayStream(Tone(50.0), Bus::Effects, {1.0, 0.0, 0.0}, kNear);
		aboard.audio.DefineHelmet("closed", shell(first));
		CHECK(aboard.audio.Helmet().empty());
		aboard.audio.SetHelmet("closed");
		aboard.Hear(30);
		aboard.audio.DefineHelmet("closed", shell(then));
		CHECK(aboard.audio.Helmet() == "closed");
		const double decibels = Decibels(Energy(aboard.Steady()));
		ring = aboard.audio.Heard().front().ringDecibels;
		return decibels;
	};
	float openRing = 0.0f;
	float shutRing = 0.0f;
	const double open = heard(0.0f, 0.0f, openRing);
	CHECK(open - heard(30.0f, 10.0f, shutRing) == doctest::Approx(10.0).epsilon(0.02));
	CHECK(openRing - shutRing == doctest::Approx(10.0f).epsilon(0.01));

	Aboard aboard{rooms};
	CHECK_THROWS_AS(aboard.audio.DefineHelmet("closed", shell(-1.0f)), std::invalid_argument);
}
