#include "LabWorld.h"

#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <cstddef>
#include <format>
#include <functional>
#include <memory>
#include <stdexcept>
#include <string_view>
#include <utility>
#include <vector>

#include <jettison/audio/Rooms.h>
#include <jettison/audio/SurfaceSounds.h>
#include <jettison/ecs/Scheduler.h>
#include <jettison/physics/Character.h>
#include <jettison/physics/Components.h>
#include <jettison/physics/PhysicsWorld.h>
#include <jettison/physics/Shape.h>
#include <jettison/reflect/Reflect.h>
#include <jettison/sim/DefinitionRegistry.h>
#include <jettison/sim/Order.h>
#include <jettison/sim/SimWorld.h>
#include <jettison/sim/Snapshot.h>

#include "Plan.h"

namespace Jettison::SoundLab
{
namespace
{
constexpr std::string_view kWalkerShape = "walker";
constexpr float kWalkerMass = 70.0f;
constexpr double kGravity = 9.81;

// What a door is of, for what it lets by when it is shut: a definition of its own (defs/surfaces).
constexpr std::string_view kDoorSurface = "door";

// How long a door takes from shut to open, in seconds.
constexpr double kDoorSeconds = 0.9;


class LabModel final : public Physics::FrameModel
{
  public:
	bool HasBody(std::string_view /*body*/) const override
	{
		return false;
	}


	Sim::Transform BodyAt(std::string_view /*body*/, double /*simSeconds*/) const override
	{
		return {};
	}


