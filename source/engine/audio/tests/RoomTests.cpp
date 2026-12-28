#include <jettison/animation/RigLoader.h>
#include <jettison/audio/AudioSystem.h>
#include <jettison/audio/Rooms.h>
#include <jettison/audio/SoundSources.h>
#include <jettison/jobs/IoWorker.h>
#include <jettison/resource/ResourceManager.h>
#include <jettison/scene/Components.h>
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
#include <functional>
#include <memory>
#include <numbers>
#include <span>
#include <string>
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
	explicit System(std::vector<Audio::DuckRule> rules = {})
	    : audio{files, {.output = Audio::Output::None, .duckRules = std::move(rules)}}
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


// The rooms of definitions written for a test.
Audio::Rooms RoomsOf(
    const std::vector<std::pair<std::string, std::string>> &files,
    const Resource::ResourceManager *pResources = nullptr)
{
	const Test::Scratch scratch{"room-tests"};
	Vfs::FileSystem mounted;
	mounted.AddMount({"scratch", scratch.Directory(), false});
	for (const auto &[name, text] : files)
		scratch.Put("defs/rooms/" + name + ".yaml", "version: 1\n" + text);
	Audio::RegisterRooms();
	Sim::DefinitionRegistry definitions{mounted};
	definitions.Load<RoomSound>(Audio::kRoomDirectory, Serialise::FormatVersion{Audio::kRoomVersion});
	return Audio::Rooms{definitions, pResources};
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
	    std::vector<Audio::DuckRule> rules = {})
	    : system{std::move(rules)}, rooms{heardRooms}, scene{heardScene}
	{
		system.audio.SetRoomWays([this](const glm::dvec3 &sound, std::uint64_t before)
		                         { return rooms.WayFrom(sound, before); });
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
