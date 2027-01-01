#include <jettison/render/IRenderer.h>

#include <GLFW/glfw3.h>
#include <imgui.h>
#include <imgui_impl_glfw.h>
#include <imgui_impl_vulkan.h>

#include <algorithm>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "vulkan/DeviceContext.h"
#include "vulkan/Renderer.h"
#include "vulkan/Swapchain.h"
#include "vulkan/Window.h"
#include "vulkan/imgui/ImGuiRenderer.h"

namespace Jettison::Render
{
namespace
{
// The backend's objects, in the order Init makes them: the window carries the surface, the device
// context the device the rest allocate on, and the renderer the output format the UI draws into.
// They go in the reverse order, as members.
class VulkanRenderer final : public IRenderer
{
  public:
	VulkanRenderer(
	    const Vfs::FileSystem &assets, Resource::ResourceManager &resources, Jobs::WorkerPool &workers,
	    RendererOptions options)
	    : m_assets{assets}, m_resources{resources}, m_workers{workers}, m_options{std::move(options)}
	{
	}


	VulkanRenderer(const VulkanRenderer &) = delete;


	VulkanRenderer &operator=(const VulkanRenderer &) = delete;


	// The frame loop's last frame is submitted, not waited on: Renderer::Render returns once the work
	// is in the queue, so this wait is its last fence, and the members, freed in the reverse of their
	// order below, go with nothing in flight.
	~VulkanRenderer() override
	{
		if (m_pDeviceContext)
			check_vk_result(m_pDeviceContext->WaitIdle());
	}


	void Init() override
	{
		m_pWindow = std::make_shared<Window>();
		m_pWindow->Init(
		    m_options.offscreen, m_options.windowWidth, m_options.windowHeight, m_options.fullscreen);

		m_pDeviceContext = std::make_shared<DeviceContext>(m_pWindow);
		m_pDeviceContext->SetRequestedDevice(m_options.gpu);
		m_pDeviceContext->SetPathSettings(m_options.paths);
		m_pDeviceContext->Init();
		if (m_options.requireDebugMessenger && !m_pDeviceContext->DebugUtilsActive())
			throw std::runtime_error("Vulkan debug messenger is required for the smoke test");
		m_pSwapchain = std::make_shared<Swapchain>(m_pDeviceContext);
		m_pSwapchain->SetVsync(m_options.vsync);
		m_pSwapchain->Init();

		m_pRenderer = std::make_unique<Renderer>(
		    m_pDeviceContext, m_pWindow, m_pSwapchain, m_assets, m_resources, m_workers);
		m_pRenderer->SetClusterCheck(m_options.clusterCheck);
		m_pRenderer->SetMeshletCheck(m_options.meshletCheck);
		m_pRenderer->SetRayCheck(m_options.rayCheck);
		m_pRenderer->SetAmbientOcclusion(
		    m_options.ambientOcclusion.value_or(!m_pDeviceContext->IsCpu()));
		m_pRenderer->SetFineOcclusion(m_options.fineOcclusion);
		m_pRenderer->SetCinematicHair(m_options.cinematicHair);
		m_pRenderer->SetFineSmoke(m_options.fineSmoke);
		m_pRenderer->SetFineWater(m_options.fineWater);
		m_pRenderer->SetMotionBlur(m_options.motionBlur);
		m_pRenderer->SetPlants(m_options.plants);
		m_pRenderer->SetProbeUpdates(m_options.probeUpdates);
		m_pRenderer->SetOneStepProbes(m_options.oneStepProbes);
		m_pRenderer->SetLightShafts(m_options.lightShafts);
		m_pRenderer->SetReduceFlashing(m_options.reduceFlashing);
		m_pRenderer->SetBloom(m_options.bloom);
		m_pRenderer->SetDrawEveryFrame(m_options.drawEveryFrame);
		m_pRenderer->SetPipelineDirectory(m_options.pipelineDirectory);
		m_pRenderer->SetMeshletPoolSlots(m_options.meshletPoolSlots);
		m_pRenderer->SetGeometryBudget(WithinMemory(m_options.geometryBudget));
		m_pRenderer->SetTextureBudget(WithinMemory(m_options.textureBudget));
		m_pRenderer->Init();

		m_pImGuiRenderer = std::make_unique<ImGuiRenderer>(m_pDeviceContext, m_assets);
		m_pImGuiRenderer->Init(
		    m_pWindow->GetGLFWWindow(), m_pRenderer->GetOutputFormat(),
		    m_pRenderer->GetUiStencilFormat(), Renderer::kFramesInFlight);
		m_pRenderer->SetOutputFormatChanged(
		    [this](VkFormat format)
		    {
			    m_pImGuiRenderer->SetColorFormat(
			        format, m_pRenderer->GetUiStencilFormat(), Renderer::kFramesInFlight);
		    });
	}


