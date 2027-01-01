// What the renderer does when a swapchain is out of date, changes its format or loses its device, on a
// surface with no display (DeviceFixture.h). This binary's own vkAcquireNextImageKHR,
// vkQueuePresentKHR, vkCreateSwapchainKHR, vkGetPhysicalDeviceSurfaceFormatsKHR and vkAllocateMemory
// stand in front of the loader's, as InjectedResultTests.cpp's do.

#include <GLFW/glfw3.h>
#include <doctest/doctest.h>

#include <dlfcn.h>
#include <imgui.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <format>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

#include <jettison/test/Checks.h>
#include <jettison/test/LogCapture.h>

#include "Stage.h"
#include "vulkan/TextureUpload.h"

namespace
{
// What the next acquires say, so many of them, the image taken where it is a success of a kind.
VkResult acquireSays = VK_SUCCESS;
int acquiresSaying = 0;

// What the next present says once it is done.
VkResult presentSays = VK_SUCCESS;

int acquires = 0;
int swapchains = 0;
int presents = 0;

// The surface offers no format that encodes sRGB.
bool hideSrgb = false;

// No memory is to be had.
bool refuseMemory = false;


template <typename Function> Function Next(const char *name)
{
	return reinterpret_cast<Function>(dlsym(RTLD_NEXT, name));
}
} // namespace


extern "C" VKAPI_ATTR VkResult VKAPI_CALL vkAcquireNextImageKHR(
    VkDevice device, VkSwapchainKHR swapchain, uint64_t timeout, VkSemaphore semaphore, VkFence fence,
    uint32_t *pImageIndex)
{
	static const auto next = Next<PFN_vkAcquireNextImageKHR>("vkAcquireNextImageKHR");
	++acquires;
	const VkResult said = acquiresSaying > 0 ? acquireSays : VK_SUCCESS;
	if (acquiresSaying > 0)
		--acquiresSaying;
	if (said < 0)
		return said;
	const VkResult acquired = next(device, swapchain, timeout, semaphore, fence, pImageIndex);
	return acquired == VK_SUCCESS ? said : acquired;
}


extern "C" VKAPI_ATTR VkResult VKAPI_CALL
vkQueuePresentKHR(VkQueue queue, const VkPresentInfoKHR *pPresentInfo)
{
	static const auto next = Next<PFN_vkQueuePresentKHR>("vkQueuePresentKHR");
	++presents;
	const VkResult presented = next(queue, pPresentInfo);
	const VkResult said = std::exchange(presentSays, VK_SUCCESS);
	return presented == VK_SUCCESS ? said : presented;
}


extern "C" VKAPI_ATTR VkResult VKAPI_CALL vkCreateSwapchainKHR(
    VkDevice device, const VkSwapchainCreateInfoKHR *pCreateInfo,
    const VkAllocationCallbacks *pAllocator, VkSwapchainKHR *pSwapchain)
{
	static const auto next = Next<PFN_vkCreateSwapchainKHR>("vkCreateSwapchainKHR");
	++swapchains;
	return next(device, pCreateInfo, pAllocator, pSwapchain);
}


extern "C" VKAPI_ATTR VkResult VKAPI_CALL vkGetPhysicalDeviceSurfaceFormatsKHR(
    VkPhysicalDevice physicalDevice, VkSurfaceKHR surface, uint32_t *pSurfaceFormatCount,
    VkSurfaceFormatKHR *pSurfaceFormats)
{
	static const auto next =
	    Next<PFN_vkGetPhysicalDeviceSurfaceFormatsKHR>("vkGetPhysicalDeviceSurfaceFormatsKHR");
	const VkResult result = next(physicalDevice, surface, pSurfaceFormatCount, pSurfaceFormats);
	if (hideSrgb && pSurfaceFormats != nullptr)
		for (uint32_t index = 0; index < *pSurfaceFormatCount; ++index)
		{
			VkFormat &format = pSurfaceFormats[index].format;
			if (format == VK_FORMAT_B8G8R8A8_SRGB)
				format = VK_FORMAT_B8G8R8A8_UNORM;
			else if (format == VK_FORMAT_R8G8B8A8_SRGB)
				format = VK_FORMAT_R8G8B8A8_UNORM;
		}
	return result;
}


