#include "vulkan/StillRenderer.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <format>
#include <iterator>
#include <limits>
#include <map>
#include <numbers>
#include <numeric>
#include <stdexcept>
#include <utility>

#include <jettison/math/Integer.h>
#include <jettison/math/Intersect.h>
#include <jettison/render/MeshletCull.h>
#include <jettison/render/RayTracing.h>
#include <jettison/render/Temporal.h>

#include <tracy/Tracy.hpp>

#include "vulkan/Model.h"
#include "vulkan/ModelCache.h"

namespace Jettison::Render
{
namespace
{
// still_things.comp's steps, flags and words.
enum class Step : std::uint32_t
{
	Mark,
	Sum,
	SumBlocks,
	SumTops,
	Write,
	Draws,
};
constexpr std::uint32_t kConesFlag = 1;
constexpr std::uint32_t kPicturesFlag = 2;
constexpr std::uint32_t kPartsFlag = 4;
constexpr VkDeviceSize kMarkBytes = StillRenderer::kGroupThings * sizeof(std::uint32_t);
constexpr VkDeviceSize kSumBytes = sizeof(glm::uvec4);

struct PushConstants
{
	VkDeviceAddress frame{0};
	Step which{Step::Mark};
	std::uint32_t unused{0};
};
static_assert(sizeof(PushConstants) == 16);

// The most groups a frame has, by the instances kept for what they may be drawn as, twice each: half of
// what one storage binding holds on every device, the rest the CPU's draws'. The sums go over them
// all, and one past the last.
constexpr std::uint32_t kMostGroups = std::min(
    static_cast<std::uint32_t>(
        kMinStorageBufferRange / sizeof(GpuInstance) / 2 / (2 * StillRenderer::kGroupThings)),
    (StillRenderer::kGroupThings * StillRenderer::kGroupThings) - 1);

// How much further than it is a group's reach is taken to be, in metres and as a share, so that no
// rounding has the CPU leave out what the device keeps.
constexpr double kReachSlack = 1.0e-3;
constexpr double kReachShare = 1.0e-4;

constexpr VkBufferUsageFlags kAddressed =
    VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT;

// The structs an address is taken to are aligned to 16.
constexpr VkDeviceSize kAlignment = 16;


glm::dmat4 PlaceOf(const Scene::StillPlace &place)
{
	return glm::dmat4{glm::transpose(glm::dmat3x4{place})};
}


// The places with those near one another together: parted at the middle one along the longest side of
// their box, and each part so again, down to groups.
void Gather(std::span<Scene::StillPlace> places)
{
	const auto groups = Math::DivideUp<std::size_t>(places.size(), StillRenderer::kGroupThings);
	if (groups < 2)
		return;
	glm::vec3 least{std::numeric_limits<float>::infinity()};
	glm::vec3 most = -least;
	for (const Scene::StillPlace &place : places)
	{
		const glm::vec3 at{place[0].w, place[1].w, place[2].w};
		least = glm::min(least, at);
		most = glm::max(most, at);
	}
	const glm::vec3 size = most - least;
	const glm::length_t axis = size.x >= size.y && size.x >= size.z ? 0 : size.y >= size.z ? 1 : 2;
	const std::size_t half = groups / 2 * StillRenderer::kGroupThings;
	std::ranges::nth_element(
	    places, places.begin() + static_cast<std::ptrdiff_t>(half), {},
	    [axis](const Scene::StillPlace &place) { return place[axis].w; });
	Gather(places.first(half));
	Gather(places.subspan(half));
}
} // namespace


StillRenderer::StillRenderer(
    std::shared_ptr<DeviceContext> pDeviceContext, PipelineCache &pipelines,
    std::uint32_t framesInFlight, const StillRenderer *pFirst)
    : m_pDeviceContext{std::move(pDeviceContext)}
{
	for (Laid &laid : m_plans)
		laid.slots.resize(framesInFlight);
	static_assert(sizeof(GpuRun) == 288);
	static_assert(offsetof(GpuRun, look) == 192);
	static_assert(offsetof(GpuRun, places) == 224);
	static_assert(sizeof(GpuGroup) == 16);
	static_assert(sizeof(GpuDraw) == 48);
	static_assert(sizeof(GpuFrame) == 496);
	static_assert(offsetof(GpuFrame, occluderCount) == 384);
	static_assert(offsetof(GpuFrame, runs) == 400);
	if (pFirst != nullptr)
	{
		m_layout = pFirst->m_layout;
		m_pipeline = pFirst->m_pipeline;
		return;
	}
	const VkPushConstantRange range{VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(PushConstants)};
	VkPipelineLayoutCreateInfo info{};
	info.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
	info.pushConstantRangeCount = 1;
	info.pPushConstantRanges = &range;
	VkPipelineLayout layout = VK_NULL_HANDLE;
	const VkDevice device = m_pDeviceContext->GetLogicalDevice();
	if (vkCreatePipelineLayout(device, &info, nullptr, &layout) != VK_SUCCESS)
		throw std::runtime_error("failed to create the still things' pipeline layout");
	m_pDeviceContext->SetDebugName(layout, "still-things-layout");
	m_ownLayout = Owned<VkPipelineLayout>{device, layout};
	m_layout = m_ownLayout;
	m_pipeline = pipelines.AskCompute("still_things", m_layout);
}


void StillRenderer::BeginFrame(std::uint64_t frame, std::uint32_t slot)
{
	m_frame = frame;
	m_slot = slot;
	m_taken = 0;
	for (Laid &laid : m_plans)
	{
		laid.leftOut = {};
		laid.drawn = std::exchange(laid.slots[slot].things, 0);
		if (laid.drawn == 0)
			continue;
		m_pDeviceContext->ReadBuffer(
		    laid.slots[slot].leftOut, laid.leftOut.data(), sizeof laid.leftOut);
		laid.drawn -= std::accumulate(laid.leftOut.begin(), laid.leftOut.end(), 0u);
	}

	// No frame in flight reads what none of them had.
	std::erase_if(
	    m_arrays,
	    [&](const auto &entry) { return entry.second.frame + m_plans.front().slots.size() < m_frame; });
}


void StillRenderer::Laid::Clear()
{
	runs.clear();
	groups.clear();
	draws.clear();
}


void StillRenderer::Clear()
{
	m_held.clear();
	m_lastHeld.clear();
	m_runs.clear();
	m_byModel.clear();
	m_stood.clear();
}


bool StillRenderer::Takes(const DrawCollection::Drawn &item)
{
	const std::shared_ptr<const std::vector<Scene::StillPlace>> &places = item.still.model->places;
	if (places->empty() || !(glm::determinant(glm::dmat3{*item.world}) > 0.0))
		return false;
	const auto groups = static_cast<std::uint32_t>(
	    Math::DivideUp<std::size_t>(places->size(), kGroupThings) * item.skeleton->meshes.size());
	if (groups > kMostGroups - m_taken)
		return false;

	const auto [found, added] = m_arrays.try_emplace(places.get());
	Array &array = found->second;
	array.frame = m_frame;
	m_arrived = m_arrived || added;
	if (added)
	{
		array.places = places;
		std::ranges::copy_if(
		    *places, std::back_inserter(array.gathered),
		    [](const Scene::StillPlace &place) { return place != Scene::kTakenOut; });
		const std::size_t things = array.gathered.size();
		Gather(array.gathered);
		for (std::size_t first = 0; first < things; first += kGroupThings)
		{
			const std::size_t end = std::min(first + kGroupThings, things);
			glm::dvec3 least{std::numeric_limits<double>::infinity()};
			glm::dvec3 most = -least;
			Group group;
			for (std::size_t thing = first; thing < end; ++thing)
			{
				const glm::dmat4 place = PlaceOf(array.gathered[thing]);
				least = glm::min(least, glm::dvec3{place[3]});
				most = glm::max(most, glm::dvec3{place[3]});
				group.scale = std::max(group.scale, MaxScale(place));
				array.mirrors = array.mirrors || glm::determinant(glm::dmat3{place}) < 0.0;
				array.even = array.even && MeshletCones(place) != 0.0f;
			}
			group.middle = (least + most) / 2.0;
			group.radius = glm::length(most - least) / 2.0;
			array.groups.push_back(group);
		}
		if (things != 0)
		{
			array.buffer = m_pDeviceContext->CreateBuffer(
			    things * sizeof(Scene::StillPlace), kAddressed, MemoryUse::Upload, "still-places",
			    kAlignment);
			m_pDeviceContext->WriteBuffer(
			    array.buffer, array.gathered.data(), things * sizeof(Scene::StillPlace));
			array.address = m_pDeviceContext->GetBufferAddress(array.buffer);
		}
	}
	if (array.mirrors || array.gathered.empty())
		return false;
	m_taken += groups;
	return true;
}


bool StillRenderer::Stays(std::span<const DrawCollection::Drawn> things) const
{
	if (m_arrived || things.size() != m_held.size())
		return false;
	std::size_t run = 0;
	for (std::size_t index = 0; index < things.size(); ++index)
	{
		const DrawCollection::Drawn &item = things[index];
		const Held &held = m_held[index];
		if (held.holder != item.entity || held.firstThing != item.still.firstThing ||
		    held.places != item.still.model->places || held.byGpu != item.byGpu ||
		    held.world != *item.world || held.dither != item.dither || held.shown != kShownWhole)
			return false;
		if (!held.byGpu)
			continue;
		for (const Animation::MeshPose &pose : item.skeleton->meshes)
		{
			if (run == m_runs.size() || m_runs[run].held != index ||
			    m_runs[run].serial != item.set->Mesh(pose.mesh)->m_serial ||
			    m_runs[run].node != pose.transform)
				return false;
			++run;
		}
	}
	return run == m_runs.size();
}


void StillRenderer::Collect(
    std::span<const DrawCollection::Drawn> things, const glm::dvec3 &camera, double now,
    double newlyShown, float fadeSeconds)
{
	ZoneScopedN("render.stills");
	m_lastCamera = std::exchange(m_camera, camera);
	m_ways.clear();
	for (Laid &laid : m_plans)
		laid.Clear();
	m_traced = false;
	// shortcut: one holder that moves or fades has the runs of all made again, as every frame did; kept
	// by holder once a scene has many at rest beside one that moves.
	m_stays = Stays(things);
	m_arrived = false;
	if (m_stays)
	{
		for (Held &held : m_held)
			held.last = held.world;
		for (Run &run : m_runs)
			run.fade = 1.0f;
		for (Reach &reach : m_reaches)
			reach.sphere.centre = reach.middle - m_camera;
		return;
	}
	m_lastHeld.swap(m_held);
	m_held.clear();
	m_runs.clear();
	m_reaches.clear();
	m_things = 0;
	std::map<std::pair<entt::entity, std::size_t>, std::size_t> lastBy;
	const auto lastOf = [&](const Held &held) -> const Held *
	{
		const auto same = [&](const Held &last)
		{
			return last.holder == held.holder && last.firstThing == held.firstThing &&
			       last.places->size() == held.places->size();
		};
		if (m_held.size() < m_lastHeld.size() && same(m_lastHeld[m_held.size()]))
			return &m_lastHeld[m_held.size()];
		if (lastBy.empty())
			for (std::size_t index = 0; index < m_lastHeld.size(); ++index)
				lastBy.try_emplace({m_lastHeld[index].holder, m_lastHeld[index].firstThing}, index);
		const auto found = lastBy.find({held.holder, held.firstThing});
		return found != lastBy.end() && same(m_lastHeld[found->second]) ? &m_lastHeld[found->second]
		                                                                : nullptr;
	};
	for (const DrawCollection::Drawn &item : things)
	{
		Held held;
		held.holder = item.entity;
		held.firstThing = item.still.firstThing;
		held.places = item.still.model->places;
		held.things = held.places->size();
		held.byGpu = item.byGpu;
		held.world = *item.world;
		held.dither = item.dither;
		held.shown = newlyShown;
		if (const Held *pLast = lastOf(held))
		{
			held.last = pLast->world;

			// Another array is of new things, which come in as such.
			if (pLast->places == held.places)
				held.shown = pLast->shown;
		}

		// Whole for good once it is, and at once where a stand-in's dither has it come in.
		if (item.changesPlaces || FadeIn(held.shown, now, fadeSeconds) >= 1.0f)
			held.shown = kShownWhole;
		if (held.byGpu)
		{
			held.pArray = &m_arrays.at(held.places.get());
			for (const Animation::MeshPose &pose : item.skeleton->meshes)
			{
				const Model *pModel = item.set->Mesh(pose.mesh);
				held.bounds.push_back(TransformBounds(pModel->m_bounds, glm::dmat4{pose.transform}));
				m_runs.push_back(
				    {.model = pModel,
				     .node = pose.transform,
				     .held = m_held.size(),
				     .look = {},
				     .fade = FadeIn(held.shown, now, fadeSeconds),
				     .serial = pModel->m_serial});
				AddReaches(m_runs.back(), held);
				m_things += Standing(held);
			}
		}
		m_held.push_back(std::move(held));
	}

	// A batch is of a model, whichever holders its things are of.
	std::unordered_map<const Model *, std::size_t> met;
	m_byModel.clear();
	for (const Run &run : m_runs)
	{
		met.try_emplace(run.model, met.size());
		m_byModel.push_back(&run);
	}
	std::ranges::stable_sort(m_byModel, {}, [&](const Run *pRun) { return met.at(pRun->model); });
}


std::optional<double> StillRenderer::Shown(entt::entity holder, std::uint32_t part) const
{
	if ((part & kStillThingPart) == 0)
		return std::nullopt;
	const std::size_t thing = ThingOf(part) % kStillThingPart / Scene::kMostStillNodes;
	const auto found = std::ranges::find_if(
	    m_held,
	    [&](const Held &held)
	    {
		    return held.holder == holder && thing >= held.firstThing &&
		           thing < held.firstThing + held.things;
	    });
	return found != m_held.end() ? std::optional{found->shown} : std::nullopt;
}


void StillRenderer::RetimeFades(double now, float from, float to)
{
	for (Held &held : m_held)
		held.shown = RetimeFade(held.shown, now, from, to);
}


bool StillRenderer::Holds(entt::entity holder) const
{
	return std::ranges::any_of(
	    m_held, [&](const Held &held) { return held.byGpu && held.holder == holder; });
}


glm::dmat4 StillRenderer::Relative(const Run &run, const Scene::StillPlace &place) const
{
	glm::dmat4 relative = m_held[run.held].world * PlaceOf(place) * glm::dmat4{run.node};
	relative[3] = glm::dvec4{glm::dvec3{relative[3]} - m_camera, 1.0};
	return relative;
}


std::uint32_t StillRenderer::Standing(const Held &held)
{
	return static_cast<std::uint32_t>(held.pArray->gathered.size());
}


void StillRenderer::AddReaches(Run &run, const Held &held)
{
	const Array &array = *held.pArray;
	const glm::dmat4 node{run.node};
	const double holderScale = MaxScale(held.world);
	const bool even = array.even && MeshletCones(held.world) != 0.0f && MeshletCones(node) != 0.0f;

	// What is sheared is taken to be scaled by the root of its entries' squares (MaxScale), up to the
	// root of three of what its parts' scales make.
	const double loosened = holderScale * MaxScale(node) * (even ? 1.0 : std::numbers::sqrt3);
	const double fromThing =
	    glm::length(glm::dvec3{node * glm::dvec4{glm::dvec3{run.model->m_bounds.center}, 1.0}});
	run.firstReach = m_reaches.size();
	run.reaches = array.groups.size();
	for (const Group &group : array.groups)
	{
		const double scale = group.scale * loosened * (1.0 + kReachShare);
		const double thing =
		    (((holderScale * group.scale * fromThing) + (double{run.model->m_bounds.radius} * scale)) *
		     (1.0 + kReachShare)) +
		    kReachSlack;
		const glm::dvec3 middle{held.world * glm::dvec4{group.middle, 1.0}};
		m_reaches.push_back(
		    {{middle - m_camera, (holderScale * group.radius * (1.0 + kReachShare)) + thing},
		     middle,
		     scale,
		     thing});
	}
}


std::vector<StillInstances> StillRenderer::Traced() const
{
	ZoneScopedN("render.stills");
	std::vector<StillInstances> traced;
	traced.reserve(m_runs.size());
	for (const Run &run : m_runs)
	{
		const Held &held = m_held[run.held];
		double nearest = std::numeric_limits<double>::infinity();
		for (const Reach &reach : Reaches(run))
			nearest = std::min(nearest, glm::length(reach.sphere.centre) - reach.sphere.radius);
		traced.push_back(
		    {run.model, held.dither.x > 0.0f ? 0 : Standing(held), std::max(nearest, 0.0)});
	}
	return traced;
}


double StillRenderer::LargestScale(const Run &run) const
{
	double most = 0.0;
	for (const Reach &reach : Reaches(run))
		most = std::max(most, reach.scale);
	return most;
}


void StillRenderer::Trace(std::span<const PlacedInstances> placed)
{
	m_traced = false;
	if (placed.empty())
		return;
	for (GpuRun &gpu : m_plans.front().runs)
	{
		const PlacedInstances &like = placed[gpu.run];
		if (like.count == 0)
			continue;
		m_traced = true;
		static_assert(
		    sizeof(VkAccelerationStructureInstanceKHR) ==
		    sizeof(VkTransformMatrixKHR) + sizeof(gpu.traced));
		std::memcpy(
		    &gpu.traced,
		    reinterpret_cast<const std::byte *>(&like.written) + sizeof(VkTransformMatrixKHR),
		    sizeof(gpu.traced));
		gpu.tracedAt = like.first;
	}
}


double StillRenderer::TexelPixels(const Run &run, const TexelView &view, double atLeast) const
{
	// The things of the group that may cover the most first, and of the next, until none may cover
	// more.
	const std::span<const Reach> reaches = Reaches(run);
	const auto mostOf = [&](double ahead, double radius, double scale)
	{ return view.pixelsAtMetre * scale / std::max(ahead - radius, view.nearPlane); };
	const auto aheadOf = [&](const glm::dvec3 &at) { return -(view.rotation * at).z; };
	std::vector<std::pair<double, std::size_t>> most;
	for (std::size_t group = 0; group < reaches.size(); ++group)
	{
		const Reach &reach = reaches[group];
		if (Math::Intersects(view.frustum, reach.sphere))
			most.emplace_back(
			    mostOf(aheadOf(reach.sphere.centre), reach.sphere.radius, reach.scale), group);
	}
	std::ranges::sort(most, std::greater{});
	double pixels = atLeast;
	const Held &held = m_held[run.held];
	const std::span<const Scene::StillPlace> places = held.pArray->gathered;
	const glm::dvec4 ahead{
	    aheadOf(glm::dvec3{held.world[0]}), aheadOf(glm::dvec3{held.world[1]}),
	    aheadOf(glm::dvec3{held.world[2]}), aheadOf(glm::dvec3{held.world[3]} - m_camera)};
	for (const auto &[bound, group] : most)
	{
		if (bound <= pixels)
			break;
		const std::size_t first = group * kGroupThings;
		for (const Scene::StillPlace &place :
		     places.subspan(first, std::min<std::size_t>(kGroupThings, places.size() - first)))
		{
			// Where it stands is cheap, and its transform is not.
			const Reach &reach = reaches[group];
			const glm::dvec4 stands{place[0].w, place[1].w, place[2].w, 1.0};
			if (mostOf(glm::dot(ahead, stands), reach.thing, reach.scale) <= pixels ||
			    !Math::Intersects(
			        view.frustum,
			        Math::DSphere{glm::dvec3{held.world * stands} - m_camera, reach.thing}))
				continue;
			const glm::dmat4 relative = Relative(run, place);
			pixels = TexelPixelsOf(
			    view, TransformBounds(run.model->m_bounds, relative),
			    MaxScale(glm::dmat4{glm::mat4{relative}}), pixels);
		}
	}
	return pixels;
}


void StillRenderer::Dress(const std::function<Look(const Model &)> &look)
{
	ZoneScopedN("render.stills");
	const Run *pLast = nullptr;
	for (const Run *pRun : m_byModel)
	{
		Run &run = m_runs[static_cast<std::size_t>(pRun - m_runs.data())];
		run.look = pLast != nullptr && pLast->model == run.model ? pLast->look : look(*run.model);
		if (!run.look.fades)
			run.fade = 1.0f;
		pLast = pRun;
	}
}


std::optional<std::span<const CanopyTree>> StillRenderer::Trees(bool all)
{
	ZoneScopedN("render.stills");
	std::vector<Stood> stood;
	for (const Run &run : m_runs)
		if (run.model->m_canopy.area > 0.0f)
			stood.push_back(
			    {m_held[run.held].places.get(), run.model->m_serial, m_held[run.held].world, run.fade});
	if (!all && stood == m_stood)
		return std::nullopt;
	m_stood = std::move(stood);

	// As CollectDraws has draws: a holder's things one after another, and each one's nodes.
	m_trees.clear();
	for (std::size_t first = 0; first < m_runs.size();)
	{
		std::size_t end = first + 1;
		while (end < m_runs.size() && m_runs[end].held == m_runs[first].held)
			++end;
		for (std::size_t thing = 0; thing < m_held[m_runs[first].held].things; ++thing)
			for (std::size_t index = first; index < end; ++index)
			{
				const Run &run = m_runs[index];
				if (run.model->m_canopy.area <= 0.0f)
					continue;
				const Scene::StillPlace &place = (*m_held[run.held].places)[thing];
				if (place == Scene::kTakenOut)
					continue;
				const glm::dmat4 relative = Relative(run, place);
				CanopyTree tree = Placed(
				    run.model->m_canopy, glm::mat4{relative}, static_cast<float>(MaxScale(relative)));
				tree.area *= run.fade;
				m_trees.push_back(tree);
			}
		first = end;
	}
	return m_trees;
}


std::vector<Math::DSphere> StillRenderer::Gone() const
{
	ZoneScopedN("render.stills");
	std::vector<Math::DSphere> gone;
	if (m_stays)
		return gone;
	for (std::size_t index = 0; index < m_lastHeld.size(); ++index)
	{
		const Held &last = m_lastHeld[index];

		// Against the holder's array now, one that stands where it did is not gone, as when another was
		// taken out.
		const auto same = [&](const Held &held)
		{
			return held.holder == last.holder && held.firstThing == last.firstThing &&
			       held.places->size() == last.places->size();
		};
		const auto now = index < m_held.size() && same(m_held[index])
		                     ? m_held.begin() + static_cast<std::ptrdiff_t>(index)
		                     : std::ranges::find_if(m_held, same);
		const bool kept = now != m_held.end();
		if (!last.byGpu || (kept && now->places == last.places))
			continue;
		for (std::size_t thing = 0; thing < last.places->size(); ++thing)
		{
			const Scene::StillPlace &place = (*last.places)[thing];
			if (place == Scene::kTakenOut || (kept && (*now->places)[thing] == place))
				continue;
			const glm::dmat4 world = last.world * PlaceOf(place);
			const double scale = MaxScale(world);
			for (const Math::DSphere &bounds : last.bounds)
				gone.push_back(
				    {glm::dvec3{world * glm::dvec4{bounds.centre, 1.0}} - m_lastCamera,
				     bounds.radius * scale});
		}
	}
	return gone;
}


std::uint32_t StillRenderer::Plan(
    const View &view, std::uint32_t firstInstance, std::vector<DrawBatch> &batches, std::uint32_t most)
{
	ZoneScopedN("render.stills");
	Laid &laid = m_plans.at(view.which);
	laid.Clear();
	const std::size_t firstBatch = batches.size();
	const bool casts = view.which != 0;

	const std::span<const Run *const> runs{m_byModel};
	std::uint32_t next = firstInstance;
	for (std::size_t begin = 0; begin < runs.size();)
	{
		std::size_t end = begin;
		std::uint32_t things = 0;
		for (; end < runs.size() && runs[end]->model == runs[begin]->model; ++end)
			things += Standing(m_held[runs[end]->held]);
		const Model &model = *runs[begin]->model;
		Look look = runs[begin]->look;
		if (casts)
		{
			look.parts = false;
			look.pPictures = nullptr;
		}
		const float stray = view.strayOf ? view.strayOf(model) : 0.0f;
		const auto firstGroup = static_cast<std::uint32_t>(laid.groups.size());
		const std::size_t firstRun = laid.runs.size();

		const std::uint32_t firstParts = next;
		next += look.parts ? things : 0;
		const std::uint32_t firstWhole = next;

		// The most of either way there may be in the view, and how near.
		struct Most
		{
			std::uint32_t things{0};
			double nearest{std::numeric_limits<double>::infinity()};
			void Add(std::uint32_t count, double away)
			{
				things += count;
				nearest = std::min(nearest, away);
			}
		};
		Most parts;
		Most whole;
		for (std::size_t index = begin; index < end; ++index)
		{
			const Run &run = *runs[index];
			const Held &held = m_held[run.held];

			// A stand-in that gives way casts nothing: what it stands for does.
			const auto reaches = [&](const Reach &reach)
			{ return !casts || Math::Intersects(view.frustum, reach.sphere); };
			if (casts &&
			    (!look.drawable || held.dither.x > 0.0f || std::ranges::none_of(Reaches(run), reaches)))
				continue;
			const auto runIndex = static_cast<std::uint32_t>(laid.runs.size());
			GpuRun &gpu = laid.runs.emplace_back();
			gpu.node = RowsOf(glm::dmat4{run.node});
			const HolderRows holder = RowsFrom(m_camera, held.world);
			gpu.holder = holder.rows;
			gpu.low = holder.low;
			if (held.last)
			{
				const HolderRows last = RowsFrom(m_lastCamera, *held.last);
				gpu.last = last.rows;
				gpu.lastLow = last.low;
			}
			gpu.bounds = glm::vec4{model.m_bounds.center, model.m_bounds.radius};
			gpu.look = {
			    model.m_grain, stray, look.fades ? model.m_meshletFade : 1.0f,
			    look.fades ? 1.0f : 0.0f};
			gpu.fade = {held.dither, run.fade, held.last ? kWholeHistory : 0.0f};
			gpu.places = held.pArray->address;
			gpu.firstParts = firstParts;
			gpu.firstWhole = firstWhole;
			gpu.firstGroup = firstGroup;
			gpu.run = static_cast<std::uint32_t>(&run - m_runs.data());
			gpu.flags = (look.bothFaces ? 0 : kConesFlag) |
			            (look.pPictures != nullptr ? kPicturesFlag : 0) | (look.parts ? kPartsFlag : 0);
			const std::uint32_t count = Standing(held);
			std::uint32_t first = 0;
			for (const Reach &reach : Reaches(run))
			{
				const std::uint32_t here = std::min(kGroupThings, count - first);
				const std::uint32_t firstHere = std::exchange(first, first + here);
				if (!reaches(reach))
					continue;
				laid.groups.push_back({runIndex, firstHere, here});
				const double far = glm::length(reach.sphere.centre);

				// No thing of it is further off than its far side.
				const Math::DSphere kept{
				    reach.sphere.centre,
				    reach.sphere.radius + (double{view.ahead} * (far + reach.sphere.radius))};
				if (!look.drawable || !Math::Intersects(view.frustum, kept))
					continue;
				const double away = std::max(far - reach.sphere.radius, 0.0);

				// Its pictures begin where the last tree is not whole its parts, and so are drawn after
				// those.
				const double leaves = double{model.m_grain} * reach.scale;
				whole.Add(
				    here, look.parts
				              ? std::max(away, leaves * view.lods.pixelsPerRadian / kTreePartsWhole)
				              : away);
				if (look.parts && ProjectedError(leaves, reach.sphere, view.lods) >
				                      kTreePartsFrom * (1.0 - kReachShare))
					parts.Add(here, away);
			}
		}
		const auto endGroup = static_cast<std::uint32_t>(laid.groups.size());
		for (GpuRun &run : std::span{laid.runs}.subspan(firstRun))
			run.groups = endGroup - firstGroup;
		next += casts ? whole.things : things;

		const auto addMeshlets = [&](const Model &drawn, const Most &most, std::uint32_t way)
		{
			if (most.things == 0)
				return;
			const auto places =
			    std::max(static_cast<std::uint32_t>(drawn.m_places.size()), std::uint32_t{1});
			Way &added =
			    m_ways.emplace_back(Way{.plan = view.which, .most = most.things, .firstDraws = {}});
			const ModelLod &finest = drawn.m_lods.front();
			for (std::uint32_t index = 0; index < finest.primitiveCount; ++index)
			{
				added.firstDraws.push_back(static_cast<std::uint32_t>(laid.draws.size()));
				for (const MeshletDispatch &dispatch : MeshletDispatches(
				         drawn.m_meshletRanges.at(finest.firstPrimitive + index).meshletCount,
				         most.things * places, kMeshletTaskGroup))
					laid.draws.push_back(
					    {.firstGroup = firstGroup,
					     .endGroup = endGroup,
					     .way = way,
					     .places = places,
					     .firstRow = dispatch.firstInstance,
					     .rows = dispatch.rows,
					     .taskGroups = dispatch.groups});
			}
			batches.push_back(
			    {.key = {.model = &drawn, .meshlets = true},
			     .firstInstance = way == 0 ? firstParts : firstWhole,
			     .instanceCount = 0,
			     .distance = most.nearest,
			     .indirect = static_cast<std::uint32_t>(m_ways.size())});
		};
		if (look.parts)
			for (const Model *pPart : model.m_parts)
				addMeshlets(*pPart, parts, 0);
		if (look.pPictures == nullptr)
			addMeshlets(model, whole, 1);
		else if (whole.things != 0)
		{
			m_ways.push_back(
			    {.plan = view.which,
			     .most = whole.things,
			     .firstDraws = {static_cast<std::uint32_t>(laid.draws.size())}});
			const ModelPrimitive &square = look.pPictureSquare->m_primitives.front();
			laid.draws.push_back(
			    {.firstGroup = firstGroup,
			     .endGroup = endGroup,
			     .way = 1,
			     .indices = square.indexCount,
			     .firstIndex = square.firstIndex,
			     .firstInstance = firstWhole});
			batches.push_back(
			    {.key = {.model = look.pPictureSquare, .material = look.pPictures},
			     .firstInstance = firstWhole,
			     .instanceCount = 0,
			     .distance = whole.nearest,
			     .indirect = static_cast<std::uint32_t>(m_ways.size())});
		}
		begin = end;
	}
	if (next - firstInstance > most)
	{
		laid.Clear();
		batches.resize(firstBatch);
	}
	return next - firstInstance;
}


void StillRenderer::Fit(
    Buffer &buffer, VkDeviceSize bytes, VkBufferUsageFlags usage, MemoryUse use, const char *name)
{
	if (buffer.size >= bytes)
		return;

	// The slot's fence has been waited on, so no frame reads the one it had.
	buffer = {};
	buffer = m_pDeviceContext->CreateBuffer(
	    std::bit_ceil(bytes), usage, use, std::format("{}-{}", name, m_slot), kAlignment);
}


void StillRenderer::Write(const View &view, const Target &target)
{
	ZoneScopedN("render.stills");
	Laid &laid = m_plans.at(view.which);
	if (laid.groups.empty())
		return;
	Slot &slot = laid.slots[m_slot];
	const VkDeviceSize groups = laid.groups.size();

	// A sum for each of as many shells as a group has things, with one past the last, and one for each
	// kGroupThings of those and again of these.
	const VkDeviceSize tops = kGroupThings * kSumBytes;
	const VkDeviceSize blocks = ((groups / kGroupThings) + 1) * tops;
	const VkDeviceSize sums = (groups + 1) * tops;
	const VkDeviceSize runBytes = laid.runs.size() * sizeof(GpuRun);
	const VkDeviceSize groupBytes = groups * sizeof(GpuGroup);
	const VkDeviceSize drawBytes = laid.draws.size() * sizeof(GpuDraw);
	Fit(slot.frame, sizeof(GpuFrame) + runBytes + groupBytes + drawBytes, kAddressed, MemoryUse::Upload,
	    "still-things");
	Fit(slot.work, sums + blocks + tops + (groups * kMarkBytes), kAddressed, MemoryUse::Device,
	    "still-work");
	Fit(slot.draws, std::max<VkDeviceSize>(laid.draws.size(), 1) * kDrawBytes,
	    kAddressed | VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
	    MemoryUse::Device, "still-draws");
	Fit(slot.leftOut, sizeof laid.leftOut, kAddressed, MemoryUse::Readback, "still-left-out");

	GpuFrame frame;
	for (std::size_t plane = 0; plane < frame.planes.size(); ++plane)
		frame.planes.at(plane) = PlaneAbout(view.frustum.planes.at(plane), view.lods.from);

	// shortcut: the first eight bodies hide things, and past them things are drawn that are behind one;
	// a list as long as the scene's once one has more in view.
	for (const HorizonOccluder &body : view.occluders)
	{
		const glm::dvec3 centre = body.sphere.centre - view.lods.from;
		const double away = glm::length(centre);
		const double radius = body.sphere.radius;
		if (frame.occluderCount == kMostOccluders || away <= radius || radius <= 0.0)
			continue;
		const double sine = radius / away;
		const double horizon = ((away * away) - (radius * radius)) / away;
		const std::size_t at = std::size_t{2} * frame.occluderCount++;
		frame.occluders.at(at) = glm::vec4{glm::vec3{centre / away}, horizon};
		frame.occluders.at(at + 1) = {
		    static_cast<float>(sine), static_cast<float>(std::sqrt(1.0 - (sine * sine))), 0.0f, 0.0f};
	}
	frame.view = {
	    static_cast<float>(view.lods.pixelsPerRadian), static_cast<float>(view.lods.nearPlane),
	    view.detailPixels, static_cast<float>(kRayTracingRange)};
	frame.margin = {view.ahead, glm::vec3{view.lods.from}};
	frame.trees = {
	    static_cast<float>(kTreePartsFrom), static_cast<float>(kTreePartsWhole), view.standInStray,
	    view.strays ? 1.0f : 0.0f};
	frame.groupCount = static_cast<std::uint32_t>(groups);
	frame.drawCount = static_cast<std::uint32_t>(laid.draws.size());
	frame.firstObject = target.firstObject;
	frame.runs = m_pDeviceContext->GetBufferAddress(slot.frame) + sizeof(GpuFrame);
	frame.groups = frame.runs + runBytes;
	frame.draws = frame.groups + groupBytes;
	frame.sums = m_pDeviceContext->GetBufferAddress(slot.work);
	frame.blocks = frame.sums + sums;
	frame.tops = frame.blocks + blocks;
	frame.marks = frame.tops + tops;
	frame.commands = m_pDeviceContext->GetBufferAddress(slot.draws);
	frame.instances = target.instances;
	frame.motions = target.motions;
	frame.lifts = target.lifts;
	frame.leftOut = m_pDeviceContext->GetBufferAddress(slot.leftOut);
	if (!target.history)
		for (GpuRun &run : laid.runs)
			run.fade.w = 0.0f;
	m_pDeviceContext->WriteBuffer(slot.frame, &frame, sizeof frame);
	m_pDeviceContext->WriteBuffer(slot.frame, laid.runs.data(), runBytes, sizeof frame);
	m_pDeviceContext->WriteBuffer(slot.frame, laid.groups.data(), groupBytes, sizeof frame + runBytes);
	if (!laid.draws.empty())
		m_pDeviceContext->WriteBuffer(
		    slot.frame, laid.draws.data(), drawBytes, sizeof frame + runBytes + groupBytes);
	constexpr std::array<std::uint32_t, 3> kNone{};
	m_pDeviceContext->WriteBuffer(slot.leftOut, kNone.data(), sizeof kNone);
	slot.things = 0;
	for (const GpuGroup &group : laid.groups)
		slot.things += group.count;
}


void StillRenderer::Record(VkCommandBuffer commandBuffer) const
{
	if (std::ranges::all_of(m_plans, [](const Laid &laid) { return laid.groups.empty(); }))
		return;
	vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_COMPUTE, m_pipeline);
	VkMemoryBarrier2 written{};
	written.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2;
	written.srcStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
	written.srcAccessMask = VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT;
	written.dstStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
	written.dstAccessMask = VK_ACCESS_2_SHADER_STORAGE_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT;
	VkDependencyInfo dependency{};
	dependency.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
	dependency.memoryBarrierCount = 1;
	dependency.pMemoryBarriers = &written;

