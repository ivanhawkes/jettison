// Rooms lit by probes (docs/rendering.md): a probe's arithmetic (probe.glsl, compiled here as C++),
// where a scene's probes stand and how they are filled, and rooms drawn by them.

#include <doctest/doctest.h>

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <array>
#include <cmath>
#include <filesystem>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "Stage.h"
#include <jettison/animation/Components.h>
#include <jettison/animation/Rig.h>
#include <jettison/animation/RigLoader.h>
#include <jettison/render/Probes.h>

using doctest::Approx;
using namespace Jettison;

namespace Jettison::Render::Tests::Glsl
{
using namespace glm;
#include "probe.glsl"
} // namespace Jettison::Render::Tests::Glsl

namespace
{
namespace Glsl = Render::Tests::Glsl;

// A room of white boxes about the stage's middle, 4 m wide, 3 high and 4 deep, with a lamp under its
// ceiling and no other way in for light, seen from within it.
class Room : public Render::Stage
{
  public:
	explicit Room(bool mirrors = false, bool oneStep = false, bool shadows = true)
	    : Stage{Options(mirrors, oneStep, shadows), 0}
	{
		if (!pRenderer)
			return;
		entt::registry &registry = scene.Registry();
		registry.destroy(box);
		Wall({0.0, -1.55, 0.0}, {2.1, 0.05, 2.1});
		Wall({0.0, 1.55, 0.0}, {2.1, 0.05, 2.1});
		left = Wall({-2.05, 0.0, 0.0}, {0.05, 1.5, 2.1});
		Wall({2.05, 0.0, 0.0}, {0.05, 1.5, 2.1});
		Wall({0.0, 0.0, -2.05}, {2.0, 1.5, 0.05});
		Wall({0.0, 0.0, 2.05}, {2.0, 1.5, 0.05});
		lamp = registry.create();
		registry.emplace<Scene::WorldTransformComponent>(lamp).matrix =
		    glm::translate(glm::dmat4{1.0}, {0.0, 1.4, 0.0});
		auto &light = registry.emplace<Scene::LightComponent>(lamp);
		light.lumens = 20000.0f;
		light.range = 12.0f;
		light.castsShadows = true;
		light.type = Scene::LightType::Spot;
		light.innerConeAngle = 0.6f;
		light.outerConeAngle = 0.7f;
		registry.get<Scene::WorldTransformComponent>(lamp).matrix = glm::rotate(
		    registry.get<Scene::WorldTransformComponent>(lamp).matrix, -1.5707963, {1.0, 0.0, 0.0});
		registry.get<Scene::CameraComponent>(camera).position = {0.0, 0.0, 1.9};
	}


	entt::entity Wall(const glm::dvec3 &middle, const glm::dvec3 &half)
	{
		entt::registry &registry = scene.Registry();
		const entt::entity wall = registry.create();
		auto &mesh = registry.emplace<Scene::MeshComponent>(wall);
		mesh.shape = Scene::Shape::Box;
		mesh.color = glm::vec3{0.7f};
		registry.emplace<Scene::WorldTransformComponent>(wall).matrix =
		    glm::scale(glm::translate(glm::dmat4{1.0}, middle), half);
		return wall;
	}


	entt::entity Volume(const glm::dvec3 &middle, const glm::dvec3 &half)
	{
		entt::registry &registry = scene.Registry();
		const entt::entity volume = registry.create();
		registry.emplace<Scene::ProbeVolumeComponent>(volume, 2.0f);
		registry.emplace<Scene::WorldTransformComponent>(volume).matrix =
		    glm::scale(glm::translate(glm::dmat4{1.0}, middle), half);
		return volume;
	}


	// A material of the program mesh laid over the whole of the ceiling, or the floor.
	entt::entity Lay(const std::string &material, bool ceiling)
	{
		entt::registry &registry = scene.Registry();
		const entt::entity decal = registry.create();
		registry.emplace<Scene::DecalComponent>(decal, material);
		registry.emplace<Scene::WorldTransformComponent>(decal).matrix = glm::scale(
		    glm::rotate(
		        glm::translate(glm::dmat4{1.0}, {0.0, ceiling ? 1.5 : -1.5, 0.0}),
		        glm::radians(ceiling ? 90.0 : -90.0), {1.0, 0.0, 0.0}),
		    {2.0, 2.0, 0.1});
		return decal;
	}


	// Until its probes are filled, as the shell waits for them.
	void Fill()
	{
		int frames = 0;
		while (!pRenderer->PrefetchScene(scene) && frames++ < 200)
			Frames(1);
		REQUIRE(frames < 200);
	}

	entt::entity left{entt::null};
	entt::entity lamp{entt::null};

  private:
	static Render::RendererOptions Options(bool mirrors, bool oneStep, bool shadows)
	{
		Render::RendererOptions options = Render::StageOptions();
		options.windowWidth = 320;
		options.windowHeight = 180;
		options.paths.rayShadows = shadows;
		options.paths.rayReflections = mirrors;
		options.oneStepProbes = oneStep;
		return options;
	}
};


// The light of a frame's channel, as a share of its white.
double LinearOf(int channel)
{
	return std::pow((channel / 255.0 + 0.055) / 1.055, 2.4);
}
} // namespace