	void Finish() override
	{
		if (m_pRenderer)
			m_pRenderer->Finish();
	}


	GLFWwindow *GetGLFWWindow() const override
	{
		return m_pWindow ? m_pWindow->GetGLFWWindow() : nullptr;
	}


	ImFont *ConsoleFace() const override
	{
		return m_pImGuiRenderer ? m_pImGuiRenderer->MonoFace() : nullptr;
	}


	void BeginUi() override
	{
		ImGui_ImplVulkan_NewFrame();
		ImGui_ImplGlfw_NewFrame();
		ImGui::NewFrame();
	}


	void EndUi() override
	{
		ImGui::Render();
	}


	void WaitForFrame() override
	{
		m_pRenderer->WaitForFrame();
	}


	bool Render(
	    const Scene::Scene &scene, const DebugDraw &debugDraw, const Overlay &overlay,
	    std::span<const ScreenSource> screens, double presentationTime) override
	{
		return m_pRenderer->Render(scene, debugDraw, overlay, screens, presentationTime);
	}


	void SetExposure(float value, float share) override
	{
		m_pRenderer->SetExposure(value, share);
	}


	bool PrefetchScene(const Scene::Scene &scene) override
	{
		return m_pRenderer->PrefetchScene(scene);
	}


	void FillProbes() override
	{
		m_pRenderer->FillProbes();
	}


	bool Streaming() const override
	{
		return m_pRenderer->Streaming();
	}


	std::optional<std::uint32_t> DrawnLevel(entt::entity entity) const override
	{
		return m_pRenderer->DrawnLevel(entity);
	}


	std::vector<Math::DSphere> DrawnBounds(entt::entity entity) const override
	{
		return m_pRenderer->DrawnBounds(entity);
	}


	std::vector<Scene::ScreenHandle> SeenScreens() const override
	{
		return m_pRenderer->SeenScreens();
	}


	std::size_t ReloadChangedPrograms() override
	{
		return m_pRenderer->ReloadChangedPrograms();
	}


	void SetFade(const glm::vec3 &color, float amount) override
	{
		m_pRenderer->SetFade(color, std::clamp(amount, 0.0f, 1.0f));
	}


	void SetLetterbox(float share) override
	{
		m_pRenderer->SetLetterbox(share);
	}


	void SetSequenceGrade(std::string_view lut, float strength, float weight) override
	{
		m_pRenderer->SetSequenceGrade(lut, strength, weight);
	}


	void SetDepthOfField(float focus, float fNumber, float amount) override
	{
		m_pRenderer->SetDepthOfField(focus, fNumber, amount);
	}


	void SetDebugView(DebugView view) override
	{
		m_pRenderer->SetDebugView(view);
	}


	DebugView GetDebugView() const override
	{
		return m_pRenderer->GetDebugView();
	}


	void SetCosts(const CostMarks &marks, std::optional<glm::vec2> pointer) override
	{
		m_pRenderer->SetCosts(marks, pointer);
	}


	std::optional<CostAtPointer> CostUnderPointer() const override
	{
		return m_pRenderer->CostUnderPointer();
	}


	std::vector<TextureUse> TextureUses() const override
	{
		return m_pRenderer->TextureUses();
	}


	SceneCosts MeasureScene(const Scene::Scene &scene) const override
	{
		return m_pRenderer->MeasureScene(scene);
	}


	void SetAmbientOcclusion(bool enabled) override
	{
		m_pRenderer->SetAmbientOcclusion(enabled);
	}


	bool GetAmbientOcclusion() const override
	{
		return m_pRenderer->GetAmbientOcclusion();
	}


	void SetCinematicHair(bool enabled) override
	{
		m_pRenderer->SetCinematicHair(enabled);
	}


