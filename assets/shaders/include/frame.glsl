// The frame: descriptor set 0, written once per frame in flight and bound for every scene program.
// The compute programs that build the cluster grid bind it too. The C++ side is Render::FrameUBO and
// Render::GpuLight (render/vulkan/FrameData.h), whose sizes and offsets are asserted there against
// this layout. Positions are in render space: metres from the camera, which is at the origin, along
// the system frame's axes; view space is render space turned by the view matrix, which is a
// rotation only.

#ifndef JETTISON_FRAME_GLSL
#define JETTISON_FRAME_GLSL

#include "body.glsl"
#include "depth_pyramid.glsl"
#include "exposure.glsl"
#include "haze.glsl"
#include "fog.glsl"
#include "meshlet_cull.glsl"
#include "sky.glsl"
#include "wind.glsl"
#ifdef COSTS
#include "cost.glsl"
#endif

layout(set = 0, binding = 0) uniform FrameConstants
{
	mat4 view;
	// It draws the frame a part of a pixel off, for temporal anti-aliasing (motion.glsl's jitter), by its
	// third column's x and y.
	mat4 projection;
	// The system's directional light: xyz towards it, w 1 when there is one; its linear colour, and a: its
	// illuminance in lux.
	vec4 sunDirection;
	vec4 sunColorLux;
	// The sun as the sky draws it: x the cosine of its angular radius, y its angular radius in
	// radians, z its disc's luminance in nits, of sunColorLux's colour; w: 1 in a frame whose sun
	// shadows the opaque surfaces by the soft shadows' mask (lighting.glsl), 0 otherwise.
	vec4 sunDisc;
	// x: the environment's roughest specular level, which roughness 1 samples; y: the angle one
	// pixel covers at the centre of the view, in radians; z: how far a ray towards a light starts off a
	// surface for each metre of its distance (light_reach.glsl's RayStart); w: 1 while hair is drawn
	// at its best, 0 everyday (Render::IRenderer::SetCinematicHair).
	vec4 environment;
	Sky sky;
	// x: the lights in the light list, y: the debug view (kDebugView*, lighting.glsl), z: 1 when the
	// sun casts shadows this frame, w: the bodies in the body list.
	uvec4 counts;
	// The cluster grid (clusters.glsl): x the near plane and y the cluster range, both view depths
	// in metres; z: 1 in a frame with a lamp's soft shadows, whose mask the opaque surfaces take
	// (lighting.glsl), 0 otherwise.
	vec4 clusterDepth;
	// xy: a cluster tile's size in pixels, zw: the viewport's size in pixels.
	vec4 clusterTile;
	// The sun's shadow maps (shadows.glsl): each one's matrix from render space to it, the cascades'
	// then the close map's; the view depth each cascade ends at, and a texel's size in metres in
	// each; and the close map's, x its end and y its texel. closeShadow's z is no shadow's: how many times a kind of
	// plant's own distance it is drawn to in this frame, nought where none is (ground.glsl).
	mat4 shadowMatrices[5];
	vec4 shadowSplits;
	vec4 shadowTexels;
	vec4 closeShadow;
	// x: 1 when the opaque surfaces read their ambient access this frame (lighting.glsl), y: the
	// outlines in the outline list, z: 1 when there is a glow among them (the outline passes), w: 0 where
	// no reflections are traced, else one more than the lights that follow the view's in the light list.
	uvec4 effects;
	// What the meshlets are culled against (meshlet.task): the camera's view, then each shadow map's.
	MeshletView meshletViews[6];
	// What hides the camera's meshlets (depth_pyramid.glsl): this frame's depth pyramid and the last's,
	// and both's levels, each its first texel's place in the buffer (x) and its size (y, z).
	PyramidView pyramids[2];
	uvec4 pyramidLevels[kPyramidLevels];
	// x: the frame's turn, of kGlossyTurns. Glossy reflections (glossy.glsl), y: how many times as rough as a sharp ray
	// is right for they reach; z: the pixels on a side of the square a ray is traced for, 1 or 2; w: the blur's taps either side of a
	// pixel, across and then down.
	vec4 glossy;
	// The exposure (exposure.comp), x: what light is multiplied by, where the CPU knows it, else 0; y: an exposure
	// value held over the scene's, by the share z; w: the seconds to adapt over, 0 for none.
	vec4 exposing;
	// The scene's, x: the exposure value it starts from, y and z: the least and the most it adapts between; w: 1 to
	// start from it in this frame.
	vec4 exposureRange;
	// The scene's wind, and as it was in the last frame, seen from this one's camera.
	Wind wind;
	Wind lastWind;
	// The squares of the frame's canopy (canopy_map.glsl), xyz: each one's corner, whose height its heights are over;
	// w: one over its side in metres, 0 in a frame with no trees. canopyBeside, x: how far off a place its sides are
	// looked up, in metres; y: the area of leaf over the camera, metre over metre.
	vec4 canopy[2];
	vec4 canopyBeside;
	// The meshlets' pages asked for ahead of the view, x: by what share of its distance nearer a mesh is taken to be
	// (meshlet_cull.glsl's MeshletAheadSphere), 0 in a frame that asks for what it draws alone. yzw: where what is drawn is
	// chosen from while the culling is held still, in render space, which a program built with HELD alone reads;
	// meshletViews and pyramids are then about that place.
	vec4 meshletAhead;
	// The probe volumes (probes.glsl), x: how many are read, 0 in a frame with none; y: the atlases' layer they are read
	// from; z: the lights that follow the view's in the light list, for what rays meet; w: 1 where a leaf reads them for itself,
	// 0 everyday, when it takes the laid light of the surface it is (lighting.glsl's LaidProbes).
	uvec4 probes;
	// xyz: what takes a place in this view's render space to that of the window's view, which the structures rays meet
	// and the probe volumes are in, for every view reads the one; 0 for the window's.
	vec4 toShared;
	// The scene's haze (hazed.glsl).
	Haze haze;
	// The fogs placed in it, those the view sees first, x: how many it sees, y: how many there are, for the ways of a
	// mirror's rays.
	uvec4 fogCount;
	Fog fogs[kMostFogs];
	// The shadows of far hills (far_hills_map.glsl). The first, xyz: the map's corner, whose height is the one its 0
	// stands for, w: one over its side in metres, 0 in a frame with none. The second, x and y: the metres its 1 stands
	// for, of height and of distance; z: its newer layer, w: how far that has taken over from the other.
	vec4 farHills[2];
	// The water the camera is in (hazed.glsl).
	Underwater underwater;
#ifdef COSTS
	// The address of the views of cost's constants (cost.glsl).
	uvec2 costs;
#endif
} frame;