extern "C" VKAPI_ATTR VkResult VKAPI_CALL vkAllocateMemory(
    VkDevice device, const VkMemoryAllocateInfo *pAllocateInfo, const VkAllocationCallbacks *pAllocator,
    VkDeviceMemory *pMemory)
{
	static const auto next = Next<PFN_vkAllocateMemory>("vkAllocateMemory");
	return refuseMemory ? VK_ERROR_OUT_OF_DEVICE_MEMORY
	                    : next(device, pAllocateInfo, pAllocator, pMemory);
}

using namespace Jettison;
using namespace Jettison::Render;


namespace
{
constexpr const char *kLosing = "Lost device: the call JETTISON_LOSE_AT names loses it";
constexpr const char *kLoseAt = "JETTISON_LOSE_AT";

RendererOptions SmallWindow(bool everyFrame = true)
{
	RendererOptions options;
	options.windowWidth = 128;
	options.windowHeight = 72;
	options.drawEveryFrame = everyFrame;
	return options;
}


void AcquiresSay(VkResult result, int count)
{
	acquireSays = result;
	acquiresSaying = count;
	acquires = 0;
	swapchains = 0;
	presents = 0;
}


// A frame of the stage's, and whether it says the swapchain was made again.
bool Frame(Stage &stage)
{
	stage.pRenderer->BeginUi();
	stage.pRenderer->EndUi();
	return stage.pRenderer->Render(stage.scene, {}, stage.frameUi, {}, stage.seconds);
}
} // namespace


TEST_CASE("Swapchain: one out of date is made again until the frame is drawn, and no more than 8 times")
{
	Stage stage{SmallWindow(), Stage::kLoaded, true};
	if (!stage.pRenderer)
		return;
	AcquiresSay(VK_SUCCESS, 0);
	CHECK_FALSE(Frame(stage));
	CHECK(swapchains == 0);
	CHECK(presents == 1);

	AcquiresSay(VK_ERROR_OUT_OF_DATE_KHR, 2);
	CHECK(Frame(stage));
	CHECK(swapchains == 2);
	CHECK(presents == 1);

	AcquiresSay(VK_ERROR_OUT_OF_DATE_KHR, 8);
	CHECK(Frame(stage));
	CHECK(swapchains == 8);
	CHECK(presents == 1);

	AcquiresSay(VK_ERROR_OUT_OF_DATE_KHR, 9);
	CHECK_THROWS_WITH_AS(
	    Frame(stage), "the swapchain was still out of date after 8 recreates", std::runtime_error);
	CHECK(swapchains == 8);
	CHECK(presents == 0);

	// Nothing was queued, so the next frame is drawn as any other.
	AcquiresSay(VK_SUCCESS, 0);
	CHECK_FALSE(Frame(stage));
	CHECK(presents == 1);
}


TEST_CASE("Swapchain: where a frame may be skipped, one out of date twice is, and the next is drawn")
{
	Vfs::FileSystem files;
	files.AddMount({"assets", JETTISON_ENGINE_ASSET_DIR, false});
	Jobs::IoWorker worker;
	Jobs::WorkerPool workers{2};
	Resource::ResourceManager resources{files, worker, {.hotReload = false}};
	Scene::Scene scene{&resources};
	scene.Registry().storage<Scene::HiddenComponent>();
	const std::unique_ptr<IRenderer> pRenderer =
	    OffscreenRenderer(files, resources, workers, SmallWindow(), false, true);
	if (!pRenderer)
		return;
	const auto frame = [&]
	{
		pRenderer->BeginUi();
		pRenderer->EndUi();
		return pRenderer->Render(scene, {}, {}, {}, 0.0);
	};
	AcquiresSay(VK_ERROR_OUT_OF_DATE_KHR, 1);
	CHECK(frame());
	CHECK(swapchains == 1);
	CHECK(presents == 1);
	AcquiresSay(VK_ERROR_OUT_OF_DATE_KHR, 2);
	CHECK(frame());
	CHECK(swapchains == 1);
	CHECK(presents == 0);
	CHECK_FALSE(frame());
	CHECK(presents == 1);
}


