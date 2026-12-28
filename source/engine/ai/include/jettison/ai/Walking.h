#pragma once

#include <entt/entt.hpp>
#include <glm/vec3.hpp>

#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

#include <jettison/ai/Navigation.h>
#include <jettison/sim/Controller.h>
#include <jettison/sim/Reason.h>

namespace Jettison::Physics
{
class PhysicsWorld;
}
namespace Jettison::Sim
{
class SimWorld;
}
namespace Jettison::Spatial
{
class FrameIndices;
}

namespace Jettison::Ai
{
// Characters that find their own way on foot (docs/ai.md, "Walking").

// A character (Physics::Character) that walks over a mesh. Registered with Reflect, every field Saved,
// by RegisterTypes.
struct Walker
{
	// By its name (NavigationMeshes), and the entity whose axes it is in, such as a deck, or null for
	// the frame's own.
	std::string mesh;
	entt::entity on{entt::null};

	// In metres a second, and how near its destination it has arrived.
	float speed{1.4f};
	float arrival{0.5f};

	bool operator==(const Walker &) const = default;
};

enum class WalkState : std::uint8_t
{
	Going,
	Arrived,

	// It cannot get on (WalkBlocked). It goes on looking for a way, and goes when there is one.
	Blocked,

	// At a link's near end, for the game to take it over and send it on.
	AtLink
};

// What the last corner a walker knows of is.
enum class WalkEnd : std::uint8_t
{
	Turn,
	Destination,

	// As near as it can get.
	Short,
	Link,

	// Out of another's way.
	Aside
};

// Where a walker is going, set by SetWalk, and how it is getting on. The way itself is looked for again
// and never saved; what is here is what the walker does until it is. Registered with Reflect, every
// field Saved, by RegisterTypes.
struct WalkTo
{
	// This and the corners in the mesh's axes.
	glm::dvec3 destination{0.0};

	// The next corners of its way, as many as it knows of, and what the last of them is.
	glm::dvec3 corner{0.0};
	glm::dvec3 after{0.0};
	std::uint8_t corners{0};
	WalkEnd end{WalkEnd::Turn};
	WalkState state{WalkState::Going};

	// The link that corner is at, by its place among the definition's, and whether it is taken from its
	// to.
	std::uint32_t link{0};
	bool back{false};

	// Whom it makes way for, while it does (WalkEnd::Aside).
	entt::entity asideFor{entt::null};

	// The step it is due to look for its way again from; the one longest due looks first.
	std::uint64_t due{0};

	// Where it last got to, and the step it did: a walker that has not moved on since is held up.
	glm::dvec3 mark{0.0};
	std::uint64_t marked{0};

	bool operator==(const WalkTo &) const = default;
};

// A body that shuts the ground under its shape's box to walkers: a door, or a crate put down. Where it
// is as each step begins is what counts, so an open door shuts nothing but where its leaf is.
// Registered with Reflect by RegisterTypes.
struct Blocks
{
	bool operator==(const Blocks &) const = default;
};

// The commands that send a walker to a place on its mesh, in the mesh's axes, and stop it. Either does
// nothing for one no longer in the world, and is refused, with a WalkRefused, from a sender that does
// not command it (Sim::MayCommand); SetWalk is for an entity that is no walker of a mesh there is, and
// for a destination that is not on it. Registered with Reflect, every field Saved, by RegisterTypes.
struct SetWalk
{
	Sim::Controller sender;
	entt::entity walker{entt::null};
	glm::dvec3 destination{0.0};
};
struct ClearWalk
{
	Sim::Controller sender;
	entt::entity walker{entt::null};
};

// Raised as a walker arrives, and again if it made way for another and has come back; as it cannot get
// on, and why, once until it moves again; as it comes to a link's near end, with the end to put it down
// at, in the mesh's axes, before it is sent on by another SetWalk; and as a command is refused.
// Registered with Reflect, every field Saved, by RegisterTypes.
struct WalkArrived
{
	entt::entity walker{entt::null};
};
struct WalkBlocked
{
	entt::entity walker{entt::null};
	Sim::Reason reason;
};
struct WalkerAtLink
{
	entt::entity walker{entt::null};
	std::string kind;
	glm::dvec3 to{0.0};
};
struct WalkRefused
{
	Sim::Controller sender;
	entt::entity walker{entt::null};
	Sim::Reason reason;
};

// What Blocks in a frame, in entity order, on a mesh whose axes are there in it.
std::vector<Blocker> BlockersOn(
    const entt::registry &world, const Physics::PhysicsWorld &physics, std::uint64_t frame,
    const Sim::Transform &on);

// Walking in a simulation world: the components, the commands, and the system "walking", after the
// spatial index's ("spatial") and before the flight model's ("flight"). Each step, for the walkers in
// entity order:
//   1. Those due look for their way, from where they are, round what Blocks: the longest due first,
//      kMostWays a step, and each again kLookAgain steps later, so that a door that shuts turns them
//      round. One off the mesh goes to the nearest place on it.
//   2. Each heads for its next corner, turned aside from the others by the velocity, of a few tried,
//   that
//      keeps it nearest its way and longest clear of them; both of two who meet keep to their right.
//   3. One held up is made way for by whoever is on its way: those standing, and of the rest those
//   after
//      it in entity order, go to the nearest place clear of it, and then on. So of any that meet where
//      only one can pass, the first by entity passes.
// It turns a character about its mesh's up to face as it walks, and sets its
// Physics::CharacterControls, which nothing else may then.
//
// The world holds it from Attach on, through the systems and commands it registers.
class Walking
{
  public:
	static constexpr std::string_view kSystemName = "walking";

