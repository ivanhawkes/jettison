#include <jettison/app/Footing.h>

#include <doctest/doctest.h>

#include <glm/gtc/matrix_transform.hpp>

#include <optional>
#include <string>

#include <jettison/animation/Components.h>
#include <jettison/cues/CueQueue.h>
#include <jettison/physics/Components.h>
#include <jettison/physics/PhysicsWorld.h>
#include <jettison/physics/SnapshotPicker.h>
#include <jettison/scene/Components.h>
#include <jettison/scene/SceneSystems.h>
#include <jettison/sim/SimWorld.h>
#include <jettison/sim/Snapshot.h>

using namespace Jettison;

namespace
{
const std::uint64_t kYard = Sim::FrameId("yard");

// A floor of three parts side by side along X, two metres each: gravel, one that says nothing, so the
// floor's own concrete, and a crate standing on it of its own; and a walker of no surface.
struct Yard
{
	Yard()
	{
		Physics::RegisterTypes();
		world.RegisterComponent<Sim::Transform>();
		world.RegisterComponent<Sim::InFrame>();
		Physics::PhysicsWorld &physics = Physics::PhysicsWorld::Attach(world);
		world.ShowInSnapshots<Physics::Body>();
		Physics::ShapeDefinition part;
		part.halfExtents = glm::vec3{1.0f, 0.1f, 1.0f};
		part.offset = {0.0f, -0.1f, 0.0f};
		part.surface = "gravel";
		Physics::ShapeDefinition floor;
		floor.kind = Physics::ShapeKind::Compound;
		floor.surface = "concrete";
		floor.parts = {part, part};
		floor.parts[1].offset.x = 2.0f;
		floor.parts[1].surface.reset();
		physics.DefineShape("floor", floor);
		Physics::ShapeDefinition box;
		physics.DefineShape("walker", box);
		box.surface = "wood";
		physics.DefineShape("crate", box);
		Add("floor", {0.0, 0.0, 0.0});
		Add("crate", {6.0, 0.5, 0.0});
		walker = Add("walker", {0.0, 0.5, 0.0});
		shown = Sim::Capture(world);
		picker.emplace(physics);
	}


	entt::entity Add(const std::string &shape, const glm::dvec3 &place)
	{
		entt::registry &registry = world.Registry();
		const entt::entity entity = registry.create();
		registry.emplace<Sim::Transform>(entity, Sim::Transform{place});
		registry.emplace<Sim::InFrame>(entity, kYard);
		registry.emplace<Physics::Body>(entity, Physics::Body{Physics::BodyKind::Static, shape});
		return entity;
	}


	App::Footing Footing() const
	{
		return {*picker, shown, shown, 1.0, kYard};
	}

	Sim::SimWorld world{1.0 / 60.0, 1};
	entt::entity walker{entt::null};
	Sim::Snapshot shown;
	std::optional<Physics::SnapshotPicker> picker;
};
} // namespace


TEST_CASE("Footing: the surface underfoot is the part's own, its shape's, or none, past the walker")
{
	const Yard yard;
	const auto under = [&](const glm::dvec3 &feet)
	{ return yard.Footing().Under(feet, {0.0, 1.0, 0.0}, yard.walker); };
	CHECK(under({0.0, 0.0, 0.0}) == "gravel");
	CHECK(under({2.0, 0.0, 0.0}) == "concrete");
	CHECK(under({6.0, 1.0, 0.0}) == "wood");
	CHECK(under({6.0, 1.3, 0.0}) == "wood");

	// Over nothing within reach.
	CHECK(under({0.0, 2.0, 0.0}).empty());
	CHECK(under({20.0, 0.0, 0.0}).empty());
}


TEST_CASE("Footing: a step's cue says what it lands on and how fast, and any other clip's neither")
{
	const Yard yard;
	entt::registry scene;
	const entt::entity proxy = scene.create();
	scene.emplace<Scene::SimProxyComponent>(proxy, yard.walker);
	scene.emplace<Scene::WorldTransformComponent>(proxy);
	const entt::entity model = scene.create();
	scene.emplace<Scene::ParentComponent>(model, proxy);
	scene.emplace<Scene::WorldTransformComponent>(model);
	scene.emplace<Animation::LocomotionComponent>(model).velocity = {0.0f, 0.0f, 1.5f};

	Cues::CueQueue cues;
	std::optional<std::string> surface;
	std::optional<double> speed;
	int heard = 0;
	const auto listen = [&](const Cues::Cue &cue)
	{
		++heard;
		CHECK(cue.entity == model);
		const auto *pSurface = cue.Get<std::string_view>(App::kSurfaceValue);
		surface = pSurface != nullptr ? std::optional{std::string{*pSurface}} : std::nullopt;
		const auto *pSpeed = cue.Get<double>(App::kSpeedValue);
		speed = pSpeed != nullptr ? std::optional{*pSpeed} : std::nullopt;
	};
	cues.Listen("foot", listen);
	cues.Listen("clamp", listen);
	const App::Footing footing = yard.Footing();
	App::SendClipEvent(cues, scene, {model, "foot.left"}, &footing);
	cues.Deliver();
	CHECK(surface == "gravel");
	CHECK(speed == 1.5);

	// In a game that picks nowhere, the speed alone.
	App::SendClipEvent(cues, scene, {model, "foot.right"}, nullptr);
	cues.Deliver();
	CHECK_FALSE(surface.has_value());
	CHECK(speed == 1.5);
	App::SendClipEvent(cues, scene, {model, "clamp.closed"}, &footing);
	cues.Deliver();
	CHECK_FALSE(speed.has_value());
	CHECK(heard == 3);

	// A tag's event is the tag's cue, not this one's.
	App::SendClipEvent(cues, scene, {model, "hold:body.stride"}, &footing);
	cues.Deliver();
	CHECK(cues.Unanswered().empty());
}
