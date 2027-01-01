#pragma once

#include <entt/entt.hpp>

#include <algorithm>
#include <any>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include <jettison/core/Assert.h>
#include <jettison/ecs/Scheduler.h>
#include <jettison/jobs/WorkerPool.h>
#include <jettison/math/Random.h>
#include <jettison/serialise/Binary.h>
#include <jettison/serialise/Migration.h>
#include <jettison/sim/CommandQueue.h>
#include <jettison/sim/Events.h>
#include <jettison/sim/Snapshot.h>
#include <jettison/time/Clock.h>

namespace Jettison::Sim
{
namespace Detail
{
// EnTT's snapshot and snapshot loader call an archive with entity counts, entities and
// components; these hand each to the binary streams. Through the snapshot, the save keeps the
// entity storage as it was (packed order, free list, the next identifier) and every component
// storage in its packed order, so a loaded world creates the same entities and its views visit
// them in the same order as the world that was saved.
struct SnapshotOutput
{
	Serialise::BinaryWriter &writer;

	void operator()(std::uint32_t count)
	{
		writer.WriteUnsigned(count, 4);
	}

	void operator()(entt::entity entity)
	{
		writer.Write(entity);
	}

	template <typename T> void operator()(const T &component)
	{
		writer.Write(component);
	}
};

struct SnapshotInput
{
	Serialise::BinaryReader &reader;

	// For a component's storage, the registry its entities were loaded into: EnTT's loader makes an
	// entity it is given that the registry lacks, and asserts it made the one asked for, which the
	// save fuzz target found a component's storage naming (snapshot.hpp, 2026-11-28).
	const entt::registry *pRegistry{nullptr};

	// And its storage, where the loader puts each value before it asks for the next: the loader asserts
	// on an entity given one twice, which the save fuzz target found (sparse_set.hpp, 2026-11-28).
	const entt::sparse_set *pStorage{nullptr};

	// Every counted item is at least an entity's four bytes, so a count the data cannot hold is
	// refused before the loader reserves storage for it.
	void operator()(std::uint32_t &count)
	{
		count = static_cast<std::uint32_t>(reader.ReadUnsigned(4));
		if (count > reader.Remaining() / 4)
			reader.Fail("the count is more than the data holds");
	}

	void operator()(entt::entity &entity)
	{
		reader.Read(entity);
		if (pRegistry == nullptr || entity == entt::null)
			return;
		if (!pRegistry->valid(entity))
			reader.Fail("a component is given to an entity the save does not hold");
		if (pStorage->contains(entity))
			reader.Fail("a component is given to an entity twice");
	}

	template <typename T> void operator()(T &component)
	{
		reader.Read(component);
	}
};

// A storage saved at an earlier version of its component: each value read as its record, brought
// up by the component's chain, then read as the type is now.
struct MigratingInput : SnapshotInput
{
	const Serialise::Migrations<Serialise::BinaryRecord> &migrations;
	std::uint32_t version;

	using SnapshotInput::operator();

	template <typename T> void operator()(T &component)
	{
		Serialise::BinaryRecord record = reader.ReadRecord();
		migrations.Run(record, version);
		record.ReadInto(component);
	}
};

// Writes each sample's value over again, and says so, if the samples are of the very entities the
// storage holds; if not, some may have been written, and the samples are to be made again. The samples
// keep their order, so a capture of the entities the last one had sorts nothing, and each copy goes
// where its entity's last was, into the memory it holds.
template <typename Sample, typename Storage, typename Write>
bool Refresh(std::vector<Sample> &samples, const Storage *pStorage, Write write)
{
	if (pStorage == nullptr || pStorage->size() != samples.size())
		return false;
	for (Sample &sample : samples)
	{
		if (!pStorage->contains(sample.entity))
			return false;
		write(sample, pStorage->get(sample.entity));
	}
	return true;
}

// Every storage's size, the entities' own and how many of them are alive first: what a
// ComputeThenApply's items must leave as it was, since the packed order a save keeps rests on it.
std::vector<std::size_t> StorageSizes(const entt::registry &registry);

// The name Reflect registered a type under; throws std::logic_error if it has none.
std::string_view ReflectedName(const entt::meta_type &type, std::string_view what);
} // namespace Detail

// State the world keeps outside its registry, in a service it owns: physics' bodies and their
// contacts, which live in Jolt. A service is saved beside the components, so its state is in the
// save and the hash as theirs is, and a world loaded from a save carries on as the one saved did.
// Its systems are registered with the world like any other, and reach it through what they capture.
class WorldService
{
  public:
	WorldService() = default;