TEST_CASE("Probes: a tile holds every way once, and its edge what is over the fold")
{
	for (int way = 0; way < 500; ++way)
	{
		const glm::vec3 towards = Glsl::ProbeRayWay(way, 500);
		CHECK(glm::length(towards) == Approx(1.0f));
		CHECK(glm::distance(Glsl::ProbeUnfold(Glsl::ProbeFold(towards)), towards) < 1.0e-5f);
	}

	// Each texel of the edge looks where one of the rest does, two texels or a corner's three from it
	// on the sphere.
	const int side = Glsl::kProbeLightSide;
	for (int y = 0; y < side + 2; ++y)
		for (int x = 0; x < side + 2; ++x)
		{
			const glm::vec3 way = Glsl::ProbeTexelWay({x, y}, side);
			CHECK(glm::length(way) == Approx(1.0f));
			float nearest = -1.0f;
			for (int row = 1; row <= side; ++row)
				for (int column = 1; column <= side; ++column)
					nearest =
					    std::max(nearest, glm::dot(way, Glsl::ProbeTexelWay({column, row}, side)));
			CHECK(nearest == Approx(1.0f).epsilon(1.0e-4));

			// And is as near the next along the row as any two neighbours are, so what is read between
			// them is between them.
			if (x > 0)
				CHECK(glm::dot(way, Glsl::ProbeTexelWay({x - 1, y}, side)) > 0.5f);
		}
}


TEST_CASE("Probes: a probe sees what is before the wall it met, and little of what is behind it")
{
	// A wall at 2 m, met at from 1.9 to 2.1.
	const glm::vec2 wall{2.0f, 4.0f + 0.01f};
	CHECK(Glsl::ProbeSees(wall, 1.0f) == 1.0f);
	CHECK(Glsl::ProbeSees(wall, 2.0f) == 1.0f);
	CHECK(Glsl::ProbeSees(wall, 2.5f) < 1.0e-4f);

	// One in a wall has met nothing, and one behind a surface counts less than one before it.
	CHECK(Glsl::ProbeCounts(1.0f, Glsl::ProbeSees({0.0f, 0.0f}, 0.5f)) < 1.0e-10f);
	CHECK(Glsl::ProbeCounts(1.0f, 1.0f) == Approx(1.2f));
	CHECK(Glsl::ProbeCounts(-1.0f, 1.0f) == Approx(0.2f));
}


TEST_CASE("Probes: a place has the box it is deeper in, and no step from one to the next")
{
	CHECK(Glsl::ProbeInward({0.0f, 0.0f, 0.9f}, {1.0f, 2.0f, 1.0f}) == Approx(0.1f));
	CHECK(Glsl::ProbeInward({0.0f, 2.5f, 0.0f}, {1.0f, 2.0f, 1.0f}) == Approx(-0.5f));
	CHECK(Glsl::ProbeFirstShare(0.4f, -0.4f, 0.3f) == 1.0f);
	CHECK(Glsl::ProbeFirstShare(-0.1f, -0.1f, 0.3f) == Approx(0.5f));
	CHECK(Glsl::ProbeFirstShare(0.0f, -0.15f, 0.3f) == Approx(0.75f));
}


TEST_CASE("Probes: light laid by four ways is found again on them and between, in its colour")
{
	const glm::vec3 normal = glm::normalize(glm::vec3{0.3f, 0.8f, -0.4f});
	const glm::vec3 along = glm::normalize(glm::cross(normal, {0.0f, 1.0f, 0.0f}));
	const glm::vec3 across = glm::cross(normal, along);
	const glm::vec3 colour{1.4f, 0.9f, 0.6f};
	const glm::vec3 slope{0.2f, 0.5f, -0.3f};
	const auto falls = [&](const glm::vec3 &way) { return colour * (1.0f + glm::dot(slope, way)); };
	const float grey = glm::dot(colour, Glsl::kProbeLuminance);
	for (const float leans : {Glsl::kProbeWayLeans, 0.2f, 0.0f})
	{
		glm::vec4 luminance{0.0f};
		for (int way = 0; way < 4; ++way)
		{
			const glm::vec3 towards = Glsl::ProbeWay(way, normal, along, across, leans);
			CHECK(glm::length(towards) == Approx(1.0f));
			luminance[way] = glm::dot(falls(towards), Glsl::kProbeLuminance);
		}
		const glm::vec4 light = Glsl::ProbeLightOf(luminance, normal, along, across, leans);
		for (int way = 0; way < 20; ++way)
		{
			const glm::vec3 towards = Glsl::ProbeRayWay(way, 20);
			const glm::vec3 laid =
			    Glsl::ProbeLightAlong(light, glm::vec2{colour.r, colour.b} / grey, towards);
			CHECK(glm::distance(laid, falls(towards)) < 1.0e-4f);
		}
	}
}


