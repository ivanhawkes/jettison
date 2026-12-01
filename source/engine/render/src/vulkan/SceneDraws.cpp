#include "vulkan/SceneDraws.h"

#include <algorithm>
#include <cstddef>
#include <limits>
#include <optional>
#include <utility>

#include <jettison/render/Camera.h>
#include <jettison/render/MeshletCull.h>
#include <jettison/render/PostProcess.h>
#include <jettison/scene/Components.h>

#include "vulkan/Model.h"
#include "vulkan/ModelCache.h"

namespace Jettison::Render
{
namespace
{
// The nearest of an entity and its ancestors to have a component, and the component, or null.
template <typename Component>
std::pair<entt::entity, const Component *> Nearest(const entt::registry &registry, entt::entity entity)
{
	// A parent chain is a few links; the bound only stops a cycle a broken file could make.
	for (int depth = 0; depth < 64 && registry.valid(entity); ++depth)
	{
		if (const auto *component = registry.try_get<Component>(entity))
			return {entity, component};
		const auto *parent = registry.try_get<Scene::ParentComponent>(entity);
		if (parent == nullptr)
			break;
		entity = parent->entity;
	}
	return {entt::null, nullptr};
}


// One mesh node's draw, or a shape's, placed at world: none for a mesh scaled to nothing. It only
// reads the registry, so meshes' draws are made on several threads at once.
std::optional<SceneDrawCommand> MakeDraw(
    const entt::registry &registry, entt::entity entity, std::uint32_t part,
    const Scene::MeshComponent &mesh, const Model &model, const Animation::MeshPose *pose,
    const glm::dmat4 &world, const glm::dvec3 &camera)
{
	using Scene::Shape;

	// The bounds come from the double-precision matrix, made camera-relative before anything is
	// rounded: a planet's centre ten thousand kilometres off keeps its metres.
	glm::dmat4 relative = world;
	relative[3] = glm::dvec4{glm::dvec3{world[3]} - camera, 1.0};

	// A mesh scaled to nothing, a rig's part put away (a berth's stowed clamps), is neither drawn
	// nor casts a shadow, which no culling by size would keep it from.
	const double scale = MaxScale(relative);
	if (!(scale > 0.0))
		return std::nullopt;

	// The draw's own transform is ToRenderSpace's, which the large-world test measures.
	SceneDrawCommand draw{
	    &model,
	    entity,
	    part,
	    ToRenderSpace(world, camera),
	    pose,
	    &mesh.material,
	    // TransformBounds', with the scale already found.
	    {glm::dvec3{relative * glm::dvec4{glm::dvec3{model.m_bounds.center}, 1.0}},
	     double{model.m_bounds.radius} * scale},
	    scale,
	    double{model.m_bounds.radius} * MiddleScale(relative),
	    0.0};
	const bool round = mesh.shape == Shape::Sphere || mesh.shape == Shape::IcoSphere ||
	                   mesh.shape == Shape::CubeSphere;
	if (round && registry.all_of<Scene::BodyComponent>(entity))
	{
		draw.occluderRadius = MinScale(relative);
		draw.atmosphere = registry.try_get<Scene::AtmosphereComponent>(entity);
		draw.rings = registry.try_get<Scene::RingsComponent>(entity);
		draw.spinAxis = glm::vec3{glm::normalize(glm::dvec3{world[1]})};
		draw.color = mesh.color;
	}
	const auto [owner, outline] = Nearest<Scene::OutlineComponent>(registry, entity);
	draw.emissiveScale = mesh.emissiveScale;
	draw.outline = outline;
	draw.outlineOwner = owner;
	draw.stencil =
	    StencilBits(Nearest<Scene::MaskComponent>(registry, entity).second, outline != nullptr);
	return draw;
}
} // namespace


void CollectDraws(
    const entt::registry &registry, const glm::dvec3 &camera, ModelCache &models,
    Jobs::WorkerPool &workers, DrawCollection &collection)
{
	using Scene::MeshComponent;
	std::vector<SceneDrawCommand> &draws = collection.draws;
	std::vector<DrawCollection::Drawn> &drawn = collection.drawn;
	collection.entities.clear();
	collection.meshes.clear();
	drawn.clear();

	// A hidden layer's meshes are neither drawn nor cast shadows.
	const auto view = registry.view<const MeshComponent, const Scene::WorldTransformComponent>(
	    entt::exclude<Scene::HiddenComponent>);
	for (const entt::entity entity : view)
	{
		collection.entities.push_back(entity);
		collection.meshes.push_back(&view.get<const MeshComponent>(entity));
	}

	// A model's file is asked for while its rig is still on the way.
	collection.sets.assign(collection.entities.size(), nullptr);
	models.ResolveAll(collection.meshes, collection.sets, workers);
	std::size_t slots = 0;
	for (std::size_t index = 0; index < collection.entities.size(); ++index)
	{
		const entt::entity entity = collection.entities[index];
		const MeshComponent &mesh = *collection.meshes[index];
		const ModelSet *set = collection.sets[index];
		const auto *skeleton = registry.try_get<Animation::SkeletonComponent>(entity);
		if (set == nullptr || (!mesh.shape && skeleton == nullptr))
			continue;
		drawn.push_back(
		    {entity, &mesh, set, skeleton,
		     &view.get<const Scene::WorldTransformComponent>(entity).matrix, slots});
		slots += mesh.shape ? 1 : skeleton->meshes.size();
	}

	// Each mesh's draws into its own slots, so the list is in the order above on any number of
	// threads; the slots left empty are closed up after.
	draws.resize(slots);
	collection.made.assign(slots, 0);
	const auto place = [&](std::size_t slot, std::optional<SceneDrawCommand> draw)
	{
		if (!draw)
			return;
		draws[slot] = *draw;
		collection.made[slot] = 1;
	};
	constexpr std::size_t kMeshesAChunk = 256;
	workers.ParallelFor(
	    drawn.size(), kMeshesAChunk,
	    [&](std::size_t begin, std::size_t end)
	    {
		    for (std::size_t index = begin; index < end; ++index)
		    {
			    const DrawCollection::Drawn &item = drawn[index];
			    if (item.mesh->shape)
			    {
				    place(
				        item.first, MakeDraw(
				                        registry, item.entity, 0, *item.mesh, *item.set->Mesh(0),
				                        nullptr, *item.world, camera));
				    continue;
			    }
			    for (std::size_t part = 0; part < item.skeleton->meshes.size(); ++part)
			    {
				    // A reload publishes the model's geometry and its rig apart: until both are of one
				    // version of the file, a pose could name another version's meshes or joints, so the
				    // part waits.
				    const Animation::MeshPose &pose = item.skeleton->meshes[part];
				    if (pose.source != item.set->source)
					    continue;
				    if (const Model *model = item.set->Mesh(pose.mesh))
					    place(
					        item.first + part,
					        MakeDraw(
					            registry, item.entity, static_cast<std::uint32_t>(part), *item.mesh,
					            *model, &pose, *item.world * glm::dmat4{pose.transform}, camera));
			    }
		    }
	    });
	std::size_t kept = 0;
	for (std::size_t slot = 0; slot < slots; ++slot)
		if (collection.made[slot] != 0)
		{
			if (kept != slot)
				draws[kept] = draws[slot];
			++kept;
		}
	draws.resize(kept);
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
		if (draw.model == nullptr || !draw.Skinned())
			continue;
		const std::uint32_t count = draw.model->DrawnVertices(lods[drawIndex]);
		const std::size_t poseJoints = draw.pose->jointMatrices.size();
		if (poseJoints < draw.model->m_skinJoints || count > kMaxDeformDrawVertices ||
		    joints + poseJoints > kMaxPaletteJoints)
			continue;
		ranges[drawIndex].vertices = count;
		total += count;
		joints += poseJoints;
		deforming.push_back(drawIndex);
	}