	virtual ~WorldService() = default;

	WorldService(const WorldService &) = delete;

	WorldService &operator=(const WorldService &) = delete;

	// The state, after the world's components. Part of Save, so of StateHash.
	virtual void Save(Serialise::BinaryWriter &writer) const = 0;

	// Reads a save's state against the registry the save is being loaded into, which is complete
	// but not yet the world's, the commands the save queues, in the order they will run, and the time
	// the save was taken at, which the world's clock will read. A service whose state answers for
	// queued work, such as a ledger of the requests it queued, checks the two agree. Returns the state
	// read, everything it needs already allocated, for Commit. Throws FormatError, through reader.Fail,
	// for state that does not fit, and the world is then as it was.
	virtual std::any Prepare(
	    Serialise::BinaryReader &reader, const entt::registry &loaded,
	    std::span<const entt::meta_any> queued, double simSeconds) const = 0;

	// Moves what Prepare returned into place, once that registry is the world's. It cannot throw, so
	// the world takes the whole save or none of it.
	virtual void Commit(std::any &prepared) noexcept = 0;

	// Puts what the service's state holds of time where it has it at the time given, which the clock is
	// about to be put at (SimWorld::StartAt), so a save taken before the next step is of one moment.
	virtual void StartAt(SimWorld & /*world*/, double /*simSeconds*/)
	{
	}
};

class SimWorld;

// How a system tells SimWorld::FastForward which steps it can be passed over in: those in which, with
// no command applied, it would write nothing, or only what a formula of the clock gives.
struct Quiet
{
	// The first step, by the count the clock reads as it begins (Time::SimClock::Step), the system
	// has to run in, the world as the last step left it and no command applied: the clock's own count,
	// or less, for the next step. Called between steps; changes nothing.
	std::function<std::uint64_t(const SimWorld &)> next;

	// Puts what the system writes where the steps passed over (passed of them) would have left it, the
	// clock already at the end of them; lastBegan is the time the last of them began at. Run in the
	// order the step runs the systems in. Empty for a system that writes nothing in the steps it may be
	// passed over in.
	std::function<void(SimWorld &, std::uint64_t passed, double lastBegan)> skip{};
};

// A component's migrations: a chain over the binary record of one value (Serialise::BinaryRecord),
// a step from each of its versions to the next, under the component's registered name. A step reads
// what the version before it wrote, by the field names and the bytes the record holds, so a field
// removed or retyped is decoded by the step that knows how it was laid out, and the old type is not
// needed. A reflected struct inside a component is migrated by the component's steps.
using ComponentMigrations = Serialise::Migrations<Serialise::BinaryRecord>;

// The authoritative world: its own registry, advanced in fixed steps on simulation time,
// deterministic across runs and across Debug and Release (docs/coding-standards.md, "Simulation
// code"). Everything a save contains lives here. Presentation never holds a reference into it; it
// reads snapshots and events.
//
// The game registers, at start-up and in the same order every run, the component types the world
// holds, the commands it accepts and the systems a step runs. Components and commands are classes
// registered with Reflect; a component's Saved fields are what a save keeps, so a component holds
// no state outside them that the simulation depends on.
//
// The world's generator is in the registry's context (Random()), where systems reach it. A system
// draws from it in an order its step fixes, so the draws are part of the replay. The event queue
// to presentation (Events()) is in the context too, and is not part of the state.
class SimWorld
{
  public:
	// Throws std::invalid_argument for a step that is not positive and finite.
	SimWorld(double fixedStep, std::uint64_t seed);

	// Its systems, services and steppers hold references to it, so it stays where it was made: what
	// hands a world on hands on the pointer that owns it.
	SimWorld(const SimWorld &) = delete;

	SimWorld &operator=(const SimWorld &) = delete;