TEST_CASE("Swapchain: an image acquired or presented as suboptimal is drawn to, and nothing made again")
{
	Stage stage{SmallWindow(), Stage::kLoaded, true};
	if (!stage.pRenderer)
		return;
	AcquiresSay(VK_SUBOPTIMAL_KHR, 1);
	CHECK_FALSE(Frame(stage));
	CHECK(presents == 1);
	presentSays = VK_SUBOPTIMAL_KHR;
	CHECK_FALSE(Frame(stage));
	CHECK(presents == 2);
	CHECK(swapchains == 0);

	// Found out of date by the present, it is made again behind the frame.
	presentSays = VK_ERROR_OUT_OF_DATE_KHR;
	CHECK(Frame(stage));
	CHECK(presents == 3);
	CHECK(swapchains == 1);
	CHECK_FALSE(Frame(stage));
	CHECK(presents == 4);
}


TEST_CASE("Swapchain: the image waited for before a frame is the one it draws to, and the only one")
{
	const Test::LogCapture warnings{{}, Core::Severity::Warning};
	Stage stage{SmallWindow(), Stage::kLoaded, true};
	if (!stage.pRenderer)
		return;
	AcquiresSay(VK_SUCCESS, 0);

	// Asked twice before it is drawn to, it is held: a second acquire would signal the slot's
	// semaphore again.
	stage.pRenderer->WaitForFrame();
	stage.pRenderer->WaitForFrame();
	CHECK(acquires == 1);
	CHECK(presents == 0);
	CHECK_FALSE(Frame(stage));
	CHECK(acquires == 1);
	CHECK(presents == 1);

	// A frame that nobody waited for waits itself.
	CHECK_FALSE(Frame(stage));
	CHECK(acquires == 2);
	CHECK(presents == 2);

	// Out of date as it is waited for, it is made again by the frame, which says so.
	AcquiresSay(VK_ERROR_OUT_OF_DATE_KHR, 1);
	stage.pRenderer->WaitForFrame();
	CHECK(swapchains == 0);
	CHECK(Frame(stage));
	CHECK(acquires == 2);
	CHECK(swapchains == 1);
	CHECK(presents == 1);

	// The window resized, or the vsync changed, with an image held: the frame is drawn to it, and the
	// swapchain made again behind it.
	const auto changedWhileHeld = [&](const auto &change)
	{
		AcquiresSay(VK_SUCCESS, 0);
		stage.pRenderer->WaitForFrame();
		change();
		CHECK(Frame(stage));
		CHECK(acquires == 1);
		CHECK(swapchains == 1);
		CHECK(presents == 1);
		stage.pRenderer->WaitForFrame();
		CHECK_FALSE(Frame(stage));
		CHECK(acquires == 2);
		CHECK(presents == 2);
	};
	changedWhileHeld([&] { glfwSetWindowSize(stage.pRenderer->GetGLFWWindow(), 96, 64); });
	CHECK(stage.pRenderer->FrameWidth() == 96);
	const DisplayState display = stage.pRenderer->GetDisplayState();
	const auto other =
	    std::ranges::find_if(display.vsyncOffered, [&](Vsync vsync) { return vsync != display.vsync; });
	if (other != display.vsyncOffered.end())
		changedWhileHeld([&] { stage.pRenderer->SetVsync(*other); });

	// The window divided between two cameras, whose targets are made again, and whole again.
	entt::registry &registry = stage.scene.Registry();
	const entt::entity second = registry.create();
	registry.emplace<Scene::CameraComponent>(second, registry.get<Scene::CameraComponent>(stage.camera))
	    .active = false;
	for (const bool halves : {true, false})
	{
		stage.pRenderer->WaitForFrame();
		if (halves)
			registry.emplace<Scene::HalfCameraComponent>(second);
		else
			registry.remove<Scene::HalfCameraComponent>(second);
		for (int frame = 0; frame < 4; ++frame)
		{
			CHECK_FALSE(Frame(stage));
			stage.pRenderer->WaitForFrame();
		}
		CHECK(stage.pRenderer->GetFrameStats().otherViews == (halves ? 1 : 0));
	}

	// Gone with an image held.
	stage.pRenderer.reset();
	CHECK(warnings.Messages().empty());
}


