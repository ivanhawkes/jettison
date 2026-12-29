#include "vulkan/Renderer.h"

#include <algorithm>
#include <format>
#include <stdexcept>
#include <utility>

#include <jettison/profile/FrameEvents.h>
#include <jettison/scene/Scene.h>

#include "vulkan/MaterialCache.h"
#include "vulkan/ModelCache.h"
#include "vulkan/PipelineCache.h"

// What a recording asks of the renderer (docs/recording.md), beside the frame itself.
namespace Jettison::Render
{
bool Renderer::WaitForSample(std::uint32_t slot)
{
	const Profile::ScopedEvent event{kDeviceWaits, "the recorded frame"};
	RequireSuccess(
	    vkWaitForFences(
	        m_pDeviceContext->GetLogicalDevice(), 1, m_frames[slot].inFlight.Address(), VK_TRUE,
	        UINT64_MAX),
	    std::format("waiting for the recorded frame of slot {}", slot));
	return m_pModels->ReadFeedback(slot);
}


std::vector<std::string_view> Renderer::SampleWants(bool wait)
{
	const bool wantsPages = wait && WaitForSample(LastSlot());
	std::vector<std::string_view> wants;
	const auto lacks = [&](bool lacked, std::string_view what)
	{
		if (lacked)
			wants.push_back(what);
	};
	lacks(!m_pView->frameHistory, "a history");
	lacks(wantsPages, "a mesh's page");
	lacks(m_pModels->WantsLevels(), "a mesh's level");
	lacks(m_pMaterials->Streaming(), "a texture");
	lacks(m_pPipelines->Making(), "a pipeline");
	return wants;
}


void Renderer::KeepSample()
{
	FrameData &frame = m_frames[LastSlot()];
	if (MeansSamples())
		m_pMean->Keep();
	if (m_sample && m_sample->written && !frame.screenshotPending)
		throw std::runtime_error("the recording's frame cannot be read back from this swapchain");
	frame.kept = m_sample;
}


std::optional<TakenSample> Renderer::TakeSample(bool all)
{
	for (std::uint32_t offset = 0; offset < (all ? kFramesInFlight : 1); ++offset)
	{
		const std::uint32_t slot = (m_currentFrame + offset) % kFramesInFlight;
		FrameData &frame = m_frames[slot];
		TakenSample taken{.wanting = WaitForSample(slot)};
		const std::optional<FrameSample> kept = std::exchange(frame.kept, std::nullopt);
		if (!kept)
			continue;
		taken.sample = *kept;
		if (kept->written)
		{
			const Profile::ScopedEvent event{"recording", "the picture read back"};
			ReadScreenshot(frame, m_recorded);
			taken.pPicture = &m_recorded;
		}
		return taken;
	}
	return std::nullopt;
}


void Renderer::SkipFrame(const Scene::Scene &scene, double presentationTime)
{
	const double seconds =
	    m_lastPresentationTime ? std::max(presentationTime - *m_lastPresentationTime, 0.0) : 0.0;
	m_lastPresentationTime = presentationTime;
	CollectEmitters(scene.Registry());
	m_pView->emitterDraws.clear();
	m_particlePool.Update(
	    m_emitterInputs, glm::dvec3{0.0}, seconds, m_pView->emitterDraws, m_fieldInputs);
	m_particlePool.LeaveUnstepped();
}
} // namespace Jettison::Render