	// A component type the world saves and hashes, at version 1, or at its chain's current version,
	// which the world saves with its storage and runs the chain from as it loads a storage of an
	// earlier one. Adding or renaming a field needs no version (fields are found by name, and a
	// rename is a step of the world's over the table of names); removing a field, or changing its
	// type, does. Throws std::logic_error for a type Reflect does not know, one registered twice, or
	// a chain under another name than the type's.
	// A type with a static Migrations() is registered with that chain. EnTT has to swap the storage's
	// last value into the place of one removed, as it does unless a type cannot be moved or asks for
	// its values to stay put (in_place_delete): the places those leave empty are not in a save, so the
	// loaded storage would be in another order.
	template <typename T> void RegisterComponent()
	{
		if constexpr (requires { T::Migrations(); })
			RegisterComponent<T>(T::Migrations());
		else
			RegisterComponent<T>(ComponentMigrations{
			    std::string{Detail::ReflectedName(entt::resolve<T>(), "component")}, {}});
	}

	template <typename T> void RegisterComponent(ComponentMigrations migrations)
	{
		static_assert(
		    entt::registry::storage_for_type<T>::storage_policy != entt::deletion_policy::in_place,
		    "a saved component is not deleted in place: a save would lose its storage's order");
		AddComponent(
		    entt::resolve<T>(),
		    {[](const entt::registry &registry, Serialise::BinaryWriter &writer)
		     {
			     Detail::SnapshotOutput output{writer};
			     entt::snapshot{registry}.get<T>(output);
		     },
		     [](entt::snapshot_loader &loader, entt::registry &registry,
		        Serialise::BinaryReader &reader, const ComponentMigrations &chain,
		        std::uint32_t version)
		     {
			     if (version == chain.Current().version)
			     {
				     Detail::SnapshotInput input{reader, &registry, &registry.storage<T>()};
				     loader.get<T>(input);
				     return;
			     }
			     Detail::MigratingInput input{
			         {reader, &registry, &registry.storage<T>()}, chain, version};
			     loader.get<T>(input);
		     },
		     [](entt::registry &to, entt::entity entity, entt::registry &from, entt::entity made)
		     {
			     if (!from.all_of<T>(made))
				     to.remove<T>(entity);
			     else if constexpr (entt::component_traits<T>::page_size == 0)
				     to.emplace_or_replace<T>(entity);
			     else
				     to.emplace_or_replace<T>(entity, std::move(from.get<T>(made)));
		     },
		     {},
		     0,
		     std::move(migrations)});
	}

	// How a command is applied. Throws std::logic_error for a type Reflect does not know or one
	// registered twice.
	template <typename T> void RegisterCommand(std::function<void(SimWorld &, const T &)> apply)
	{
		AddCommand(
		    entt::resolve<T>(),
		    [apply = std::move(apply)](SimWorld &world, const entt::meta_any &command)
		    { apply(world, command.cast<const T &>()); });
	}

	// A component presentation may see: every snapshot taken of the world from now on carries every
	// entity's copy of it (Snapshot::Components), which is how a market reaches a screen without the
	// screen reading the world. Copied at each capture, so a component shown should be small; the
	// order is the entities' identifiers'. Throws std::logic_error for a type shown twice.
	template <typename T> void ShowInSnapshots()
	{
		AddShown(
		    {entt::type_hash<T>::value(),
		     [](const entt::registry &registry, std::any &samples)
		     {
			     // Into the copies the snapshot already holds, so a capture into a snapshot used before
			     // reuses its memory, strings' included; a type that cannot be assigned is copied anew.
			     auto *copied = std::any_cast<std::vector<ComponentSample<T>>>(&samples);
			     if (copied == nullptr)
				     copied = &samples.emplace<std::vector<ComponentSample<T>>>();
			     if constexpr (std::is_copy_assignable_v<T>)
				     if (Detail::Refresh(
				             *copied, registry.storage<T>(),
				             [](ComponentSample<T> &sample, const T &value) { sample.value = value; }))
					     return;
			     std::size_t at = 0;
			     for (const auto [entity, value] : registry.view<const T>().each())
			     {
				     if constexpr (std::is_copy_assignable_v<T>)
					     if (at < copied->size())
					     {
						     (*copied)[at].entity = entity;
						     (*copied)[at].value = value;
						     ++at;
						     continue;
					     }
				     if (at < copied->size())
					     copied->erase(
					         copied->begin() + static_cast<std::ptrdiff_t>(at), copied->end());
				     copied->push_back({entity, value});
				     ++at;
			     }
			     copied->erase(copied->begin() + static_cast<std::ptrdiff_t>(at), copied->end());
			     std::ranges::sort(
			         *copied, {},
			         [](const ComponentSample<T> &sample) { return entt::to_integral(sample.entity); });
		     },
		     [](const Snapshot &snapshot, entt::entity entity) -> const void *
		     { return snapshot.Get<T>(entity); },
		     [](const Snapshot &snapshot, entt::entity after, std::span<entt::entity> into)
		     {
			     const std::span<const ComponentSample<T>> samples = snapshot.Components<T>();
			     const auto identifier = [](const ComponentSample<T> &sample)
			     { return entt::to_integral(sample.entity); };
			     const auto first =
			         after == entt::null
			             ? samples.begin()
			             : std::ranges::upper_bound(samples, entt::to_integral(after), {}, identifier);
			     const std::size_t count =
			         std::min(into.size(), static_cast<std::size_t>(samples.end() - first));
			     std::ranges::transform(
			         first, first + static_cast<std::ptrdiff_t>(count), into.begin(),
			         &ComponentSample<T>::entity);
			     return count;
		     }});
	}

