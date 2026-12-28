#include <jettison/render/MeshletCull.h>
#include <jettison/render/MeshletResidency.h>

#include <glm/gtc/matrix_transform.hpp>

#include <jettison/core/File.h>
#include <jettison/geometry/Meshlets.h>

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <iterator>
#include <map>
#include <random>
#include <span>
#include <string>
#include <utility>
#include <vector>

using namespace Jettison;
using namespace Jettison::Render;

namespace
{
using Triangle = std::array<glm::vec3, 3>;

// The cooked small asteroid's page file, its pages decoded, and each meshlet's triangles in the mesh's
// space.
struct Rock
{
	Geometry::MeshletFile file;
	MeshletCullTables tables;
	std::vector<std::vector<Triangle>> triangles;
};


Rock LoadRock(std::string_view name = "asteroid-small")
{
	const std::vector<std::byte> bytes = Core::ReadFile(
	    std::filesystem::path{JETTISON_COOKED_CONTENT_DIR} /
	    ("models/asteroids/" + std::string{name} + ".meshlets"));

	Rock rock;
	rock.file = Geometry::ReadMeshletFile(bytes, name);
	REQUIRE(rock.file.parts.size() == 1);
	const Geometry::MeshletPart &part = rock.file.parts.front();
	const auto streams = std::span{rock.file.streams}.subspan(part.firstStream, part.streamCount);
	REQUIRE(streams.front().name == "POSITION");
	REQUIRE(streams.front().stride == sizeof(glm::vec3));
	std::size_t streamBytes = 0;
	for (const Geometry::MeshletStream &meshletStream : streams)
		streamBytes += meshletStream.stride;
	std::vector<std::vector<std::byte>> pages;
	pages.reserve(rock.file.pages.size());
	for (std::size_t page = 0; page < rock.file.pages.size(); ++page)
		pages.push_back(Geometry::DecodeMeshletPage(rock.file, page, name));
	for (const Geometry::Meshlet &meshlet : rock.file.meshlets)
	{
		const std::vector<std::byte> &page = pages[meshlet.page];
		const std::size_t vertices = rock.file.pages[meshlet.page].vertexCount;
		const std::byte *pTriangles =
		    page.data() + (streamBytes * vertices) + (std::size_t{meshlet.firstTriangle} * 3);
		std::vector<Triangle> &own = rock.triangles.emplace_back();
		for (std::uint32_t triangle = 0; triangle < meshlet.triangleCount; ++triangle)
		{
			Triangle &corners = own.emplace_back();
			for (std::size_t corner = 0; corner < 3; ++corner)
			{
				const auto local =
				    std::to_integer<std::uint32_t>(pTriangles[(std::size_t{triangle} * 3) + corner]);
				std::memcpy(
				    &corners[corner],
				    page.data() + (std::size_t{meshlet.firstVertex + local} * sizeof(glm::vec3)),
				    sizeof(glm::vec3));
			}
		}
	}
	rock.tables = MakeMeshletCullTables(rock.file);
	return rock;
}


// A view that every sphere is inside, at the threshold, by the cones or not.
GpuMeshletView OpenView(float threshold, bool cones)
{
	GpuMeshletView view;
	view.planes.fill(glm::vec4{0.0f, 0.0f, 0.0f, 1.0f});
	view.pixelsPerRadian = 1000.0f;
	view.threshold = threshold;
	view.nearPlane = 0.1f;
	view.cones = cones ? 1.0f : 0.0f;
	return view;
}


MeshletInstance Instance(const Rock &rock, const glm::dmat4 &transform)
{
	return {
	    glm::mat4{transform}, static_cast<float>(MaxScale(transform)), MeshletCones(transform), 0,
	    static_cast<std::uint32_t>(rock.tables.meshlets.size())};
}


// How many triangles have each edge, its ends welded by position.
std::map<std::pair<std::array<float, 3>, std::array<float, 3>>, int> Edges(
    const Rock &rock, std::span<const std::uint32_t> meshlets)
{
	const auto key = [](glm::vec3 point) { return std::array{point.x, point.y, point.z}; };
	std::map<std::pair<std::array<float, 3>, std::array<float, 3>>, int> edges;
	for (const std::uint32_t meshlet : meshlets)
		for (const Triangle &triangle : rock.triangles[meshlet])
			for (std::size_t corner = 0; corner < 3; ++corner)
			{
				const std::array<float, 3> from = key(triangle[corner]);
				const std::array<float, 3> to = key(triangle[(corner + 1) % 3]);
				++edges[{std::min(from, to), std::max(from, to)}];
			}
	return edges;
}


std::size_t TriangleCount(const Rock &rock, std::span<const std::uint32_t> meshlets)
{
	std::size_t count = 0;
	for (const std::uint32_t meshlet : meshlets)
		count += rock.triangles[meshlet].size();
	return count;
}
} // namespace


TEST_CASE("Meshlet culling: the cull tables are the page file's, its groups by the file's index")
{
	const Rock rock = LoadRock();
	REQUIRE(rock.tables.meshlets.size() == rock.file.meshlets.size());
	REQUIRE(rock.tables.groups.size() == rock.file.groups.size());
	for (std::size_t index = 0; index < rock.file.meshlets.size(); ++index)
	{
		const Geometry::Meshlet &meshlet = rock.file.meshlets[index];
		const GpuMeshletCull &entry = rock.tables.meshlets[index];
		CHECK(entry.sphere == glm::vec4{meshlet.bounds.centre, meshlet.bounds.radius});
		CHECK(entry.cone == glm::vec4{meshlet.coneAxis, meshlet.coneCutoff});
		CHECK(entry.group == meshlet.group);
		CHECK(
		    entry.refined ==
		    (meshlet.refined < 0 ? kMeshletNoGroup : static_cast<std::uint32_t>(meshlet.refined)));
	}
	CHECK(rock.tables.groups.back().error.x == rock.file.groups.back().bounds.error);
}