TEST_CASE("Probes: a volume has whole cells as near its spacing as fit, and goes where its entity does")
{
	entt::registry registry;
	registry.storage<Scene::HiddenComponent>();
	const auto add = [&](const glm::dmat4 &world, float spacing)
	{
		const entt::entity entity = registry.create();
		registry.emplace<Scene::ProbeVolumeComponent>(entity, spacing, 0.2f);
		registry.emplace<Scene::WorldTransformComponent>(entity).matrix = world;
		return entity;
	};
	const glm::dvec3 far{1.0e9, -2.0e8, 3.0e8};
	const glm::dmat4 turned =
	    glm::rotate(glm::translate(glm::dmat4{1.0}, far), 0.5, glm::dvec3{0.0, 1.0, 0.0});
	add(glm::scale(turned, {4.5, 1.6, 4.0}), 1.0f);
	add(glm::scale(glm::dmat4{1.0}, {0.1, 1.0, 1.0}), 0.6f);
	add(glm::scale(glm::dmat4{1.0}, {100.0, 100.0, 100.0}), 1.0f);

	std::uint32_t leftOut = 0;
	const std::vector<Render::ProbeVolume> volumes = Render::PlaceProbes(registry, leftOut);
	CHECK(leftOut == 1);
	REQUIRE(volumes.size() == 2);
	CHECK(volumes[0].grid == glm::uvec3{9, 3, 8});
	CHECK(volumes[1].grid == glm::uvec3{1, 3, 3});
	CHECK(volumes[1].first == 9 * 3 * 8);

	// A metre along its own X from its middle, by a camera a few metres off.
	const Render::GpuProbeVolume gpu = Render::PackProbes(volumes[0], far + glm::dvec3{3.0, 1.0, 0.0});
	const glm::vec4 place{
	    static_cast<float>(std::cos(0.5) - 3.0), -1.0f, static_cast<float>(-std::sin(0.5)), 1.0f};
	CHECK(glm::dot(gpu.toBox[0], place) == Approx(1.0f).epsilon(1.0e-5));
	CHECK(std::abs(glm::dot(gpu.toBox[1], place)) < 1.0e-5f);
	CHECK(std::abs(glm::dot(gpu.toBox[2], place)) < 1.0e-5f);
	CHECK(gpu.steps.w == Approx(1.0f));
	CHECK(gpu.halfSides.w == 0.2f);
}


TEST_CASE(
    "Probes: filling goes over every probe a step, and what is shown is not written till it is whole")
{
	Render::ProbeFill fill;
	const std::uint32_t probes = Render::ProbeFill::kProbesAFrame + 100;
	for (int again = 0; again < 2; ++again)
	{
		const std::uint32_t shown = fill.Shown();
		fill.Begin();

		// What each step's rays are of what is written at the end.
		std::map<std::uint32_t, std::vector<double>> held;
		std::uint32_t written = 0;
		int frames = 0;
		int step = 0;
		while (fill.Filling())
		{
			const Render::ProbeFill::Part part = fill.Next(probes);
			++frames;
			CHECK(part.first == (frames == 1));
			CHECK(part.push.firstProbe == written);
			CHECK(part.push.target != shown);
			CHECK(part.push.source != shown);
			CHECK(part.push.target != part.push.source);
			CHECK(glm::length(part.push.turn) == Approx(1.0f));
			written += part.probes;
			if (written < probes)
				continue;
			written = 0;
			std::vector<double> now = held[part.push.source];
			for (double &share : now)
				share *= 1.0 - double{part.push.share};
			now.resize(static_cast<std::size_t>(step), 0.0);
			now.push_back(part.push.share);
			held[part.push.target] = now;
			++step;
			CHECK(part.last == !fill.Filling());
		}
		CHECK(step == static_cast<int>(Render::ProbeFill::kSteps));
		CHECK(frames == 2 * step);
		CHECK(fill.Shown() != shown);

		// The mean of the last whole step and all after it.
		const std::vector<double> &shares = held[fill.Shown()];
		for (std::size_t at = 0; at < shares.size(); ++at)
			CHECK(
			    shares[at] == Approx(
			                      at + 1 < Render::ProbeFill::kBounceSteps
			                          ? 0.0
			                          : 1.0 / (Render::ProbeFill::kMeanSteps + 1))
			                      .epsilon(1.0e-5));
	}
}


TEST_CASE(
    "Probes: a room's ceiling is lit by its floor, by the colour of the wall beside it, and again as "
    "asked")
{
	Room room;
	if (!room.pRenderer)
		return;
	room.scene.Registry().get<Scene::MeshComponent>(room.left).color = glm::vec3{0.7f, 0.02f, 0.02f};
	room.Frames(Room::kLoaded);
	const Render::TextureData without = room.Shot();
	const auto ceiling = [](const Render::TextureData &frame, std::uint32_t x, std::size_t channel)
	{ return Render::Channel(frame, x, 25, channel); };
	CHECK(ceiling(without, 160, 1) < 5);

	const entt::entity volume = room.Volume({0.0, 0.0, 0.0}, {2.0, 1.5, 2.0});
	room.Frames(1);
	CHECK_FALSE(room.pRenderer->PrefetchScene(room.scene));
	room.Fill();
	const Render::TextureData lit = room.Shot();
	CHECK(ceiling(lit, 160, 1) > 40);
	const auto redness = [&](std::uint32_t x)
	{ return static_cast<double>(ceiling(lit, x, 0)) / ceiling(lit, x, 1); };
	CHECK(redness(100) > 1.03 * redness(220));

	// The lamp put out leaves the room as it was where nothing keeps it up, until it is asked for
	// again.
	room.pRenderer->SetProbeUpdates(Render::ProbeUpdates::Off);
	room.scene.Registry().remove<Scene::LightComponent>(room.lamp);
	room.Frames(2);
	CHECK(ceiling(room.Shot(), 160, 1) > 30);
	room.pRenderer->FillProbes();
	room.Frames(1);
	CHECK(room.pRenderer->Streaming());
	room.Fill();
	CHECK(ceiling(room.Shot(), 160, 1) == 0);

	// And a room whose volume goes is as it was before it had one.
	room.scene.Registry().destroy(volume);
	room.Frames(2);
	CHECK(ceiling(room.Shot(), 160, 1) == 0);
}


