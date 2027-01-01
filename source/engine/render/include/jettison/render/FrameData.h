#pragma once

#include <glm/glm.hpp>

#include <array>
#include <cstddef>

#include <jettison/render/Canopy.h>
#include <jettison/render/DepthPyramid.h>
#include <jettison/render/MeshletCull.h>
#include <jettison/render/Plants.h>

namespace Jettison::Render
{
// The C++ side of assets/shaders/include/frame.glsl and sky.glsl. The GLSL is the one source of the
// layout; these mirror it, and the asserts below are what hold the two together, so a field added
// to one and not the other fails the build rather than the frame. Every position in them is in
// render space, metres from the camera, so the camera's own position is the origin and is not
// passed.

// sky.glsl's Sky: the same bytes under std140 and std430, being vec4s only. Render::PackSky
// (render/vulkan/Environment.h) fills it from a SkyComponent.
struct GpuSky
{
	// x: the star lattice's radius in cells, y: the brightest star's flux, z: the widest a star is
	// drawn, in radians, w: one when there are stars.
	alignas(16) glm::vec4 stars{0.0f};

	// xyz: the galactic plane's normal, w: the band's angular half-width.
	alignas(16) glm::vec4 band{0.0f, 1.0f, 0.0f, 0.1f};
	alignas(16) glm::vec4 bandColor{0.0f};

	// rgb: radiance, a: repeats around the sky.
	alignas(16) glm::vec4 nebula{0.0f};
	alignas(16) glm::uvec4 seed{0u};
};
static_assert(sizeof(GpuSky) == 80);

// haze.glsl's Haze: the scene's haze, which PackHaze (render/Haze.h) fills.
struct GpuHaze
{
	// rgb: its light in nits, a: its density a metre at its base, 0 for no haze.
	alignas(16) glm::vec4 light{0.0f};

	// xyz: how many of the heights it thins over a metre each way climbs, w: the camera's over its
	// base.
	alignas(16) glm::vec4 rise{0.0f};

	// x: 1 in a frame with something in a body's air; y: 1 for a haze in a box; z: how much of the
	// sun's light the haze and the fogs are lit by.
	alignas(16) glm::vec4 air{0.0f};

	// rgb: the share of the sun's and the lamps' light it stops that it sends on; a: 1 in a view with a
	// grid of that light (Render::ShaftGrid).
	alignas(16) glm::vec4 albedo{0.0f};

	// The grid's cells across, down and deep, and w: the frame's turn.
	alignas(16) glm::vec4 cells{0.0f};

	// The box's axes, xyz: how many half sides a metre each way is along each, w: the camera's place.
	alignas(16) std::array<glm::vec4, 3> toBox{};
};
static_assert(sizeof(GpuHaze) == 128);

// haze.glsl's Underwater: the water a camera is in, which PackUnderwater (render/WaterWaves.h) fills.
struct GpuUnderwater
{
	// rgb: the share of the light it stops a metre, a: 1 where the camera is in it, else 0.
	alignas(16) glm::vec4 stops{0.0f};

	// xyz: the way up, w: how deep the camera is, in metres.
	alignas(16) glm::vec4 depth{0.0f};

	// rgb: the colour of water too deep to see the bed of, a: how far over the camera all of its
	// surface lies under, in metres, and 0 where what lies past it may be seen without it.
	alignas(16) glm::vec4 deep{0.0f};

	// The two sides of its surface, xyz: how many half sides a metre each way is along each, w: the
	// camera's place.
	alignas(16) glm::vec4 across{0.0f};
	alignas(16) glm::vec4 along{0.0f};
};
static_assert(sizeof(GpuUnderwater) == 80);

// The most volumes of fog a frame shows, fog.glsl's kMostFogs: those in view, then the nearest.
inline constexpr std::size_t kMostFogs = 16;

// fog.glsl's Fog: a volume placed by an artist, which PackFog (render/Haze.h) fills.
struct GpuFog
{
	// Its axes, xyz: how many half sides a metre each way is along each, w: the camera's place.
	alignas(16) std::array<glm::vec4, 3> toBox{};

	// rgb: its light in nits, a: its density a metre at its thickest.
	alignas(16) glm::vec4 light{0.0f};

	// rgb: the share of the sun's and the lamps' light it stops that it sends on; a: 1 for a ball.
	alignas(16) glm::vec4 albedo{0.0f};

