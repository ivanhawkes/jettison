#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <vector>

#include <jettison/render/MeshletCull.h>

namespace Jettison::Render
{
// A model's meshlet pages as residency is told of them: its cull tables with every group resident,
// each meshlet's page by its index, and a flag a page for the pinned ones, loaded with the model and
// never evicted. A page is pinned when it holds a meshlet of a group simplified no further, so each
// part always has its coarsest cut to draw.
struct MeshletPageMap
{
	std::shared_ptr<const MeshletCullTables> tables;
	std::vector<std::uint32_t> meshletPages;
	std::vector<bool> pinned;
};

// Which of the models' meshlet pages are in the page pool's slots, and which to read, place and evict
// (docs/rendering.md, "Streaming meshlets"), on the CPU; MeshletStreamer does the reading and the
// copies. Each frame's feedback from the task stage (WriteMeshletFeedback) says which pages the frame
// used, those of each group that refined, and which groups it wanted. A wanted group's pages are read,
// with those of every coarser group its residency waits on (MarkResidentGroups), coarsest wanted
// first, and only when the pool has room for all of them: a group read in part draws nothing finer,
// and its pages, unused, would be evicted for the next read, again and again, in a pool too small for
// the view. A page read goes to a free slot, or to the least recently used page's that the last
// feedback did not use, which is evicted; a page placed counts as used in its frame, as do the pages
// already in of the groups being read, so a group read across several pages is not evicted page by
// page before it is whole. The same feedback, requests
// and placements give the same slots.
//
// A model whose cut changes as pages come cross-fades from the cut before (docs/rendering.md, "Fading
// in what loads late"): its tables mark both, the one before in each group's z, until Settle, and
// the pages placed meanwhile wait out of its tables, held from eviction while they are wanted, for the
// next. A page evicted leaves both cuts at once, as its slot holds another's.
//
// A page the feedback uses or wants only from where the camera may soon be (kMeshletAhead) is asked for
// after every one the view wants, into slots neither has a use for, and gives way to those the view
// wants. Nothing waits for one, and nothing says so where it has no room.
//
// shortcut: eviction scans every page for the least recently used, linear in the pool's slots; an
// ordered set when a pool of many thousands of slots shows in a profile.
class MeshletResidency
{
  public:
	using ModelId = std::uint64_t;

	static constexpr std::uint32_t kNoSlot = 0xffff'ffffu;

	explicit MeshletResidency(std::uint32_t slotCount);

	// A model added: its id, a slot a page (kNoSlot for a page left to stream), and its tables, its
	// groups marked resident as those slots make them.
	struct Added
	{
		ModelId id{0};
		std::vector<std::uint32_t> slots;
		std::shared_ptr<const MeshletCullTables> tables;
	};

	// Places the model's pinned pages, in free slots lowest first and then in evicted ones, as of the
	// frame: streamed pages give way to them, the least recently used first, in use or not, so every
	// model draws its coarsest cut; those models' tables are then fresh. Nullopt, with nothing changed,
	// when the pool cannot hold them. Throws std::invalid_argument for a map with no tables, a
	// meshlet's page past its flags, or flags not one a meshlet.
	std::optional<Added> Add(MeshletPageMap map, std::uint64_t frame);

	// Forgets the model, and hands back the slots its pages are in, to Free once no frame in flight
	// reads them. Its pages being read are placed nowhere.
	std::vector<std::uint32_t> Remove(ModelId id);

	void Free(std::span<const std::uint32_t> slots);

	// The model's feedback from the frame: a word a page, then a word a group, those the frame wrote
	// holding its stamp. Ignored for a model removed since. Throws std::invalid_argument for words not
	// one a page and group.
	void Feedback(
	    ModelId id, std::span<const std::uint32_t> words, std::uint32_t stamp, std::uint64_t frame);

	struct Request
	{
		ModelId id{0};
		std::uint32_t page{0};
	};

	// The pages to read for what the last feedback wanted, a wanted group's all together: at most
	// limit, unless one group alone waits on more, and no more than the pool has room for, counting
	// those being read: free slots and evictable pages. Each is being read until Place or Fail.
	std::vector<Request> Requests(std::size_t limit);

	// The slot for a page read, its page now resident, as of the frame: a free one, or one evicted.
	// Nullopt for a model removed, or when nothing can be evicted, and the page is asked for again
	// when it is next wanted. Throws std::logic_error for a page not being read.
	std::optional<std::uint32_t> Place(ModelId id, std::uint32_t page, std::uint64_t frame);

	// A page that could not be read, never asked for again: the groups it is in stay out.
	void Fail(ModelId id, std::uint32_t page);

	// The model's tables as its pages' residency marks them, when they have changed since they were
	// last taken (or added); null otherwise, and for a model removed.
	std::shared_ptr<const MeshletCullTables> TakeTables(ModelId id);

	// The model's tables taken again by the next TakeTables, as those taken last did not reach the
	// device.
	void Retake(ModelId id);

	// Whether the model's tables, as last marked, hold a cut it is cross-fading from.
	bool Fading(ModelId id) const;