TEST_CASE(
    "Probes: a decal has their light as what it lies on has, seen and mirrored, and they have its")
{
	for (const bool mirrors : {false, true})
	{
		Room room{mirrors};
		if (!room.pRenderer)
			return;
		const auto paint = [&](const std::string &name, const std::string &parameters)
		{
			room.Put(
			    "base/materials/" + name + ".material.yaml",
			    "version: 1\nprogram: mesh\nparameters:\n" + parameters);
			return "materials/" + name + ".material.yaml";
		};
		const std::string same = paint("same", "  - {name: baseColor, value: [0.7, 0.7, 0.7, 1]}\n");
		const std::string black = paint("black", "  - {name: baseColor, value: [0, 0, 0, 1]}\n");
		entt::registry &registry = room.scene.Registry();
		registry.get<Scene::CameraComponent>(room.camera).verticalFovDegrees = 90.0f;
		const entt::entity mirror = room.Wall({0.0, 1.2, -1.98}, {1.0, 0.28, 0.01});
		registry.get<Scene::MeshComponent>(mirror).color = glm::vec3{1.0f};
		registry.get<Scene::MeshComponent>(mirror).material =
		    paint("mirror", "  - {name: metallicRoughness, value: [1, 0, 0, 0]}\n");
		room.Volume({0.0, 0.0, 0.0}, {2.0, 1.5, 2.0});
		room.Frames(Room::kLoaded);
		room.Fill();

		// The ceiling, which the lamp does not reach, and what the mirror shows of it.
		const auto ceiling = [&](const Render::TextureData &frame, bool mirrored)
		{ return Render::Channel(frame, 160, mirrored ? 62 : 10, 1); };
		const auto after = [&](const std::string &material, bool above)
		{
			const entt::entity decal = room.Lay(material, above);
			room.Frames(Room::kLoaded);
			const Render::TextureData shot = room.Shot();
			registry.destroy(decal);
			return shot;
		};
		const Render::TextureData bare = room.Shot();
		REQUIRE(ceiling(bare, false) > 40);
		const Render::TextureData painted = after(same, true);
		const Render::TextureData blacked = after(black, true);
		CHECK(std::abs(ceiling(painted, false) - ceiling(bare, false)) <= 1);
		CHECK(ceiling(blacked, false) < ceiling(bare, false) / 2);
		if (mirrors)
		{
			REQUIRE(ceiling(bare, true) > 40);
			CHECK(std::abs(ceiling(painted, true) - ceiling(bare, true)) <= 1);
			CHECK(ceiling(blacked, true) < ceiling(bare, true) / 2);
		}

		// Filled again, what bounces is by the floor's decal, whether or not mirrors are by rays.
		room.Lay(black, false);
		room.Frames(Room::kLoaded);
		room.pRenderer->FillProbes();
		room.Frames(1);
		room.Fill();
		CHECK(ceiling(room.Shot(), false) < ceiling(bare, false) * 3 / 4);
	}
}


TEST_CASE("Probes: a shift is held as it is taken, and one at an edge neither comes nor goes")
{
	for (const glm::vec3 &shift :
	     {glm::vec3{0.0f}, glm::vec3{0.45f, -0.45f, 0.45f}, glm::vec3{-0.45f, 0.45f, -0.06f},
	      glm::vec3{0.12f, -0.09f, 0.3f}})
		CHECK(glm::distance(Glsl::ProbeShift(Glsl::ProbeShiftPacked(shift)), shift) < 0.001f);
	CHECK(Glsl::ProbeShift(glm::vec2{0.0f}) == glm::vec3{0.0f});

	CHECK(Glsl::ProbeStandsInWall(0.26f, false, true));
	CHECK_FALSE(Glsl::ProbeStandsInWall(0.27f, false, false));
	CHECK(Glsl::ProbeStandsInWall(0.23f, true, false));
	CHECK_FALSE(Glsl::ProbeStandsInWall(0.15f, true, false));
}


TEST_CASE("Probes: a mean of many rays follows by how what a few bring changed, and stands on those")
{
	// Nothing changed, it is what it was, however far off the few were; and with every lamp out, none.
	CHECK(Glsl::ProbeFollowed(1.0f, 1.7f, 1.7f) == 1.0f);
	CHECK(Glsl::ProbeFollowed(1.0f, 0.4f, 0.4f) == 1.0f);
	CHECK(Glsl::ProbeFollowed(1.0f, 1.7f, 0.0f) == 0.0f);
	CHECK(Glsl::ProbeFollowed(1.0f, 1.6f, 0.8f) == Approx(0.5f));

	// More comes as so much more, in the dark too.
	CHECK(Glsl::ProbeFollowed(1.0f, 0.4f, 0.9f) == Approx(1.5f));
	CHECK(Glsl::ProbeFollowed(0.0f, 0.0f, 0.8f) == 0.8f);

	CHECK(Glsl::ProbeAskings(40.0f, 1.0f, 1.0f) == 40.0f);
	CHECK(Glsl::ProbeAskings(40.0f, 1.0f, 0.5f) == Approx(20.0f));
	CHECK(Glsl::ProbeAskings(40.0f, 0.0f, 1.0f) == 1.0f);
}