TEST_CASE("Meshlet culling: the cut is whole at every distance, and coarser further off")
{
	const Rock rock = LoadRock();

	// At no threshold to speak of, the finest level whole.
	const auto finest = CullMeshlets(
	    OpenView(1.0e-9f, false), Instance(rock, glm::translate(glm::dmat4{1.0}, {0, 0, -50})),
	    rock.tables);
	for (const std::uint32_t meshlet : finest)
		CHECK(rock.tables.meshlets[meshlet].refined == kMeshletNoGroup);
	CHECK(
	    finest.size() == static_cast<std::size_t>(std::ranges::count(
	                         rock.tables.meshlets, kMeshletNoGroup, &GpuMeshletCull::refined)));

	std::size_t last = TriangleCount(rock, finest);
	std::size_t coarsest = last;
	for (const double distance : {20.0, 60.0, 200.0, 800.0, 4000.0, 40000.0})
	{
		CAPTURE(distance);
		const auto visible = CullMeshlets(
		    OpenView(1.0f, false), Instance(rock, glm::translate(glm::dmat4{1.0}, {0, 0, -distance})),
		    rock.tables);
		REQUIRE_FALSE(visible.empty());

		// Every edge had by an even number of triangles: no crack opens a border. The simplifier
		// pinches an edge or two of the cooked asteroid's coarser cuts to four triangles, by its
		// errors alone too, which a draw shows as nothing.
		std::size_t pinched = 0;
		for (const auto &[edge, count] : Edges(rock, visible))
		{
			REQUIRE(count % 2 == 0);
			pinched += count > 2 ? 1 : 0;
		}
		CHECK(pinched <= 2);
		const std::size_t triangles = TriangleCount(rock, visible);
		CHECK(triangles <= last);
		last = triangles;
		coarsest = std::min(coarsest, triangles);
	}
	CHECK(coarsest < TriangleCount(rock, finest) / 8);

	// Twice the scale is the same cut twice as far off.
	const auto scaled = CullMeshlets(
	    OpenView(1.0f, false),
	    Instance(rock, glm::scale(glm::translate(glm::dmat4{1.0}, {0, 0, -400}), glm::dvec3{2.0})),
	    rock.tables);
	const auto unscaled = CullMeshlets(
	    OpenView(1.0f, false), Instance(rock, glm::translate(glm::dmat4{1.0}, {0, 0, -200})),
	    rock.tables);
	CHECK(scaled == unscaled);
}


TEST_CASE("Meshlet culling: with some pages out the cut is still whole, drawing only what is resident")
{
	const Rock rock = LoadRock();
	const auto instance = Instance(rock, glm::translate(glm::dmat4{1.0}, {0, 0, -20}));
	const auto all = CullMeshlets(OpenView(1.0f, false), instance, rock.tables);

	// Every page resident is the cut with no residency.
	MeshletCullTables tables = rock.tables;
	MarkResidentGroups(tables, std::vector<bool>(tables.meshlets.size(), true));
	CHECK(CullMeshlets(OpenView(1.0f, false), instance, tables) == all);
	CHECK_THROWS_AS(MarkResidentGroups(tables, std::vector<bool>(2, true)), std::invalid_argument);

	// Pages out at random, but the coarsest group's: the cut whole, every meshlet in it on a resident
	// page, and no finer than the cut with every page in.
	std::mt19937 random{43};
	std::size_t partial = 0;
	for (int trial = 0; trial < 40; ++trial)
	{
		CAPTURE(trial);
		std::vector<bool> pages(rock.file.pages.size());
		for (auto &&page : pages)
			page = random() % 3 != 0;
		std::vector<bool> resident(rock.file.meshlets.size());
		for (std::size_t meshlet = 0; meshlet < resident.size(); ++meshlet)
			resident[meshlet] =
			    pages[rock.file.meshlets[meshlet].page] ||
			    rock.tables.groups[rock.tables.meshlets[meshlet].group].error.x >= 3.4e38f;
		MarkResidentGroups(tables, resident);
		const auto visible = CullMeshlets(OpenView(1.0f, false), instance, tables);
		REQUIRE_FALSE(visible.empty());
		for (const std::uint32_t meshlet : visible)
			CHECK(resident[meshlet]);
		std::size_t pinched = 0;
		for (const auto &[edge, count] : Edges(rock, visible))
		{
			REQUIRE(count % 2 == 0);
			pinched += count > 2 ? 1 : 0;
		}
		CHECK(pinched <= 2);
		CHECK(TriangleCount(rock, visible) <= TriangleCount(rock, all));
		partial += visible != all ? 1 : 0;
	}
	CHECK(partial > 0);

	// Only the coarsest group in: the coarsest cut.
	std::vector<bool> coarsest(rock.file.meshlets.size());
	for (std::size_t meshlet = 0; meshlet < coarsest.size(); ++meshlet)
		coarsest[meshlet] = rock.tables.groups[rock.tables.meshlets[meshlet].group].error.x >= 3.4e38f;
	MarkResidentGroups(tables, coarsest);
	const auto far = CullMeshlets(OpenView(1.0f, false), instance, tables);
	for (const std::uint32_t meshlet : far)
		CHECK(coarsest[meshlet]);
	CHECK(far.size() == static_cast<std::size_t>(std::ranges::count(coarsest, true)));
}


namespace
{
// The rock streamed as the renderer streams it, but with each page read the frame it is asked for:
// the task stage's feedback from the CPU's reference, the pages it wants read and placed, its groups
// marked.
struct StreamedRock
{
	const Rock &rock;
	MeshletResidency residency;
	std::vector<std::uint32_t> meshletPages;
	std::vector<bool> pinned;
	MeshletResidency::ModelId id{0};
	std::shared_ptr<const MeshletCullTables> tables;
	std::uint64_t frame{0};

	// Whether each frame ends the cross-fade its pages started, as a fade of no time does.
	bool settle{true};

	// How far ahead of the view each frame asks (WriteMeshletFeedback).
	float ahead{0.0f};

	StreamedRock(const Rock &streamed, std::uint32_t slots) : rock{streamed}, residency{slots}
	{
		pinned.resize(rock.file.pages.size());
		for (const Geometry::Meshlet &meshlet : rock.file.meshlets)
		{
			meshletPages.push_back(meshlet.page);
			if (rock.tables.groups[meshlet.group].error.x >= 3.4e38f)
				pinned[meshlet.page] = true;
		}
		auto added = residency.Add(
		    {std::make_shared<const MeshletCullTables>(rock.tables), meshletPages, pinned}, frame);
		REQUIRE(added);
		id = added->id;
		tables = added->tables;
	}

	// A frame drawn with the view, and what it wanted read; what it draws.
	std::vector<std::uint32_t> Frame(const GpuMeshletView &view, const MeshletInstance &instance)
	{
		++frame;
		const auto visible = CullMeshlets(view, instance, *tables);
		std::vector<std::uint32_t> words(pinned.size() + rock.tables.groups.size());
		const auto stamp = static_cast<std::uint32_t>(frame);
		WriteMeshletFeedback(view, instance, *tables, meshletPages, words, stamp, ahead);
		residency.Feedback(id, words, stamp, frame);
		for (const MeshletResidency::Request &request : residency.Requests(16))
			residency.Place(request.id, request.page, frame);
		if (settle)
			residency.Settle(id);
		if (auto pTables = residency.TakeTables(id))
			tables = std::move(pTables);
		return visible;
	}
};


// What a frame draws is a whole cut of resident meshlets.
void CheckWhole(const StreamedRock &streamed, std::span<const std::uint32_t> visible)
{
	REQUIRE_FALSE(visible.empty());
	for (const std::uint32_t meshlet : visible)
		CHECK(streamed.tables->groups[streamed.tables->meshlets[meshlet].group].error.y != 0.0f);
	std::size_t pinched = 0;
	for (const auto &[edge, count] : Edges(streamed.rock, visible))
	{
		REQUIRE(count % 2 == 0);
		pinched += count > 2 ? 1 : 0;
	}
	CHECK(pinched <= 2);
}
} // namespace