TEST_CASE("Swapchain: a frame waited for shows, to the bit, what one that waits itself does")
{
	std::array<TextureData, 2> shots;
	for (const bool before : {false, true})
	{
		// Offscreen, as the runs by a fixed step are.
		Stage stage{SmallWindow(), Stage::kLoaded};
		if (!stage.pRenderer)
			return;
		for (int frame = 0; frame < Stage::kSettled; ++frame)
		{
			stage.scene.Registry().get<Scene::CameraComponent>(stage.camera).position.x += 0.02;
			if (before)
				stage.pRenderer->WaitForFrame();
			stage.Frames(1);
		}
		if (before)
			stage.pRenderer->WaitForFrame();
		shots.at(before ? 1 : 0) = stage.Shot();
	}
	CHECK(Difference(shots[0], shots[1]) == 0);
}


TEST_CASE("Swapchain: one of another format when made again shows what one made with that format does")
{
	// Over the scene the UI's square, half let through, and the dev tools' square and text.
	const auto shot = [](Stage &stage)
	{
		constexpr std::array<std::uint8_t, 4> kColour{100, 40, 20, 128};
		constexpr std::array<std::uint32_t, 6> kIndices{0, 1, 2, 0, 2, 3};
		stage.frameUi.Clear();
		stage.frameUi.Draw(
		    std::array<OverlayVertex, 4>{
		        {{{0.0f, 0.0f}, kColour, {0.0f, 0.0f}},
		         {{24.0f, 0.0f}, kColour, {1.0f, 0.0f}},
		         {{24.0f, 24.0f}, kColour, {1.0f, 1.0f}},
		         {{0.0f, 24.0f}, kColour, {0.0f, 1.0f}}}},
		    kIndices, {52.0f, 24.0f}, kNoOverlayTexture);
		stage.pRenderer->RequestScreenshot(stage.Path("shot.png"));
		stage.pRenderer->BeginUi();
		ImDrawList &devTools = *ImGui::GetForegroundDrawList();
		devTools.AddRectFilled({0.0f, 0.0f}, {16.0f, 16.0f}, IM_COL32(30, 90, 200, 255));
		devTools.AddText({2.0f, 20.0f}, IM_COL32(200, 200, 200, 255), "text");
		stage.pRenderer->EndUi();
		(void)stage.pRenderer->Render(stage.scene, {}, stage.frameUi, {}, stage.seconds);
		stage.pRenderer->Finish();
		return DecodeImageTopLevel(Core::ReadFile(stage.Path("shot.png")), false, "shot.png");
	};
	std::optional<TextureData> plain;
	{
		hideSrgb = true;
		Stage stage{SmallWindow(), Stage::kLoaded, true};
		hideSrgb = false;
		if (!stage.pRenderer)
			return;
		plain = shot(stage);
	}
	Stage stage{SmallWindow(), Stage::kLoaded, true};
	const TextureData before = shot(stage);
	CHECK(Channel(before, 8, 8, 2) == 200);

	// The two blend in other spaces, so they are not alike under what is let through.
	CHECK(Difference(before, *plain) > 1);

	hideSrgb = true;
	AcquiresSay(VK_ERROR_OUT_OF_DATE_KHR, 1);
	const TextureData changed = shot(stage);
	const TextureData after = shot(stage);
	hideSrgb = false;
	CHECK(swapchains == 1);
	AcquiresSay(VK_ERROR_OUT_OF_DATE_KHR, 1);
	const TextureData back = shot(stage);
	CHECK(swapchains == 1);
	CHECK(Difference(changed, *plain) == 0);
	CHECK(Difference(after, *plain) == 0);
	CHECK(Difference(back, before) == 0);
}


