#include "RecordQueue.h"

#include <algorithm>
#include <tuple>
#include <utility>

#include <jettison/core/Assert.h>
#include <jettison/core/Bytes.h>
#include <jettison/core/Log.h>
#include <jettison/core/Sorted.h>

#include "NetLog.h"

namespace Jettison::Net
{
namespace
{
using std::chrono::milliseconds;

// How long most of every update must go early for changed revisions before the log says so: longer than
// a fight's turns.
constexpr std::chrono::seconds kWatched{5};


// The most that counts as waited between two updates. A server held for longer has moved nothing
// meanwhile, and all it had waiting would be late together, the seldom ahead of the urgent.
constexpr std::chrono::seconds kMostWaited{1};


// In milliseconds throughout: compared in a finer unit, kWhenChanged would overflow.
milliseconds Since(std::chrono::nanoseconds then, std::chrono::nanoseconds now)
{
	return std::chrono::duration_cast<milliseconds>(now - then);
}


double Seconds(milliseconds duration)
{
	return std::chrono::duration<double>{duration}.count();
}


std::uint32_t Number(RecordId id)
{
	return static_cast<std::uint32_t>(id);
}


constexpr auto kIdOf = [](const auto &held) { return held.thing.id; };
} // namespace


void RecordQueue::Hold(std::vector<KnownThing> &known)
{
	std::ranges::sort(known, {}, &KnownThing::id);
	std::vector<Held> merged;
	merged.reserve(known.size());
	auto held = m_held.cbegin();

	// The things held before the id are known no longer: one never sent is forgotten.
	const auto leave = [&](std::optional<RecordId> before)
	{
		for (; held != m_held.cend() && (!before || held->thing.id < *before); ++held)
		{
			if (held->update == 0)
				continue;
			merged.push_back(*held);
			if (held->leaving)
				continue;
			merged.back().leaving = true;
			merged.back().raisedAt = m_now;
		}
	};
	for (const KnownThing &thing : known)
	{
		JETTISON_ASSERT(thing.rate.weight > 0.0f);
		if (!merged.empty() && merged.back().thing.id == thing.id)
		{
			KnownThing &twice = merged.back().thing;
			twice.rate.interval = std::min(twice.rate.interval, thing.rate.interval);
			twice.rate.longest = std::min(twice.rate.longest, thing.rate.longest);
			twice.rate.weight = std::max(twice.rate.weight, thing.rate.weight);
			twice.revision = std::max(twice.revision, thing.revision);
			continue;
		}
		leave(thing.id);
		if (held == m_held.cend() || held->thing.id != thing.id)
		{
			merged.push_back({.thing = thing, .sentAt = m_now, .raisedAt = m_now});
			continue;
		}
		merged.push_back(*held++);
		merged.back().thing = thing;
		if (std::exchange(merged.back().leaving, false))
			merged.back().raisedAt = m_now;
	}
	leave(std::nullopt);
	m_held = std::move(merged);
}


std::optional<std::vector<std::byte>> RecordQueue::Next(
    std::uint64_t step, Time now, std::vector<KnownThing> &known, const Encode &encode,
    const Bounds &bounds)
{
	if (m_asked)
		m_now += std::min<std::chrono::nanoseconds>(
		    now - *m_asked, std::max<std::chrono::nanoseconds>(kMostWaited, 2 * bounds.interval));
	m_asked = now;
	Hold(known);

	// What is due, the first to go at the heap's top: the late, then by score, then by the lower id, so
	// the same things are always sent in the same order.
	struct Due
	{
		bool late;
		double score;
		std::uint32_t index;
	};
	std::vector<Due> due;
	for (std::uint32_t index = 0; index < m_held.size(); ++index)
	{
		Held &held = m_held[index];
		const RecordRate &rate = held.thing.rate;

		// One told to have left goes again only if that is lost: sent again before the answer came, it
		// would never be the one answered for.
		if (held.leaving && !held.raisedAt)
			continue;
		const bool changed = held.thing.revision != held.sentRevision;
		const milliseconds waited = Since(held.sentAt, m_now);

		// To the nearest update: one due a moment after this would otherwise wait for the next.
		const bool timely = waited + bounds.interval / 2 >= rate.interval;
		if (changed && !held.raisedAt)
		{
			held.raisedAt = m_now;
			held.early = !timely && rate.interval != kWhenChanged;
		}
		if (held.raisedAt || waited >= rate.longest)
		{
			const milliseconds late = std::max(
			    held.raisedAt ? Since(*held.raisedAt, m_now) : milliseconds{0}, waited - rate.longest);
			due.push_back({true, rate.weight * (1.0 + Seconds(late)), index});
		}
		else if (timely)
			due.push_back(
			    {false,
			     rate.weight * Seconds(waited) /
			         Seconds(std::max({rate.interval, bounds.interval, milliseconds{1}})),
			     index});
	}
	const auto after = [](const Due &left, const Due &right)
	{
		return std::tuple{left.late, left.score, right.index} <
		       std::tuple{right.late, right.score, left.index};
	};
	std::ranges::make_heap(due, after);

	std::vector<std::byte> body = Wire::SnapshotBody(step, m_nextSequence, {});
	std::vector<RecordId> ids;
	std::size_t early = 0;
	for (; !due.empty(); due.pop_back())
	{
		std::ranges::pop_heap(due, after);
		Held &held = m_held[due.back().index];
		std::optional<std::vector<std::byte>> record;
		if (!held.leaving)
			record = encode(held.thing.id);
		if (record && !Wire::RecordFits(record->size(), bounds.budget))
		{
			// It waits its time as if sent, so it neither holds back the rest nor is encoded at every
			// update.
			if (!std::exchange(m_warnedTooLong, true))
				Core::Log(
				    Core::Severity::Warning, kNet,
				    "session {}'s record {} is {} bytes, more than an update of {} holds, and is not "
				    "sent",
				    static_cast<std::uint32_t>(m_session), Number(held.thing.id), record->size(),
				    bounds.budget);
			held.sentAt = m_now;
			held.sentRevision = held.thing.revision;
			held.raisedAt.reset();
			continue;
		}

		// The first that does not fit ends it: a long one passed over for shorter ones might never go.
		if (!Wire::AppendRecord(body, held.thing.id, record, bounds.budget))
			break;
		ids.push_back(held.thing.id);
		early += std::exchange(held.early, false) ? 1 : 0;
		held.sentAt = m_now;
		held.sentRevision = held.thing.revision;
		held.update = m_nextSequence;
		held.raisedAt.reset();
	}
	Watch(ids.size(), early);
	if (ids.empty() && m_unanswered.empty())
		return std::nullopt;

	const Wire::SnapshotSequence sequence = m_nextSequence++;
	if (!ids.empty())
		m_unanswered.push_back({sequence, std::move(ids)});

	// One too old for a receipt to name counts as lost, so a silent client costs no more than this.
	if (sequence - m_unanswered.front().sequence > Wire::kReceiptBits)
		Settle(false);
	return body;
}


void RecordQueue::Acknowledge(const Wire::Receipt &receipt)
{
	// One of an update never sent: a client may say so, and settles nothing.
	if (receipt.newest >= m_nextSequence)
		return;
	while (!m_unanswered.empty() && m_unanswered.front().sequence <= receipt.newest)
		Settle(receipt.Has(m_unanswered.front().sequence));
}


void RecordQueue::Settle(bool received)
{
	const Update update = std::move(m_unanswered.front());
	m_unanswered.pop_front();
	bool left = false;
	for (const RecordId id : update.ids)
	{
		Held *pHeld = Core::FindSorted(m_held, id, kIdOf);

		// Sent again since, it stands or falls by that; raised since, it goes again whatever came.
		if (pHeld == nullptr || pHeld->update != update.sequence || pHeld->raisedAt)
			continue;
		if (!received)
			pHeld->raisedAt = m_now;
		else if (pHeld->leaving)
		{
			pHeld->update = 0;
			left = true;
		}
	}
	if (left)
		std::erase_if(m_held, [](const Held &held) { return held.update == 0 && held.leaving; });
}


void RecordQueue::Watch(std::size_t sent, std::size_t early)
{
	if (early * 2 <= sent)
	{
		m_mostlyEarlySince.reset();
		return;
	}
	if (!m_mostlyEarlySince)
		m_mostlyEarlySince = m_now;
	if (m_warnedEarly || m_now - *m_mostlyEarlySince < kWatched)
		return;
	m_warnedEarly = true;
	Core::Log(
	    Core::Severity::Debug, kNet,
	    "most of session {}'s records have gone early for a changed revision for {}: a revision is for "
	    "what the client cannot foresee, not for each move",
	    static_cast<std::uint32_t>(m_session), kWatched);
}
} // namespace Jettison::Net