TEST_CASE("Meshlet streaming: pages read as the feedback wants them bring the cut to the whole one")
{
	const Rock rock = LoadRock();
	const auto instance = Instance(rock, glm::translate(glm::dmat4{1.0}, {0, 0, -20}));
	const GpuMeshletView view = OpenView(1.0f, false);
	const auto all = CullMeshlets(view, instance, rock.tables);
	StreamedRock streamed{rock, 1024};

	// Its pinned pages alone first: the coarsest cut. Then finer each frame, whole every frame, until
	// it is the cut with every page in and nothing more is read.
	const auto pinnedPages = static_cast<std::uint32_t>(std::ranges::count(streamed.pinned, true));
	CHECK(streamed.residency.UsedSlots() == pinnedPages);
	CHECK(pinnedPages < rock.file.pages.size());
	std::vector<std::uint32_t> visible = streamed.Frame(view, instance);
	CHECK(visible != all);
	for (int frame = 0; frame < 64 && (visible != all || streamed.residency.Busy()); ++frame)
	{
		CAPTURE(frame);
		CheckWhole(streamed, visible);
		visible = streamed.Frame(view, instance);
	}
	CHECK(visible == all);
	CHECK_FALSE(streamed.residency.Busy());
	CHECK(streamed.residency.UsedSlots() <= rock.file.pages.size());

	// A frame more reads nothing.
	CHECK(streamed.Frame(view, instance) == all);
	CHECK(streamed.residency.Requests(16).empty());

	// Removed, its slots are handed back.
	const std::uint32_t used = streamed.residency.UsedSlots();
	const std::vector<std::uint32_t> slots = streamed.residency.Remove(streamed.id);
	CHECK(slots.size() == used);
	streamed.residency.Free(slots);
	CHECK(streamed.residency.UsedSlots() == 0);
	CHECK(streamed.residency.TakeTables(streamed.id) == nullptr);
}


TEST_CASE("Meshlet streaming: a cut that changes cross-fades from the one before, the next waiting")
{
	const Rock rock = LoadRock();
	const auto instance = Instance(rock, glm::translate(glm::dmat4{1.0}, {0, 0, -20}));
	const GpuMeshletView view = OpenView(1.0f, false);
	StreamedRock streamed{rock, 1024};
	streamed.settle = false;
	MeshletResidency &residency = streamed.residency;
	const auto oneCut = [](const MeshletCullTables &tables)
	{
		return std::ranges::all_of(
		    tables.groups, [](const GpuMeshletGroup &group) { return group.error.y == group.error.z; });
	};

	// As added, its tables mark one cut, in y and z alike.
	CHECK_FALSE(residency.Fading(streamed.id));
	CHECK(oneCut(*streamed.tables));

	// The first pages placed change the cut: z marks the one before, and the camera's view draws
	// both, each meshlet once.
	const std::vector<std::uint32_t> coarsest = streamed.Frame(view, instance);
	REQUIRE(residency.Fading(streamed.id));
	const std::shared_ptr<const MeshletCullTables> fading = streamed.tables;
	CHECK_FALSE(oneCut(*fading));
	MeshletCullTables before = *fading;
	for (GpuMeshletGroup &group : before.groups)
		group.error.y = group.error.z;
	CHECK(CullMeshlets(view, instance, before) == coarsest);
	const std::vector<std::uint32_t> now = CullMeshlets(view, instance, *fading);
	CHECK(now != coarsest);
	CheckWhole(streamed, now);
	MeshletInstance both = instance;
	both.cutBefore = true;
	std::vector<std::uint32_t> either;
	std::ranges::set_union(coarsest, now, std::back_inserter(either));
	CHECK(CullMeshlets(view, both, *fading) == either);

	// While it fades, the pages the cut now wants are read and placed, but its tables wait.
	const std::uint32_t used = residency.UsedSlots();
	for (int frame = 0; frame < 4; ++frame)
		CHECK(streamed.Frame(view, instance) == now);
	CHECK(streamed.tables == fading);
	CHECK(residency.UsedSlots() > used);

	// Its fade is timed from the first frame that asks, and keeps that time.
	CHECK(residency.FadeBegan(streamed.id, 10.0) == 10.0);
	CHECK(residency.FadeBegan(streamed.id, 10.5) == 10.0);
	residency.Retime(streamed.id, 9.0);
	CHECK(residency.FadeBegan(streamed.id, 10.5) == 9.0);

	// Settled, the cut now is the one before, and the pages placed meanwhile start the next fade,
	// timed afresh from the frame that asks next, not from the last fade's start.
	residency.Settle(streamed.id);
	const std::shared_ptr<const MeshletCullTables> next = residency.TakeTables(streamed.id);
	REQUIRE(next);
	CHECK(residency.Fading(streamed.id));
	CHECK(residency.FadeBegan(streamed.id, 11.0) == 11.0);
	for (std::size_t group = 0; group < next->groups.size(); ++group)
		CHECK(next->groups[group].error.z == fading->groups[group].error.y);

	// Settled each frame from here, it comes to the whole cut, and rests on one.
	streamed.tables = next;
	streamed.settle = true;
	for (int frame = 0; frame < 64 && (residency.Busy() || residency.Fading(streamed.id)); ++frame)
		streamed.Frame(view, instance);
	CHECK_FALSE(residency.Busy());
	CHECK_FALSE(residency.Fading(streamed.id));
	CHECK(oneCut(*streamed.tables));
	CHECK(streamed.Frame(view, instance) == CullMeshlets(view, instance, rock.tables));
}