// The exposure, which exposure.comp makes before anything is lit, and meter.comp counts the finished frame's light
// for: what light is multiplied by, and that over what the last frame's was; the exposure value that is, and the one
// the scene alone has come to; and the pixels metered, by their light.
#ifdef WRITES_EXPOSURE
layout(std430, set = 0, binding = 31) buffer ExposureState
#else
layout(std430, set = 0, binding = 31) readonly buffer ExposureState
#endif
{
	float scale;
	float change;
	float value;
	float adapted;
	uint metered[kMeterBins];

	// What the finished frame is multiplied by as it is shown: 1, but in the first frame of a shot.
	float shown;
} exposure;

// Light in nits as the frame holds it: in the display's whites, and no more of them than a half float takes.
vec3 Exposed(vec3 nits)
{
	return min(nits * exposure.scale, vec3(kMostRadiance));
}

// The frame's local lights, collected on the CPU in render space; the cluster passes assign them to
// the grid, and a fragment loops over its cluster's share of them (lighting.glsl). After the view's, where
// reflections are traced, come all those within the rays' range, the view's among them again, so what is
// mirrored is lit from outside the view too (reflections.glsl), and by the same lights in the same order
// whichever way the camera turns.
struct Light
{
	// xyz: the position, w: the range in metres, past which the light reaches nothing.
	vec4 positionRange;
	// rgb: linear colour, a: intensity in candelas.
	vec4 colorCandelas;
	// xyz: the way a spot, a panel or a profile points, unit length, w: kLightPoint or kLightSpot, kLightCasts more
	// for one that casts shadows, and its shape's steps of kLightShapeStep; and up to kLightOutOfHaze for how much of its
	// light the haze is not lit by (clusters.glsl).
	vec4 directionType;
	// x, y: the spot's angular falloff as a scale and offset on the cosine past the outer angle's
	// (SpotAttenuation), 0 and 1 for a point light; z, w: the outer cone angle's cosine and sine.
	vec4 cone;
	// Of a light that casts and has a size, x: its radius in metres, else 0; y: its number, a whole one that is its
	// own from frame to frame, by which the soft shadows know it. z: of one with a shape, half its breadth in metres, a
	// ball's or a tube's radius; w: the texture table's element of its profile or its pattern, 0 for neither.
	vec4 lamp;
	// Of a light with a shape or a picture, xyz: the way its X axis lies, unit length; w: half its length along that.
	vec4 along;
};