	// A component the snapshots copy, by EnTT's type hash: how Capture copies it, and how one
	// entity's copy is found in a snapshot without its type, as a script's read finds it
	// (Script::ScriptHost).
	using ShownCapture = std::function<void(const entt::registry &, std::any &)>;
	using ShownFind = const void *(*)(const Snapshot &snapshot, entt::entity entity);

	// ListShown, for the component's type.
	using ShownList =
	    std::size_t (*)(const Snapshot &snapshot, entt::entity after, std::span<entt::entity> into);

	struct ShownComponent
	{
		entt::id_type type{0};
		ShownCapture capture;
		ShownFind find{nullptr};
		ShownList list{nullptr};
	};

	const std::vector<ShownComponent> &Shown() const
	{
		return m_shown;
	}

	bool Shows(entt::id_type type) const;

	// The entity's copy, in the snapshot, of the shown component of that type hash; null for an
	// entity that has none there, or a type the world does not show.
	const void *FindShown(const Snapshot &snapshot, entt::id_type type, entt::entity entity) const;

	// The entities that have a copy of it in the snapshot, in the order of their identifiers: those
	// after the one given, or from the first for entt::null, as many as into holds. How many it put
	// there, so a walk of all goes on after the last of them until it is given none.
	std::size_t ListShown(
	    const Snapshot &snapshot, entt::id_type type, entt::entity after,
	    std::span<entt::entity> into) const;

	// A system for the simulation phase; throws std::logic_error for one in another phase, and
	// as Ecs::Scheduler::Register does. One without a quiet (one with no next) has to run in every
	// step, so no step is passed over while it is registered.
	void RegisterSystem(Ecs::SystemDescription system, Quiet quiet = {});

	// The systems registered, and the order a step runs them in.
	const Ecs::Scheduler &Scheduler() const
	{
		return m_scheduler;
	}

	// A service whose state the world saves, held by the world from now on, under a name a save
	// knows it by. Throws std::logic_error for a name already registered.
	WorldService &AddService(std::string name, std::unique_ptr<WorldService> service);

	// What a save holds, by the names it lists them under, in its order: the registered components,
	// then the services. Copies, since a later registration may move the names the world holds.
	std::vector<std::string> ComponentNames() const;

	std::vector<std::string> ServiceNames() const;

	// The service registered under the name, or null for none: how a host finds what a game attached.
	WorldService *FindService(std::string_view name);

	// Why the world cannot take a save, for what its state names that the game's definitions rather
	// than the save must hold, as a trip's exit (Transit::Portals); none when it can. Given the
	// registry loaded, not yet the world's, and the time the save was taken at.
	using LoadCheck =
	    std::function<std::optional<std::string>(const entt::registry &loaded, double simSeconds)>;

	// A check every Load makes, in the order they were added, before the world takes the save.
	void AddLoadCheck(LoadCheck check);

	// Gives the entity exactly the saved components another has in a registry of its own: each of those
	// moved over the entity's, and any other the entity has taken from it. One it has already keeps its
	// place in its storage, so where nothing differs the world saves the bytes it did. Throws
	// std::logic_error, changing nothing, where the other has a component the world does not register,
	// which would be lost.
	void TakeComponents(entt::entity entity, entt::registry &from, entt::entity made);