TEST_CASE(
    "Probes: what changed is followed until it is past, the nearest room's first, and then they rest")
{
	const auto volume = [](std::uint32_t entity, double x, const glm::uvec3 &grid, std::uint32_t first)
	{
		Render::ProbeVolume made;
		made.entity = entt::entity{entity};
		made.middle = {x, 0.0, 0.0};
		made.halfSides = glm::dvec3{2.0};
		made.grid = grid;
		made.first = first;
		return made;
	};
	const std::vector<Render::ProbeVolume> volumes{
	    volume(1, 0.0, {10, 10, 10}, 0), volume(2, 10.0, {20, 10, 10}, 1000),
	    volume(3, 20.0, {10, 10, 10}, 3000)};
	const Render::ProbeUpkeep upkeep{.rounds = 2, .probes = 1200, .besides = 4};
	const glm::dvec3 camera{10.0, 0.0, 0.0};
	Render::ProbeKeep keep;
	keep.Take(volumes);
	CHECK(keep.Resting());
	CHECK(keep.Next(volumes, camera, upkeep, true).empty());

	using Render::ProbeTask;
	keep.Stir();
	std::map<std::pair<std::size_t, ProbeTask>, std::uint32_t> given;
	std::array<int, 3> firstAt{-1, -1, -1};
	int rounds = 0;
	while (!keep.Resting())
	{
		REQUIRE(++rounds < 2000);
		std::uint32_t probes = 0;
		std::uint32_t besides = 0;
		std::vector<Render::ProbeKeep::Part> followed;
		for (const Render::ProbeKeep::Part &part : keep.Next(volumes, camera, upkeep, rounds % 2 == 0))
		{
			// The same probes by the list and by the atlases, whose order is the same here.
			CHECK(part.push.firstProbe == part.stored);
			CHECK(part.push.volumes == 3);
			const std::size_t of = part.stored < 1000 ? 0 : part.stored < 3000 ? 1 : 2;
			CHECK(part.stored + part.probes <= std::array{1000u, 3000u, 4000u}.at(of));
			given[{of, part.push.does}] += part.probes;
			if (firstAt.at(of) < 0)
				firstAt.at(of) = rounds;
			if (part.push.does != ProbeTask::AskBeside)
			{
				CHECK(besides == 0);
				probes += part.probes;
				followed.push_back(part);
				continue;
			}

			// Only those that the round has followed are asked besides.
			besides += part.probes;
			CHECK(
			    std::ranges::any_of(
			        followed,
			        [&](const Render::ProbeKeep::Part &other)
			        {
				        return other.push.does == ProbeTask::Follow && other.stored <= part.stored &&
				               part.stored + part.probes <= other.stored + other.probes;
			        }));
		}
		CHECK(probes <= upkeep.probes);
		CHECK((besides == 0 || rounds % 2 == 0));
		CHECK(besides <= upkeep.probes / 4 + 1);
	}

	// Every probe followed as often, and the camera's room begun at once, with most of the first round.
	const std::uint32_t followed = given[{0, ProbeTask::Follow}];
	CHECK(followed == 40 * 1000);
	CHECK(given[{2, ProbeTask::Follow}] == followed);
	CHECK(given[{1, ProbeTask::Follow}] == 2 * followed);
	CHECK(given[{0, ProbeTask::AskAnew}] == 100 * 1000);
	CHECK(given[{1, ProbeTask::AskBeside}] > followed / 5);
	CHECK(firstAt[1] == 1);
	CHECK(firstAt[0] < 5);
	CHECK(firstAt[2] < 5);

	// Stirred again as it asks for the mean, it goes back to following.
	keep.Stir();
	const std::vector<Render::ProbeVolume> room{volumes.front()};
	keep.Take(room);
	const auto first = [&]
	{ return keep.Next(room, camera, {.rounds = 1, .probes = 1000}, true).front().push.does; };
	for (int pass = 0; pass < 45; ++pass)
		first();
	CHECK(first() == ProbeTask::AskAnew);
	keep.Stir();
	CHECK(first() == ProbeTask::Follow);
}


TEST_CASE(
    "Probes: a thing that moves, or a lamp that dims, is a change, and what no one would see is none")
{
	Render::ProbeWatch watch;
	Render::ProbeSight door{.which = 1};
	Render::ProbeSight lamp{.which = 2, .shines = glm::vec3{800.0f}};
	const auto changed = [&]
	{
		watch.See(door);
		watch.See(lamp);
		return watch.Changed();
	};
	CHECK(changed());
	CHECK_FALSE(changed());

	// Creeping, it is one once it comes to enough.
	int moves = 0;
	for (int step = 0; step < 100; ++step)
	{
		door.stands[3].x += 0.0001f;
		moves += changed() ? 1 : 0;
	}
	CHECK(moves >= 3);
	CHECK(moves <= 5);

	door.stands[0] = {0.99f, 0.0f, 0.14f};
	CHECK(changed());
	lamp.shines *= 0.99f;
	CHECK_FALSE(changed());
	lamp.shines *= 0.8f;
	CHECK(changed());
	lamp.shines = glm::vec3{0.0f};
	CHECK(changed());
	door.looks = 7;
	CHECK(changed());
	watch.See(door);
	CHECK(watch.Changed());

	// What sways, as a plant's joint, is none until it goes further than it may.
	Render::ProbeSight leaf{.which = 3, .least = 0.1f};
	watch.See(leaf);
	CHECK(watch.Changed());
	leaf.stands[3].y = 0.08f;
	watch.See(leaf);
	CHECK_FALSE(watch.Changed());
	leaf.stands[3].y = 0.12f;
	watch.See(leaf);
	CHECK(watch.Changed());
}