	std::function<glm::dvec3(const glm::dvec3 &)> GravityAt(double /*simSeconds*/) const override
	{
		return [](const glm::dvec3 &) { return glm::dvec3{0.0, -kGravity, 0.0}; };
	}
};


std::string LeafShape(std::size_t door)
{
	return std::format("leaf-{}", door);
}


// A slab has a shape for each surface, since a surface is its shape's, and a world's shapes are defined
// once, before it starts.
std::string SlabShape(std::size_t slab, std::string_view surface)
{
	return std::format("slab-{}/{}", slab, surface);
}


std::string_view SurfaceOf(const Slab &slab, const Audio::RoomDefinition &room)
{
	const std::string &own = slab.side == Side::Floor     ? room.floor
	                         : slab.side == Side::Ceiling ? room.ceiling
	                                                      : room.walls;
	return own.empty() ? room.walls : own;
}


// Calls back with each body of a room's shell and the shape it is to have to be of that.
void EachLined(auto &registry, const LineRoom &lining, const auto &act)
{
	Audio::RoomDefinition room;
	room.walls = lining.walls;
	room.floor = lining.floor;
	room.ceiling = lining.ceiling;
	for (const entt::entity entity : registry.template view<const Shell>())
	{
		const std::uint32_t index = registry.template get<const Shell>(entity).slab;
		const Slab &slab = Slabs().at(index);
		if (slab.surface.empty() && Places()[slab.place].room == lining.room)
			act(registry.template get<Physics::Body>(entity), SlabShape(index, SurfaceOf(slab, room)));
	}
}


glm::dvec3 MiddleOf(const DoorPlan &door, double open)
{
	return door.sill + glm::dvec3{0.0, door.height / 2.0, 0.0} + SlideOf(door) * (open * door.width);
}


entt::entity Make(entt::registry &registry, const glm::dvec3 &at, const Physics::Body &body)
{
	const entt::entity entity = registry.create();
	registry.emplace<Sim::Transform>(entity, Sim::Transform{at});
	registry.emplace<Sim::InFrame>(entity, LabFrame());
	registry.emplace<Physics::Body>(entity, body);
	return entity;
}


void MoveDoors(entt::registry &registry, double fixedStep)
{
	for (const entt::entity entity : Sim::InEntityOrder<Leaf>(registry))
	{
		auto &leaf = registry.get<Leaf>(entity);
		const double most = fixedStep / kDoorSeconds;
		leaf.open += std::clamp(leaf.toOpen - leaf.open, -most, most);
		registry.get<Sim::Transform>(entity).position = MiddleOf(Doors().at(leaf.door), leaf.open);
	}
}
} // namespace


std::uint64_t LabFrame()
{
	return Sim::FrameId("sound-lab");
}


void LabWorld::RegisterTypes()
{
	Physics::RegisterTypes();
	Audio::RegisterSurfaceSounds();
	Audio::RegisterRooms();
	static const bool registered = []
	{
		using namespace Reflect;
		RegisterType<Leaf>("SoundLab.Leaf")
		    .Field<&Leaf::door>("door", Attribute::Saved)
		    .Field<&Leaf::open>("open", Attribute::Saved)
		    .Field<&Leaf::toOpen>("toOpen", Attribute::Saved);
		RegisterType<Shell>("SoundLab.Shell").Field<&Shell::slab>("slab", Attribute::Saved);
		RegisterType<MoveDoor>("SoundLab.MoveDoor")
		    .Field<&MoveDoor::door>("door", Attribute::Saved)
		    .Field<&MoveDoor::open>("open", Attribute::Saved);
		RegisterType<PutWalker>("SoundLab.PutWalker").Field<&PutWalker::feet>("feet", Attribute::Saved);
		RegisterType<LineRoom>("SoundLab.LineRoom")
		    .Field<&LineRoom::room>("room", Attribute::Saved)
		    .Field<&LineRoom::walls>("walls", Attribute::Saved)
		    .Field<&LineRoom::floor>("floor", Attribute::Saved)
		    .Field<&LineRoom::ceiling>("ceiling", Attribute::Saved);
		return true;
	}();
	(void)registered;
}


void LabWorld::LoadContent(
    const Vfs::FileSystem & /*files*/, std::span<const Host::Package> /*packages*/,
    Sim::DefinitionRegistry &definitions)
{
	definitions.Load<Audio::SurfaceSound>(
	    Audio::kSurfaceSoundDirectory, Serialise::FormatVersion{Audio::kSurfaceSoundVersion});
	definitions.Load<Audio::RoomDefinition>(
	    Audio::kRoomDirectory, Serialise::FormatVersion{Audio::kRoomVersion});
	for (const Place &place : Places())
		if (!place.room.empty() && definitions.Find<Audio::RoomDefinition>(place.room) == nullptr)
			throw std::runtime_error(std::format("no {}/{}.yaml", Audio::kRoomDirectory, place.room));
}


void LabWorld::RegisterWorld(Sim::SimWorld &world, const Sim::DefinitionRegistry &definitions)
{
	m_pDefinitions = &definitions;
	Physics::PhysicsWorld &physics = Physics::ComposePhysicalWorld(world);
	physics.AttachCharacters(world);
	world.RegisterComponent<Leaf>();
	world.RegisterComponent<Shell>();
	world.ShowInSnapshots<Leaf>();

	Physics::ShapeDefinition box;
	const std::vector<std::string> surfaces = definitions.Names<Audio::SurfaceSound>();
	for (std::size_t slab = 0; slab < Slabs().size(); ++slab)
	{
		box.halfExtents = Slabs()[slab].half;
		for (const std::string &surface : surfaces)
		{
			box.surface = surface;
			physics.DefineShape(SlabShape(slab, surface), box);
		}
	}
	box.surface = kDoorSurface;
	for (std::size_t door = 0; door < Doors().size(); ++door)
	{
		box.halfExtents = LeafOf(Doors()[door]);
		physics.DefineShape(LeafShape(door), box);
	}
	Physics::ShapeDefinition capsule;
	capsule.kind = Physics::ShapeKind::Capsule;
	capsule.radius = kWalkerRadius;
	capsule.halfHeight = kWalkerHalfHeight;
	physics.DefineShape(std::string{kWalkerShape}, capsule);
	physics.DefineFrame(LabFrame(), std::make_unique<LabModel>());

	world.RegisterCommand<MoveDoor>(
	    [](Sim::SimWorld &target, const MoveDoor &command)
	    {
		    const entt::entity leaf = FindLeaf(target.Registry(), command.door);
		    if (leaf != entt::null)
			    target.Registry().get<Leaf>(leaf).toOpen = std::clamp(command.open, 0.0, 1.0);
	    });
	world.RegisterCommand<PutWalker>(
	    [](Sim::SimWorld &target, const PutWalker &command)
	    {
		    const entt::entity walker = FindWalker(target.Registry());
		    target.Registry().get<Sim::Transform>(walker).position =
		        command.feet + glm::dvec3{0.0, kWalkerMiddle, 0.0};
	    });
	world.RegisterCommand<LineRoom>(
	    [](Sim::SimWorld &target, const LineRoom &command)
	    {
		    EachLined(
		        target.Registry(), command,
		        [](Physics::Body &body, std::string shape) { body.shape = std::move(shape); });
	    });
	world.RegisterSystem(
	    {.name = "sound-lab.doors",
	     .phase = Ecs::TickPhase::Simulation,
	     .access = Ecs::Access::Of<>().Writing<Leaf, Sim::Transform>(),
	     .after = {},
	     .run = MoveDoors,
	     .before = {std::string{Physics::PhysicsWorld::kSystemName}}});
}


void LabWorld::CreateInitialState(Sim::SimWorld &world)
{
	entt::registry &registry = world.Registry();
	for (std::size_t index = 0; index < Slabs().size(); ++index)
	{
		const Slab &slab = Slabs()[index];
		const std::string_view surface =
		    !slab.surface.empty()
		        ? slab.surface
		        : SurfaceOf(
		              slab, *m_pDefinitions->Find<Audio::RoomDefinition>(Places()[slab.place].room));
		const entt::entity entity =
		    Make(registry, slab.middle, {Physics::BodyKind::Static, SlabShape(index, surface)});
		registry.emplace<Shell>(entity, static_cast<std::uint32_t>(index));
	}
	for (std::size_t index = 0; index < Doors().size(); ++index)
	{
		const DoorPlan &door = Doors()[index];
		const entt::entity leaf =
		    Make(registry, MiddleOf(door, door.open), {Physics::BodyKind::Kinematic, LeafShape(index)});
		registry.emplace<Leaf>(leaf, static_cast<std::uint32_t>(index), door.open, door.open);
	}
	const entt::entity walker = Make(
	    registry, Places().front().stands + glm::dvec3{0.0, kWalkerMiddle, 0.0},
	    {Physics::BodyKind::Character, std::string{kWalkerShape}, kWalkerMass});
	registry.emplace<Physics::Character>(walker);
}


bool IsLined(const entt::registry &world, const LineRoom &lining)
{
	bool lined = true;
	EachLined(
	    world, lining, [&](const Physics::Body &body, const std::string &shape)
	    { lined = lined && body.shape == shape; });
	return lined;
}


entt::entity FindWalker(const entt::registry &world)
{
	const auto walkers = world.view<const Physics::Character>();
	return walkers.empty() ? entt::entity{entt::null} : walkers.front();
}


entt::entity FindLeaf(const entt::registry &world, std::size_t door)
{
	for (const auto [entity, leaf] : world.view<const Leaf>().each())
		if (leaf.door == door)
			return entity;
	return entt::null;
}
} // namespace Jettison::SoundLab
