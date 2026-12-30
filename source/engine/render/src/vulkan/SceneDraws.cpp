#include "vulkan/SceneDraws.h"

#include <glm/gtc/type_ptr.hpp>

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <iterator>
#include <limits>
#include <optional>
#include <span>
#include <tuple>
#include <utility>

#include <jettison/core/Assert.h>
#include <jettison/core/Sorted.h>
#include <jettison/geometry/GltfFile.h>
#include <jettison/math/Integer.h>
#include <jettison/render/Camera.h>
#include <jettison/render/MeshletCull.h>
#include <jettison/render/PostProcess.h>
#include <jettison/scene/Components.h>

#include "vulkan/Model.h"
#include "vulkan/ModelCache.h"

namespace Jettison::Render
{
// The deform pass's workgroup as deform.comp declares it.
namespace Glsl
{
using namespace glm;
#include "deform.glsl"
#define precise
#include "still_place.glsl"
#undef precise
} // namespace Glsl

static_assert(Glsl::kDeformGroupSize == kDeformGroupSize);

namespace
{
// The palette floats a weighed shape takes: its target, as bits, and its weight.
constexpr std::size_t kWeighedShapeFloats = 2;


// The shapes a pose weighs: those of a weight not 0.
std::uint32_t WeighedShapes(std::span<const float> weights)
{
	return static_cast<std::uint32_t>(
	    std::ranges::count_if(weights, [](float weight) { return weight != 0.0f; }));
}


// The palette matrices a draw's weighed shapes take, eight to each.
std::size_t WeightMatrices(std::uint32_t weighed)
{
	return Math::DivideUp<std::size_t>(
	    std::size_t{weighed} * kWeighedShapeFloats, kWeightsPerPaletteMatrix);
}


template <typename Component> using StorageOf = entt::registry::storage_for_type<Component>;


// An entity's component from its storage, or null: a pass over the draws finds the storage once
// rather than through the registry a draw at a time, and a const registry has none for a type
// nothing has.
template <typename Storage>
const typename Storage::value_type *Find(const Storage *pStorage, entt::entity entity)
{
	return pStorage != nullptr && pStorage->contains(entity) ? &pStorage->get(entity) : nullptr;
}


// The nearest of an entity and its ancestors to have a component, and the component, or null.
template <typename Storage>
std::pair<entt::entity, const typename Storage::value_type *> Nearest(
    const entt::registry &registry, const Storage *pComponents,
    const StorageOf<Scene::ParentComponent> *pParents, entt::entity entity)
{
	// A parent chain is a few links; the bound only stops a cycle a broken file could make.
	for (int depth = 0; depth < 64 && registry.valid(entity); ++depth)
	{
		if (const auto *component = Find(pComponents, entity))
			return {entity, component};
		const auto *parent = Find(pParents, entity);
		if (parent == nullptr)
			break;
		entity = parent->entity;
	}
	return {entt::null, nullptr};
}


// Whether two draws are of one entity, and of one of its still things where they are of any.
bool OfOne(const SceneDrawCommand &left, const SceneDrawCommand &right)
{
	return left.entity == right.entity && ThingOf(left.part) == ThingOf(right.part);
}


// Which of the frame's meshes are stand-ins or under one, into the collection.
void FindStandIns(
    const entt::registry &registry, std::span<const entt::entity> entities, DrawCollection &collection)
{
	const auto *pStandIns = registry.storage<Scene::StandInComponent>();
	collection.standInOf.assign(entities.size(), entt::null);
	collection.stoodInFor.assign(entities.size(), 0);
	if (pStandIns == nullptr || pStandIns->empty())
	{
		collection.standIns.clear();
		return;
	}
	std::erase_if(
	    collection.standIns, [&](const auto &entry) { return !pStandIns->contains(entry.first); });
	for (auto &[entity, standIn] : collection.standIns)
		standIn = {standIn.given};
	const auto *pParents = registry.storage<Scene::ParentComponent>();
	for (std::size_t index = 0; index < entities.size(); ++index)
	{
		const entt::entity standIn = Nearest(registry, pStandIns, pParents, entities[index]).first;
		collection.standInOf[index] = standIn;
		collection.stoodInFor[index] = standIn != entt::null && standIn != entities[index] ? 1 : 0;
	}
}


// One mesh node's draw, or a shape's, placed at world: none for a mesh scaled to nothing. It only
// reads the registry, so meshes' draws are made on several threads at once.
std::optional<SceneDrawCommand> MakeDraw(
    const entt::registry &registry, const DrawCollection::Drawn &item, std::uint32_t part,
    const Model &model, const Animation::MeshPose *pose, const glm::dmat4 &world,
    const glm::dvec3 &camera, const glm::vec4 &glow)
{
	using Scene::Shape;
	const Scene::MeshComponent &mesh = *item.mesh;

	// The bounds come from the double-precision matrix, made camera-relative before anything is
	// rounded: a planet's centre ten thousand kilometres off keeps its metres.
	glm::dmat4 relative = world;
	relative[3] = glm::dvec4{glm::dvec3{world[3]} - camera, 1.0};

	// A mesh scaled to nothing, a rig's part put away (a berth's stowed clamps), is neither drawn
	// nor casts a shadow, which no culling by size would keep it from.
	const double scale = MaxScale(relative);
	if (!(scale > 0.0))
		return std::nullopt;

	// A morphed draw's vertices leave its model's bounds by as much as its weights take them, and cloth
	// by as far as it may hang from its skin.
	const bool morphed =
	    pose != nullptr && pose->weights.size() == model.m_targetCount &&
	    std::ranges::any_of(pose->weights, [](float weight) { return weight != 0.0f; });
	const double radius =
	    (morphed ? double{MorphedRadius(model, pose->weights)} : double{model.m_bounds.radius}) +
	    double{model.m_clothReach};

	// The draw's own transform is ToRenderSpace's, which the large-world test measures.
	SceneDrawCommand draw{
	    &model,
	    item.entity,
	    part,
	    ToRenderSpace(world, camera),
	    pose,
	    mesh.material.empty() ? nullptr : &mesh.material,
	    // TransformBounds', with the scale already found.
	    {glm::dvec3{relative * glm::dvec4{glm::dvec3{model.m_bounds.center}, 1.0}}, radius * scale},
	    scale,
	    radius * MiddleScale(relative),
	    0.0};
	draw.morphed = morphed;
	draw.mirrored = glm::determinant(glm::dmat3{relative}) < 0.0;
	const bool round = mesh.shape == Shape::Sphere || mesh.shape == Shape::IcoSphere ||
	                   mesh.shape == Shape::CubeSphere;
	if (round && registry.all_of<Scene::BodyComponent>(item.entity))
	{
		draw.occluderRadius = MinScale(relative);
		draw.atmosphere = registry.try_get<Scene::AtmosphereComponent>(item.entity);
		draw.rings = registry.try_get<Scene::RingsComponent>(item.entity);
		draw.spinAxis = glm::vec3{glm::normalize(glm::dvec3{world[1]})};
		draw.color = mesh.color;
	}
	draw.emissiveScale = mesh.emissiveScale * glow;
	draw.screens = item.screens;
	draw.outline = item.outline;
	draw.outlineOwner = item.outlineOwner;
	draw.stencil = item.stencil;
	draw.changesPlaces = item.changesPlaces;
	draw.dither = item.dither;
	return draw;
}
} // namespace

std::array<glm::vec4, 3> RowsOf(const glm::dmat4 &transform)
{
	std::array<glm::vec4, 3> rows;
	for (glm::length_t row = 0; row < 3; ++row)
		rows.at(static_cast<std::size_t>(row)) = {
		    transform[0][row], transform[1][row], transform[2][row], transform[3][row]};
	return rows;
}


HolderRows RowsFrom(const glm::dvec3 &camera, const glm::dmat4 &world)
{
	glm::dmat4 relative = world;
	relative[3] = glm::dvec4{glm::dvec3{world[3]} - camera, 1.0};
	const glm::dvec3 place{relative[3]};
	return {RowsOf(relative), glm::vec4{glm::vec3{place - glm::dvec3{glm::vec3{place}}}, 0.0f}};
}


glm::mat4 StillTransform(
    const HolderRows &holder, const Scene::StillPlace &thing, const glm::mat4 &node)
{
	const auto rowsOf = [](const std::array<glm::vec4, 3> &rows)
	{ return Glsl::StillRows{rows[0], rows[1], rows[2]}; };
	const Glsl::StillRows rows = Glsl::StillToRender(
	    rowsOf(holder.rows), holder.low,
	    Glsl::StillToHolder({thing[0], thing[1], thing[2]}, rowsOf(RowsOf(glm::dmat4{node}))));
	return glm::transpose(glm::mat4{rows.x, rows.y, rows.z, glm::vec4{0.0f, 0.0f, 0.0f, 1.0f}});
}


glm::vec4 GlowWith(
    const entt::registry &registry, entt::entity entity, const Scene::LightMoment &moment)
{
	const auto *pLight =
	    registry.valid(entity) ? registry.try_get<Scene::LightComponent>(entity) : nullptr;
	if (pLight == nullptr)
		return glm::vec4{1.0f};
	const Scene::LightOutput output =
	    Scene::LightOutputAt(*pLight, registry.try_get<Scene::LightLevelComponent>(entity), moment);
	glm::vec4 glow{1.0f, 1.0f, 1.0f, output.share};
	for (int channel = 0; channel < 3; ++channel)
		if (pLight->color[channel] > 0.0f)
			glow[channel] = output.color[channel] / pLight->color[channel];
	return glow;
}


entt::entity ParticleFrame(
    const entt::registry &registry, entt::entity entity, const Scene::ParticleEmitterComponent &emitter)
{
	return registry.valid(emitter.frame) &&
	               registry.all_of<Scene::WorldTransformComponent>(emitter.frame)
	           ? emitter.frame
	           : entity;
}


bool StoodInFor(const entt::registry &registry, entt::entity entity)
{
	const entt::entity standIn = Nearest(
	                                 registry, registry.storage<Scene::StandInComponent>(),
	                                 registry.storage<Scene::ParentComponent>(), entity)
	                                 .first;
	return standIn != entt::null && standIn != entity;
}


void CollectDraws(
    const entt::registry &registry, const glm::dvec3 &camera, const Scene::LightMoment &moment,
    float fadeStep, ModelCache &models, Jobs::WorkerPool &workers, DrawCollection &collection,
    const StillChoice &byGpu, const DrawsAfter &after)
{
	using Scene::MeshComponent;
	std::vector<SceneDrawCommand> &draws = collection.draws;
	std::vector<DrawCollection::Drawn> &drawn = collection.drawn;
	std::vector<entt::entity> &entities = collection.entities;
	std::vector<const MeshComponent *> &meshes = collection.meshes;
	constexpr std::size_t kMeshesAChunk = 256;
	constexpr std::size_t kSlotsAChunk = 256;

	// The still things first, a holder's each model as one mesh.
	std::vector<DrawCollection::Still> &stills = collection.stills;
	stills.clear();
	entities.clear();
	for (const auto [entity, things, world] :
	     registry
	         .view<const Scene::StillThingsComponent, const Scene::WorldTransformComponent>(
	             entt::exclude<Scene::HiddenComponent>)
	         .each())
	{
		std::size_t placed = 0;
		for (const Scene::StillModel &still : things.models)
		{
			entities.push_back(entity);
			stills.push_back({&still, placed});
			placed += still.places->size();
		}
		JETTISON_ASSERT(placed <= Scene::kMostStillThings);
	}
	collection.stillMeshes.resize(stills.size());
	for (std::size_t index = 0; index < stills.size(); ++index)
		collection.stillMeshes[index].model = stills[index].model->model;

	// A hidden layer's meshes are neither drawn nor cast shadows. The entities of the storage the
	// view walks are looked up in the others' on the workers, which is the cost, and the view's are
	// kept, in its order.
	const auto view = registry.view<const MeshComponent, const Scene::WorldTransformComponent>(
	    entt::exclude<Scene::HiddenComponent>);
	const entt::sparse_set *pWalked = view ? view.handle() : nullptr;
	if (pWalked != nullptr)
		entities.insert(entities.end(), pWalked->begin(), pWalked->end());

	// The meshes are resized, not cleared and filled, so the caller does not write every entry before
	// the workers do: within the vector's capacity it writes only the entries it grows by, which resize
	// value-initialises, and past it the reallocation moves the rest too. The workers write every
	// entry; then the caller reads them all and compacts the vector, in order, to the meshes kept
	// (Jobs::WorkerPool).
	meshes.resize(entities.size());
	workers.ParallelFor(
	    entities.size(), kMeshesAChunk,
	    [&](std::size_t begin, std::size_t end)
	    {
		    for (std::size_t index = begin; index < end; ++index)
			    if (index < stills.size())
				    meshes[index] = &collection.stillMeshes[index];
			    else
				    meshes[index] = view.contains(entities[index])
				                        ? &view.get<const MeshComponent>(entities[index])
				                        : nullptr;
	    });
	std::size_t kept = 0;
	for (std::size_t index = 0; index < entities.size(); ++index)
		if (meshes[index] != nullptr)
		{
			entities[kept] = entities[index];
			meshes[kept] = meshes[index];
			++kept;
		}
	entities.resize(kept);
	meshes.resize(kept);

	// A model's file is asked for while its rig is still on the way.
	collection.sets.resize(entities.size());
	FindStandIns(registry, entities, collection);
	models.ResolveAll(meshes, collection.sets, workers, collection.stoodInFor);

	// Each mesh's slots, counted on the workers and laid out here, in the meshes' order.
	const auto *pWorlds = registry.storage<Scene::WorldTransformComponent>();
	const auto *pParents = registry.storage<Scene::ParentComponent>();
	const auto *pOutlines = registry.storage<Scene::OutlineComponent>();
	const auto *pMasks = registry.storage<Scene::MaskComponent>();
	const auto *pScreens = registry.storage<Scene::ScreensComponent>();
	const auto *pSkeletons = registry.storage<Animation::SkeletonComponent>();
	const auto skeletonOf = [&](std::size_t index)
	{
		if (index >= stills.size())
			return Find(pSkeletons, entities[index]);
		const Animation::SkeletonComponent &pose = stills[index].model->pose;
		return pose.restRevision != 0 ? &pose : nullptr;
	};
	const auto posed = [&](std::size_t index)
	{
		return collection.sets[index] != nullptr &&
		       (meshes[index]->shape || skeletonOf(index) != nullptr);
	};
	for (std::size_t index = 0; index < entities.size(); ++index)
		if (collection.stoodInFor[index] != 0)
		{
			StandIn &standIn = collection.standIns[collection.standInOf[index]];
			++standIn.meshes;
			standIn.in = standIn.in && posed(index);
		}
	for (auto &[entity, standIn] : collection.standIns)
	{
		const bool gives =
		    registry.get<Scene::StandInComponent>(entity).near && standIn.meshes != 0 && standIn.in;
		standIn.given = std::clamp(standIn.given + (gives ? fadeStep : -fadeStep), 0.0f, 1.0f);
	}

	// The share of the dither a mesh draws: none of it for one whose stand-in, or what it stands for,
	// has it all.
	const auto ditherOf = [&](std::size_t index)
	{
		const auto found = collection.standIns.find(collection.standInOf[index]);
		if (found == collection.standIns.end())
			return glm::vec2{0.0f, 1.0f};
		const float given = found->second.given;
		return collection.stoodInFor[index] != 0 ? glm::vec2{0.0f, given} : glm::vec2{given, 1.0f};
	};
	drawn.resize(entities.size());
	workers.ParallelFor(
	    entities.size(), kMeshesAChunk,
	    [&](std::size_t begin, std::size_t end)
	    {
		    for (std::size_t index = begin; index < end; ++index)
		    {
			    DrawCollection::Drawn &item = drawn[index];
			    item = {};
			    const glm::vec2 dither = ditherOf(index);
			    if (!posed(index) || dither.x == dither.y)
				    continue;
			    const bool still = index < stills.size();
			    item.entity = entities[index];
			    item.mesh = meshes[index];
			    item.set = collection.sets[index];
			    item.skeleton = skeletonOf(index);
			    item.world = &pWorlds->get(item.entity).matrix;
			    if (still)
			    {
				    item.still = stills[index];
				    item.holder = RowsFrom(camera, *item.world);
			    }
			    item.slots = item.mesh->shape ? 1 : item.skeleton->meshes.size();
			    if (still)
				    item.slots *= item.still.model->places->size();
			    item.changesPlaces = collection.standInOf[index] != entt::null;
			    item.dither = dither;
			    if (!still)
				    item.screens = Find(pScreens, item.entity);
			    std::tie(item.outlineOwner, item.outline) =
			        Nearest(registry, pOutlines, pParents, item.entity);
			    item.stencil = StencilBits(
			        Nearest(registry, pMasks, pParents, item.entity).second, item.outline != nullptr);
		    }
	    });
	std::size_t slots = 0;
	kept = 0;
	collection.things.clear();
	for (DrawCollection::Drawn &item : drawn)
	{
		if (item.mesh == nullptr)
			continue;
		if (item.still.model != nullptr)
		{
			item.byGpu = byGpu && item.outline == nullptr && item.stencil == 0 && byGpu(item);
			collection.things.push_back(item);
			if (item.byGpu)
				continue;
		}
		item.first = slots;
		slots += item.slots;
		drawn[kept++] = item;
	}
	drawn.resize(kept);

	// Each mesh's draws into its own slots, so the list is in the order above on any number of
	// threads; the slots left empty are closed up after.
	const std::size_t all = slots + after.count;
	draws.resize(all);
	collection.made.resize(all);
	const auto place = [&](std::size_t slot, std::optional<SceneDrawCommand> draw)
	{
		collection.made[slot] = draw ? 1 : 0;
		if (draw)
			draws[slot] = *draw;
	};
	workers.ParallelFor(
	    all, kSlotsAChunk,
	    [&](std::size_t begin, std::size_t end)
	    {
		    for (std::size_t slot = std::max(begin, slots); slot < end; ++slot)
			    place(slot, after.make(slot - slots));
		    if (begin >= slots)
			    return;

		    // The mesh the first slot is of, the last to start at or before it.
		    auto item =
		        std::prev(std::ranges::upper_bound(drawn, begin, {}, &DrawCollection::Drawn::first));
		    glm::vec4 glow = GlowWith(registry, item->mesh->glowsWith, moment);
		    for (std::size_t slot = begin; slot < std::min(end, slots); ++slot)
		    {
			    while (slot >= item->first + item->slots)
			    {
				    ++item;
				    glow = GlowWith(registry, item->mesh->glowsWith, moment);
			    }
			    if (item->mesh->shape)
			    {
				    place(
				        slot, MakeDraw(
				                  registry, *item, 0, *item->set->Mesh(0), nullptr, *item->world,
				                  camera, glow));
				    continue;
			    }
			    const std::size_t nodes = item->skeleton->meshes.size();
			    const std::size_t thing = (slot - item->first) / nodes;
			    const std::size_t node = (slot - item->first) % nodes;

			    // A reload publishes the model's geometry and its rig apart: until both are of one
			    // version of the file, a pose could name another version's meshes or joints, so the
			    // part waits.
			    const Animation::MeshPose &pose = item->skeleton->meshes[node];
			    const Model *model =
			        pose.source == item->set->source ? item->set->Mesh(pose.mesh) : nullptr;
			    if (model == nullptr)
			    {
				    place(slot, std::nullopt);
				    continue;
			    }
			    glm::dmat4 world = *item->world;
			    const Scene::StillPlace *pStands = nullptr;
			    auto part = static_cast<std::uint32_t>(node);
			    if (item->still.model != nullptr)
			    {
				    const Scene::StillPlace &stands = (*item->still.model->places)[thing];
				    if (stands == Scene::kTakenOut)
				    {
					    place(slot, std::nullopt);
					    continue;
				    }
				    world *= glm::dmat4{glm::transpose(glm::dmat3x4{stands})};
				    part = StillPart(item->still.firstThing + thing, node);
				    pStands = &stands;
			    }
			    std::optional<SceneDrawCommand> draw = MakeDraw(
			        registry, *item, part, *model, &pose, world * glm::dmat4{pose.transform}, camera,
			        glow);
			    if (draw && pStands != nullptr)
				    draw->renderTransform = StillTransform(item->holder, *pStands, pose.transform);
			    place(slot, draw);
		    }
	    });
	kept = 0;
	for (std::size_t slot = 0; slot < all; ++slot)
		if (collection.made[slot] != 0)
		{
			if (kept != slot)
				draws[kept] = draws[slot];
			++kept;
		}
	draws.resize(kept);
}


void SelectAuthoredLevels(
    std::vector<SceneDrawCommand> &draws, const LodSelection &selection,
    std::span<const GroupLevel> last, std::vector<GroupLevel> &chosen)
{
	constexpr int kEntityShift = 32;
	const auto member = [](const SceneDrawCommand &draw)
	{ return draw.model != nullptr && !draw.model->m_groupLods.empty(); };
	chosen.clear();
	std::size_t kept = 0;
	std::vector<std::size_t> picked;
	std::size_t begin = 0;
	while (begin < draws.size() && !draws[begin].debris)
	{
		// One entity's draws are next to one another, as CollectDraws makes them, and one thing's.
		std::size_t end = begin + 1;
		while (end < draws.size() && OfOne(draws[end], draws[begin]))
			++end;

		const std::uint32_t thing = ThingOf(draws[begin].part);

		// For each of its groups, the member whose level it is drawn at.
		picked.clear();
		for (std::size_t index = begin; index < end; ++index)
		{
			if (!member(draws[index]))
				continue;
			const std::uint32_t group = draws[index].model->m_levelGroup;
			const bool seen = std::ranges::any_of(
			    picked, [&](std::size_t other) { return draws[other].model->m_levelGroup == group; });
			if (seen)
				continue;
			const auto ofGroup = [&](const SceneDrawCommand &draw)
			{ return member(draw) && draw.model->m_levelGroup == group; };
			std::size_t finestIndex = index;
			for (std::size_t other = index + 1; other < end; ++other)
				if (ofGroup(draws[other]) &&
				    draws[other].model->m_groupLevel < draws[finestIndex].model->m_groupLevel)
					finestIndex = other;
			const SceneDrawCommand &finest = draws[finestIndex];
			const std::uint64_t key =
			    (std::uint64_t{entt::to_integral(draws[index].entity)} << kEntityShift) |
			    (kLevelGroupPart | thing | group);
			const GroupLevel *found = Core::FindSorted(last, key, &GroupLevel::key);
			const std::optional<std::uint32_t> previous =
			    found ? std::optional{found->level} : std::nullopt;
			const std::uint32_t wanted =
			    SelectLod(finest.model->m_groupLods, finest.scale, finest.bounds, selection, previous);
			chosen.push_back({key, wanted});

			// The level wanted where it is drawn; otherwise the nearest finer one drawn, or where none
			// is, the finest drawn.
			std::size_t best = finestIndex;
			for (std::size_t other = begin; other < end; ++other)
				if (ofGroup(draws[other]) && draws[other].model->m_groupLevel <= wanted &&
				    draws[other].model->m_groupLevel > draws[best].model->m_groupLevel)
					best = other;
			picked.push_back(best);
		}

		for (std::size_t index = begin; index < end; ++index)
		{
			if (member(draws[index]) && std::ranges::find(picked, index) == picked.end())
				continue;
			SceneDrawCommand &draw = draws[kept];
			if (kept++ != index)
				draw = draws[index];
			if (member(draw))
				draw.part = kLevelGroupPart | thing | draw.model->m_levelGroup;
		}
		begin = end;
	}
	if (kept != begin)
		draws.erase(
		    draws.begin() + static_cast<std::ptrdiff_t>(kept),
		    draws.begin() + static_cast<std::ptrdiff_t>(begin));
	std::ranges::sort(chosen, {}, &GroupLevel::key);
}


void FinestDrawnLevels(std::span<const SceneDrawCommand> draws, std::vector<EntityLevel> &levels)
{
	levels.clear();

	// One entity's draws are next to one another, as CollectDraws makes them.
	for (const SceneDrawCommand &draw : draws)
	{
		if (draw.debris)
			break;
		if ((draw.part & kLevelGroupPart) == 0 || ThingOf(draw.part) != 0 || draw.model == nullptr)
			continue;
		const std::uint32_t level = draw.model->m_groupLevel;
		if (!levels.empty() && levels.back().entity == draw.entity)
			levels.back().level = std::min(levels.back().level, level);
		else
			levels.push_back({draw.entity, level});
	}
	std::ranges::sort(
	    levels, {}, [](const EntityLevel &entry) { return entt::to_integral(entry.entity); });
}


float MorphedRadius(const Model &model, std::span<const float> weights)
{
	float radius = model.m_bounds.radius;
	for (std::size_t target = 0; target < weights.size() && target < model.m_targetReach.size();
	     ++target)
		radius += std::abs(weights[target]) * model.m_targetReach[target];
	return radius;
}


std::uint32_t PlanDeforms(
    const std::vector<SceneDrawCommand> &draws, std::span<std::uint32_t> lods,
    std::uint32_t maxVertices, std::vector<DeformRange> &ranges, std::vector<glm::mat4> &palette)
{
	ranges.assign(draws.size(), {});

	// What each skinned draw would deform at the level it is given, and the joints they take.
	std::vector<std::size_t> deforming;
	std::uint64_t total = 0;
	std::uint64_t joints = palette.size();
	for (std::size_t drawIndex = 0; drawIndex < draws.size(); ++drawIndex)
	{
		const SceneDrawCommand &draw = draws[drawIndex];
		if (draw.model == nullptr || !draw.Deformed())
			continue;
		const std::uint32_t count = draw.model->DrawnVertices(lods[drawIndex]);
		const bool skinned = draw.Skinned();
		const std::uint32_t weighed = draw.morphed ? WeighedShapes(draw.pose->weights) : 0;
		const bool morphed = weighed != 0 && draw.pose->weights.size() == draw.model->m_targetCount &&
		                     draw.model->m_morphAddress != 0;
		const std::size_t poseJoints = skinned ? draw.pose->jointMatrices.size() : 0;
		const std::size_t taken = poseJoints + (morphed ? WeightMatrices(weighed) : 0);
		if ((!skinned && !morphed) || (skinned && poseJoints < draw.model->m_skinJoints) ||
		    count > kMaxDeformDrawVertices || joints + taken > kMaxPaletteJoints)
			continue;
		ranges[drawIndex].vertices = count;
		ranges[drawIndex].skinned = skinned;
		ranges[drawIndex].weighed = morphed ? weighed : 0;
		total += count;
		joints += taken;
		deforming.push_back(drawIndex);
	}

	// Past the most, the farthest give way first, the later of two as far.
	const std::uint32_t most = std::min(maxVertices, kMaxDeformedVertices);
	if (total > most)
	{
		const auto distance = [&](std::size_t drawIndex)
		{ return glm::length(draws[drawIndex].bounds.centre); };
		std::ranges::sort(
		    deforming, [&](std::size_t left, std::size_t right)
		    { return std::pair{distance(left), left} > std::pair{distance(right), right}; });
		for (const std::size_t drawIndex : deforming)
		{
			const Model &model = *draws[drawIndex].model;
			const auto coarsest =
			    static_cast<std::uint32_t>(std::max<std::size_t>(model.m_lods.size(), 1) - 1);
			DeformRange &range = ranges[drawIndex];
			while (total > most && lods[drawIndex] < coarsest)
			{
				++lods[drawIndex];
				const std::uint32_t count = model.DrawnVertices(lods[drawIndex]);
				total -= range.vertices - count;
				range.vertices = count;
				range.giveWay = DeformGiveWay::Coarser;
			}
		}
		for (const std::size_t drawIndex : deforming)
		{
			if (total <= most)
				break;
			total -= std::exchange(ranges[drawIndex].vertices, 0);
			ranges[drawIndex].giveWay = DeformGiveWay::Rest;
		}
		std::ranges::sort(deforming);
	}

	// Their shares, in draw order.
	std::uint32_t vertices = 0;
	for (const std::size_t drawIndex : deforming)
	{
		DeformRange &range = ranges[drawIndex];
		if (range.vertices == 0)
			continue;
		const Animation::MeshPose &pose = *draws[drawIndex].pose;
		range.model = draws[drawIndex].model;
		range.firstJoint = static_cast<std::uint32_t>(palette.size());
		range.firstVertex = vertices;
		if (range.skinned)
			palette.insert(palette.end(), pose.jointMatrices.begin(), pose.jointMatrices.end());
		if (range.weighed != 0)
		{
			range.firstWeight = static_cast<std::uint32_t>(palette.size()) * kWeightsPerPaletteMatrix;
			const std::size_t first = palette.size();
			palette.resize(first + WeightMatrices(range.weighed), glm::mat4{0.0f});
			std::size_t at = 0;
			const auto put = [&](float value)
			{
				glm::mat4 &matrix = palette[first + (at / kWeightsPerPaletteMatrix)];
				const std::size_t inMatrix = at++ % kWeightsPerPaletteMatrix;
				matrix[static_cast<glm::length_t>(inMatrix / 4)]
				      [static_cast<glm::length_t>(inMatrix % 4)] = value;
			};
			for (std::uint32_t target = 0; target < pose.weights.size(); ++target)
				if (pose.weights[target] != 0.0f)
				{
					put(std::bit_cast<float>(target));
					put(pose.weights[target]);
				}
		}
		vertices += range.vertices;
	}

	for (std::size_t drawIndex = 0; drawIndex < draws.size(); ++drawIndex)
	{
		const Animation::MeshPose *pPose = draws[drawIndex].pose;
		if (draws[drawIndex].model == nullptr || pPose == nullptr ||
		    palette.size() + kWrinkleMatrices > kMaxPaletteJoints ||
		    std::ranges::none_of(pPose->regions, [](float weight) { return weight != 0.0f; }))
			continue;
		ranges[drawIndex].wrinkles = static_cast<std::uint32_t>(palette.size()) + 1;
		const std::size_t first = palette.size();
		palette.resize(first + kWrinkleMatrices, glm::mat4{0.0f});
		std::memcpy(
		    glm::value_ptr(palette[first]), pPose->regions.data(),
		    std::min(pPose->regions.size(), Geometry::kMaxWrinkleRegions) * sizeof(float));
	}
	return vertices;
}


void RecordDeformDispatches(
    VkCommandBuffer commandBuffer, VkPipelineLayout layout, const std::vector<DeformRange> &ranges)
{
	for (const DeformRange &range : ranges)
	{
		if (range.vertices == 0)
			continue;
		const DeformPushConstants pushConstants{
		    range.model->m_vertexAddress,
		    range.weighed != 0 ? range.model->m_morphAddress : 0,
		    range.vertices,
		    range.firstJoint,
		    range.firstVertex,
		    range.firstWeight,
		    range.skinned ? 1u : 0u,
		    range.weighed};
		vkCmdPushConstants(
		    commandBuffer, layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, kDeformPushBytes, &pushConstants);
		vkCmdDispatch(
		    commandBuffer, Math::DivideUp<std::uint32_t>(range.vertices, kDeformGroupSize), 1, 1);
	}
}


std::uint64_t GrownCapacity(std::uint64_t current, std::uint64_t bytes)
{
	std::uint64_t size = std::max<std::uint64_t>(current, 1);
	while (size < bytes && size <= std::numeric_limits<std::uint64_t>::max() / 2)
		size *= 2;
	size = std::max(size, bytes);
	return bytes <= kMinStorageBufferRange ? std::min(size, kMinStorageBufferRange) : size;
}


float FadeIn(double shown, double now, float seconds)
{
	if (seconds <= 0.0f)
		return 1.0f;
	return static_cast<float>(std::clamp((now - shown) / double{seconds}, 0.0, 1.0));
}


double RetimeFade(double since, double now, float from, float to)
{
	if (!std::isfinite(since))
		return since;
	return to > 0.0f ? now - (FadeIn(since, now, from) * double{to}) : kShownWhole;
}


LevelChange ChangeLevel(
    const LevelChange &last, std::uint32_t level, std::uint32_t finestLoaded, double now, double begins,
    float seconds, bool deformed)
{
	if (deformed || !std::isfinite(begins) || seconds <= 0.0f)
		return {level};
	LevelChange next = last;
	next.drawn = level;
	if (last.drawn != kNoLevel && last.drawn != level)
	{
		const bool fading = last.from != kNoLevel && last.from >= finestLoaded;
		if (fading && level == last.from)
		{
			// Turned at the value between them now, which each level keeps its side of.
			next.from = last.drawn;
			next.changed = begins;
			next.start = LevelBoundary(last, now, seconds);
			next.reversed = !last.reversed;
		}
		else if (fading && last.drawn >= finestLoaded)
			next.drawn = last.drawn;
		else
		{
			next.from = last.drawn;
			next.changed = begins;
			next.start = 0.0f;
			next.reversed = false;
		}
	}
	if (next.from == kNoLevel || next.from == next.drawn || next.from < finestLoaded)
		return {next.drawn};
	next.fade = LevelBoundary(next, now, seconds);
	if (next.reversed ? next.fade <= 0.0f : next.fade >= 1.0f)
		return {next.drawn};
	return next;
}


float LevelBoundary(const LevelChange &change, double now, float seconds)
{
	if (seconds <= 0.0f)
		return change.reversed ? 0.0f : 1.0f;
	const double moved = std::max(now - change.changed, 0.0) / double{seconds};
	const double value = double{change.start} + (change.reversed ? -moved : moved);
	return static_cast<float>(std::clamp(value, 0.0, 1.0));
}


DitherRange LevelRange(float fadeIn, float level, bool reversed, bool outgoing)
{
	const DitherRange below{0.0f, std::min(fadeIn, level)};
	const DitherRange above{level, fadeIn};
	return outgoing != reversed ? above : below;
}


GpuInstance PackInstance(
    const SceneDrawCommand &draw, const DeformRange &deform, std::uint32_t body, std::uint32_t objectId,
    float fadeIn)
{
	return {
	    draw.renderTransform,
	    glm::uvec4{deform.firstVertex, deform.vertices != 0 ? 1u : 0u, body, objectId},
	    draw.emissiveScale,
	    glm::vec4{
	        static_cast<float>(draw.scale), MeshletCones(glm::dmat4{draw.renderTransform}), 0.0f, 0.0f},
	    deform.wrinkles,
	    fadeIn};
}
} // namespace Jettison::Render