TEST_CASE("Probes: a lamp put out darkens its room within half a second, and then nothing is traced")
{
	for (const Render::ProbeUpdates level : {Render::ProbeUpdates::On, Render::ProbeUpdates::High})
	{
		Room room;
		if (!room.pRenderer)
			return;
		room.pRenderer->SetProbeUpdates(level);
		room.Volume({0.0, 0.0, 0.0}, {2.0, 1.5, 2.0});
		room.Frames(Room::kLoaded);
		room.Fill();
		const auto ceiling = [&] { return Render::Channel(room.Shot(), 160, 25, 1); };
		const Render::TextureData lit = room.Shot();
		CHECK(Render::Channel(lit, 160, 25, 1) > 40);

		// Nothing has changed, so nothing is worked out again.
		room.Frames(3);
		const auto traced = [&] { return room.pRenderer->GetFrameStats().probesTraced; };
		CHECK(traced() == 0);

		auto &light = room.scene.Registry().get<Scene::LightComponent>(room.lamp);
		light.active = false;
		room.Frames(30);
		CHECK(traced() > 0);
		CHECK(LinearOf(ceiling()) < 0.06 * LinearOf(Render::Channel(lit, 160, 25, 1)));
		light.active = true;
		room.Frames(30);
		CHECK(LinearOf(ceiling()) > 0.94 * LinearOf(Render::Channel(lit, 160, 25, 1)));

		// At rest again soon after, on what it was filled with but for its rays' noise.
		room.Frames(150);
		CHECK(traced() == 0);
		CHECK(std::abs(ceiling() - Render::Channel(lit, 160, 25, 1)) <= 1);
	}
}


TEST_CASE("Probes: a coat that sways wakes no room at rest, and who wears it does by moving")
{
	Room room;
	if (!room.pRenderer)
		return;
	room.files.AddMount({"content", std::filesystem::path{JETTISON_COOKED_CONTENT_DIR}, false});
	Animation::RegisterRigLoader(room.resources);
	const std::string coat{"models/person-in-coat.glb"};
	const auto handle = room.resources.Load<Animation::Rig>(coat);
	room.worker.WaitIdle();
	room.resources.Update();
	const Animation::Rig *pRig = room.resources.TryGet(handle);
	REQUIRE(pRig != nullptr);
	entt::registry &registry = room.scene.Registry();
	const entt::entity wearer = registry.create();
	registry.emplace<Scene::WorldTransformComponent>(wearer).matrix =
	    glm::translate(glm::dmat4{1.0}, {-1.0, -1.5, -1.0});
	registry.emplace<Scene::MeshComponent>(wearer).model = coat;
	auto &skeleton = registry.emplace<Animation::SkeletonComponent>(wearer);
	pRig->EvaluatePose("", 0.0f, skeleton.meshes);
	const Animation::RigGarment &garment = pRig->garments.at(0);
	std::vector<glm::mat4> &joints = skeleton.meshes.at(garment.mesh).jointMatrices;
	const std::size_t cloth = garment.shape.vertices.size();
	joints.resize(joints.size() + cloth, glm::mat4{1.0f});

	room.Volume({0.0, 0.0, 0.0}, {2.0, 1.5, 2.0});
	room.Frames(Room::kLoaded);
	room.Fill();
	room.Frames(3);
	const auto traced = [&] { return room.pRenderer->GetFrameStats().probesTraced; };
	REQUIRE(traced() == 0);
	for (std::size_t joint = joints.size() - cloth; joint < joints.size(); ++joint)
		joints[joint][3].z += 0.3f;
	room.Frames(3);
	CHECK(traced() == 0);
	joints.front()[3].z += 0.3f;
	room.Frames(3);
	CHECK(traced() > 0);
}


TEST_CASE("Probes: two programs fill and follow as the one does, to the byte")
{
	std::array<std::vector<Render::TextureData>, 2> shots;
	for (const bool oneStep : {false, true})
	{
		Room room{false, oneStep};
		if (!room.pRenderer)
			return;
		room.pRenderer->SetProbeUpdates(Render::ProbeUpdates::High);
		room.Volume({-1.0, 0.0, 0.0}, {1.0, 1.5, 2.0});
		room.Volume({1.0, 0.0, 0.0}, {1.0, 1.5, 2.0});
		room.Frames(Room::kLoaded);
		room.Fill();
		std::vector<Render::TextureData> &seen = shots.at(oneStep ? 1 : 0);
		seen.push_back(room.Shot());

		// While both kinds of round go on, and as the mean settles.
		room.scene.Registry().get<Scene::LightComponent>(room.lamp).lumens = 5000.0f;
		room.Frames(5);
		CHECK(room.pRenderer->GetFrameStats().probesTraced > 0);
		seen.push_back(room.Shot());
		room.Frames(60);
		seen.push_back(room.Shot());
	}
	for (std::size_t shot = 0; shot < shots.front().size(); ++shot)
		CHECK(shots.front().at(shot).bytes == shots.back().at(shot).bytes);
	CHECK(shots.front().at(0).bytes != shots.front().at(1).bytes);
}


