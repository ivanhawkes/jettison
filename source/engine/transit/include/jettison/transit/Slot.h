#pragma once

#include <entt/entt.hpp>

#include <algorithm>
#include <cstdint>
#include <format>
#include <initializer_list>
#include <limits>
#include <span>
#include <stdexcept>
#include <utility>
#include <vector>

#include <jettison/physics/Components.h>
#include <jettison/physics/PhysicsWorld.h>
#include <jettison/sim/SimWorld.h>
#include <jettison/sim/Snapshot.h>

namespace Jettison::Transit
{
// A slot, any game's (docs/transit.md): what one entity holds at a time, a car
// park's bay or a toll booth's lane, until it gives it up or its hold lapses, and the entities
// waiting for it, first come first. A gated portal is a slot with a sensor: its holder touching the
// sensor goes through, and any other body that touches it passes, unsent (Crossed). What a hold
// asks of its holder, and what going through does, are the game's. A game keeps its slots and
// claims in Slot and Claim, or in components of its own derived from them that save fields of their
// own; the parts below take either, as Kept and Held.

// A slot: the entity holding it and the step its hold lapses at (Time::SimClock::Step), and those
// waiting for it, first come first. Free while none holds it and none waits. Registered with
// Reflect, every field Saved, by RegisterTypes.
struct Slot
{
	entt::entity holder{entt::null};
	std::uint64_t lapses{0};
	std::vector<entt::entity> queue;

	bool operator==(const Slot &) const = default;
};

// An entity's business with a slot: waiting for it, or holding it. Registered with Reflect, every
// field Saved, by RegisterTypes.
struct Claim
{
	entt::entity slot{entt::null};
	bool held{false};