	bool GetCinematicHair() const override
	{
		return m_pRenderer->GetCinematicHair();
	}


	void SetFineOcclusion(bool enabled) override
	{
		m_pRenderer->SetFineOcclusion(enabled);
	}


	bool GetFineOcclusion() const override
	{
		return m_pRenderer->GetFineOcclusion();
	}


	void SetFineWater(bool enabled) override
	{
		m_pRenderer->SetFineWater(enabled);
	}


	bool GetFineWater() const override
	{
		return m_pRenderer->GetFineWater();
	}


	void SetFineSmoke(bool enabled) override
	{
		m_pRenderer->SetFineSmoke(enabled);
	}


	bool GetFineSmoke() const override
	{
		return m_pRenderer->GetFineSmoke();
	}


	void SetMotionBlur(bool enabled) override
	{
		m_pRenderer->SetMotionBlur(enabled);
	}


	bool GetMotionBlur() const override
	{
		return m_pRenderer->GetMotionBlur();
	}


	void SetPlants(PlantDetail detail) override
	{
		m_pRenderer->SetPlants(detail);
	}


	PlantDetail GetPlants() const override
	{
		return m_pRenderer->GetPlants();
	}


	void SetProbeUpdates(ProbeUpdates level) override
	{
		m_pRenderer->SetProbeUpdates(level);
	}


	ProbeUpdates GetProbeUpdates() const override
	{
		return m_pRenderer->GetProbeUpdates();
	}


	void SetLightShafts(LightShafts level) override
	{
		m_pRenderer->SetLightShafts(level);
	}


	LightShafts GetLightShafts() const override
	{
		return m_pRenderer->GetLightShafts();
	}


	void SetReduceFlashing(bool enabled) override
	{
		m_pRenderer->SetReduceFlashing(enabled);
	}


	bool GetReduceFlashing() const override
	{
		return m_pRenderer->GetReduceFlashing();
	}


	void SetBloom(float strength) override
	{
		m_pRenderer->SetBloom(strength);
	}


	float GetBloom() const override
	{
		return m_pRenderer->GetBloom();
	}


	void SetRipples(const Ripples &ripples) override
	{
		m_pRenderer->SetRipples(ripples);
	}


	Ripples GetRipples() const override
	{
		return m_pRenderer->GetRipples();
	}


	void SetSwell(const SwellScale &swell) override
	{
		m_pRenderer->SetSwell(swell);
	}


	SwellScale GetSwell() const override
	{
		return m_pRenderer->GetSwell();
	}


	void SetLodThreshold(float pixels) override
	{
		m_pRenderer->SetLodThreshold(pixels);
	}


	float GetLodThreshold() const override
	{
		return m_pRenderer->GetLodThreshold();
	}


	void SetOcclusionCulling(bool enabled) override
	{
		m_pRenderer->SetOcclusionCulling(enabled);
	}


	bool GetOcclusionCulling() const override
	{
		return m_pRenderer->GetOcclusionCulling();
	}


	void HoldCulling(bool held) override
	{
		m_pRenderer->HoldCulling(held);
	}


	std::optional<HeldCulling> CullingHeldFrom() const override
	{
		return m_pRenderer->CullingHeldFrom();
	}


	void SetStillsByGpu(bool enabled) override
	{
		m_pRenderer->SetStillsByGpu(enabled);
	}


	bool GetStillsByGpu() const override
	{
		return m_pRenderer->GetStillsByGpu();
	}


	void SetFadeInSeconds(float seconds) override
	{
		m_pRenderer->SetFadeInSeconds(seconds);
	}


	float GetFadeInSeconds() const override
	{
		return m_pRenderer->GetFadeInSeconds();
	}


	RenderPaths PathsFor(const PathSettings &settings) const override
	{
		return ChoosePaths(m_pDeviceContext->Capabilities(), settings);
	}


	RenderPaths Paths() const override
	{
		return m_pRenderer->Paths();
	}


	void SetPaths(const PathSettings &settings) override
	{
		m_pRenderer->SetPaths(PathsFor(settings));
	}


	void SetTextureBudget(std::uint64_t bytes) override
	{
		m_pRenderer->SetTextureBudget(WithinMemory(bytes));
	}


	void SetVsync(Vsync vsync) override
	{
		m_pSwapchain->SetVsync(vsync);
	}