layout(std430, set = 0, binding = 2) readonly buffer LightList
{
	Light lights[];
};

// The celestial bodies drawn this frame with an atmosphere or rings (body.glsl): the planet program
// reads its own by the index its instance carries, and the atmosphere program reads them all.
layout(std430, set = 0, binding = 12) readonly buffer BodyList
{
	Body bodies[];
};

// Binding 1 is the skin palette, every skinned draw's joint matrices one after another, which the
// deform pass reads (deform.comp), and the wrinkled instances' region weights, which mesh's wrinkles
// read (wrinkles.glsl), and binding 17 the frame's deformed vertices, which it writes and
// mesh_vertex.glsl reads, kDeformedVertexFloats a vertex: a position, a normal and a tangent in the
// model's space (Render::GpuDeformedVertex). Binding 3 is the frame's material blocks, which
// material_block.glsl declares for the programs that read them, and bindings 4 to 6 are the
// environment, which lighting.glsl and light_reach.glsl declare. Bindings 7 to 9
// are the cluster grid, one set shared by the frames in flight as the render targets are: 7 the
// clusters' bounds, which only the compute programs read, and 8 and 9 each cluster's offset and
// count into the light index list, and the list, which the assignment program writes and
// lighting.glsl reads. Binding 10 is the sun's shadow maps, which light_reach.glsl declares, shared as
// the grid is, and 20 the same maps read as depths. Binding 11 is the frame's instances, which mesh_vertex.glsl declares. Binding 15 is the
// frame's outlines, which the outline passes declare, and 16 the ambient access the ambient occlusion
// passes leave, which lighting.glsl declares. Binding 23 is the prepass's depth, which
// depth_pyramid.comp reads. Bindings 24 to 27 are temporal anti-aliasing's
// (motion.glsl), the last the frame's motion, which temporal_depths.comp reads. Bindings 28 to 30 are the soft
// shadows' masks, which lighting.glsl declares, 31 is the exposure, above, 32 the finished frame, which
// meter.comp reads, and 33 the prepass's normals, which particles.comp reads with 23.

const uint kDeformedVertexFloats = 10u;

// The render-space direction of the view ray through a point on the screen, from 0 to 1 across it.
// The view matrix is a rotation, the camera being the origin of render space, so its transpose takes
// a view-space direction back to render space.
vec3 ViewDirection(vec2 uv)
{
	vec2 ndc = uv * 2.0 - 1.0;
	ndc += vec2(frame.projection[2][0], frame.projection[2][1]);
	vec3 viewRay = vec3(ndc.x / frame.projection[0][0], ndc.y / frame.projection[1][1], -1.0);
	return normalize(transpose(mat3(frame.view)) * viewRay);
}

#endif
