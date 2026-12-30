#include "vulkan/Renderer.h"

#include <algorithm>
#include <span>
#include <string_view>

#include <jettison/core/Hash.h>
#include <jettison/scene/Components.h>

#include "vulkan/MaterialCache.h"
#include "vulkan/ModelCache.h"
#include "vulkan/ProbeField.h"

// What the renderer does for the rooms' probes (docs/rendering.md, "Rooms lit by probes").
namespace Jettison::Render
{
namespace
{
// The frames in a row with nothing streaming in after which the models are at the levels rays are
// traced against: one asks for them, the next begins to load them, and the last has their structures.
// And the most that are waited, for a scene that never stops.
constexpr std::uint32_t kStillFrames = 3;
constexpr std::uint32_t kMostWaited = 600;

// How far outside a volume a thing still matters to what is in it, in metres: a door's leaf, a lamp's
// shade.
constexpr double kWatchReach = 2.0;

// The sun's way is told as where the end of an arm this long stands, in metres, so that the least that
// counts of where a thing stands (ProbeWatch) is half a degree of it.
constexpr double kSunArm = 0.2;

// How far a joint takes its model before that counts, in metres: a figure's step or its arm, and not a
// plant's leaf that sways, whose light the probes stand too far apart to tell.
constexpr float kPosed = 0.1f;

// Which kind of thing a sight is of, beside its entity.
constexpr std::uint64_t kLampSight = std::uint64_t{1} << 63U;
constexpr std::uint64_t kSunSight = ~std::uint64_t{0};


// The volume a ball touches that its middle is furthest into, or null.
const ProbeVolume *VolumeAbout(
    const std::vector<ProbeVolume> &volumes, const glm::dvec3 &middle, double radius)
{
	const ProbeVolume *pFound = nullptr;
	double least = radius;
	for (const ProbeVolume &volume : volumes)
		if (const double past = volume.Past(middle); past <= least)
		{
			pFound = &volume;
			least = past;
		}
	return pFound;
}


glm::mat4x3 InVolume(const ProbeVolume &volume, const glm::dmat4 &world)
{
	glm::mat4x3 stands;
	for (glm::length_t axis = 0; axis < 3; ++axis)
		stands[axis] = glm::vec3{glm::dvec3{world[axis]} * volume.axes};
	stands[3] = glm::vec3{(glm::dvec3{world[3]} - volume.middle) * volume.axes};
	return stands;
}
} // namespace


void Renderer::PlanProbes(
    const entt::registry &registry, const std::vector<SceneDrawCommand> &draws,
    const CameraView &camera)
{
	const bool traces = m_pRays && m_paths.rayTracing.enabled;
	const bool keeps = traces && m_probeUpdates != ProbeUpdates::Off;
	if (keeps)
		WatchProbes(registry, draws, camera);
	m_frameFillsProbes = traces && m_pProbes->Wanting() && ModelsIn(registry);
	m_frameTracesProbes = m_frameFillsProbes || (keeps && m_pProbes->Keeping());
	if (!m_frameFillsProbes)
	{
		m_probesReady = false;
		m_probesStill = 0;
		m_probesWaited = 0;
	}
	else if (!m_probesReady)
	{
		m_probesStill = m_pModels->Streaming() || m_pMaterials->Streaming() ? 0 : m_probesStill + 1;
		m_probesReady = m_probesStill > kStillFrames || ++m_probesWaited > kMostWaited;
	}
}


void Renderer::WatchProbes(
    const entt::registry &registry, const std::vector<SceneDrawCommand> &draws,
    const CameraView &camera)
{
	const std::vector<ProbeVolume> &volumes = m_pProbes->Placed();
	if (volumes.empty())
		return;
	for (const SceneDrawCommand &draw : draws)
	{
		// A planet is watched by what the sky's capture has of it (UpdateEnvironment).
		// Debris is too small and too soon gone.
		if (draw.model == nullptr || draw.occluderRadius > 0.0 || draw.debris)
			continue;
		const ProbeVolume *pVolume = VolumeAbout(
		    volumes, camera.position + draw.bounds.centre, draw.bounds.radius + kWatchReach);
		if (pVolume == nullptr)
			continue;
		glm::dmat4 world{draw.renderTransform};
		world[3] += glm::dvec4{camera.position, 0.0};
		ProbeSight sight;
		sight.which = Core::HashCombine(entt::to_integral(draw.entity), draw.part);
		sight.stands = InVolume(*pVolume, world);
		sight.shines = glm::vec3{draw.emissiveScale} * draw.emissiveScale.a;
		sight.looks = Core::Fnv1a64(std::as_bytes(std::span{&draw.color, 1}));
		if (draw.material != nullptr)
			sight.looks =
			    Core::HashCombine(sight.looks, Core::Fnv1a64(std::string_view{*draw.material}));
		m_probeWatch.See(sight);
		if (draw.pose == nullptr)
			continue;

		// Its joints, each by where it takes the model's middle. A face's shapes are too small to tell,
		// and what hangs free of a garment, a joint a vertex, is never quite still: the skin's tell of
		// it.
		const std::size_t cloth = std::min(draw.model->m_clothJoints, draw.pose->jointMatrices.size());
		for (std::size_t joint = 0; joint < draw.pose->jointMatrices.size() - cloth; ++joint)
		{
			const glm::vec4 middle =
			    draw.pose->jointMatrices[joint] * glm::vec4{draw.model->m_bounds.center, 1.0f};
			ProbeSight part{.which = Core::HashCombine(sight.which, joint), .least = kPosed};
			part.stands[3] = sight.stands * middle;
			m_probeWatch.See(part);
		}
	}
	const Scene::LightMoment moment{m_presentationTime, m_reduceFlashing};
	for (const auto [entity, light, world] :
	     registry
	         .view<const Scene::LightComponent, const Scene::WorldTransformComponent>(
	             entt::exclude<Scene::HiddenComponent>)
	         .each())
	{
		const ProbeVolume *pVolume =
		    VolumeAbout(volumes, glm::dvec3{world.matrix[3]}, double{light.range});
		if (pVolume == nullptr)
			continue;
		const Scene::LightOutput output =
		    Scene::LightOutputAt(light, registry.try_get<Scene::LightLevelComponent>(entity), moment);
		m_probeWatch.See(
		    {.which = kLampSight | entt::to_integral(entity),
		     .stands = InVolume(*pVolume, world.matrix),
		     .shines = output.color * (light.lumens * output.share)});
	}
	for (const auto [entity, sun, world] :
	     registry.view<const Scene::SunComponent, const Scene::WorldTransformComponent>().each())
	{
		const ProbeVolume &volume = volumes.front();
		const glm::dvec3 towards = glm::normalize(glm::dvec3{world.matrix[3]} - volume.middle);
		ProbeSight sight{.which = kSunSight, .shines = sun.color * sun.lux};
		sight.stands[3] = glm::vec3{(towards * volume.axes) * kSunArm};
		m_probeWatch.See(sight);
	}
	if (m_probeWatch.Changed())
		m_pProbes->Stir();
}
} // namespace Jettison::Render