	entt::registry &Registry()
	{
		return m_registry;
	}

	const entt::registry &Registry() const
	{
		return m_registry;
	}

	CommandQueue &Commands()
	{
		return m_commands;
	}

	const Time::SimClock &Clock() const
	{
		return m_clock;
	}

	double FixedStep() const
	{
		return m_clock.FixedStep();
	}

	// Puts the clock at the step, for a world whose state is made rather than loaded: a client that
	// makes its server's world from the same content and joins it part-way. The services put what they
	// hold of time, such as a body on its rails, at the new time (WorldService::StartAt), and the clock
	// stays where it was if one throws. Nothing else changes.
	void StartAt(std::uint64_t step);

	Math::Random &Random();

	EventQueue &Events();

	// One fixed step: apply the queued commands in order, run the simulation-phase systems, and
	// advance the clock. Throws std::logic_error, before applying any, if a queued command has
	// no registered handler. An exception from a command or a system leaves the world part-way
	// through a step, from which only a load recovers (PartWay).
	void Step();

	// Whether a step has failed since the world was made or loaded, so that its state may be no step's:
	// what a game must not write over a good save (SaveGame::Of refuses it).
	bool PartWay() const
	{
		return m_partWay;
	}

	// Steps on towards the step until, by the clock's count: when no command is queued and every
	// system's quiet says the next step may be passed over, passes over every step before until or the
	// first step a system has to run in, whichever is sooner, to the state stepping through them would
	// leave, to the bit, in a few additions a step; otherwise runs one Step. Returns how many steps it
	// advanced, none for an until the clock has reached. A change made to the registry between steps
	// other than by a command is not seen by the systems' quiets: a Step after it shows it to them.
	// Throws as Step does.
	std::uint64_t FastForward(std::uint64_t until);

	// Shares out a system's per-item work over the world's threads (Workers()), the same on any number
	// of them: compute(item) for each item of [0, count) into a result of its own, then apply(item,
	// result) on the stepping thread, in item order (Jobs::WorkerPool::ComputeInOrder says what compute
	// may touch and what is thrown; no result is applied if an item throws). An item creates or
	// destroys no entity, and adds or removes no component, since the packed order a save keeps would
	// then depend on the threads; a debug build asserts it of the registry's storages, but for a system
	// run beside others (SetParallelSystems), whose others may change their own. apply may do anything
	// a system does.
	template <typename Compute, typename Apply>
	void ComputeThenApply(std::size_t count, std::size_t grain, const Compute &compute, Apply &&apply)
	{
#ifndef NDEBUG
		const bool beside = Jobs::WorkerPool::InBody();
		const std::vector<std::size_t> sizes =
		    beside ? std::vector<std::size_t>{} : Detail::StorageSizes(m_registry);
#endif
		auto results = Workers().ComputeInOrder(count, grain, compute);
#ifndef NDEBUG
		JETTISON_ASSERT(beside || Detail::StorageSizes(m_registry) == sizes);
#endif
		for (std::size_t item = 0; item < count; ++item)
			apply(item, std::move(results[item]));
	}

	// The pool ComputeThenApply shares work over, made at its first use, so a world that shares none
	// starts no thread. A system may run Jobs::WorkerPool::ParallelFor on it too, each item writing
	// only its own. Called from the stepping thread alone, or from a system run beside others: the
	// pool takes one caller at a time, and runs a loop called from its own body in place.
	Jobs::WorkerPool &Workers();

	// Whether a step runs its systems side by side on Workers() where their declared access lets it
	// (Ecs::Scheduler::Run on workers), to the same state, to the hash, as one after another on the
	// stepping thread, which it does by default. On, each system's access names all it touches
	// (Ecs::Access), and one run beside others runs its own loops in place.
	void SetParallelSystems(bool parallel)
	{
		m_parallelSystems = parallel;
	}

	// The workers beside the stepping thread, Jobs::WorkerPool::DefaultThreads() until set; none runs
	// every item on the stepping thread, as a test may ask. Results are the same either way. Takes
	// effect at the next Workers(), the pool made again.
	void SetWorkerThreads(std::size_t workers);