	void SetFullscreen(bool fullscreen) override
	{
		m_pWindow->SetFullscreen(fullscreen);
	}


	DisplayState GetDisplayState() const override
	{
		return {
		    .vsync = m_pSwapchain->GetVsync(),
		    .vsyncOffered = m_pSwapchain->OfferedVsync(),
		    .fullscreen = m_pWindow->IsFullscreen(),
		    .canFullscreen = !m_pWindow->IsOffscreen() && glfwGetPrimaryMonitor() != nullptr,
		    .deviceMemory = m_pDeviceContext->LocalMemory(),
		    .geometryBudget = m_pRenderer->GeometryBudget(),
		    .textureBudget = m_pRenderer->TextureBudget()};
	}


	const FrameStats &GetFrameStats() const override
	{
		return m_pRenderer->GetFrameStats();
	}


	const std::vector<PassTiming> &GetPassTimings() const override
	{
		return m_pRenderer->GetPassTimings();
	}


	std::uint64_t GetMeasuredFrames() const override
	{
		return m_pRenderer->GetMeasuredFrames();
	}


	void ResetPassTimings() override
	{
		m_pRenderer->ResetPassTimings();
	}


	const ClusterCheckTotals &GetClusterChecks() const override
	{
		return m_pRenderer->GetClusterChecks();
	}


	const MeshletCheckTotals &GetMeshletChecks() const override
	{
		return m_pRenderer->GetMeshletChecks();
	}


	const RayCheckTotals &GetRayChecks() const override
	{
		return m_pRenderer->GetRayChecks();
	}


	void RequestScreenshot(const std::filesystem::path &path, std::uint32_t width) override
	{
		m_pRenderer->RequestScreenshot({path, width});
	}


	bool ScreenshotRequested() const override
	{
		return m_pRenderer->ScreenshotRequested();
	}


	std::size_t ScreenshotsFailed() const override
	{
		return m_pRenderer ? m_pRenderer->ScreenshotsFailed() : 0;
	}


	void SetSample(const FrameSample &sample) override
	{
		m_pRenderer->SetSample(sample);
	}


	std::vector<std::string_view> SampleWants(bool wait) override
	{
		return m_pRenderer->SampleWants(wait);
	}


	void KeepSample() override
	{
		m_pRenderer->KeepSample();
	}


	std::optional<TakenSample> TakeSample(bool all) override
	{
		return m_pRenderer->TakeSample(all);
	}


	void SkipFrame(const Scene::Scene &scene, double presentationTime) override
	{
		m_pRenderer->SkipFrame(scene, presentationTime);
	}


	const std::string &DeviceName() const override
	{
		return m_pDeviceContext->GetDeviceName();
	}


	std::uint32_t FrameWidth() const override
	{
		return m_pSwapchain->GetExtents().width;
	}


	std::uint32_t FrameHeight() const override
	{
		return m_pSwapchain->GetExtents().height;
	}

  private:
	// A budget asked for, no more than the device has; 0, for the default, stays.
	std::uint64_t WithinMemory(std::uint64_t budget) const
	{
		return std::min(budget, m_pDeviceContext->LocalMemory());
	}


	const Vfs::FileSystem &m_assets;
	Resource::ResourceManager &m_resources;
	Jobs::WorkerPool &m_workers;
	RendererOptions m_options;

	// Shared where the backend hands one object to several of its neighbours: the device context to
	// all of them, the window to the device context and the renderer. In the order Init makes them,
	// so each is freed before what it was made on: the UI, the renderer, the swapchain, the device
	// and its surface, then the window.
	std::shared_ptr<Window> m_pWindow;
	std::shared_ptr<DeviceContext> m_pDeviceContext;
	std::shared_ptr<Swapchain> m_pSwapchain;
	std::unique_ptr<Renderer> m_pRenderer;
	std::unique_ptr<ImGuiRenderer> m_pImGuiRenderer;
};
} // namespace


std::unique_ptr<IRenderer> CreateRenderer(
    const Vfs::FileSystem &assets, Resource::ResourceManager &resources, Jobs::WorkerPool &workers,
    RendererOptions options)
{
	return std::make_unique<VulkanRenderer>(assets, resources, workers, std::move(options));
}
} // namespace Jettison::Render