TEST_CASE(
    "Meshlet streaming: a full pool asks for no page that a page held for a fade leaves no room for")
{
	// Three groups, each one meshlet on its own page, each refining the one before: page 0 pinned.
	auto chain = std::make_shared<MeshletCullTables>();
	chain->groups.resize(3);
	chain->groups[0].error.x = 3.4e38f;
	chain->groups[1].error.x = 2.0f;
	chain->groups[2].error.x = 1.0f;
	chain->meshlets.resize(3);
	for (std::uint32_t meshlet = 0; meshlet < 3; ++meshlet)
	{
		chain->meshlets[meshlet].group = meshlet;
		chain->meshlets[meshlet].refined = meshlet == 2 ? kMeshletNoGroup : meshlet + 1;
	}
	const MeshletPageMap map{chain, {0, 1, 2}, {true, false, false}};

	// Two models in four slots, the later one taking the other two, its last placed while it fades.
	MeshletResidency residency{4};
	const auto earlier = residency.Add(map, 0);
	const auto later = residency.Add(map, 0);
	REQUIRE(earlier);
	REQUIRE(later);
	const auto feed =
	    [&](MeshletResidency::ModelId id, std::uint32_t stamp, std::uint32_t used, std::uint32_t wanted)
	{
		std::array<std::uint32_t, 6> words{};
		for (std::uint32_t page = 0; page < used; ++page)
			words[page] = stamp;
		if (wanted != 0)
			words[3 + wanted] = stamp;
		residency.Feedback(id, words, stamp, stamp);
	};
	for (std::uint32_t stamp = 1; stamp <= 2; ++stamp)
	{
		feed(earlier->id, stamp, 1, 0);
		feed(later->id, stamp, stamp, stamp);
		const auto requests = residency.Requests(64);
		REQUIRE(requests.size() == 1);
		CHECK(requests[0].id == later->id);
		REQUIRE(residency.Place(later->id, stamp, stamp));
		static_cast<void>(residency.TakeTables(later->id));
	}
	REQUIRE(residency.Fading(later->id));

	// The earlier model wants a page while the later one's page waits on its fade, wanted: no slot
	// is free of a page in use, so nothing is asked for, frame after frame, and the pool is full.
	for (std::uint32_t stamp = 3; stamp <= 7; ++stamp)
	{
		feed(earlier->id, stamp, 1, 1);
		feed(later->id, stamp, 2, 2);
		CHECK(residency.Requests(64).empty());
		CHECK(residency.Full());
		CHECK(residency.Reading() == 0);
	}
}


TEST_CASE("Meshlet streaming: a page two wanted groups share, asked for once, leaves the second's held")
{
	// A root of three meshlets refining to groups 1, 2 and 3: groups 1 and 2 share page X (1), groups 2
	// and 3 page Y (2). A second model refines its root to groups 1 and 2, on pages 1 and 2.
	const auto meshlet = [](std::uint32_t group, std::uint32_t refined)
	{
		GpuMeshletCull entry;
		entry.group = group;
		entry.refined = refined;
		return entry;
	};
	auto branches = std::make_shared<MeshletCullTables>();
	branches->groups.resize(4);
	branches->groups[0].error.x = 100.0f;
	branches->groups[1].error.x = 3.0f;
	branches->groups[2].error.x = 2.0f;
	branches->groups[3].error.x = 1.0f;
	branches->meshlets = {
	    meshlet(0, 1),
	    meshlet(0, 2),
	    meshlet(0, 3),
	    meshlet(1, kMeshletNoGroup),
	    meshlet(2, kMeshletNoGroup),
	    meshlet(2, kMeshletNoGroup),
	    meshlet(3, kMeshletNoGroup)};
	auto other = std::make_shared<MeshletCullTables>();
	other->groups.resize(3);
	other->groups[0].error.x = 100.0f;
	other->groups[1].error.x = 2.0f;
	other->groups[2].error.x = 1.0f;
	other->meshlets = {
	    meshlet(0, 1), meshlet(0, 2), meshlet(1, kMeshletNoGroup), meshlet(2, kMeshletNoGroup)};

	// Each model's order in the pool's, which the requests go in.
	for (const bool branchesFirst : {true, false})
	{
		CAPTURE(branchesFirst);

		// Four slots: each root's page, then Y for group 3 and the other model's page 1.
		MeshletResidency residency{4};
		const MeshletPageMap branchesMap{branches, {0, 0, 0, 1, 1, 2, 2}, {true, false, false}};
		const MeshletPageMap otherMap{other, {0, 0, 1, 2}, {true, false, false}};
		auto first = residency.Add(branchesFirst ? branchesMap : otherMap, 0);
		auto second = residency.Add(branchesFirst ? otherMap : branchesMap, 0);
		REQUIRE(first);
		REQUIRE(second);
		if (!branchesFirst)
			std::swap(first, second);
		const auto feed = [&](MeshletResidency::ModelId id, std::size_t groups, std::uint32_t stamp,
		                      std::initializer_list<std::uint32_t> wanted)
		{
			std::vector<std::uint32_t> words(3 + groups, 0);
			words[0] = stamp;
			for (const std::uint32_t group : wanted)
				words[3 + group] = stamp;
			residency.Feedback(id, words, stamp, stamp);
		};
		const auto settle = [&]
		{
			for (const MeshletResidency::ModelId id : {first->id, second->id})
			{
				static_cast<void>(residency.TakeTables(id));
				residency.Settle(id);
				static_cast<void>(residency.TakeTables(id));
			}
		};
		feed(first->id, 4, 1, {3});
		feed(second->id, 3, 1, {1});
		REQUIRE(residency.Requests(64).size() == 2);
		REQUIRE(residency.Place(first->id, 2, 1));
		REQUIRE(residency.Place(second->id, 1, 1));
		settle();

		// The first wants groups 1 and 2, the second its group 2, frame after frame: every page asked
		// for finds a slot, none taken by a hold after it was asked for.
		for (std::uint32_t stamp = 2; stamp <= 6; ++stamp)
		{
			CAPTURE(stamp);
			feed(first->id, 4, stamp, {1, 2});
			feed(second->id, 3, stamp, {2});
			const auto requests = residency.Requests(64);

			// In the first's turn first, X is read once for both its groups, Y held for group 2 while
			// it is, and the second's page waits for room rather than evict Y.
			if (branchesFirst && stamp == 2)
			{
				REQUIRE(requests.size() == 1);
				CHECK(requests[0].id == first->id);
				CHECK(requests[0].page == 1);
				CHECK(residency.Full());
			}
			for (const MeshletResidency::Request &request : requests)
				CHECK(residency.Place(request.id, request.page, stamp));
			if (branchesFirst && stamp == 2)
			{
				const auto tables = residency.TakeTables(first->id);
				REQUIRE(tables);
				CHECK(tables->groups[1].error.y != 0.0f);
				CHECK(tables->groups[2].error.y != 0.0f);
			}
			settle();
		}
	}
}