	// Every view's at once, so that the views share the barriers.
	const auto step = [&](Step which, const auto &workgroups)
	{
		for (const Laid &laid : m_plans)
		{
			if (laid.groups.empty())
				continue;
			const PushConstants push{
			    m_pDeviceContext->GetBufferAddress(laid.slots[m_slot].frame), which};
			vkCmdPushConstants(
			    commandBuffer, m_layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof push, &push);
			vkCmdDispatch(commandBuffer, workgroups(laid), 1, 1);
		}
		if (which != Step::Write)
			vkCmdPipelineBarrier2(commandBuffer, &dependency);
	};
	const auto groups = [](const Laid &laid) { return static_cast<std::uint32_t>(laid.groups.size()); };
	step(Step::Mark, groups);
	step(Step::Sum, [&](const Laid &laid) { return groups(laid) + 1; });
	step(Step::SumBlocks, [&](const Laid &laid) { return (groups(laid) / kGroupThings) + 1; });
	step(Step::SumTops, [](const Laid &) { return 1u; });
	written.dstAccessMask |= VK_ACCESS_2_INDIRECT_COMMAND_READ_BIT | VK_ACCESS_2_HOST_READ_BIT;
	written.dstStageMask |= VK_PIPELINE_STAGE_2_DRAW_INDIRECT_BIT |
	                        VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT |
	                        VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_2_HOST_BIT;
	if (m_pDeviceContext->Paths().meshlets.enabled)
		written.dstStageMask |=
		    VK_PIPELINE_STAGE_2_TASK_SHADER_BIT_EXT | VK_PIPELINE_STAGE_2_MESH_SHADER_BIT_EXT;
	if (m_traced)
	{
		written.dstStageMask |= VK_PIPELINE_STAGE_2_ACCELERATION_STRUCTURE_BUILD_BIT_KHR;
		written.dstAccessMask |= VK_ACCESS_2_SHADER_READ_BIT;
	}
	step(Step::Write, groups);
	step(
	    Step::Draws, [](const Laid &laid)
	    { return Math::DivideUp(static_cast<std::uint32_t>(laid.draws.size()), kGroupThings); });
}


void StillRenderer::DrawIndirect(
    VkCommandBuffer commandBuffer, const DrawBatch &batch, std::uint32_t primitive,
    std::uint32_t dispatch) const
{
	const Way &way = m_ways.at(batch.indirect - 1);
	const VkDeviceSize offset = (way.firstDraws.at(primitive) + dispatch) * kDrawBytes;
	const VkBuffer draws = m_plans.at(way.plan).slots[m_slot].draws.handle;
	if (batch.key.meshlets)
		m_pDeviceContext->DrawMeshTasksIndirect(commandBuffer, draws, offset);
	else
		vkCmdDrawIndexedIndirect(commandBuffer, draws, offset, 1, 0);
}
} // namespace Jettison::Render