TEST_CASE("Probes: no light comes through a wall between two rooms, of two volumes or of one")
{
	// The camera's room is dark, and the lamp is in the next past its left wall.
	for (const bool one : {false, true})
	{
		Room room;
		if (!room.pRenderer)
			return;
		entt::registry &registry = room.scene.Registry();
		room.Wall({-4.1, -1.55, 0.0}, {2.1, 0.05, 2.1});
		room.Wall({-4.1, 1.55, 0.0}, {2.1, 0.05, 2.1});
		room.Wall({-6.15, 0.0, 0.0}, {0.05, 1.5, 2.1});
		room.Wall({-4.1, 0.0, -2.05}, {2.0, 1.5, 0.05});
		room.Wall({-4.1, 0.0, 2.05}, {2.0, 1.5, 0.05});
		auto &lamp = registry.get<Scene::WorldTransformComponent>(room.lamp).matrix;
		lamp[3].x = -4.1;
		if (one)
			room.Volume({-2.05, 0.0, 0.0}, {4.05, 1.5, 2.0});
		else
		{
			room.Volume({0.0, 0.0, 0.0}, {2.0, 1.5, 2.0});
			room.Volume({-4.1, 0.0, 0.0}, {2.0, 1.5, 2.0});
		}
		CHECK_FALSE(room.pRenderer->PrefetchScene(room.scene));
		room.Fill();
		const Render::TextureData dark = room.Shot();
		int most = 0;
		for (std::size_t at = 0; at < dark.bytes.size(); at += 4)
			most = std::max(most, std::to_integer<int>(dark.bytes[at + 1]));
		CHECK(most <= 3);

		// The other is lit.
		registry.get<Scene::CameraComponent>(room.camera).position.x = -4.1;
		CHECK(Render::Channel(room.Shot(), 160, 25, 1) > 40);
		registry.get<Scene::CameraComponent>(room.camera).position.x = 0.0;

		// The wall between them drawn up as a door, the camera's is lit within half a second, and it
		// is dark again once that is down.
		auto &door = registry.get<Scene::WorldTransformComponent>(room.left).matrix;
		door[3].y += 3.2;
		room.Frames(30);
		CHECK(Render::Channel(room.Shot(), 160, 25, 1) > 28);
		door[3].y -= 3.2;
		room.Frames(120);
		CHECK(Render::Channel(room.Shot(), 160, 25, 1) <= 3);
	}
}


TEST_CASE(
    "Probes: a crate put down over a probe has it left out, and it is read again once that is gone")
{
	Room room;
	if (!room.pRenderer)
		return;
	room.Volume({0.0, 0.0, 0.0}, {2.0, 1.5, 2.0});
	room.Frames(Room::kLoaded);
	room.Fill();
	const auto most = [](const Render::TextureData &one, const Render::TextureData &other)
	{
		int apart = 0;
		for (std::size_t at = 0; at < one.bytes.size(); ++at)
			apart = std::max(
			    apart,
			    std::abs(std::to_integer<int>(one.bytes[at]) - std::to_integer<int>(other.bytes[at])));
		return apart;
	};
	const auto settle = [&]
	{
		room.Frames(200);
		CHECK(room.pRenderer->GetFrameStats().probesTraced == 0);
		return room.Shot();
	};
	const Render::TextureData without = room.Shot();

	// About the probe at (-1, -0.75, -1), and on the floor.
	const entt::entity crate = room.Wall({-1.0, -0.95, -1.0}, {0.5, 0.55, 0.5});
	const Render::TextureData kept = settle();
	CHECK(most(kept, without) > 20);
	room.scene.Registry().destroy(crate);
	CHECK(most(settle(), without) <= 3);
}


TEST_CASE("Probes: a wall that takes another material or colour colours what is beside it")
{
	Room room;
	if (!room.pRenderer)
		return;
	room.Put(
	    "base/materials/red.material.yaml", "version: 1\nprogram: mesh\nparameters:\n"
	                                        "  - {name: baseColor, value: [0.7, 0.02, 0.02, 1]}\n");
	room.Volume({0.0, 0.0, 0.0}, {2.0, 1.5, 2.0});
	room.Frames(Room::kLoaded);
	room.Fill();
	auto &wall = room.scene.Registry().get<Scene::MeshComponent>(room.left);
	const auto redder = [&]
	{
		room.Frames(60);
		const Render::TextureData shot = room.Shot();
		return static_cast<double>(Render::Channel(shot, 100, 25, 0)) /
		       Render::Channel(shot, 100, 25, 1);
	};
	const double white = redder();
	wall.material = "materials/red.material.yaml";
	CHECK(redder() > 1.03 * white);
	wall.material.clear();
	CHECK(redder() == Approx(white).epsilon(0.02));
	wall.color = glm::vec3{0.7f, 0.02f, 0.02f};
	CHECK(redder() > 1.03 * white);
}


