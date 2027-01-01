#include <jettison/audio/AudioSystem.h>
#include <jettison/audio/Echoes.h>
#include <jettison/math/Random.h>
#include <jettison/vfs/FileSystem.h>

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <memory>
#include <numbers>
#include <optional>
#include <span>
#include <utility>
#include <vector>

using namespace Jettison;
using Audio::Bus;
using Audio::EchoFace;
using Audio::EchoHit;

namespace
{
constexpr std::size_t kFrame = 800;
constexpr Audio::Falloff kNear{.minDistance = 2.0f, .maxDistance = 1000.0f};

// A half-space's face, by a point on it and the way it looks.
struct Plane
{
	glm::dvec3 point;
	glm::dvec3 normal;

	// What of it there is, by where it is met.
	std::function<bool(const glm::dvec3 &)> has = [](const glm::dvec3 &) { return true; };
};


// The first of the planes a ray meets from before it.
Audio::EchoRay RayOf(std::vector<Plane> planes)
{
	return [planes = std::move(planes)](
	           const glm::dvec3 &from, const glm::dvec3 &way, double metres) -> std::optional<EchoHit>
	{
		std::optional<EchoHit> first;
		for (const Plane &plane : planes)
		{
			const double closing = -glm::dot(way, plane.normal);
			const double far = glm::dot(from - plane.point, plane.normal) / closing;
			if (closing <= 0.0 || far < 0.0 || far > (first ? first->metres : metres) ||
			    !plane.has(from + way * far))
				continue;
			first = EchoHit{far, plane.normal};
		}
		return first;
	};
}


// Ground that is level, and a cliff of a height that stands on it to the right, square to the listener.
Plane Ground()
{
	return {glm::dvec3{0.0}, {0.0, 1.0, 0.0}};
}


Plane Cliff(double metres, double height)
{
	return {
	    {metres, 0.0, 0.0},
	    {-1.0, 0.0, 0.0},
	    [height](const glm::dvec3 &at) { return at.y <= height && std::abs(at.z) < 100.0; }};
}


// The faces once the rays have gone round and the ease is over.
std::vector<EchoFace> Settled(Audio::Echoes &echoes, const glm::dvec3 &at, const Audio::EchoRay &ray)
{
	for (int look = 0; look < 160; ++look)
		echoes.Look(at, ray);
	std::vector<EchoFace> faces;
	for (const EchoFace &face : echoes.Look(at, ray))
		if (face.strength > 0.0f)
			faces.push_back(face);
	return faces;
}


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


std::shared_ptr<Feed> Click(float loud = 1.0f)
{
	return std::make_shared<Feed>([loud](std::uint64_t frame) { return frame == 0 ? loud : 0.0f; });
}


std::shared_ptr<Feed> Tone(double hertz)
{
	return std::make_shared<Feed>(
	    [hertz](std::uint64_t frame)
	    {
		    return static_cast<float>(
		        0.5 *
		        std::sin(
		            2.0 * std::numbers::pi * hertz * static_cast<double>(frame) / Audio::kMixRate));
	    });
}


struct System
{
	explicit System(std::vector<Audio::DuckRule> rules = {})
	    : audio{files, {.output = Audio::Output::None, .duckRules = std::move(rules)}}
	{
		audio.SetListener(glm::dvec3{0.0}, glm::dquat{1.0, 0.0, 0.0, 0.0});
		audio.SetAir(Acoustics::AirState{});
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

	Vfs::FileSystem files;
	Audio::AudioSystem audio;
};


// The cliff's face, 85 m to the right.
EchoFace ToTheRight(float strength = 0.7f)
{
	return {{85.0, 0.0, 0.0}, {-1.0, 0.0, 0.0}, strength};
}


float Loudest(std::span<const float> samples)
{
	float loudest = 0.0f;
	for (const float sample : samples)
		loudest = std::max(loudest, std::abs(sample));
	return loudest;
}


float Roughest(std::span<const float> samples)
{
	float roughest = 0.0f;
	for (std::size_t at = 4; at < samples.size(); ++at)
		roughest = std::max(roughest, std::abs(samples[at] - 2.0f * samples[at - 2] + samples[at - 4]));
	return roughest;
}


// From one time to another, in seconds.
std::span<const float> Between(const std::vector<float> &heard, double from, double to)
{
	const auto at = [](double seconds)
	{ return Audio::kMixChannels * static_cast<std::size_t>(seconds * Audio::kMixRate); };
	return std::span{heard}.subspan(at(from), at(to) - at(from));
}
} // namespace


TEST_CASE("Echoes: a cliff, a hill's side and a wood's edge answer, and open ground and a post do not")
{
	const glm::dvec3 standing{0.0, 1.7, 0.0};
	{
		Audio::Echoes echoes;
		CHECK(Settled(echoes, standing, RayOf({Ground()})).empty());

		// Ground that rises one in five, on every side.
		std::vector<Plane> bowl;
		for (int side = 0; side < 8; ++side)
		{
			const double turn = side * std::numbers::pi / 4.0;
			const glm::dvec3 out{std::sin(turn), 0.0, std::cos(turn)};
			bowl.push_back({30.0 * out, glm::normalize(glm::dvec3{0.0, 5.0, 0.0} - out)});
		}
		CHECK(Settled(echoes, standing, RayOf(bowl)).empty());

		// A mast is met by one ray, and what is within a few metres is no echo.
		Plane post = Cliff(40.0, 30.0);
		post.has = [](const glm::dvec3 &at) { return std::abs(at.z) < 0.5; };
		CHECK(Settled(echoes, standing, RayOf({Ground(), post})).empty());
		CHECK(Settled(echoes, standing, RayOf({Ground(), Cliff(6.0, 30.0)})).empty());
	}
	{
		Audio::Echoes echoes;
		const std::vector<EchoFace> faces =
		    Settled(echoes, standing, RayOf({Ground(), Cliff(85.0, 12.0)}));
		REQUIRE(faces.size() == 1);
		CHECK(faces[0].point.x == doctest::Approx(85.0).epsilon(0.02));
		CHECK(faces[0].normal.x < -0.95);
		CHECK(faces[0].strength > 0.55f);
		CHECK(faces[0].strength <= 0.7f);
	}
	{
		// A hill as steep as a roof, behind.
		Audio::Echoes echoes;
		const double steep = glm::radians(35.0);
		const Plane hill{{0.0, 0.0, 60.0}, {0.0, std::cos(steep), -std::sin(steep)}};
		const std::vector<EchoFace> faces = Settled(echoes, standing, RayOf({Ground(), hill}));
		REQUIRE(faces.size() == 1);
		CHECK(faces[0].point.z > 60.0);
		CHECK(faces[0].strength > 0.15f);
	}
	{
		// Trunks half a metre through, six metres apart, from 40 m on to the left.
		Audio::Echoes echoes;
		Math::Random random{173};
		std::vector<glm::dvec2> trunks;
		for (int row = 0; row < 25; ++row)
			for (int column = -25; column < 25; ++column)
				trunks.emplace_back(
				    -40.0 - 6.0 * row + 3.0 * random.NextDouble(),
				    6.0 * column + 3.0 * random.NextDouble());
		const Audio::EchoRay wood = [&trunks](
		                                const glm::dvec3 &from, const glm::dvec3 &way,
		                                double metres) -> std::optional<EchoHit>
		{
			std::optional<EchoHit> first;
			const glm::dvec2 along{way.x, way.z};
			const double level = glm::length(along);
			for (const glm::dvec2 &trunk : trunks)
			{
				const glm::dvec2 to = trunk - glm::dvec2{from.x, from.z};
				const double near = glm::dot(to, along) / level;
				const double beside = glm::dot(to, to) - near * near;
				if (near < 0.0 || beside > 0.06)
					continue;
				const double far = (near - std::sqrt(0.06 - beside)) / level;
				const glm::dvec3 at = from + way * far;
				if (at.y > 20.0 || far > (first ? first->metres : metres))
					continue;
				first = EchoHit{far, glm::normalize(glm::dvec3{at.x - trunk.x, 0.0, at.z - trunk.y})};
			}
			return first;
		};
		const std::vector<EchoFace> faces = Settled(echoes, standing, wood);
		REQUIRE(!faces.empty());
		CHECK(faces[0].point.x < -35.0);
		CHECK(faces[0].strength > 0.1f);
		CHECK(faces[0].strength < 0.6f);
	}
}


TEST_CASE(
    "Echoes: of three walls the two nearest answer, each moves by little as one walks, and a cut "
    "forgets")
{
	Audio::Echoes echoes;
	Plane left = Cliff(0.0, 30.0);
	left.point = {-60.0, 0.0, 0.0};
	left.normal = {1.0, 0.0, 0.0};
	Plane ahead{
	    {0.0, 0.0, -150.0},
	    {0.0, 0.0, 1.0},
	    [](const glm::dvec3 &at) { return std::abs(at.x) < 60.0; }};
	const Audio::EchoRay ray = RayOf({Ground(), Cliff(90.0, 30.0), left, ahead});
	const glm::dvec3 start{0.0, 1.7, 0.0};
	const std::vector<EchoFace> faces = Settled(echoes, start, ray);
	REQUIRE(faces.size() == 2);
	CHECK(faces[0].point.x * faces[1].point.x < 0.0);

	const std::span<const EchoFace, Audio::kEchoesHeard> now = echoes.Look(start, ray);
	std::vector<EchoFace> last{now.begin(), now.end()};
	for (int frame = 0; frame < 1200; ++frame)
	{
		CAPTURE(frame);
		const std::span<const EchoFace, Audio::kEchoesHeard> next =
		    echoes.Look(start + glm::dvec3{0.0, 0.0, -frame / 12.0}, ray);
		for (std::size_t slot = 0; slot < next.size(); ++slot)
		{
			REQUIRE(std::abs(next[slot].strength - last[slot].strength) < 0.05f);
			REQUIRE(
			    (last[slot].strength == 0.0f || next[slot].strength == 0.0f ||
			     glm::distance(next[slot].point, last[slot].point) < 6.0));
			last[slot] = next[slot];
		}
	}

	// Somewhere else, with nothing about.
	const glm::dvec3 away{5000.0, 1.7, 0.0};
	CHECK(Settled(echoes, away, ray).empty());
	CHECK(Settled(echoes, start, {}).empty());
}


TEST_CASE(
    "Echoes: after a cut of 25 m through a wall a clap comes back as it does to one who was there")
{
	Plane left = Cliff(0.0, 30.0);
	left.point = {-60.0, 0.0, 0.0};
	left.normal = {1.0, 0.0, 0.0};
	Plane wall = left;
	wall.point = {10.0, 0.0, 0.0};
	const Audio::EchoRay ray = RayOf({Ground(), Cliff(10.0, 30.0), Cliff(90.0, 30.0), left, wall});
	const glm::dvec3 before{-10.0, 1.7, 0.0};
	const glm::dvec3 after{15.0, 1.7, 0.0};
	constexpr int kCut = 10;
	const auto heard = [&](const glm::dvec3 &from, const std::shared_ptr<Feed> &pFeed, int plays)
	{
		System system;
		Audio::Echoes echoes;
		Settled(echoes, from, ray);
		return system.Hear(
		    90,
		    [&](int frame)
		    {
			    system.audio.SetEchoes(echoes.Look(frame < kCut ? from : after, ray));
			    if (frame == plays)
				    system.audio.PlayStream(pFeed, Bus::Effects, {0.0, 0.0, -1.0}, kNear);
		    });
	};
	const std::vector<float> there = heard(after, Click(), kCut);
	CHECK(Loudest(Between(there, 0.5, 1.0)) > 0.0f);
	CHECK(heard(before, Click(), kCut) == there);

	// A note held over it has no step.
	CHECK(Roughest(heard(before, Tone(200.0), 0)) < 1.1f * Roughest(heard(after, Tone(200.0), 0)));
}


TEST_CASE("Echoes: a clap 85 m from a cliff comes back after half a second, from its side and duller")
{
	const auto clap = [](std::optional<EchoFace> face, const glm::dvec3 &place, float loud = 1.0f)
	{
		System system;
		if (face)
			system.audio.SetEchoes(std::span{&*face, 1});
		system.audio.PlayStream(Click(loud), Bus::Effects, place, kNear);
		std::vector<float> heard = system.Hear(90);
		System alone;
		alone.audio.PlayStream(Click(loud), Bus::Effects, place, kNear);
		const std::vector<float> dry = alone.Hear(90);
		for (std::size_t at = 0; at < heard.size(); ++at)
			heard[at] -= dry[at];
		return heard;
	};
	const std::vector<float> echo = clap(ToTheRight(), {0.0, 0.0, -1.0});
	const auto first = static_cast<double>(
	    std::ranges::find_if(echo, [](float sample) { return std::abs(sample) > 1e-5f; }) -
	    echo.begin());
	CHECK(first / 2.0 / Audio::kMixRate == doctest::Approx(170.0 / 343.2).epsilon(0.01));
	float left = 0.0f;
	float right = 0.0f;
	double sum = 0.0;
	for (std::size_t at = 0; at < echo.size(); at += 2)
	{
		left = std::max(left, std::abs(echo[at]));
		right = std::max(right, std::abs(echo[at + 1]));
		sum += double{echo[at + 1]};
	}
	CHECK(right > 100.0f * left);

	// All of its lows, by its way and what the cliff gives back, and little of its edge.
	CHECK(sum == doctest::Approx(2.0 * 0.7 * std::numbers::sqrt2 * 2.0 / 170.0).epsilon(0.1));
	CHECK(double{right} < 0.6 * sum);

	// One before the cliff comes back sooner after itself; one behind it, one beside the listener's
	// wall, a faint one and one with nothing to answer do not.
	const std::vector<float> nearer = clap(ToTheRight(), {40.0, 0.0, 0.0});
	CHECK(Loudest(Between(nearer, 0.0, 0.25)) == 0.0f);
	CHECK(Loudest(Between(nearer, 0.25, 0.28)) > 0.0f);
	CHECK(Loudest(clap(ToTheRight(), {90.0, 0.0, 0.0})) == 0.0f);
	CHECK(Loudest(clap(ToTheRight(0.0f), {0.0, 0.0, -1.0})) == 0.0f);
	CHECK(Loudest(clap(EchoFace{{5.0, 0.0, 0.0}, {-1.0, 0.0, 0.0}, 0.7f}, {0.0, 0.0, -1.0})) == 0.0f);

	// A step, by the volume it is played at.
	System quiet;
	const EchoFace face = ToTheRight();
	quiet.audio.SetEchoes(std::span{&face, 1});
	const Audio::SourceHandle step =
	    quiet.audio.PlayStream(Tone(200.0), Bus::Effects, {0.0, 0.0, -1.0}, kNear);
	quiet.audio.SetVolume(step, 0.2f);
	quiet.Hear(2);
	CHECK(quiet.audio.Counters().echoing == 0);
	quiet.audio.SetVolume(step, 1.0f);
	quiet.Hear(2);
	CHECK(quiet.audio.Counters().echoing == 1);
}


TEST_CASE(
    "Echoes: nothing answers in a room, in a vacuum or on a bus turned down, and none is a mix as it "
    "was")
{
	const EchoFace face = ToTheRight();
	const auto heard = [&](const std::function<void(System &)> &set, bool answers)
	{
		System system;
		set(system);
		if (answers)
			system.audio.SetEchoes(std::span{&face, 1});
		system.audio.PlayStream(Click(), Bus::Effects, {0.0, 0.0, -1.0}, kNear);
		return system.Hear(60);
	};
	for (const std::function<void(System &)> &set :
	     std::vector<std::function<void(System &)>>{
	         [](System &system) { system.audio.SetAir(std::nullopt); },
	         [](System &system) { system.audio.SetBusVolume(Bus::Effects, 0.0f); },
	         [](System &system) { system.audio.SetRoomsVolume(0.0f); },
	         [](System &system)
	         {
		         system.audio.SetRooms(std::array{Audio::HeardRoom{"cabin", {.seconds = 0.2f}, 1.0f}});
	         }})
		CHECK(heard(set, true) == heard(set, false));
	const auto open = [](System & /*system*/) {};
	CHECK(heard(open, true) != heard(open, false));

	// With no air a far sound is as it was before there was any.
	const auto far = [](bool cleared)
	{
		Vfs::FileSystem files;
		Audio::AudioSystem audio{files, {.output = Audio::Output::None}};
		if (cleared)
			audio.SetAir(std::nullopt);
		audio.PlayStream(Tone(5000.0), Bus::Effects, {0.0, 0.0, -300.0}, kNear);
		audio.Update();
		std::vector<float> mixed(9600);
		audio.Mix(mixed);
		return mixed;
	};
	CHECK(far(true) == far(false));
}


TEST_CASE(
    "Echoes: a held note's echo has no step as the listener walks, turns and leaves, nor as the air "
    "changes")
{
	System system;
	EchoFace face = ToTheRight(0.6f);
	system.audio.SetEchoes(std::span{&face, 1});
	system.audio.PlayStream(Tone(150.0), Bus::Effects, {0.0, 0.0, -2.0}, {.minDistance = 20.0f});
	system.Hear(120);
	const float steady = Roughest(system.Hear(30));
	const auto step = [&](int frame)
	{
		system.audio.SetListener(
		    {frame / 15.0, 0.0, 0.0}, glm::angleAxis(frame / 20.0, glm::dvec3{0.0, 1.0, 0.0}));
		face.strength = frame < 120 ? 0.6f : 0.0f;
		system.audio.SetEchoes(std::span{&face, 1});
		system.audio.SetAir(Acoustics::AirState{.celsius = 20.0f - static_cast<float>(frame) / 10.0f});
	};
	CHECK(Roughest(system.Hear(240, step)) < 2.5f * steady);
	CHECK(system.audio.Counters().echoing == 0);
}