TEST_CASE("Meshlet streaming: a pool too small for both halves evicts one for the other, whole")
{
	const Rock rock = LoadRock("asteroid-large");
	const auto instance = Instance(rock, glm::translate(glm::dmat4{1.0}, {0, 0, -150}));
	GpuMeshletView left = OpenView(1.0f, false);
	left.planes[0] = {-1.0f, 0.0f, 0.0f, 0.0f};
	GpuMeshletView right = OpenView(1.0f, false);
	right.planes[0] = {1.0f, 0.0f, 0.0f, 0.0f};
	const auto settle = [&](StreamedRock &streamed, const GpuMeshletView &view)
	{
		std::vector<std::uint32_t> visible;
		for (int frame = 0; frame < 64; ++frame)
		{
			CAPTURE(frame);
			// A half view's meshlets end at its plane: the cut whole is the one through the tables in
			// an open view, and what the half draws is of it.
			const auto cut = CullMeshlets(OpenView(1.0f, false), instance, *streamed.tables);
			CheckWhole(streamed, cut);
			visible = streamed.Frame(view, instance);
			CHECK(std::ranges::includes(cut, visible));
			CHECK(streamed.residency.UsedSlots() <= streamed.residency.SlotCount());
		}
		return visible;
	};

	// The slots each half takes alone.
	StreamedRock leftAlone{rock, 1024};
	settle(leftAlone, left);
	StreamedRock rightAlone{rock, 1024};
	settle(rightAlone, right);
	const std::uint32_t slots =
	    std::max(leftAlone.residency.UsedSlots(), rightAlone.residency.UsedSlots());
	REQUIRE(slots < rock.file.pages.size());

	// In a pool of the larger, each half in turn draws its whole cut: the other's pages evicted, the
	// least recently used first.
	StreamedRock streamed{rock, slots};
	CHECK(settle(streamed, left) == CullMeshlets(left, instance, rock.tables));
	CHECK(settle(streamed, right) == CullMeshlets(right, instance, rock.tables));
	CHECK(settle(streamed, left) == CullMeshlets(left, instance, rock.tables));
	CHECK_FALSE(streamed.residency.Busy());
	CHECK_FALSE(streamed.residency.Full());

	// In a pool with room for little more than the pinned pages, the cut stays whole and coarser,
	// what it cannot read is not waited on, and the pool says it is full.
	const auto pinnedPages = static_cast<std::uint32_t>(std::ranges::count(streamed.pinned, true));
	StreamedRock cramped{rock, pinnedPages + 2};
	const auto coarse = settle(cramped, left);
	CHECK(TriangleCount(rock, coarse) < TriangleCount(rock, CullMeshlets(left, instance, rock.tables)));
	CHECK_FALSE(cramped.residency.Busy());
	CHECK(cramped.residency.Full());
	CHECK(cramped.residency.UsedSlots() == cramped.residency.SlotCount());

	// In a pool between the pinned pages and what the half wants, reading settles: no page goes on
	// being read and evicted for the next, frame after frame.
	StreamedRock between{rock, (pinnedPages + slots) / 2};
	(void)settle(between, left);
	const std::uint64_t evicted = between.residency.Evicted();
	(void)settle(between, left);
	CHECK(between.residency.Evicted() == evicted);
	CHECK_FALSE(between.residency.Busy());

	// One too small for its pinned pages takes none of it.
	MeshletResidency tiny{pinnedPages - 1};
	CHECK_FALSE(tiny.Add(
	    {std::make_shared<const MeshletCullTables>(rock.tables), streamed.meshletPages,
	     streamed.pinned},
	    0));
	CHECK(tiny.UsedSlots() == 0);
}


TEST_CASE("Meshlet streaming: a model's pinned pages take the slots of pages streamed and in use")
{
	const Rock rock = LoadRock("asteroid-large");
	const auto instance = Instance(rock, glm::translate(glm::dmat4{1.0}, {0, 0, -150}));
	const GpuMeshletView view = OpenView(1.0f, false);
	const StreamedRock probe{rock, 1024};
	const auto pinnedPages = static_cast<std::uint32_t>(std::ranges::count(probe.pinned, true));

	// A pool the first model fills, its streamed pages all in the cut it draws.
	StreamedRock first{rock, (2 * pinnedPages) + 1};
	std::vector<std::uint32_t> visible;
	for (int frame = 0; frame < 64; ++frame)
		visible = first.Frame(view, instance);
	REQUIRE(first.residency.UsedSlots() == first.residency.SlotCount());
	REQUIRE(first.residency.Full());
	const std::uint64_t evicted = first.residency.Evicted();

	// A second model's pinned pages evict them, and the first draws a coarser cut, still whole.
	const auto second = first.residency.Add(
	    {std::make_shared<const MeshletCullTables>(rock.tables), first.meshletPages, first.pinned},
	    first.frame);
	REQUIRE(second);
	CHECK(first.residency.Evicted() == evicted + pinnedPages);
	CHECK(first.residency.UsedSlots() == first.residency.SlotCount());
	auto pTables = first.residency.TakeTables(first.id);
	REQUIRE(pTables);
	first.tables = std::move(pTables);
	const auto coarser = CullMeshlets(view, instance, *first.tables);
	CheckWhole(first, coarser);
	CHECK(TriangleCount(rock, coarser) < TriangleCount(rock, visible));
	CheckWhole(first, first.Frame(view, instance));
}


namespace
{
// A model of two groups: the root, on a pinned page, and the group simplified to it, on two pages.
std::shared_ptr<const MeshletCullTables> TwoGroups()
{
	auto pTables = std::make_shared<MeshletCullTables>();
	pTables->groups.resize(2);
	pTables->groups[0].error.x = 3.4e38f;
	pTables->groups[1].error.x = 1.0f;
	pTables->meshlets.resize(3);
	pTables->meshlets[0].group = 0;
	pTables->meshlets[0].refined = 1;
	pTables->meshlets[1].group = 1;
	pTables->meshlets[2].group = 1;
	return pTables;
}
} // namespace


TEST_CASE("Meshlet streaming: a group a pinned page took a page of is not read again until it fits")
{
	MeshletResidency residency{3};
	const auto first = residency.Add({TwoGroups(), {0, 1, 2}, {true, false, false}}, 0);
	REQUIRE(first);

	// The root's page used, the finer group wanted: both its pages read and placed.
	const std::array<std::uint32_t, 5> wantsFine{1, 0, 0, 0, 1};
	residency.Feedback(first->id, wantsFine, 1, 1);
	const auto requests = residency.Requests(64);
	REQUIRE(requests.size() == 2);
	for (const MeshletResidency::Request &request : requests)
		REQUIRE(residency.Place(request.id, request.page, 1));
	CHECK(residency.TakeTables(first->id)->groups[1].error.y != 0.0f);

	// Another model's pinned page takes one of them; the one left is not evicted for the other.
	auto pOther = std::make_shared<MeshletCullTables>();
	pOther->groups.resize(1);
	pOther->meshlets.resize(1);
	REQUIRE(residency.Add({pOther, {0}, {true}}, 2));
	CHECK(residency.Evicted() == 1);
	for (std::uint64_t frame = 2; frame < 10; ++frame)
	{
		residency.Feedback(first->id, wantsFine, 1, frame);
		CHECK(residency.Requests(64).empty());
		CHECK(residency.Full());
	}
	CHECK(residency.Evicted() == 1);
	CHECK(residency.TakeTables(first->id)->groups[1].error.y == 0.0f);
}