	// The shares of a box's half sides it thins over, xyz: to its +X, +Y and +Z faces; a: how uneven it
	// is.
	alignas(16) glm::vec4 edge{0.0f};

	// xyz: to the faces opposite.
	alignas(16) glm::vec4 edgeOpposite{0.0f};

	// xyz: half a side along each axis, and how far the billows have drifted, in the billows' radians.
	alignas(16) glm::vec4 billows{0.0f};
	alignas(16) glm::vec4 drift{0.0f};

	// The ball about it, xyz: its middle in render space, w: its radius.
	alignas(16) glm::vec4 about{0.0f};
};
static_assert(sizeof(GpuFog) == 160);

struct FrameUBO
{
	alignas(16) glm::mat4 view{1.0f};
	alignas(16) glm::mat4 projection{1.0f};

	// Towards the sun, normalised, in render space; w is 1 when the scene has one.
	alignas(16) glm::vec4 sunDirection{0.0f};
	alignas(16) glm::vec4 sunColorLux{0.0f};

	// x: the cosine of the sun's angular radius, y: the radius in radians, z: the disc's luminance in
	// nits, of the sun's colour, w: 1 in a frame whose sun shadows by the soft shadows' mask.
	alignas(16) glm::vec4 sunDisc{0.0f};

	// x: the environment's roughest specular level, y: the angle a pixel covers at the view's
	// centre, in radians, z: how far a ray towards a light starts off a surface for each metre of its
	// distance, in a frame that traces shadows.
	alignas(16) glm::vec4 environment{0.0f};
	GpuSky sky{};

	// x: the lights in the light list, y: the debug view (Render::DebugView), z: 1 when the sun
	// casts shadows this frame, w: the bodies in the body list.
	alignas(16) glm::uvec4 counts{0u};

	// The cluster grid (clusters.glsl): x the near plane, y the cluster range, as view depths; z: 1 in
	// a frame with a lamp's soft shadows.
	alignas(16) glm::vec4 clusterDepth{0.0f};

	// xy: a cluster tile's size in pixels, zw: the viewport's size in pixels.
	alignas(16) glm::vec4 clusterTile{0.0f};

	// The sun's shadow maps (render/Shadows.h): render space to each, the cascades' then the close
	// map's; the view depth each cascade ends at, and a texel's size in metres in each; and the close
	// map's, x its end and y its texel.
	alignas(16) std::array<glm::mat4, kShadowMaps> shadowMatrices{};
	alignas(16) glm::vec4 shadowSplits{0.0f};
	alignas(16) glm::vec4 shadowTexels{0.0f};
	alignas(16) glm::vec4 closeShadow{0.0f};

	// x: 1 when the opaque surfaces read their ambient access, y: the outlines in the outline list,
	// z: 1 when there is a glow among them, w: 0 where no reflections are traced, else one more than
	// the lights that follow the view's in the light list.
	alignas(16) glm::uvec4 effects{0u};

	// What the meshlets are culled against: the camera's view, then each shadow map's.
	alignas(16) std::array<GpuMeshletView, kMeshletViews> meshletViews{};

	// What hides the camera's meshlets: this frame's depth pyramid and the last's, and both's levels.
	alignas(16) std::array<GpuPyramidView, 2> pyramids{};
	alignas(16) std::array<glm::uvec4, kPyramidLevels> pyramidLevels{};

	// Glossy reflections, by their level: x: the frame's turn, y: how many times as rough as a sharp
	// ray is right for they reach, z: the pixels on a side of the square a ray is traced for, w: the
	// blur's taps either side.
	alignas(16) glm::vec4 glossy{0.0f};

	// The exposure, x: what light is multiplied by, where it is known here, else 0; y: an exposure
	// value held over the scene's, by the share z; w: the seconds to adapt over, 0 for none.
	alignas(16) glm::vec4 exposing{0.0f};

	// The scene's, x: the exposure value it starts from, y and z: the least and the most it adapts
	// between; w: 1 to start from it in this frame.
	alignas(16) glm::vec4 exposureRange{0.0f};

	// The scene's wind, and as it was in the last frame, seen from this one's camera.
	alignas(16) GpuWind wind;
	alignas(16) GpuWind lastWind;