TEST_CASE(
    "Probes: a pane before a lamp colours what its light sends about the room, however they are filled")
{
	// By two programs, by one, and by two where what is seen has no shadows by rays.
	for (const auto &[oneStep, shadows] : {std::pair{false, true}, {true, true}, {false, false}})
	{
		CAPTURE(oneStep);
		CAPTURE(shadows);
		Room room{false, oneStep, shadows};
		if (!room.pRenderer)
			return;
		const auto glass = [&](const std::string &name, const std::string &tint)
		{
			room.Put(
			    "base/materials/" + name + ".material.yaml",
			    "version: 1\nprogram: glass\nparameters:\n  - {name: tint, value: " + tint + "}\n");
		};
		glass("clear", "[1, 1, 1, 1]");
		glass("red", "[0.9, 0.2, 0.2, 1]");

		// Over all the lamp lights, and past what its own fitting hides of a ray's way. The ceiling is
		// lit by the probes alone, and is not seen through the pane.
		const entt::entity pane = room.Wall({0.0, 1.05, 0.0}, {0.45, 0.005, 0.45});
		auto &mesh = room.scene.Registry().get<Scene::MeshComponent>(pane);
		mesh.material = "materials/clear.material.yaml";
		room.Volume({0.0, 0.0, 0.0}, {2.0, 1.5, 2.0});
		room.Frames(Room::kLoaded);
		room.Fill();
		const auto redder = [&]
		{
			room.Frames(60);
			const Render::TextureData shot = room.Shot();
			return LinearOf(Render::Channel(shot, 60, 25, 0)) /
			       LinearOf(Render::Channel(shot, 60, 25, 1));
		};
		const double clear = redder();
		mesh.material = "materials/red.material.yaml";
		CHECK(redder() > 3.0 * clear);
	}
}


TEST_CASE(
    "Probes: another view of a room is lit by them, as they follow too: half the window, or a screen")
{
	Room room;
	if (!room.pRenderer)
		return;
	entt::registry &registry = room.scene.Registry();
	room.Volume({0.0, 0.0, 0.0}, {2.0, 1.5, 2.0});
	const entt::entity other = registry.create();
	registry.emplace<Scene::CameraComponent>(other, registry.get<Scene::CameraComponent>(room.camera));
	registry.get<Scene::CameraComponent>(other).active = false;
	registry.get<Scene::CameraComponent>(other).position = {0.6, 0.3, 1.5};
	registry.emplace<Scene::HalfCameraComponent>(other);
	room.Frames(Room::kLoaded);
	room.Fill();
	room.Frames(20);
	const Render::TextureData lit = room.Shot();
	CHECK(room.pRenderer->GetFrameStats().otherViews == 1);
	CHECK(Render::Channel(lit, 240, 25, 1) > 40);

	// What the right half shows is what the left does from there.
	std::swap(
	    registry.get<Scene::CameraComponent>(room.camera).position,
	    registry.get<Scene::CameraComponent>(other).position);
	room.Frames(20);
	const Render::TextureData swapped = room.Shot();
	int most = 0;
	for (std::uint32_t y = 0; y < lit.height; ++y)
		for (std::uint32_t x = 0; x < lit.width / 2; ++x)
			most = std::max(
			    most,
			    std::abs(
			        Render::Channel(lit, x + lit.width / 2, y, 1) - Render::Channel(swapped, x, y, 1)));
	CHECK(most <= 2);

	auto &light = registry.get<Scene::LightComponent>(room.lamp);
	light.active = false;
	room.Frames(30);
	const Render::TextureData dark = room.Shot();
	for (const std::uint32_t x : {80u, 240u})
		CHECK(
		    LinearOf(Render::Channel(dark, x, 25, 1)) <
		    0.06 * LinearOf(Render::Channel(swapped, x, 25, 1)));

	// On a screen in another place, before the window's camera there.
	constexpr Scene::ScreenHandle kScreen{0, 1};
	constexpr double kAway = 100.0;
	room.Put(
	    "base/materials/display.material.yaml", "version: 1\nprogram: mesh\nparameters:\n"
	                                            "  - {name: baseColor, value: [0, 0, 0, 1]}\n"
	                                            "  - {name: emissive, value: [1, 1, 1, 1000]}\n"
	                                            "textures:\n  - {slot: emissive, screen: face}\n");
	const entt::entity display = room.Wall({kAway, 0.0, 0.0}, glm::dvec3{1.0});
	registry.get<Scene::MeshComponent>(display).material = "materials/display.material.yaml";
	registry.emplace<Scene::ScreensComponent>(display).places = {{"face", kScreen}};
	room.screens = {{kScreen, 128, 128}};
	registry.remove<Scene::HalfCameraComponent>(other);
	registry.emplace<Scene::ScreenCameraComponent>(
	    other, Scene::ScreenCameraComponent{.screen = kScreen, .rate = 0.0f});
	registry.get<Scene::CameraComponent>(room.camera).position = {kAway, 0.0, 8.0};
	room.Frames(Room::kSettled);
	const auto shown = [&] { return Render::Channel(room.Shot(), 160, 30, 1); };
	CHECK(shown() <= 8);
	light.active = true;
	room.Frames(30);
	CHECK(room.pRenderer->GetFrameStats().otherViews == 1);
	CHECK(shown() > 40);
}