TEST_CASE("Memory: a swapchain made again with none left ends the frame, and all is freed")
{
	Stage stage{SmallWindow(), Stage::kLoaded, true};
	if (!stage.pRenderer)
		return;
	AcquiresSay(VK_ERROR_OUT_OF_DATE_KHR, 1);
	refuseMemory = true;
	std::string why;
	try
	{
		(void)Frame(stage);
	}
	catch (const std::runtime_error &error)
	{
		why = error.what();
	}
	refuseMemory = false;
	CAPTURE(why);
	CHECK(why.starts_with("failed to create image '"));
	CHECK(presents == 0);

	// The device's allocator says what is left as it goes, and asserts there is nothing.
	stage.pRenderer.reset();
}


TEST_CASE(
    "Memory: a buffer and a texture there is none for throw, naming themselves, and leave nothing")
{
	const TestDevice device;
	if (!device.context)
	{
		MESSAGE("no Vulkan device, not run: " << device.why);
		return;
	}
	const std::uint32_t before = device.context->LiveAllocations();
	const std::array<std::uint8_t, 64> data{};
	TextureData texture;
	texture.width = 4;
	texture.height = 4;
	texture.format = TextureFormat::Rgba8Unorm;
	texture.bytes.assign(std::size_t{4} * 4 * 4, std::byte{255});
	texture.levels.push_back({4, 4, 0, texture.bytes.size()});
	Image image;
	Owned<VkImageView> view;
	refuseMemory = true;
	CHECK_THROWS_WITH_AS(
	    device.context->CreateDeviceBuffer(
	        data.data(), data.size(), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, "refused"),
	    "failed to create buffer 'refused-staging'", std::runtime_error);
	CHECK_THROWS_AS(
	    UploadTexture(*device.context, texture, "refused", image, view), std::runtime_error);
	refuseMemory = false;
	CHECK(view == VK_NULL_HANDLE);
	CHECK(device.context->LiveAllocations() == before);
	UploadTexture(*device.context, texture, "kept", image, view);
	CHECK(view != VK_NULL_HANDLE);
	device.context->Finish();
}


// What the case below runs, by itself: it aborts.
TEST_CASE(kLosing *doctest::skip())
{
	const char *at = std::getenv(kLoseAt);
	REQUIRE(at != nullptr);
	Stage stage{SmallWindow(), Stage::kLoaded, true};
	REQUIRE(stage.pRenderer);
	// The abort's own action, not doctest's handler, which allocates inside the signal.
	std::signal(SIGABRT, SIG_DFL);
	if (std::string_view{at} == "acquire")
		AcquiresSay(VK_ERROR_DEVICE_LOST, 1);
	else
		presentSays = VK_ERROR_DEVICE_LOST;
	(void)Frame(stage);
}


TEST_CASE(
    "Swapchain: a device lost at an acquire or a present says what its driver knows and stops the run")
{
	if (const TestDevice device; !device.context)
	{
		MESSAGE("no Vulkan device, not run: " << device.why);
		return;
	}
	for (const char *at : {"acquire", "present"})
	{
		CAPTURE(at);
		const std::string command = std::format(
		    "ulimit -c 0; {}={} exec /proc/{}/exe --no-skip --test-case='{}' 2>&1", kLoseAt, at,
		    getpid(), kLosing);
		FILE *pRun = popen(command.c_str(), "r");
		REQUIRE(pRun != nullptr);
		std::string said;
		std::array<char, 256> part{};
		while (std::fgets(part.data(), part.size(), pRun) != nullptr)
			said += part.data();
		const int status = pclose(pRun);
		CAPTURE(said);
		CHECK(WIFSIGNALED(status));
		CHECK(WTERMSIG(status) == SIGABRT);
		CHECK(Test::Contains(said, "VkResult = -4"));
		CHECK((Test::Contains(said, "device fault") || Test::Contains(said, "the device was lost")));
	}
}