	// The squares of the frame's canopy (Render::Canopy::Squares), and x: how far off a place its
	// sides are looked up, y: the leaves over the camera.
	alignas(16) std::array<glm::vec4, kCanopyLevels> canopy{};
	alignas(16) glm::vec4 canopyBeside{0.0f};

	// x: the share of its distance nearer that a mesh's pages are asked for by, 0 in a frame that asks
	// for those it draws alone.
	alignas(16) glm::vec4 meshletAhead{0.0f};

	// x: the probe volumes read, y: their atlases' layer (Render::ProbeField), z: the lights that
	// follow the view's in the light list.
	alignas(16) glm::uvec4 probes{0u};

	// xyz: what takes a place in the view's render space to the window's view's, which what all views
	// share is in; 0 for that view.
	alignas(16) glm::vec4 toShared{0.0f};
	alignas(16) GpuHaze haze{};

	// The fogs placed in it, x: how many the view sees, which are the first, y: how many there are.
	alignas(16) glm::uvec4 fogCount{0u};
	alignas(16) std::array<GpuFog, kMostFogs> fogs{};

	// The shadows of far hills (Render::FarHills::Placed).
	alignas(16) std::array<glm::vec4, 2> farHills{};
	alignas(16) GpuUnderwater underwater{};

	// The address of the views of cost's constants, which their own programs alone declare.
	alignas(16) std::uint64_t costs{0};
};
static_assert(sizeof(FrameUBO) == 4736);
static_assert(offsetof(FrameUBO, costs) == 4720);
static_assert(offsetof(FrameUBO, underwater) == 4640);
static_assert(offsetof(FrameUBO, farHills) == 4608);
static_assert(offsetof(FrameUBO, projection) == 64);
static_assert(offsetof(FrameUBO, sunDirection) == 128);
static_assert(offsetof(FrameUBO, sunColorLux) == 144);
static_assert(offsetof(FrameUBO, sunDisc) == 160);
static_assert(offsetof(FrameUBO, environment) == 176);
static_assert(offsetof(FrameUBO, sky) == 192);
static_assert(offsetof(FrameUBO, counts) == 272);
static_assert(offsetof(FrameUBO, clusterDepth) == 288);
static_assert(offsetof(FrameUBO, clusterTile) == 304);
static_assert(offsetof(FrameUBO, shadowMatrices) == 320);
static_assert(offsetof(FrameUBO, shadowSplits) == 640);
static_assert(offsetof(FrameUBO, shadowTexels) == 656);
static_assert(offsetof(FrameUBO, closeShadow) == 672);
static_assert(offsetof(FrameUBO, effects) == 688);
static_assert(offsetof(FrameUBO, meshletViews) == 704);
static_assert(offsetof(FrameUBO, pyramids) == 1280);
static_assert(offsetof(FrameUBO, pyramidLevels) == 1472);
static_assert(offsetof(FrameUBO, glossy) == 1696);
static_assert(offsetof(FrameUBO, exposing) == 1712);
static_assert(offsetof(FrameUBO, exposureRange) == 1728);
static_assert(offsetof(FrameUBO, wind) == 1744);
static_assert(offsetof(FrameUBO, lastWind) == 1776);
static_assert(offsetof(FrameUBO, canopy) == 1808);
static_assert(offsetof(FrameUBO, canopyBeside) == 1840);
static_assert(offsetof(FrameUBO, meshletAhead) == 1856);
static_assert(offsetof(FrameUBO, probes) == 1872);
static_assert(offsetof(FrameUBO, haze) == 1904);
static_assert(offsetof(FrameUBO, fogs) == 2048);

// exposure.glsl's kMeterBins, and the pixels across and down that one of is metered.
inline constexpr std::uint32_t kMeterBins = 256;
inline constexpr std::uint32_t kMeterStride = 2;

// frame.glsl's ExposureState, std430.
struct GpuExposure
{
	// What light is multiplied by, and that over what the last frame's was.
	float scale{0.0f};
	float change{0.0f};

	// The exposure value that is, and the one the scene alone has come to.
	float value{0.0f};
	float adapted{0.0f};
	std::array<std::uint32_t, kMeterBins> metered{};

