#include <jettison/render/MeshletResidency.h>

#include <algorithm>
#include <cmath>
#include <format>
#include <functional>
#include <numeric>
#include <stdexcept>
#include <utility>

namespace Jettison::Render
{
MeshletResidency::MeshletResidency(std::uint32_t slotCount) : m_slotCount{slotCount}
{
	m_free.resize(slotCount);
	std::iota(m_free.rbegin(), m_free.rend(), 0u);
}


std::optional<MeshletResidency::Added> MeshletResidency::Add(MeshletPageMap map, std::uint64_t frame)
{
	if (!map.tables || map.meshletPages.size() != map.tables->meshlets.size() ||
	    std::ranges::any_of(
	        map.meshletPages, [&](std::uint32_t page) { return page >= map.pinned.size(); }))
		throw std::invalid_argument(
		    "a meshlet page map with no tables, or pages not one a meshlet within its flags");
	const auto pinned = static_cast<std::size_t>(std::ranges::count(map.pinned, true));
	if (pinned > m_free.size() + Evictable(SlotFor::Pinned))
		return std::nullopt;

	Model model;
	model.all = std::move(map.tables);
	model.meshletPages = std::move(map.meshletPages);
	model.pages.resize(map.pinned.size());
	model.groupPages.resize(model.all->groups.size());
	model.coarser.resize(model.all->groups.size());
	for (std::size_t meshlet = 0; meshlet < model.meshletPages.size(); ++meshlet)
	{
		const GpuMeshletCull &entry = model.all->meshlets[meshlet];
		model.groupPages.at(entry.group).push_back(model.meshletPages[meshlet]);
		if (entry.refined != kMeshletNoGroup)
			model.coarser.at(entry.refined).push_back(entry.group);
	}
	for (auto *pLists : {&model.groupPages, &model.coarser})
		for (std::vector<std::uint32_t> &list : *pLists)
		{
			std::ranges::sort(list);
			list.erase(std::ranges::unique(list).begin(), list.end());
		}

	Added added;
	added.slots.assign(model.pages.size(), kNoSlot);
	for (std::size_t page = 0; page < model.pages.size(); ++page)
	{
		if (!map.pinned[page])
			continue;
		Page &placed = model.pages[page];
		placed.pinned = true;
		placed.slot = *TakeSlot(SlotFor::Pinned);
		placed.lastUse = frame;
		added.slots[page] = placed.slot;
	}
	model.shown.assign(map.pinned.begin(), map.pinned.end());
	model.before = model.shown;
	model.stale = true;
	Mark(model);
	model.fresh = false;
	m_settleFrame = std::max(m_settleFrame, frame + 1);
	added.id = m_nextId++;
	added.tables = model.tables;
	m_models.emplace(added.id, std::move(model));
	return added;
}


std::vector<std::uint32_t> MeshletResidency::Remove(ModelId id)
{
	std::vector<std::uint32_t> slots;
	const auto found = m_models.find(id);
	if (found == m_models.end())
		return slots;
	for (Page &page : found->second.pages)
	{
		if (page.slot != kNoSlot)
			slots.push_back(page.slot);
		EndRead(page);
	}
	m_models.erase(found);
	return slots;
}


void MeshletResidency::Free(std::span<const std::uint32_t> slots)
{
	m_free.insert(m_free.end(), slots.begin(), slots.end());
	std::ranges::sort(m_free, std::greater{});
}


void MeshletResidency::Feedback(
    ModelId id, std::span<const std::uint32_t> words, std::uint32_t stamp, std::uint64_t frame)
{
	m_lastFeedback = std::max(m_lastFeedback, frame);
	const auto found = m_models.find(id);
	if (found == m_models.end())
		return;
	Model &model = found->second;
	if (words.size() != model.pages.size() + model.all->groups.size())
		throw std::invalid_argument(
		    std::format(
		        "{} feedback words for {} pages and {} groups", words.size(), model.pages.size(),
		        model.all->groups.size()));
	for (std::size_t page = 0; page < model.pages.size(); ++page)
	{
		Page &used = model.pages[page];
		if (words[page] == stamp)
			used.lastUse = std::max(used.lastUse, frame);
		else if (words[page] == (stamp | kMeshletAhead))
			used.lastAhead = std::max(used.lastAhead, frame);
	}
	model.wanted.clear();
	model.wantedAhead.clear();
	for (std::size_t group = 0; group < model.all->groups.size(); ++group)
	{
		const std::uint32_t word = words[model.pages.size() + group];
		if (word == stamp)
			model.wanted.push_back(static_cast<std::uint32_t>(group));
		else if (word == (stamp | kMeshletAhead))
			model.wantedAhead.push_back(static_cast<std::uint32_t>(group));
	}
}


std::vector<MeshletResidency::Request> MeshletResidency::Requests(std::size_t limit)
{
	std::vector<Request> requests;
	m_unmet = false;
	m_full = false;
	Ask(SlotFor::View, limit, requests);
	Ask(SlotFor::Ahead, limit, requests);
	return requests;
}


void MeshletResidency::Ask(SlotFor use, std::size_t limit, std::vector<Request> &requests)
{
	const bool ahead = use == SlotFor::Ahead;
	std::vector<std::uint32_t> Model::*const pWanted = ahead ? &Model::wantedAhead : &Model::wanted;
	std::uint64_t Page::*const pLastUse = ahead ? &Page::lastAhead : &Page::lastUse;

	// The pages a wanted group waits on that are not in or being read: all of them or none, since a
	// group read in part draws nothing finer, and its pages would be evicted for the next. Those it
	// waits on that are in, unused, are held as used while the rest are read, or they would be the
	// next evicted for them.
	struct Waits
	{
		std::vector<std::uint32_t> missing;
		std::vector<std::uint32_t> held;
		std::vector<std::uint32_t> ahead;
		bool failed{false};
	};
	const auto waits = [&](const Model &model, std::uint32_t wanted)
	{
		Waits found;
		std::vector<bool> visited(model.all->groups.size());
		std::vector<std::uint32_t> stack{wanted};
		while (!stack.empty() && !found.failed)
		{
			const std::uint32_t group = stack.back();
			stack.pop_back();
			if (visited[group] || model.tables->groups[group].error.y != 0.0f)
				continue;
			visited[group] = true;
			for (const std::uint32_t pageIndex : model.groupPages[group])
			{
				const Page &page = model.pages[pageIndex];
				found.failed = found.failed || page.failed;
				if (page.slot == kNoSlot && !page.reading && !page.failed &&
				    std::ranges::find(found.missing, pageIndex) == found.missing.end())
					found.missing.push_back(pageIndex);
				if (page.reading && page.ahead)
					found.ahead.push_back(pageIndex);
				if (CanEvict(page, use) && std::ranges::find(found.held, pageIndex) == found.held.end())
					found.held.push_back(pageIndex);
			}
			stack.insert(stack.end(), model.coarser[group].begin(), model.coarser[group].end());
		}
		return found;
	};

	// A group whose pages are all in or being read waits to be marked, as the pages placed while its
	// model fades do, or for the rest: its pages in are held first, every model's, so the room counted
	// next is not given to a read that a later model's hold would leave no slot for.
	for (auto &[id, model] : m_models)
	{
		if ((model.*pWanted).empty())
			continue;
		Mark(model);
		for (const std::uint32_t wanted : model.*pWanted)
		{
			const Waits found = waits(model, wanted);
			if (!found.failed && found.missing.empty())
				for (const std::uint32_t pageIndex : found.held)
					model.pages[pageIndex].*pLastUse = m_lastFeedback;

			// What was asked for ahead and is wanted now is waited for as any other.
			if (!ahead)
				for (const std::uint32_t pageIndex : found.ahead)
					m_readingAhead -= std::exchange(model.pages[pageIndex].ahead, false) ? 1 : 0;
		}
	}

	const std::size_t capacity = m_free.size() + Evictable(use);
	std::size_t room = capacity > m_reading ? capacity - m_reading : 0;
	for (auto &[id, model] : m_models)
	{
		if ((model.*pWanted).empty())
			continue;

		// The coarsest wanted first, as the closest to drawing.
		std::vector<std::uint32_t> order = model.*pWanted;
		std::ranges::sort(
		    order,
		    [&](std::uint32_t left, std::uint32_t right)
		    {
			    const float leftError = model.all->groups[left].error.x;
			    const float rightError = model.all->groups[right].error.x;
			    return leftError != rightError ? leftError > rightError : left < right;
		    });
		std::vector<Waits> before;
		before.reserve(order.size());
		for (const std::uint32_t wanted : order)
			before.push_back(waits(model, wanted));
		for (const std::uint32_t wanted : order)
		{
			auto [missing, held, readAhead, failed] = waits(model, wanted);
			const auto hold = [&]
			{
				for (const std::uint32_t pageIndex : held)
					model.pages[pageIndex].*pLastUse = m_lastFeedback;
				room -= held.size();
			};
			if (failed)
				continue;

			// All in or being read, some by a read asked for above, which counted those in as held.
			if (missing.empty())
			{
				if (held.size() <= room)
					hold();
				continue;
			}

			// The model's other wanted groups this read leaves waiting on reads alone hold their pages
			// in from now too, counted with it, or a slot it is given would go to their hold after.
			const auto coming = [&](std::uint32_t pageIndex)
			{
				return model.pages[pageIndex].reading ||
				       std::ranges::find(missing, pageIndex) != missing.end();
			};
			for (const Waits &other : before)
			{
				if (other.failed || other.missing.empty() ||
				    !std::ranges::all_of(other.missing, coming))
					continue;
				for (const std::uint32_t pageIndex : other.held)
					if (CanEvict(model.pages[pageIndex], use) &&
					    std::ranges::find(held, pageIndex) == held.end())
						held.push_back(pageIndex);
			}
			if (missing.size() + held.size() > room)
			{
				m_full = m_full || !ahead;
				continue;
			}

			// Past the limit, but whole: a group waiting on more pages than the limit is read alone.
			if (limit == 0 || (!requests.empty() && requests.size() + missing.size() > limit))
			{
				m_unmet = m_unmet || !ahead;
				continue;
			}
			hold();
			for (const std::uint32_t pageIndex : missing)
			{
				model.pages[pageIndex].reading = true;
				model.pages[pageIndex].ahead = ahead;
				requests.push_back({id, pageIndex});
			}
			m_reading += missing.size();
			m_readingAhead += ahead ? missing.size() : 0;
			room -= missing.size();
		}
	}
}


void MeshletResidency::EndRead(Page &page)
{
	if (!page.reading)
		return;
	page.reading = false;
	--m_reading;
	m_readingAhead -= page.ahead ? 1 : 0;
}


std::optional<std::uint32_t> MeshletResidency::Place(
    ModelId id, std::uint32_t page, std::uint64_t frame)
{
	const auto found = m_models.find(id);
	if (found == m_models.end())
		return std::nullopt;
	Page &placed = found->second.pages.at(page);
	if (!placed.reading)
		throw std::logic_error(std::format("meshlet page {} is placed but was not being read", page));
	EndRead(placed);
	const std::optional<std::uint32_t> slot = TakeSlot(placed.ahead ? SlotFor::Ahead : SlotFor::View);
	if (!slot)
		return std::nullopt;
	placed.slot = *slot;
	found->second.stale = true;
	if (placed.ahead)
	{
		placed.lastAhead = frame;
		return slot;
	}
	placed.lastUse = frame;
	m_settleFrame = std::max(m_settleFrame, frame);
	return slot;
}


void MeshletResidency::Fail(ModelId id, std::uint32_t page)
{
	const auto found = m_models.find(id);
	if (found == m_models.end())
		return;
	Page &failed = found->second.pages.at(page);
	EndRead(failed);
	failed.failed = true;
}


std::shared_ptr<const MeshletCullTables> MeshletResidency::TakeTables(ModelId id)
{
	const auto found = m_models.find(id);
	if (found == m_models.end())
		return nullptr;
	Mark(found->second);
	if (!found->second.fresh)
		return nullptr;
	found->second.fresh = false;
	return found->second.tables;
}


void MeshletResidency::Retake(ModelId id)
{
	if (const auto found = m_models.find(id); found != m_models.end())
		found->second.fresh = true;
}


bool MeshletResidency::Fading(ModelId id) const
{
	const auto found = m_models.find(id);
	return found != m_models.end() && found->second.fading;
}


void MeshletResidency::Settle(ModelId id)
{
	const auto found = m_models.find(id);
	if (found == m_models.end() || !found->second.fading)
		return;
	Model &model = found->second;
	model.fading = false;
	model.fadeBegan = std::numeric_limits<double>::quiet_NaN();
	model.before = model.shown;
	model.stale = true;
}


double MeshletResidency::FadeBegan(ModelId id, double now)
{
	const auto found = m_models.find(id);
	if (found == m_models.end() || !found->second.fading)
		return std::numeric_limits<double>::quiet_NaN();
	if (std::isnan(found->second.fadeBegan))
		found->second.fadeBegan = now;
	return found->second.fadeBegan;
}


void MeshletResidency::Retime(ModelId id, double began)
{
	if (const auto found = m_models.find(id); found != m_models.end() && found->second.fading)
		found->second.fadeBegan = began;
}


void MeshletResidency::Mark(Model &model)
{
	if (!model.stale)
		return;
	std::vector<bool> in(model.pages.size());
	for (std::size_t page = 0; page < in.size(); ++page)
	{
		in[page] = model.pages[page].slot != kNoSlot;
		model.shown[page] = model.shown[page] && in[page];
		model.before[page] = model.before[page] && in[page];
	}
	const auto groups = [&](const std::vector<bool> &pages)
	{
		std::vector<bool> resident(model.meshletPages.size());
		for (std::size_t meshlet = 0; meshlet < resident.size(); ++meshlet)
			resident[meshlet] = pages[model.meshletPages[meshlet]];
		return ResidentGroups(*model.all, resident);
	};
	std::vector<bool> now = groups(model.shown);
	std::vector<bool> before = model.fading ? groups(model.before) : now;

	// Pages placed while the model fades wait for the next. Ones that change no group, as the first
	// read of a group's several do, go in at once.
	if (!model.fading)
	{
		std::vector<bool> placed = groups(in);
		if (placed != now)
		{
			model.before = model.shown;
			model.fading = true;
			now = std::move(placed);
		}
		model.shown = std::move(in);
	}
	model.stale = false;

	// Pages that wait, or that change no group, leave the tables as they were, not taken again.
	const auto marked = [&](const MeshletCullTables &tables)
	{
		for (std::size_t group = 0; group < tables.groups.size(); ++group)
			if ((tables.groups[group].error.y != 0.0f) != now[group] ||
			    (tables.groups[group].error.z != 0.0f) != before[group])
				return false;
		return true;
	};
	if (model.tables && marked(*model.tables))
		return;
	MeshletCullTables tables = *model.all;
	for (std::size_t group = 0; group < tables.groups.size(); ++group)
	{
		tables.groups[group].error.y = now[group] ? 1.0f : 0.0f;
		tables.groups[group].error.z = before[group] ? 1.0f : 0.0f;
	}
	model.tables = std::make_shared<const MeshletCullTables>(std::move(tables));
	model.fresh = true;
}


std::optional<std::uint32_t> MeshletResidency::TakeSlot(SlotFor use)
{
	if (!m_free.empty())
	{
		const std::uint32_t slot = m_free.back();
		m_free.pop_back();
		return slot;
	}

	// The least recently used, the first in the models' and pages' order among equals.
	const auto last = [](const Page &page) { return std::max(page.lastUse, page.lastAhead); };
	Page *pOldest = nullptr;
	Model *pOwner = nullptr;
	for (auto &[id, model] : m_models)
		for (Page &page : model.pages)
			if (CanEvict(page, use) && (pOldest == nullptr || last(page) < last(*pOldest)))
			{
				pOldest = &page;
				pOwner = &model;
			}
	if (pOldest == nullptr)
		return std::nullopt;
	const std::uint32_t slot = std::exchange(pOldest->slot, kNoSlot);
	pOwner->stale = true;
	++m_evicted;
	return slot;
}


std::size_t MeshletResidency::Evictable(SlotFor use) const
{
	std::size_t count = 0;
	for (const auto &[id, model] : m_models)
		count += static_cast<std::size_t>(
		    std::ranges::count_if(model.pages, [&](const Page &page) { return CanEvict(page, use); }));
	return count;
}
} // namespace Jettison::Render