TEST_CASE(
    "Meshlet streaming: what is asked for ahead is in as the view comes to want it, and changes no cut")
{
	const Rock rock = LoadRock();
	const GpuMeshletView view = OpenView(1.0f, false);

	// Whether all that is wanted a twelfth of the way nearer is in once nothing more is asked for here.
	const auto ready = [&](double distance, float ahead)
	{
		const auto far = Instance(rock, glm::translate(glm::dmat4{1.0}, {0, 0, -distance}));
		const auto near =
		    Instance(rock, glm::translate(glm::dmat4{1.0}, {0, 0, -distance * 11.0 / 12.0}));
		StreamedRock streamed{rock, 1024};
		streamed.ahead = ahead;
		for (int frame = 0; frame < 16; ++frame)
			(void)streamed.Frame(view, far);
		CHECK(CullMeshlets(view, far, *streamed.tables) == CullMeshlets(view, far, rock.tables));
		CHECK_FALSE(streamed.residency.WantsMore());
		return CullMeshlets(view, near, *streamed.tables) == CullMeshlets(view, near, rock.tables);
	};
	int late = 0;
	for (double distance = 20.0; distance < 400.0; distance *= 1.2)
	{
		CAPTURE(distance);
		late += ready(distance, 0.0f) ? 0 : 1;
		CHECK(ready(distance, 0.1f));
	}
	CHECK(late > 0);
}


TEST_CASE("Meshlet streaming: a page asked for ahead gives way to one the view wants, and to no other")
{
	MeshletResidency residency{4};
	const std::vector<bool> pinned{true, false, false};
	const auto first = residency.Add({TwoGroups(), {0, 1, 2}, pinned}, 0);
	const auto second = residency.Add({TwoGroups(), {0, 1, 2}, pinned}, 0);
	REQUIRE(first);
	REQUIRE(second);
	const auto feed = [&](std::uint32_t frame, std::uint32_t firstBits, bool secondWants)
	{
		const std::uint32_t asked = frame | firstBits;
		residency.Feedback(
		    first->id, std::array<std::uint32_t, 5>{frame, asked, asked, 0, asked}, frame, frame);
		const std::uint32_t wanted = secondWants ? frame : 0;
		residency.Feedback(
		    second->id, std::array<std::uint32_t, 5>{frame, wanted, wanted, 0, wanted}, frame, frame);
	};
	const auto place = [&](const std::vector<MeshletResidency::Request> &requests, std::uint64_t frame)
	{
		for (const MeshletResidency::Request &request : requests)
			CHECK(residency.Place(request.id, request.page, frame));
		return requests.size();
	};

	// Asked for ahead alone: read, and nothing waits for it.
	feed(1, kMeshletAhead, false);
	CHECK_FALSE(residency.WantsMore());
	const auto requests = residency.Requests(64);
	CHECK_FALSE(residency.Busy());
	CHECK(place(requests, 1) == 2);
	CHECK_FALSE(residency.Busy());
	CHECK(residency.TakeTables(first->id)->groups[1].error.y != 0.0f);

	// The other's group is wanted by the view, and takes their slots.
	feed(2, kMeshletAhead, true);
	CHECK(residency.WantsMore());
	CHECK(place(residency.Requests(64), 2) == 2);
	CHECK(residency.Evicted() == 2);

	// Asked for ahead again, there is no room: nothing is read, frame after frame, nor said to be full.
	for (std::uint32_t frame = 3; frame < 8; ++frame)
	{
		feed(frame, kMeshletAhead, true);
		CHECK(residency.Requests(64).empty());
		CHECK_FALSE(residency.Full());
	}
	CHECK(residency.Evicted() == 2);
}


TEST_CASE("Meshlet streaming: a page being read ahead is waited for once the view wants it")
{
	MeshletResidency residency{3};
	const auto added = residency.Add({TwoGroups(), {0, 1, 2}, {true, false, false}}, 0);
	REQUIRE(added);
	const auto feed = [&](std::uint32_t frame, std::uint32_t word)
	{
		residency.Feedback(added->id, std::array<std::uint32_t, 5>{frame, 0, 0, 0, word}, frame, frame);
	};
	feed(1, 1 | kMeshletAhead);
	const auto requests = residency.Requests(64);
	REQUIRE(requests.size() == 2);
	CHECK_FALSE(residency.Busy());
	feed(2, 2);
	CHECK(residency.Requests(64).empty());
	CHECK(residency.Busy());
	for (const MeshletResidency::Request &request : requests)
		CHECK(residency.Place(request.id, request.page, 2));
	feed(3, 0);
	CHECK_FALSE(residency.Busy());
}


TEST_CASE("Meshlet streaming: busy until a frame drawn with what was placed has been fed back")
{
	MeshletResidency residency{3};
	const auto added = residency.Add({TwoGroups(), {0, 1, 2}, {true, false, false}}, 0);
	REQUIRE(added);
	CHECK(residency.Busy());

	// The first frame to draw the model is 1.
	const std::array<std::uint32_t, 5> wantsFine{1, 0, 0, 0, 1};
	residency.Feedback(added->id, wantsFine, 1, 1);
	CHECK_FALSE(residency.Busy());
	const auto requests = residency.Requests(64);
	CHECK(residency.Busy());

	// Placed in frame 3, as frame 1's feedback is read: busy until frame 3's is.
	for (const MeshletResidency::Request &request : requests)
		REQUIRE(residency.Place(request.id, request.page, 3));
	CHECK(residency.Busy());
	residency.Feedback(added->id, wantsFine, 2, 2);
	CHECK(residency.Busy());
	residency.Feedback(added->id, wantsFine, 3, 3);
	CHECK_FALSE(residency.Busy());
}


