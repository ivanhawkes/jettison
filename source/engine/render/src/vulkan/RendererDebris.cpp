#include "vulkan/Renderer.h"

#include "vulkan/ModelCache.h"

#include <glm/ext/matrix_transform.hpp>

#include <algorithm>
#include <utility>

#include <jettison/render/Fields.h>
#include <jettison/scene/Components.h>

// The renderer's debris (docs/rendering-effects.md, "Debris").
namespace Jettison::Render
{
namespace
{
// Set in a piece's part (SceneDrawCommand::part), beside its serial number, so it is no other draw of
// its emitter's entity.
constexpr std::uint32_t kDebrisPart = std::uint32_t{1} << 30;


Scene::MeshComponent MeshOf(const Scene::ParticleDebris &debris)
{
	Scene::MeshComponent mesh;
	mesh.model = debris.model;
	return mesh;
}


// How far over the floor a model that lies on it has its bounds' centre, as a share of how far across
// they are.
float RestOf(const Model &model)
{
	return (model.m_top - model.m_bounds.center.y) / (2.0f * model.m_bounds.radius);
}
} // namespace

void Renderer::PlanDebris(FrameData &frame)
{
	std::vector<DebrisRead> &reads = frame.debrisReads.emplace();
	std::size_t slots = 0;
	for (EmitterDraw &draw : m_pView->emitterDraws)
	{
		if (!draw.emitter->debris)
			continue;
		const Scene::ParticleDebris &debris = *draw.emitter->debris;
		if (const ModelSet *pSet = m_pModels->Resolve(MeshOf(debris));
		    pSet != nullptr && pSet->Mesh(0) != nullptr)
			draw.gpu.form.x = RestOf(*pSet->Mesh(0));
		reads.push_back({draw.key, draw.gpu, debris.tumble, debris.sizeJitter});
		slots += draw.gpu.slots.y;
	}
	if (const VkDeviceSize bytes = slots * sizeof(GpuParticle); frame.debrisReadback.size < bytes)
	{
		frame.debrisReadback = {};
		frame.debrisReadback = m_pDeviceContext->CreateBuffer(
		    bytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT, MemoryUse::Readback,
		    "debris-readback-" + std::to_string(m_currentFrame));
	}
}


void Renderer::ReadDebris(FrameData &frame)
{
	if (!frame.debrisReads)
		return;
	const std::vector<DebrisRead> reads = std::move(*std::exchange(frame.debrisReads, std::nullopt));
	std::size_t slots = 0;
	for (const DebrisRead &read : reads)
		slots += read.gpu.slots.y;
	m_debrisScratch.resize(slots);
	if (slots != 0)
		m_pDeviceContext->ReadBuffer(
		    frame.debrisReadback, m_debrisScratch.data(), slots * sizeof(GpuParticle));
	m_debris.Update(reads, m_debrisScratch);
}


void Renderer::AddDebris(const entt::registry &registry)
{
	const glm::dvec3 &camera = m_pView->cameraView.position;
	std::vector<SceneDrawCommand> &draws = m_pView->drawCollection.draws;
	for (const auto [entity, emitter, world] :
	     registry
	         .view<const Scene::ParticleEmitterComponent, const Scene::WorldTransformComponent>(
	             entt::exclude<Scene::HiddenComponent>)
	         .each())
	{
		if (!emitter.debris)
			continue;

		// Whether or not any of it is out, so a burst's is in by its cue.
		const ModelSet *pSet = m_pModels->Resolve(MeshOf(*emitter.debris));
		if (pSet == nullptr || pSet->meshes.empty())
			continue;
		glm::dmat4 frame = WithoutScale(
		    registry.get<Scene::WorldTransformComponent>(ParticleFrame(registry, entity, emitter))
		        .matrix);
		frame[3] -= glm::dvec4{camera, 0.0};
		for (const DebrisChip &chip : m_debris.Of(entt::to_integral(entity)))
		{
			const auto count = pSet->meshes.size();
			const Model *pModel = pSet->Mesh(
			    std::min(static_cast<std::size_t>(chip.which * static_cast<float>(count)), count - 1));
			if (!chip.alive || !(chip.size > 0.0f) || pModel == nullptr || pModel->m_lods.empty())
				continue;

			// Laid as high as the first of its models would be at the size it had then.
			const float lift = (RestOf(*pModel) * chip.size - chip.height) * chip.settled;
			const float scale = chip.size / (2.0f * pModel->m_bounds.radius);
			glm::dmat4 placed = glm::translate(frame, glm::dvec3{chip.position + chip.normal * lift}) *
			                    glm::dmat4{glm::mat4_cast(chip.turn)};
			SceneDrawCommand draw;
			draw.model = pModel;
			draw.entity = entity;
			draw.part = kDebrisPart | (chip.serial & (kDebrisPart - 1));
			draw.bounds = {glm::dvec3{placed[3]}, 0.5 * double{chip.size}};
			draw.scale = scale;
			draw.breadth = draw.bounds.radius;
			placed = glm::translate(
			    glm::scale(placed, glm::dvec3{double{scale}}), -glm::dvec3{pModel->m_bounds.center});
			draw.renderTransform = glm::mat4{placed};

			// Whole from its first frame.
			draw.changesPlaces = true;
			draw.debris = true;
			draws.push_back(draw);
		}
	}
}
} // namespace Jettison::Render
