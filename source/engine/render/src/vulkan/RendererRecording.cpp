#include "vulkan/Renderer.h"

#include <algorithm>
#include <format>
#include <stdexcept>

#include <jettison/profile/FrameEvents.h>
#include <jettison/scene/Scene.h>

#include "vulkan/MaterialCache.h"
#include "vulkan/ModelCache.h"
#include "vulkan/PipelineCache.h"

// What a recording asks of the renderer (docs/recording.md), beside the frame itself.
namespace Jettison::Render
{
std::vector<std::string_view> Renderer::SampleWants()
{
	const std::uint32_t slot = LastSlot();
	const Profile::ScopedEvent event{kDeviceWaits, "the recorded frame"};
	RequireSuccess(
	    vkWaitForFences(
	        m_pDeviceContext->GetLogicalDevice(), 1, m_frames[slot].inFlight.Address(), VK_TRUE,
	        UINT64_MAX),
	    std::format("waiting for the recorded frame of slot {}", slot));
	m_pModels->ReadFeedback(slot);
	std::vector<std::string_view> wants;
	const auto lacks = [&](bool lacked, std::string_view what)
	{
		if (lacked)
			wants.push_back(what);
	};
	lacks(!m_frameHistory, "a history");
	lacks(m_pModels->WantsPages(), "a mesh's page");
	lacks(m_pModels->WantsLevels(), "a mesh's level");
	lacks(m_pModels->Streaming(), "a mesh on its way");
	lacks(m_pMaterials->Streaming(), "a texture");
	lacks(m_pPipelines->Making(), "a pipeline");
	return wants;
}


const Screenshot *Renderer::KeepSample()
{
	FrameData &frame = m_frames[LastSlot()];
	if (MeansSamples())
		m_pMean->Keep();
	if (!m_sample || !m_sample->written)
		return nullptr;
	if (!frame.screenshotPending)
		throw std::runtime_error("the recording's frame cannot be read back from this swapchain");
	const Profile::ScopedEvent event{"recording", "the picture read back"};
	ReadScreenshot(frame, m_recorded);
	return &m_recorded;
}


void Renderer::SkipFrame(const Scene::Scene &scene, double presentationTime)
{
	const double seconds =
	    m_lastPresentationTime ? std::max(presentationTime - *m_lastPresentationTime, 0.0) : 0.0;
	m_lastPresentationTime = presentationTime;
	CollectEmitters(scene.Registry());
	m_emitterDraws.clear();
	m_particlePool.Update(m_emitterInputs, glm::dvec3{0.0}, seconds, m_emitterDraws);
	m_particlePool.LeaveUnstepped();
}
} // namespace Jettison::Render