	// What the finished frame is multiplied by as it is shown (frame.glsl).
	float shown{1.0f};
};
static_assert(sizeof(GpuExposure) == 1044);
static_assert(offsetof(GpuExposure, value) == 8);
static_assert(offsetof(GpuExposure, metered) == 16);

// One entry of the light list, std430: frame.glsl's Light. Render::PackLight (render/Clusters.h)
// fills it from a LightComponent.
struct GpuLight
{
	// xyz: render-space position, w: range in metres.
	glm::vec4 positionRange{0.0f};

	// rgb: linear colour, a: intensity in candelas.
	glm::vec4 colorCandelas{0.0f};

	// xyz: the way a spot, a panel or a profile points, w: 0 for a point light, 1 for a spot, 2 more
	// for one that casts shadows, and 4, 8 or 12 more for a ball, a tube or a panel.
	glm::vec4 directionType{0.0f};

	// x, y: the spot's angular falloff as a scale and offset on the cosine past the outer angle's; z,
	// w: the outer angle's cosine and sine.
	glm::vec4 cone{0.0f, 1.0f, -1.0f, 0.0f};

	// Of one that casts and has a size, x: its radius in metres, else 0; y: its number, its own from
	// frame to frame. z: of one with a shape, half its breadth in metres; w: the texture table's
	// element of its profile or its pattern, 0 for neither.
	glm::vec4 lamp{0.0f};

	// Of a light with a shape or a picture, xyz: the way its X axis lies; w: half its length along
	// that.
	glm::vec4 along{0.0f};
};
static_assert(sizeof(GpuLight) == 96);
static_assert(offsetof(GpuLight, along) == 80);

// One entry of the frame's atmospheres, std430: atmosphere.glsl's Atmosphere. Render::PackAtmosphere
// (render/Atmosphere.h) fills it from an AtmosphereComponent.
struct GpuAtmosphere
{
	// xyz: the body's centre in render space, w: its surface's radius.
	glm::vec4 centreRadius{0.0f};

	// rgb: Rayleigh scattering per metre at the surface, a: its scale height.
	glm::vec4 rayleigh{0.0f};

	// x: Mie scattering, y: its extinction, z: its scale height, w: its anisotropy.
	glm::vec4 mie{0.0f};

	// x: the top's radius, y: 1 when there is an atmosphere, z: in the frame's list, the draw's part of
	// the object ID of the body's own surface, where its program lays its air over it, else 0.
	glm::vec4 shell{0.0f};
};
static_assert(sizeof(GpuAtmosphere) == 64);

// rings.glsl's Rings, std430. Render::PackRings (render/Atmosphere.h) fills it from a RingsComponent.
struct GpuRings
{
	// xyz: the plane's normal in render space, w: the inner radius.
	glm::vec4 normalInner{0.0f};

	// rgb: the albedo, a: the outer radius.
	glm::vec4 colorOuter{0.0f};

	// x: the densest band's opacity, y: the seed, z: 1 when there are rings.
	glm::vec4 shape{0.0f};
};
static_assert(sizeof(GpuRings) == 48);

// One entry of the frame's bodies, std430: frame.glsl's Body, a body drawn with an
// atmosphere or rings. The atmosphere's centre and radius are the body's whether or not it has air.
struct GpuBody
{
	GpuAtmosphere atmosphere{};
	GpuRings rings{};
};
static_assert(sizeof(GpuBody) == 112);

// GpuInstance::meshlet's y for one that a recording's view draws none of, only asking for its pages
// (instance.glsl's kMeshletsAhead). A cascade draws it as any other.
inline constexpr float kMeshletsAhead = -1.0f;

// One entry of the frame's instance buffer, std430: mesh_vertex.glsl's Instance. Every draw is an
// instanced one (render/DrawBatches.h), and reads its transform here by gl_InstanceIndex.
struct GpuInstance
{
	// Object space to render space.
	glm::mat4 model{1.0f};

	// x: where the instance's deformed vertices start in the frame's (GpuDeformedVertex), y: 1 when it
	// is deformed, z: one more than the index of the body in the frame's list of them, 0 for none, w:
	// its object ID (render/PostProcess.h).
	glm::uvec4 skin{0u};

	// A scale on the material's glow, by channel (Scene::MeshComponent::emissiveScale).
	glm::vec4 emissiveScale{1.0f};