TEST_CASE("Meshlet streaming: what residency is told is checked")
{
	const Rock rock = LoadRock();
	StreamedRock streamed{rock, 1024};
	MeshletResidency &residency = streamed.residency;
	CHECK_THROWS_AS(
	    (void)residency.Add({nullptr, streamed.meshletPages, streamed.pinned}, 0),
	    std::invalid_argument);
	CHECK_THROWS_AS(
	    (void)residency.Add(
	        {std::make_shared<const MeshletCullTables>(rock.tables), streamed.meshletPages, {true}}, 0),
	    std::invalid_argument);
	const std::vector<std::uint32_t> words(3);
	CHECK_THROWS_AS(residency.Feedback(streamed.id, words, 1, 1), std::invalid_argument);
	CHECK_THROWS_AS((void)residency.Place(streamed.id, 0, 1), std::logic_error);

	// A model removed: its feedback, placements and tables are nobody's.
	(void)residency.Remove(streamed.id);
	residency.Feedback(streamed.id, words, 1, 1);
	CHECK_FALSE(residency.Place(streamed.id, 0, 1));
	CHECK(residency.TakeTables(streamed.id) == nullptr);

	// A page that fails is not asked for again.
	StreamedRock failing{rock, 1024};
	const auto instance = Instance(rock, glm::translate(glm::dmat4{1.0}, {0, 0, -20}));
	const GpuMeshletView view = OpenView(1.0f, false);
	std::vector<std::uint32_t> feedback(failing.pinned.size() + rock.tables.groups.size());
	WriteMeshletFeedback(view, instance, *failing.tables, failing.meshletPages, feedback, 1);
	failing.residency.Feedback(failing.id, feedback, 1, 1);
	const auto requests = failing.residency.Requests(1024);
	REQUIRE_FALSE(requests.empty());
	failing.residency.Fail(requests.front().id, requests.front().page);
	for (std::size_t request = 1; request < requests.size(); ++request)
		(void)failing.residency.Place(requests[request].id, requests[request].page, 1);
	failing.residency.Feedback(failing.id, feedback, 1, 1);
	for (const MeshletResidency::Request &request : failing.residency.Requests(1024))
		CHECK(request.page != requests.front().page);
}


TEST_CASE("Meshlet culling: a meshlet outside one of the view's planes is left out, as a draw is")
{
	const Rock rock = LoadRock();
	const glm::dmat4 transform = glm::translate(glm::dmat4{1.0}, {0, 0, -60});
	const MeshletInstance instance = Instance(rock, transform);
	const auto cut = CullMeshlets(OpenView(0.05f, false), instance, rock.tables);

	// Only x >= 0 kept, through the rock's middle.
	GpuMeshletView half = OpenView(0.05f, false);
	half.planes[0] = {1.0f, 0.0f, 0.0f, 0.0f};
	Frustum frustum;
	frustum.planes.fill(glm::dvec4{0.0, 0.0, 0.0, 1.0});
	frustum.planes[0] = {1.0, 0.0, 0.0, 0.0};
	const auto visible = CullMeshlets(half, instance, rock.tables);
	CHECK(visible.size() < cut.size());
	CHECK_FALSE(visible.empty());
	for (const std::uint32_t meshlet : cut)
	{
		const glm::vec4 sphere = rock.tables.meshlets[meshlet].sphere;
		const Math::DSphere bounds{
		    glm::dvec3{transform * glm::dvec4{glm::dvec3{sphere}, 1.0}}, double{sphere.w}};
		CHECK(std::ranges::binary_search(visible, meshlet) == Intersects(frustum, bounds));
	}
}


TEST_CASE("Meshlet culling: a meshlet left out by its cone shows the camera only its triangles' backs")
{
	const Rock rock = LoadRock();
	const auto check = [&](const glm::dmat4 &transform)
	{
		// A mirrored draw is drawn with its front face turned with its winding (BatchKey::mirrored),
		// so its fronts are the faces its transformed winding shows as backs.
		const double front = glm::determinant(glm::dmat3{transform}) < 0.0 ? -1.0 : 1.0;
		const MeshletInstance instance = Instance(rock, transform);
		const auto all = CullMeshlets(OpenView(1.0f, false), instance, rock.tables);
		const auto fronts = CullMeshlets(OpenView(1.0f, true), instance, rock.tables);
		CHECK(fronts.size() < all.size());
		std::size_t culled = 0;
		for (const std::uint32_t meshlet : all)
		{
			if (std::ranges::binary_search(fronts, meshlet))
				continue;
			++culled;
			for (const Triangle &triangle : rock.triangles[meshlet])
			{
				std::array<glm::dvec3, 3> corners;
				for (std::size_t corner = 0; corner < 3; ++corner)
					corners[corner] =
					    glm::dvec3{transform * glm::dvec4{glm::dvec3{triangle[corner]}, 1.0}};
				const glm::dvec3 normal = glm::cross(corners[1] - corners[0], corners[2] - corners[0]);
				CHECK(front * glm::dot(normal, corners[0]) >= -1.0e-9);
			}
		}
		return culled;
	};

	// Turned, scaled the same each way, and mirrored, whose cones are culled as they are unmirrored.
	const glm::dmat4 placed = glm::rotate(
	    glm::translate(glm::dmat4{1.0}, {3, -2, -40}), 0.7, glm::normalize(glm::dvec3{1, 2, 3}));
	CHECK(check(placed) > 0);
	CHECK(check(glm::scale(placed, glm::dvec3{2.5})) > 0);
	CHECK(check(glm::scale(placed, glm::dvec3{-1.5, 1.5, 1.5})) > 0);

	// Stretched, the cones do not hold, and nothing is left out by one.
	const MeshletInstance stretched = Instance(rock, glm::scale(placed, glm::dvec3{1.0, 2.0, 1.0}));
	CHECK(stretched.cones == 0.0f);
	CHECK(
	    CullMeshlets(OpenView(1.0f, true), stretched, rock.tables) ==
	    CullMeshlets(OpenView(1.0f, false), stretched, rock.tables));
}


TEST_CASE(
    "Meshlet culling: a transform's cones cull, mirrored or not, but not where its scale is uneven")
{
	const glm::dmat4 turned = glm::rotate(glm::dmat4{1.0}, 1.1, glm::normalize(glm::dvec3{-1, 4, 2}));
	CHECK(MeshletCones(glm::dmat4{1.0}) == 1.0f);
	CHECK(MeshletCones(glm::scale(turned, glm::dvec3{3.0})) == 1.0f);
	CHECK(MeshletCones(glm::scale(turned, glm::dvec3{2.0, -2.0, 2.0})) == 1.0f);
	CHECK(MeshletCones(glm::scale(turned, glm::dvec3{1.0, 1.01, 1.0})) == 0.0f);
	glm::dmat4 sheared{1.0};
	sheared[1][0] = 0.1;
	CHECK(MeshletCones(sheared) == 0.0f);
	CHECK(MeshletCones(glm::dmat4{0.0}) == 0.0f);
}