	// The model's cross-fade done: its tables are marked with the cut now alone, and with the pages
	// placed meanwhile, which may start the next.
	void Settle(ModelId id);

	// When the model's cross-fade began, in the caller's seconds: now for one first asked of since it
	// began, so a fade that Settle's marking starts is timed from the frame it is drawn; NaN for a
	// model not fading.
	double FadeBegan(ModelId id, double now);

	// The model's cross-fade, if it is fading, taken to have begun at began, as one placed back in
	// time for a fade of another length is.
	void Retime(ModelId id, double began);

	// Whether pages the view wants are being read, the last Requests left wanted ones for its limit, or
	// no feedback has been read yet from a frame drawn with the last pages placed or the last model
	// added, which may want more: what a capture waits on. Wanted pages the pool has no room for are
	// not waited on, nor is a cross-fade, which a run of fixed frames holds the clock still for while
	// this is busy.
	bool Busy() const
	{
		return m_reading > m_readingAhead || m_unmet ||
		       (!m_models.empty() && m_lastFeedback < m_settleFrame);
	}

	// Whether the last feedback wanted a group that was not resident, whether or not it can be.
	bool WantsMore() const
	{
		return std::ranges::any_of(
		    m_models, [](const auto &entry) { return !entry.second.wanted.empty(); });
	}

	// The pages being read: asked for, and not placed or failed yet.
	std::size_t Reading() const
	{
		return m_reading;
	}

	// Whether the last Requests left wanted pages unread for want of room in the pool.
	bool Full() const
	{
		return m_full;
	}

	std::uint32_t SlotCount() const
	{
		return m_slotCount;
	}

	std::uint32_t UsedSlots() const
	{
		return m_slotCount - static_cast<std::uint32_t>(m_free.size());
	}

	// The pages evicted so far.
	std::uint64_t Evicted() const
	{
		return m_evicted;
	}

  private:
	struct Page
	{
		std::uint32_t slot{kNoSlot};
		std::uint64_t lastUse{0};

		// The last frame that used it from where the camera may soon be.
		std::uint64_t lastAhead{0};
		bool pinned{false};
		bool reading{false};

		// Being read for that alone.
		bool ahead{false};
		bool failed{false};
	};
	struct Model
	{
		// Every group resident, as added, and as the pages' residency marks them.
		std::shared_ptr<const MeshletCullTables> all;
		std::shared_ptr<const MeshletCullTables> tables;
		std::vector<std::uint32_t> meshletPages;
		std::vector<Page> pages;

		// Each group's pages, and the groups its residency waits on: those of the meshlets simplified
		// from it.
		std::vector<std::vector<std::uint32_t>> groupPages;
		std::vector<std::vector<std::uint32_t>> coarser;

		// What the last feedback wanted, and what it wanted ahead of the view alone.
		std::vector<std::uint32_t> wanted;
		std::vector<std::uint32_t> wantedAhead;

		// The pages its tables mark the cut now with, and the cut it is fading from, a flag a page:
		// those in a slot, less the ones placed while it fades.
		std::vector<bool> shown;
		std::vector<bool> before;
		bool fading{false};
		double fadeBegan{std::numeric_limits<double>::quiet_NaN()};

		// The pages' residency changed since the tables were marked, and since they were taken.
		bool stale{false};
		bool fresh{false};
	};

	// Marks the model's tables again if its pages changed, starting a cross-fade where its cut does.
	static void Mark(Model &model);

	// What a slot is for, each of which may take a page's that the last feedback did not use, but for:
	// ahead, one it used ahead of the view; and pinned, any at all.
	enum class SlotFor : std::uint8_t
	{
		Ahead,
		View,
		Pinned
	};

	// What the last feedback wanted, for the view or ahead of it, that is not in: added to the reads.
	void Ask(SlotFor use, std::size_t limit, std::vector<Request> &requests);

	// A read ended, whether or not its page is in.
	void EndRead(Page &page);

	// A free slot, or an evicted page's; nullopt when there is neither.
	std::optional<std::uint32_t> TakeSlot(SlotFor use);

	// The pages that could be evicted for it.
	std::size_t Evictable(SlotFor use) const;

	bool CanEvict(const Page &page, SlotFor use) const
	{
		if (page.slot == kNoSlot || page.pinned)
			return false;
		return use == SlotFor::Pinned || (page.lastUse < m_lastFeedback &&
		                                  (use == SlotFor::View || page.lastAhead < m_lastFeedback));
	}

	std::uint32_t m_slotCount{0};

	// Highest first, so the lowest is taken from the back.
	std::vector<std::uint32_t> m_free;
	std::map<ModelId, Model> m_models;
	ModelId m_nextId{1};

	// The latest frame whose feedback was read, which a page not used since may be evicted after.
	std::uint64_t m_lastFeedback{0};

	// The first frame drawn with the last pages placed or the last model added.
	std::uint64_t m_settleFrame{0};
	std::size_t m_reading{0};
	std::size_t m_readingAhead{0};
	std::uint64_t m_evicted{0};
	bool m_unmet{false};
	bool m_full{false};
};
} // namespace Jettison::Render