	// Past the most, the farthest give way first, the later of two as far.
	const std::uint32_t most = std::min(maxVertices, kMaxDeformedVertices);
	if (total > most)
	{
		const auto distance = [&](std::size_t drawIndex)
		{ return glm::length(draws[drawIndex].bounds.center); };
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
		const std::vector<glm::mat4> &poseJoints = draws[drawIndex].pose->jointMatrices;
		range.model = draws[drawIndex].model;
		range.firstJoint = static_cast<std::uint32_t>(palette.size());
		range.firstVertex = vertices;
		palette.insert(palette.end(), poseJoints.begin(), poseJoints.end());
		vertices += range.vertices;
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
		    range.model->m_vertexAddress, range.vertices, range.firstJoint, range.firstVertex};
		vkCmdPushConstants(
		    commandBuffer, layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, kDeformPushBytes, &pushConstants);
		vkCmdDispatch(commandBuffer, (range.vertices + kDeformGroupSize - 1) / kDeformGroupSize, 1, 1);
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


GpuInstance PackInstance(
    const SceneDrawCommand &draw, const DeformRange &deform, std::uint32_t body, std::uint32_t objectId)
{
	return {
	    draw.renderTransform,
	    glm::uvec4{deform.firstVertex, deform.vertices != 0 ? 1u : 0u, body, objectId},
	    draw.emissiveScale,
	    glm::vec4{
	        static_cast<float>(draw.scale), MeshletConeSign(glm::dmat4{draw.renderTransform}), 0.0f,
	        0.0f}};
}
} // namespace Jettison::Render
