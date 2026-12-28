#pragma once

#include <vulkan/vulkan.h>

#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

#include "vulkan/DeviceContext.h"
#include "vulkan/Owned.h"
#include "vulkan/PipelineCache.h"
#include <jettison/render/FrameData.h>

namespace Jettison::Scene
{
struct SkyComponent;
}

namespace Jettison::Render
{
// The sky as sky.glsl takes it. The stars sit on a shell of an integer lattice half a cell thick,
// which holds 2 pi r^2 of them at radius r, so r is sqrt(count / 2 pi); a star is drawn no wider
// than 0.06 / r radians, which keeps every star a direction can see in the eight cells around it.
GpuSky PackSky(const Scene::SkyComponent &sky);

// One body in the environment's capture, std140: sky.frag's CaptureBody. The capture draws no mesh,
// so the body's surface is a sphere of one albedo, lit by the sun through its air.
struct GpuCaptureBody
{
	GpuBody body{};

	// rgb: the surface's albedo, linear.
	glm::vec4 albedo{0.0f};
};
static_assert(sizeof(GpuCaptureBody) == 128);

// What lights the capture besides the sky: the sun, and the nearest kCaptureBodies bodies about the
// camera, in render space at the moment of the bake, furthest first so the nearer are drawn over them.
struct CaptureLight
{
	// xyz: towards the sun, w: 1 when there is one.
	glm::vec4 sunDirection{0.0f};

	// rgb: the sun's irradiance, w: its angular radius in radians.
	glm::vec4 sunLight{0.0f};
	std::vector<GpuCaptureBody> bodies;
};

// sky.frag's CaptureSky, std140.
inline constexpr std::uint32_t kCaptureBodies = 8;
struct GpuCapture
{
	GpuSky sky{};
	alignas(16) glm::vec4 sunDirection{0.0f};
	alignas(16) glm::vec4 sunLight{0.0f};

	// x: the bodies.
	alignas(16) glm::uvec4 counts{0u};
	GpuCaptureBody bodies[kCaptureBodies]{};
};
static_assert(sizeof(GpuCapture) == 80 + 48 + kCaptureBodies * 128);

// Whether what lights the capture has changed since it was baked: moved by more than a texel of it
// shows, a body's direction or the sun's by more than a hundredth of a radian (a texel of the
// 128-square capture is 0.016), a body's size on the sky by more than 2%, or a body come or gone (the
// platform in low orbit turns a degree against the planet in fifteen seconds); or changed in what the
// bake reads where it stands, the sun's irradiance or size, or a body's albedo, air or rings.
bool CaptureMoved(const CaptureLight &baked, const CaptureLight &now);

// The image-based lighting of a scene (docs/rendering.md, "The frame"): the sky captured
// into a cube map and prefiltered for the metallic-roughness BRDF, and the split sum's lookup
// table, which depends on the BRDF alone and is made once, as is pre-integrated skin's.
//
// A bake renders the sky's six faces with sky_capture, with the bodies about the camera
// over it as lit spheres with their air and rings (so a vehicle reflects the planet it is over, and
// its night side is lit by the planet's day side), builds the capture's mip chain, then renders
// prefilter_specular into every level of the specular cube (roughness 0 to 1, one level each) and
// prefilter_irradiance into the irradiance cube. It is a one-off on the graphics queue, as a texture
// upload is, not a node of the frame's pass list, and like an upload it waits for the queue: when
// Bake returns, no submission reads the cubes it replaced, and they are freed on the spot. The
// caller rewrites whatever descriptor sets named them, which no submission reads either.
//
// Destroyed once no frame in flight samples it: its owner (Renderer) waits for the device first.
class Environment
{
  public:
	static constexpr VkFormat kCubeFormat = VK_FORMAT_R16G16B16A16_SFLOAT;
	// The split sum's scale and bias, and the sheen's albedo; the fourth channel is unused, since a
	// three-channel half-float colour target is not one a device has to support.
	static constexpr VkFormat kBrdfLutFormat = VK_FORMAT_R16G16B16A16_SFLOAT;

	// Kept small for lavapipe, where the gate bakes twice a scene, though the bake is not yet timed:
	// the sky's glow is smooth at these sizes, and the stars, which are not, are averaged away by
	// every level above the first.
	static constexpr std::uint32_t kCaptureSize = 128;
	static constexpr std::uint32_t kSpecularSize = 128;
	static constexpr std::uint32_t kSpecularLevels = 6;
	static constexpr std::uint32_t kIrradianceSize = 32;
	static constexpr std::uint32_t kBrdfLutSize = 128;