	// What its meshlets are culled with (MeshletInstance): x the transform's largest scale, y whether
	// its cones cull (MeshletCones), kMeshletsAhead for one just out of the view; z, as bits, its first
	// of the meshlet check's bits, which the renderer sets where the check is on
	// (Renderer::PlanMeshletCheck). And w, how far what rays hit of it may stray from what is drawn of
	// it, in metres (RayStray), where shadows are traced.
	glm::vec4 meshlet{1.0f, 1.0f, 0.0f, 0.0f};

	// One more than the first of the skin palette's matrices that hold its wrinkle regions' weights,
	// Geometry::kMaxWrinkleRegions floats, 0 for none (docs/characters.md, "Wrinkle maps").
	std::uint32_t wrinkles{0u};

	// The share of its pixels it draws, by the dither's value at each (fade_in.glsl): from fadeFrom
	// to fadeIn, [0, 1) whole. fadeIn is how far it has faded in since it was first drawn, and a level
	// it is changing from draws the rest of the range its new one leaves (docs/rendering.md, "Fading
	// in what loads late").
	float fadeIn{1.0f};
	float fadeFrom{0.0f};

	// How far its model's meshlets have cross-faded from the cut before its last pages came to the one
	// now (MeshletStreamer), 1 where they are not, and for a draw on the indexed path: the cut now
	// draws the dither's values up to it, within the range above, and the cut before the rest.
	float cutFade{1.0f};
};
static_assert(sizeof(GpuInstance) == 128);
static_assert(offsetof(GpuInstance, skin) == 64);
static_assert(offsetof(GpuInstance, emissiveScale) == 80);
static_assert(offsetof(GpuInstance, meshlet) == 96);
static_assert(offsetof(GpuInstance, wrinkles) == 112);
static_assert(offsetof(GpuInstance, fadeIn) == 116);
static_assert(offsetof(GpuInstance, fadeFrom) == 120);
static_assert(offsetof(GpuInstance, cutFade) == 124);

// One vertex of the frame's deformed vertices, in its model's space: deform.comp writes it and
// mesh_vertex.glsl reads it, as floats, kDeformedVertexFloats a vertex (frame.glsl). Tightly packed,
// with no vec4's alignment, so a deformed draw's positions are vertices of three floats at a 40-byte
// stride, as an acceleration structure's build reads them (docs/characters.md, "The deform pass").
// The tangent's xyz is posed as the normal is, and its w, the bitangent's sign, is the vertex's.
struct GpuDeformedVertex
{
	glm::vec3 position{0.0f};
	glm::vec3 normal{0.0f};
	glm::vec4 tangent{0.0f};
};
static_assert(sizeof(GpuDeformedVertex) == 40);
static_assert(offsetof(GpuDeformedVertex, normal) == 12);
static_assert(offsetof(GpuDeformedVertex, tangent) == 24);

// A slot of the particle pool, std430: particles.glsl's Particle. Device-local, shared by the frames
// in flight, and stepped in place once a frame (docs/rendering-effects.md, "Particles").
struct GpuParticle
{
	// xyz: where it is in its emitter's frame, w: its age in seconds, below 0 by as much once it lies.
	glm::vec4 positionAge{0.0f};

	// xyz: its velocity in the frame, w: its lifetime, 0 for a slot holding none.
	glm::vec4 velocityLifetime{0.0f};
};
static_assert(sizeof(GpuParticle) == 32);

// The points an emitter's particles go through at the most: Scene::kMostParticlePoints (Particles.cpp).
inline constexpr std::size_t kGpuParticlePoints = 6;

// How an emitter's particles look so far through their life, std430: particles.glsl's ParticlePoint.
struct GpuParticlePoint
{
	// rgb: linear colour, a: luminance in nits.
	glm::vec4 color{0.0f};

	// x: how far through, from 0 to 1, y: the diameter, z: the opacity.
	glm::vec4 look{0.0f};
};
static_assert(sizeof(GpuParticlePoint) == 32);

// What an emitter's particles are drawn as (GpuEmitter::picture's z): round dots, flat pictures,
// volumes, a ribbon, or models of their own (Render::DebrisChips), which no transparent draw draws.
inline constexpr std::uint32_t kParticleDot = 0;
inline constexpr std::uint32_t kParticlePicture = 1;
inline constexpr std::uint32_t kParticleVolume = 2;
inline constexpr std::uint32_t kParticleRibbon = 3;
inline constexpr std::uint32_t kParticleDebris = 4;

// Where the block of a particle emitter's material is in the frame's material buffer, whether its
// frames are volumes (particle_volume.glsl) and no flat pictures, and whether it is one flat picture.
struct ParticleMaterial
{
	std::uint32_t offset{0};
	bool volume{false};
	bool plain{false};
};

// One emitter this frame, std430: particles.glsl's Emitter. Render::ParticlePool (render/Particles.h)
// fills it.
struct GpuEmitter
{
	// The particles' frame to render space: a turn and a move, without the frame's scale.
	glm::mat4 frameToRender{1.0f};