	// How many ways are looked for in a step, and the steps from one look to the next.
	static constexpr std::size_t kMostWays = 16;
	static constexpr std::uint64_t kLookAgain = 30;

	// Registers the components, the commands and the system, which reads the physics world and the
	// spatial index given, both the same world's, whose characters are attached. Throws
	// std::logic_error as SimWorld's registrations do, for one already made.
	static Walking &Attach(
	    Sim::SimWorld &world, const Physics::PhysicsWorld &physics,
	    const Spatial::FrameIndices &indices, NavigationMeshes meshes);

	// Has meshes beside those of the world's pieces that are held: each read with its piece, and the
	// mesh made again as what is held changes, of it alone, so that walking is as much the state's as
	// ever. A walker may be sent over ground that is not held, and goes as near as it gets until it is;
	// one that is put by (Physics::Stopped) waits, and is not blocked. Pieces are attached to the
	// physics world, and none is read yet.
	static Walking &Attach(
	    Sim::SimWorld &world, Physics::PhysicsWorld &physics, const Spatial::FrameIndices &indices,
	    NavigationMeshes meshes, PiecedMeshes pieced);

	const NavigationMeshes &Meshes() const
	{
		return m_meshes;
	}

  private:
	struct Person;

	// What is shut of a mesh under an entity, kept from step to step for as long as the same stands on
	// it.
	struct Shut
	{
		std::vector<Blocker> blockers;
		NavigationCuts cuts;
	};

	// A mesh of pieces, and what of it is held.
	struct Held
	{
		PiecedMesh mesh;
		NavigationParts parts;
		std::shared_ptr<const NavigationMesh> pMesh;
	};

	Walking(
	    const Physics::PhysicsWorld &physics, const Spatial::FrameIndices &indices,
	    NavigationMeshes meshes);

	// Makes again each mesh of pieces that others are held of than it is made of.
	void Hold(const entt::registry &registry);

	// Whether the place, in its mesh's axes, is over a piece of the walker's ground that is not held.
	bool Beyond(
	    const entt::registry &registry, const Walker &walker, std::uint64_t frame,
	    const glm::dvec3 &place) const;

	void Step(Sim::SimWorld &world);

	const NavigationMesh *MeshOf(const Walker &walker) const;

	// Every character there is, in entity order.
	std::vector<Person> People(const entt::registry &registry) const;

	void MakeWay(std::vector<Person> &people, std::uint64_t step) const;

	void LookForWays(Sim::SimWorld &world, std::vector<Person> &people);

	// What the walker has come to: a corner, its end, or a stand.
	void GetOn(Sim::SimWorld &world, std::vector<Person> &people) const;

	void Walk(Sim::SimWorld &world, std::vector<Person> &people) const;

	const Physics::PhysicsWorld &m_physics;
	const Spatial::FrameIndices &m_indices;
	NavigationMeshes m_meshes;
	std::map<std::string, Held, std::less<>> m_held;

	// By what number physics has their parts (Physics::PhysicsWorld::ReadWith).
	std::size_t m_companion{0};


	// By a mesh, the entity it is under, and the frame.
	std::map<std::tuple<std::string, entt::entity, std::uint64_t>, Shut> m_shut;
};
} // namespace Jettison::Ai