	// Pre-integrated skin's diffusion by n.l and curvature, by colour (skin_lut.frag), in the split
	// sum's format: smooth in both, so a small table holds it.
	static constexpr std::uint32_t kSkinLutSize = 64;

	Environment(std::shared_ptr<DeviceContext> pDeviceContext, PipelineCache &pipelines);

	Environment(const Environment &) = delete;

	Environment &operator=(const Environment &) = delete;

	// The sampler, the bake's layouts and pipelines, the lookup table, and a black environment, so
	// there is always one to bind. A bake program missing from the asset tree throws here.
	void Init();

	// Replaces the environment with the sky's and the bodies', or with black for no sky. Throws
	// std::invalid_argument for more than kCaptureBodies bodies.
	void Bake(const Scene::SkyComponent *pSky, const CaptureLight &light = {});

	// What a reload of its programs changed (ProgramsRebuilt): a lookup table, baked again, whose view
	// the sets that name it have to be given; and the programs the cubes are baked with, so they are
	// due a bake.
	struct Rebuilt
	{
		bool tables{false};
		bool cubes{false};
	};

	// After the pipeline cache built these programs again (PipelineCache::ReloadChanged), which left
	// the device idle where it replaced a bake's pipeline: bakes again the lookup tables whose programs
	// are among them, at once, as Init does, the old ones freed on the spot.
	Rebuilt ProgramsRebuilt(std::span<const std::string> programs);

	VkSampler GetSampler() const
	{
		return m_sampler;
	}

	VkImageView GetSpecularView() const
	{
		return m_specular.view;
	}

	VkImageView GetIrradianceView() const
	{
		return m_irradiance.view;
	}

	VkImageView GetBrdfLutView() const
	{
		return m_brdfLutView;
	}

	VkImageView GetSkinLutView() const
	{
		return m_skinLutView;
	}

	VkImageView GetLightLobesView() const
	{
		return m_lightLobesView;
	}

	// The specular cube's last level, which roughness 1 samples.
	float GetMaxSpecularLevel() const
	{
		return static_cast<float>(kSpecularLevels - 1);
	}

  private:
	struct Cube
	{
		Image image{};
		Owned<VkImageView> view;
	};

	void CreateLayouts();

	// Renders a lookup table's program once into a square image of its own, which it makes.
	void BakeLut(
	    PipelineRef pipeline, std::uint32_t size, std::uint32_t sampleCount, const char *name,
	    Image &image, Owned<VkImageView> &view);

	Cube CreateCube(
	    std::uint32_t size, std::uint32_t levels, VkImageUsageFlags usage, const char *name);

	// One fullscreen draw into a square target, with the program's set and push constants.
	void RenderFace(
	    VkCommandBuffer commandBuffer, VkImageView target, std::uint32_t size, VkPipeline pipeline,
	    VkPipelineLayout layout, VkDescriptorSet set, const void *pushConstants,
	    std::uint32_t pushSize) const;

	std::shared_ptr<DeviceContext> m_pDeviceContext;
	PipelineCache &m_pipelines;

	Owned<VkSampler> m_sampler;
	Owned<VkDescriptorSetLayout> m_captureSetLayout;
	Owned<VkDescriptorSetLayout> m_prefilterSetLayout;
	Owned<VkPipelineLayout> m_captureLayout;
	Owned<VkPipelineLayout> m_prefilterLayout;
	Owned<VkPipelineLayout> m_brdfLutLayout;
	PipelineRef m_capturePipeline;
	PipelineRef m_specularPipeline;
	PipelineRef m_irradiancePipeline;
	PipelineRef m_brdfLutPipeline;
	PipelineRef m_skinLutPipeline;

	Image m_brdfLut{};
	Owned<VkImageView> m_brdfLutView;
	Image m_skinLut{};
	Owned<VkImageView> m_skinLutView;

	// What a shape's highlight is read from (LightLobes.h).
	Image m_lightLobes{};
	Owned<VkImageView> m_lightLobesView;
	Cube m_specular;
	Cube m_irradiance;
};
} // namespace Jettison::Render