	// xyz: the emitter now, in the frame; w: the radius particles are born within.
	glm::vec4 origin{0.0f};

	// xyz: the emitter at the last frame; w: the seconds since it.
	glm::vec4 previous{0.0f};

	// xyz: the way particles are sent, in the frame; w: the cosine of the cone's half-angle.
	glm::vec4 axis{0.0f, 0.0f, -1.0f, 1.0f};

	// x: speed, y: its jitter, z: drag a second, w: lifetime.
	glm::vec4 motion{0.0f};

	// xyz: the emitter's velocity in the frame, w: the lifetime's jitter.
	glm::vec4 inherited{0.0f};

	// x, y: the diameter at birth and death, z: the stretch in seconds, w: the opacity, the most of its
	// points' where it has them.
	glm::vec4 shape{0.0f};
	glm::vec4 colorStart{0.0f};
	glm::vec4 colorEnd{0.0f};

	// rgb: the albedo, a: 1 when it is lit.
	glm::vec4 albedo{0.0f};

	// x: 1 when its slots are drawn sorted, furthest first, y: the metres a particle fades over where
	// it nears a surface behind it, 0 for none, z: 1 where they are passing: so fast for their
	// size that each is somewhere else by the next frame, as a spark is and a plume is not, w: what one
	// does where it meets a surface, a Scene::ParticleLanding.
	glm::vec4 layering{0.0f};

	// xyz: what pulls on its particles, in metres a second squared, in the frame; w: how long before
	// now its last birth this frame was, in seconds.
	glm::vec4 pull{0.0f};

	// x: the first slot in the pool, y: the slots, z: the slot of the first birth this frame, as an
	// index into its own, w: the births this frame.
	glm::uvec4 slots{0u};

	// x: the first birth's serial number, y: the seed, z: 1 when the slots are to be emptied first, w:
	// the bits of the float seconds the slots no birth reaches are stepped by.
	glm::uvec4 spawn{0u};

	// x: how many points its look goes through, 0 for the two ends above, y: where its picture's
	// material is in the frame's, z: kParticlePicture or kParticleVolume when it has one, w: 1 when its
	// light is worked out at each pixel; the last three the renderer's. Of a ribbon, z is
	// kParticleRibbon and w 1 when it has a material; of debris, z is kParticleDebris.
	glm::uvec4 picture{0u};

	// x: the share of the wind that reaches its particles, y: how far a picture's top is carried over
	// its foot by a metre a second of it, as a share of its height.
	glm::vec4 wind{0.0f};
	std::array<GpuParticlePoint, kGpuParticlePoints> points{};

	// x: the first of the frame's fields that reach its particles (scene/Fields.h), y: how many do, z:
	// one more than which of the frame's emitters they leave particles in, 0 for none, w: where they
	// do, a Scene::ParticleLeaving.
	glm::uvec4 pushed{0u};

	// Of a ribbon, x: the most seconds between two it joins, y: those its picture covers, z: how much
	// of a picture has gone by at the emitter, w: 1 where it reaches to the emitter. Of debris, x: how
	// far over what it lies on its middle is, as a share of how far it is across.
	glm::vec4 form{0.0f};
};
static_assert(sizeof(GpuEmitter) == 528);
static_assert(offsetof(GpuEmitter, origin) == 64);
static_assert(offsetof(GpuEmitter, layering) == 208);
static_assert(offsetof(GpuEmitter, slots) == 240);
static_assert(offsetof(GpuEmitter, picture) == 272);
static_assert(offsetof(GpuEmitter, points) == 304);
static_assert(offsetof(GpuEmitter, pushed) == 496);
static_assert(offsetof(GpuEmitter, form) == 512);
} // namespace Jettison::Render