	bool operator==(const Claim &) const = default;
};

// Whether none holds the slot and none waits for it.
inline bool Free(const Slot &slot)
{
	return slot.holder == entt::null && slot.queue.empty();
}

// Throws std::invalid_argument for an entity with a claim already: an entity holds or waits for one
// slot at a time, and gives its claim up (GiveUp) before it asks for another.
template <typename Held> void RequireUnclaimed(const entt::registry &registry, entt::entity entity)
{
	if (registry.all_of<Held>(entity))
		throw std::invalid_argument{
		    std::format("Transit: {} has a slot's claim already", Sim::Describe(entity))};
}


// Gives the slot to the entity until the step its hold lapses at, its claim held. Throws, having
// changed nothing, for an entity with a claim already (RequireUnclaimed).
template <typename Kept, typename Held>
void Hold(entt::registry &registry, entt::entity slot, entt::entity entity, std::uint64_t lapses)
{
	RequireUnclaimed<Held>(registry, entity);
	Kept &state = registry.get<Kept>(slot);
	state.holder = entity;
	state.lapses = lapses;
	Held claim;
	claim.slot = slot;
	claim.held = true;
	registry.emplace_or_replace<Held>(entity, std::move(claim));
}

// Puts the entity at the back of the slot's queue, its claim waiting. Returns its place, from 1.
// Throws, having changed nothing, for an entity with a claim already (RequireUnclaimed).
template <typename Kept, typename Held>
std::uint32_t Wait(entt::registry &registry, entt::entity slot, entt::entity entity)
{
	RequireUnclaimed<Held>(registry, entity);
	Kept &state = registry.get<Kept>(slot);
	state.queue.push_back(entity);
	Held claim;
	claim.slot = slot;
	registry.emplace<Held>(entity, std::move(claim));
	return static_cast<std::uint32_t>(state.queue.size());
}

// Takes the entity's claim away: its hold, freeing the slot, or its place. Nothing for one with none.
template <typename Kept, typename Held> void GiveUp(entt::registry &registry, entt::entity entity)
{
	const auto *claim = registry.try_get<Held>(entity);
	if (!claim)
		return;
	if (auto *slot = registry.valid(claim->slot) ? registry.try_get<Kept>(claim->slot) : nullptr)
	{
		if (slot->holder == entity)
			slot->holder = entt::null;
		std::erase(slot->queue, entity);
	}
	registry.remove<Held>(entity);
}

// A slot's holder or waiting entity, as (entity, slot).
using Claimant = std::pair<entt::entity, entt::entity>;

// Takes from the slots, in the order given, the holders and waiting entities that no longer exist,
// and returns them, each slot's waiting first.
template <typename Kept>
std::vector<Claimant> DropGone(entt::registry &registry, std::span<const entt::entity> slots)
{
	std::vector<Claimant> gone;
	const auto absent = [&](entt::entity entity) { return !registry.valid(entity); };
	for (const entt::entity slot : slots)
	{
		Kept &state = registry.get<Kept>(slot);
		for (const entt::entity entity : state.queue)
			if (absent(entity))
				gone.emplace_back(entity, slot);
		std::erase_if(state.queue, absent);
		if (state.holder != entt::null && absent(state.holder))
		{
			gone.emplace_back(state.holder, slot);
			state.holder = entt::null;
		}
	}
	return gone;
}

// Gives up each hold of the slots, in the order given, that lapses as the step ending at that count
// (Time::SimClock::Step) ends, and returns them.
template <typename Kept, typename Held>
std::vector<Claimant> Lapse(
    entt::registry &registry, std::span<const entt::entity> slots, std::uint64_t ending)
{
	std::vector<Claimant> lapsed;
	for (const entt::entity slot : slots)
		if (const Kept &state = registry.get<Kept>(slot);
		    state.holder != entt::null && state.lapses <= ending)
		{
			const entt::entity holder = state.holder;
			GiveUp<Kept, Held>(registry, holder);
			lapsed.emplace_back(holder, slot);
		}
	return lapsed;
}

// Offers a slot none holds to its queue from the front, until one holds it or none waits: each
// entity offered leaves the queue, and offer(entity) gives it the slot (Hold) or turns it away. One
// that no longer exists, gone while another was offered it, is passed over.
template <typename Kept, typename Held, typename Offer>
void Serve(entt::registry &registry, entt::entity slot, Offer &&offer)
{
	while (registry.get<Kept>(slot).holder == entt::null && !registry.get<Kept>(slot).queue.empty())
	{
		std::vector<entt::entity> &queue = registry.get<Kept>(slot).queue;
		const entt::entity entity = queue.front();
		queue.erase(queue.begin());
		if (!registry.valid(entity))
			continue;
		GiveUp<Kept, Held>(registry, entity);
		offer(entity);
	}
}

// The first step a slot changes in by itself, for a slot system's quiet (Sim::Quiet::next): this
// one for a holder or a waiting entity gone, or a queue to serve, or else the step before the first
// hold lapses, which lapses as that step ends.
template <typename Kept> std::uint64_t NextLapse(const Sim::SimWorld &world)
{
	const entt::registry &registry = world.Registry();
	const std::uint64_t now = world.Clock().Step();
	std::uint64_t next = std::numeric_limits<std::uint64_t>::max();
	for (const auto [slot, state] : registry.view<const Kept>().each())
	{
		const auto gone = [&](entt::entity entity) { return !registry.valid(entity); };
		if (std::ranges::any_of(state.queue, gone) ||
		    (state.holder == entt::null ? !state.queue.empty() : gone(state.holder)))
			return now;
		if (state.holder != entt::null)
			next = std::min(next, state.lapses - std::min<std::uint64_t>(state.lapses, 1));
	}
	return next;
}

// What went through gated portals in the last physics step, as (slot, body), of the slots given
// whose Physics::Body is a sensor, the gated portals among them: each such slot's holder touching it
// (Physics::PhysicsWorld::Touching), one already inside it included, in the slots' order; and every
// other body that began to touch one, in the contacts'. A slot of a solid body, a car park's bay,
// sends and passes nothing.
struct Crossings
{
	std::vector<std::pair<entt::entity, entt::entity>> through;
	std::vector<std::pair<entt::entity, entt::entity>> passed;
};

template <typename Kept>
Crossings Crossed(
    const entt::registry &registry, const Physics::PhysicsWorld &physics,
    std::span<const entt::entity> slots)
{
	std::vector<entt::entity> gates;
	for (const entt::entity slot : slots)
		if (const auto *body = registry.try_get<const Physics::Body>(slot); body && body->sensor)
			gates.push_back(slot);

	Crossings crossings;
	for (const entt::entity gate : gates)
		if (const entt::entity holder = registry.get<Kept>(gate).holder;
		    holder != entt::null && std::ranges::binary_search(physics.Touching(gate), holder))
			crossings.through.emplace_back(gate, holder);
	for (const Physics::ContactEvent &contact : physics.Contacts())
	{
		if (contact.phase != Physics::ContactPhase::Began)
			continue;
		for (const auto [gate, body] :
		     {std::pair{contact.first, contact.second}, std::pair{contact.second, contact.first}})
			if (std::ranges::find(gates, gate) != gates.end() &&
			    body != registry.get<Kept>(gate).holder)
				crossings.passed.emplace_back(gate, body);
	}
	return crossings;
}
} // namespace Jettison::Transit
