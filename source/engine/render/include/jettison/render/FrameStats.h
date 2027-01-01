#pragma once

#include <array>
#include <chrono>
#include <cstdint>
#include <string>
#include <string_view>

#include <jettison/render/Shadows.h>

namespace Jettison::Render
{
// The kind of the events round a wait for the device (Profile::ScopedEvent).
inline constexpr std::string_view kDeviceWaits{"device waits"};

// How long the GPU spent in one declared pass, in milliseconds: the last frame measured, and the
// mean since the averages were last reset.
struct PassTiming
{
	std::string name;
	double lastMs{0.0};
	double meanMs{0.0};
};

// What the frame drew and what it left out (docs/rendering.md, "The frame"), counted as it was
// prepared: the meshes, the instanced draws they became, and the triangles those submit. What the
// meshlet path draws the task stage chooses, so its meshlets and their triangles are as the device
// counted them in the last frame of this one's slot, a frame or two behind.
struct FrameStats
{
	// The views drawn besides the window's (docs/rendering.md, "Views"), of which the rest here says
	// nothing.
	std::uint32_t otherViews{0};
	std::uint32_t meshes{0};

	// Left out of the view: outside the frustum, behind a planet's horizon, or too small to see.
	std::uint32_t frustumCulled{0};
	std::uint32_t horizonCulled{0};
	std::uint32_t detailCulled{0};
	std::uint32_t viewBatches{0};
	std::uint64_t viewTriangles{0};
	std::uint32_t viewMeshlets{0};

	// The meshlets in the view left out as hidden by what is in front of them (docs/rendering.md,
	// "Occlusion culling"), viewMeshlets the ones drawn.
	std::uint32_t viewHiddenMeshlets{0};

	// Each cascade's casters, and the instanced draws they became.
	std::array<std::uint32_t, kShadowMaps> shadowCasters{};
	std::array<std::uint32_t, kShadowMaps> shadowBatches{};
	std::uint64_t shadowTriangles{0};
	std::uint32_t shadowMeshlets{0};

	// The sun's shadows were traced (docs/rendering.md, "Sun shadows"), so the cascades drew nothing.
	bool raySun{false};

	// And were as wide as the sun's disc makes them (docs/rendering.md, "Soft shadows").
	bool softSun{false};

	// The active lights, those the light list kept, and those of them that cast shadows; and whether
	// the lights' shadows were traced, without which they shine unshadowed.
	std::uint32_t lights{0};
	std::uint32_t listedLights{0};
	std::uint32_t castingLights{0};
	bool rayLights{false};

	// The decals in view.
	std::uint32_t decals{0};

	// And those of the lamps with a size as wide as it makes them (docs/rendering.md, "Soft shadows by
	// a lamp").
	bool softLights{false};

	// Ambient occlusion was traced, not taken from the screen's depth (docs/rendering-effects.md,
	// "Ambient occlusion by rays"); false too in a frame without it.
	bool rayOcclusion{false};

	// Smooth surfaces mirrored the scene by rays, not the environment alone (docs/rendering.md,
	// "Reflections by rays").
	bool rayReflections{false};

	// And rougher ones as blurred as their roughness has it, in a frame that shows one
	// (docs/rendering.md, "Glossy reflections").
	bool glossyReflections{false};

	// The rooms' probes given rays, to be filled or kept up, each time it was: none once they rest
	// (docs/rendering.md, "Rooms lit by probes").
	std::uint32_t probesTraced{0};

	// The transparent draws in view, back to front: runs of mesh instances and emitters' particles.
	std::uint32_t transparentBatches{0};

	// The emitters stepped, in view or not, and the particle pool's slots they hold.
	std::uint32_t emitters{0};
	std::uint32_t particleSlots{0};

	// The outlines drawn: each outlined shape in view (render/PostProcess.h).
	std::uint32_t outlines{0};

	// The screens in the world drawn again: in view, and showing something else than they did
	// (docs/rendering.md, "A screen in the world").
	std::uint32_t screensDrawn{0};

	// The deform pass (docs/characters.md, "The deform pass"): the draws it posed, their vertices, and
	// the bytes the deformed vertices hold on the device, every frame in flight's buffer together; and
	// the skinned draws that gave way to the geometry budget, deforming a coarser level or drawn at
	// rest.
	std::uint32_t deformedDraws{0};
	std::uint32_t deformedVertices{0};
	std::uint64_t deformedBytes{0};
	std::uint32_t deformedCoarser{0};
	std::uint32_t deformedAtRest{0};

	// The geometry budget (docs/rendering.md, "The geometry budget") and its shares as the frame began:
	// the meshlet page pool, whole, with its slots and those holding a page; the models' meshlet
	// buffers; and their indexed levels' vertex, index and stream buffers. The deformed vertices are
	// the last share, deformedBytes.
	std::uint64_t geometryBudget{0};
	std::uint64_t poolBytes{0};
	std::uint32_t poolSlots{0};
	std::uint32_t poolUsedSlots{0};
	std::uint64_t meshletBytes{0};
	std::uint64_t levelBytes{0};

	// What rays are traced against (docs/rendering.md, "Ray tracing"), all 0 in a frame nothing traces
	// in: the instances in the top-level structure, and those the geometry budget left out of it; the
	// deformed draws' structures built and refitted; and what the structures hold on the device, a
	// share of the geometry budget: the models', the deformed draws', and the top-level one with its
	// instances and the builds' scratch.
	std::uint32_t rayInstances{0};
	std::uint32_t rayInstancesLeftOut{0};
	std::uint32_t rayBuilds{0};
	std::uint32_t rayRefits{0};
	std::uint64_t rayModelBytes{0};
	std::uint64_t rayDeformedBytes{0};
	std::uint64_t rayTopBytes{0};

	// The exposure value a frame was shown at (docs/rendering.md, "Exposure"): the last the GPU is
	// known to have done with, two frames before or so.
	float exposureValue{0.0f};

	// What the material textures hold on the device as the frame was prepared, every level each has
	// (docs/rendering.md, "Streaming textures"), and the texture budget ("The texture budget").
	std::uint64_t textureBytes{0};
	std::uint64_t textureBudget{0};

	// How long the CPU was at recording the frame's commands, in seconds, and when they were sent.
	double recordSeconds{0.0};
	std::chrono::steady_clock::time_point sent;
};
} // namespace Jettison::Render