	// A command the simulation's own agents send as a system runs, a trader's behaviour among them
	// (Ai::Behaviours): applied at once by its handler, as the queue's are at the step's start, so it
	// meets the same checks a player's does. Not recorded, since it is the state's own consequence,
	// which a replay from the same start sends again; recorded, it would be applied twice. Throws
	// std::logic_error for a command with no handler.
	template <typename T> void Apply(const T &command)
	{
		Apply(entt::forward_as_meta(command));
	}

	void Apply(const entt::meta_any &command);

	// Whether a command of the type has a handler, so a step can apply it.
	bool Accepts(const entt::meta_type &type) const;

	// While recording, every applied command is kept with the step it was applied at: fed back to
	// a world loaded from the same start, they replay the session.
	void SetRecording(bool recording)
	{
		m_recording = recording;
	}

	const std::vector<AppliedCommand> &Recorded() const
	{
		return m_recorded;
	}

	// The content the world steps by was changed under it, as a development build does (physics'
	// RereadPiece): what is recorded no longer replays it. Until a load, which starts a recording anew.
	void MarkUnreplayable()
	{
		m_replayable = false;
	}

	bool Replayable() const
	{
		return m_replayable;
	}

	// The whole state: the clock, the generator, the commands still queued, the entities, every
	// registered component and every service. Little-endian, in the binary archive's layout.
	std::vector<std::byte> Save() const;

	// Replaces the state with a save's. The registrations stay. The world's chain and each
	// component's read their current versions alone until player testing (docs/decisions.md,
	// "Formats change in place until player testing"); a component's chain may still have steps of a
	// game's. Throws FormatError or FormatVersionError for a save that does not fit, among them one
	// without the state of every service the world has, or with a component at a version its chain
	// does not reach, or one a load check refuses (AddLoadCheck), and the world is then as it was
	// before.
	void Load(std::span<const std::byte> save);

	// A hash of the save: the same seed and command stream give the same hash in every build,
	// and two worlds with the same hash have the same state.
	std::uint64_t StateHash() const;

  private:
	struct Component
	{
		std::function<void(const entt::registry &, Serialise::BinaryWriter &)> save;
		std::function<void(
		    entt::snapshot_loader &, entt::registry &, Serialise::BinaryReader &,
		    const ComponentMigrations &, std::uint32_t)>
		    load;
		void (*take)(entt::registry &to, entt::entity entity, entt::registry &from, entt::entity made);
		std::string name;
		entt::id_type type{0};
		ComponentMigrations migrations;
	};
	using Applier = std::function<void(SimWorld &, const entt::meta_any &)>;
	struct Service
	{
		std::string name;
		std::unique_ptr<WorldService> service;
	};

	void AddComponent(const entt::meta_type &type, Component component);

	void AddShown(ShownComponent shown);

	void AddCommand(const entt::meta_type &type, Applier apply);

	// Each system's quiet in the order a step runs them, null for one without; made again after a
	// registration.
	const std::vector<const Quiet *> &QuietInOrder();

	entt::registry m_registry;
	CommandQueue m_commands;
	Time::SimClock m_clock;
	Ecs::Scheduler m_scheduler;

	// Saved in registration order, which the game keeps the same from run to run.
	std::vector<Component> m_components;

	// Keyed by EnTT's type ID; looked up, never iterated, so no outcome depends on its order.
	std::unordered_map<entt::id_type, Applier> m_applies;

	// In the order they were shown; each fills its own entry of a snapshot.
	std::vector<ShownComponent> m_shown;

	// By system name; looked up, never iterated.
	std::unordered_map<std::string, Quiet> m_quiets;
	std::vector<const Quiet *> m_quietOrder;
	bool m_recording{false};
	bool m_partWay{false};
	bool m_replayable{true};
	std::vector<AppliedCommand> m_recorded;

	// Saved in the order they were added. After the registry, so they go before it: a service's
	// destructor may still look at the entities its state names.
	std::vector<Service> m_services;
	std::vector<LoadCheck> m_loadChecks;
	std::optional<std::size_t> m_workerThreads;
	std::unique_ptr<Jobs::WorkerPool> m_pWorkers;
	bool m_parallelSystems{false};
};
} // namespace Jettison::Sim
