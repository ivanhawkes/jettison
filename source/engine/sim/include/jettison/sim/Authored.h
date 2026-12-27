#pragma once

#include <entt/entt.hpp>

#include <any>
#include <functional>
#include <map>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <jettison/sim/SimWorld.h>

namespace Jettison::Sim
{
// What an entity was made from: a piece of the game's content by name, such as a level, and the thing's
// name in it. Given by AuthoredThings::Reconcile alone. A game may take it off, and the thing then
// counts as destroyed, its entity living on as any other. Registered with Reflect, both fields Saved,
// by RegisterTypes; a world registers it by AuthoredThings::Attach.
struct Authored
{
	std::string piece;
	std::string name;

	friend bool operator==(const Authored &, const Authored &) = default;
};

// A thing as the content has it now.
struct AuthoredThing
{
	std::string name;

	// Nothing in play changes it, as a wall: a load takes the content's. One that is not, as a door or
	// a crate, has a state, and a load keeps the save's.
	bool still{false};

	// Gives the entity its components, each one the world saves (SimWorld::RegisterComponent). The
	// registry is one of its own, which holds that entity alone: another thing it names is found by
	// AuthoredThings::Find, if it is before this one in the content.
	std::function<void(entt::registry &, entt::entity)> make;
};

// The things a world's content made, by name, so a save and a changed level can agree
// (docs/persistence.md, "A save and a changed level"). A game calls Reconcile for each piece as it
// makes a world's initial state, and again after each load of a save, on a server as in the shell;
// nothing in the engine calls it. A client that predicts never does after its start: its world is its
// server's, and Predictor's loads are of its own saves.
//
// A service, for what the entities cannot say: the names of the things destroyed since. The lookup is
// made from the entities, and is no state. A world that does not attach it saves and hashes as it would
// without it.
class AuthoredThings final : public WorldService
{
  public:
	static constexpr std::string_view kServiceName = "Authored";

	// Registers Authored with the world, and the service, which the world owns.
	static AuthoredThings &Attach(SimWorld &world);

	// Asked of each thing the content has dropped: true to keep it, still under its name.
	using Keep = std::function<bool(std::string_view name, entt::entity entity)>;

	// Brings the piece's things in the world to what the content has now, which is all of the piece:
	//  - a thing the content dropped is destroyed, and logged, unless keep says otherwise;
	//  - a thing destroyed since it was made stays gone, however it was destroyed;
	//  - a still thing has exactly the components the content gives it, on the entity it was;
	//  - a thing with a state is left as it is;
	//  - a thing new to the world is made: at the start, every one.
	// Those dropped go in the order of their names, then the rest are made and mended in the content's,
	// so one save and one content give one world. Where nothing differs, nothing changes. What names an
	// entity destroyed here holds an identifier that is no longer valid, as after any destroyed in
	// play, and names no other. Called between steps, and before a Predictor is made. Throws
	// std::invalid_argument, changing nothing, for two things of one name; and what a make throws, or
	// std::logic_error for one that makes another entity or gives a component the world does not save,
	// with the things before it already done.
	void Reconcile(
	    std::string_view piece, std::span<const AuthoredThing> content, const Keep &keep = {});

	// The entity of that name, by lookup, or null for one never made or destroyed since.
	entt::entity Find(std::string_view piece, std::string_view name) const;

	// The names of the piece's things destroyed since they were made, in order.
	std::vector<std::string> Destroyed(std::string_view piece) const;

	void Save(Serialise::BinaryWriter &writer) const override;

	// Refuses a save with two things of one name, or one both there and destroyed.
	std::any Prepare(
	    Serialise::BinaryReader &reader, const entt::registry &loaded,
	    std::span<const entt::meta_any> queued, double simSeconds) const override;

	void Commit(std::any &prepared) noexcept override;

  private:
	// Every thing made, by name. One destroyed keeps its entry, whose entity is then no longer it, so
	// nothing has to be told of it: that is how it is known to have been destroyed.
	using Names = std::map<std::string, entt::entity, std::less<>>;
	using Pieces = std::map<std::string, Names, std::less<>>;

	explicit AuthoredThings(SimWorld &world);

	// The entry's entity, if it is still the thing.
	entt::entity Held(std::string_view piece, const Names::value_type &entry) const;

	SimWorld &m_world;
	Pieces m_pieces;
};
} // namespace Jettison::Sim