TEST_CASE("Meshlet culling: a cascade's planes keep every sphere that can shadow its map")
{
	// A sun's map 40 m across, 200 m deep, looking down a slant, off to one side of the camera.
	const glm::dmat4 sun = glm::lookAt(
	    glm::dvec3{10, 100, 20}, glm::dvec3{10, 0, -20}, glm::normalize(glm::dvec3{0, 0.3, -1}));
	const glm::dmat4 projection = glm::ortho(-20.0, 20.0, -20.0, 20.0, 0.0, 200.0);
	ShadowCascade cascade;
	cascade.matrix = glm::mat4{
	    glm::translate(glm::dmat4{1.0}, {0, 0, 1}) * glm::scale(glm::dmat4{1.0}, {1, 1, -1}) *
	    projection * sun};
	const GpuMeshletView view = MakeCascadeMeshletView(cascade, {});
	CHECK(view.cones == 0.0f);

	std::mt19937 random{7};
	std::uniform_real_distribution<float> place{-120.0f, 120.0f};
	std::uniform_real_distribution<float> size{0.0f, 15.0f};
	std::size_t kept = 0;
	for (int sample = 0; sample < 20000; ++sample)
	{
		const glm::vec3 centre{place(random), place(random), place(random)};
		const float radius = size(random);
		const MeshletCullTables one{
		    {{glm::vec4{centre, radius}, {0, 0, 0, 1}, 0, kMeshletNoGroup, 0, 0}},
		    {{glm::vec4{centre, radius}, glm::vec4{3.4e38f}}}};
		const bool inPlanes = !CullMeshlets(view, {glm::mat4{1.0f}, 1.0f, 1.0f, 0, 1}, one).empty();
		if (CastsInto(cascade, {glm::dvec3{centre}, double{radius}}))
		{
			REQUIRE(inPlanes);
			++kept;
		}
	}
	CHECK(kept > 100);
}


TEST_CASE("Meshlet culling: a slack keeps more when positive and fewer when negative")
{
	const Rock rock = LoadRock();
	CameraView camera;
	camera.verticalFov = 0.9f;
	camera.nearPlane = 0.1f;
	const GpuMeshletView view =
	    MakeMeshletView(ViewFrustum(camera, 16.0 / 9.0), MakeLodSelection(camera, 1080.0, 1.0));
	for (const double distance : {15.0, 90.0, 700.0})
	{
		CAPTURE(distance);
		const MeshletInstance instance =
		    Instance(rock, glm::translate(glm::dmat4{1.0}, {0.4 * distance, 0, -distance}));
		const auto exact = CullMeshlets(view, instance, rock.tables);
		const auto lenient = CullMeshlets(view, instance, rock.tables, 1.0e-3f);
		const auto strict = CullMeshlets(view, instance, rock.tables, -1.0e-3f);
		CHECK(std::ranges::includes(lenient, exact));
		CHECK(std::ranges::includes(exact, strict));
		CHECK_FALSE(exact.empty());
	}
}


TEST_CASE("Meshlet culling: the meshlet check finds a meshlet the GPU dropped or added past the slack")
{
	const Rock rock = LoadRock();
	CameraView camera;
	camera.verticalFov = 0.9f;
	camera.nearPlane = 0.1f;
	const GpuMeshletView view =
	    MakeMeshletView(ViewFrustum(camera, 16.0 / 9.0), MakeLodSelection(camera, 1080.0, 1.0));
	const MeshletInstance instance = Instance(rock, glm::translate(glm::dmat4{1.0}, {20.0, 0, -90.0}));
	const auto exact = CullMeshlets(view, instance, rock.tables);
	const auto lenient = CullMeshlets(view, instance, rock.tables, kMeshletCheckSlack);
	REQUIRE_FALSE(exact.empty());

	// The instance's bits after another's 7, as a frame's are laid out.
	constexpr std::uint64_t kFirstBit = 7;
	std::vector<std::uint32_t> kept((kFirstBit + rock.tables.meshlets.size() + 31) / 32, 0u);
	const auto set = [&](std::uint32_t meshlet, bool on)
	{
		const std::uint64_t bit = kFirstBit + meshlet;
		const std::uint32_t mask = 1u << (bit % 32);
		kept[bit / 32] = on ? kept[bit / 32] | mask : kept[bit / 32] & ~mask;
	};
	for (const std::uint32_t meshlet : exact)
		set(meshlet, true);
	CHECK(CheckKeptMeshlets(view, instance, rock.tables, kept, kFirstBit).empty());

	set(exact.front(), false);
	CHECK(
	    CheckKeptMeshlets(view, instance, rock.tables, kept, kFirstBit).find("left out") !=
	    std::string::npos);
	set(exact.front(), true);

	std::uint32_t outside = 0;
	while (std::ranges::binary_search(lenient, outside))
		++outside;
	REQUIRE(outside < rock.tables.meshlets.size());
	set(outside, true);
	CHECK(
	    CheckKeptMeshlets(view, instance, rock.tables, kept, kFirstBit).find("was kept") !=
	    std::string::npos);

	CHECK_THROWS(CheckKeptMeshlets(view, instance, rock.tables, kept, kFirstBit + 64));
}


TEST_CASE("Meshlet culling: a draw's dispatches stay within every device's task workgroup limits")
{
	const auto check = [](std::uint32_t meshlets, std::uint32_t instances)
	{
		CAPTURE(meshlets);
		CAPTURE(instances);
		const std::vector<MeshletDispatch> dispatches = MeshletDispatches(meshlets, instances, 32);
		std::uint64_t covered = 0;
		for (const MeshletDispatch &dispatch : dispatches)
		{
			CHECK(dispatch.groups <= kMinTaskWorkGroups);
			CHECK(dispatch.rows <= kMinTaskWorkGroups);
			CHECK(std::uint64_t{dispatch.groups} * dispatch.rows <= kMinTaskWorkGroupTotal);
			CHECK(std::uint64_t{dispatch.groups} * 32 >= dispatch.meshletCount);
			CHECK(dispatch.firstMeshlet + dispatch.meshletCount <= meshlets);
			CHECK(dispatch.firstInstance + dispatch.rows <= instances);
			covered += std::uint64_t{dispatch.meshletCount} * dispatch.rows;
		}

		// Each meshlet of each instance is in one dispatch: the runs tile both ranges.
		CHECK(covered == std::uint64_t{meshlets} * instances);
		return dispatches.size();
	};
	CHECK(check(100, 1) == 1);
	CHECK(check(kMinTaskWorkGroups * 32, 1) == 1);
	CHECK(check(kMinTaskWorkGroups * 32 + 1, 1) == 2);
	CHECK(check(kMinTaskWorkGroups * 32 + 1, 3) == 2);
	check(64, 200'000);
	check(kMinTaskWorkGroups * 64, 70);
}
