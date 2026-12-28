#version 450
#extension GL_GOOGLE_include_directive : require
#ifdef ALPHA_TEST
#extension GL_EXT_nonuniform_qualifier : require
#endif

#ifdef ALPHA_TEST
#include "alpha_test.glsl"
#include "draw.glsl"
#include "frame.glsl"
#include "material.glsl"
#include "mesh_tex_coords.glsl"
#endif
#include "fade_in.glsl"
#ifndef OBJECT_ID
#include "frame.glsl"
#include "motion.glsl"
#include "ray_start.glsl"
#include "temporal.glsl"
#include "vertex_reads.glsl"
#endif
#include "prepass_instance.glsl"

// The opaque depth prepass's colour (docs/rendering.md, "The frame"): beside the depth, each
// surface's view-space normal, which ambient occlusion reads, and its object's ID, which the outlines
// read. The normal is the mesh's, interpolated, without its material's normal map: occlusion is of the
// shape. And the surface's movement, for temporal anti-aliasing (temporal.glsl's MotionOf).
// Built with ALPHA_TEST as depth_prepass_masked, for an alpha-tested material, laid where it is
// (alpha_test.glsl).
// Built with OBJECT_ID as object_id, for an outlined transparent draw: its ID alone, the one target.
// Built with OVERLAID as overlaid_motion, for a surface drawn over what is behind it that laid no depth, a
// refractive one, and with ALPHA_TEST as overlaid_motion_masked, for the fringe of soft coverage
// (alpha_test.glsl): its movement alone, the one target.
// Built with WHOLE as plant_prepass, for what is never faded and so needs no pixel tested (plant.vert).
layout(location = 2) in vec3 fragViewNormal;
// Its object ID, its history and its share of the dither's range (prepass_instance.glsl).
layout(location = 1) flat in uint fragInstance;
#ifdef ALPHA_TEST
layout(location = 0) in vec4 fragColor;
#endif

// A float that holds the ID as a whole number, exact to 2^24.
#ifdef OBJECT_ID
layout(location = 0) out vec2 outObject;
#elif defined(OVERLAID)
layout(location = 0) out vec4 outMotion;
#else
// A2B10G10R10: the unit normal from [-1, 1] to [0, 1]. In a frame of soft shadows, floats, and in the alpha how
// far off the surface a ray towards the sun starts, in metres (ShadowLift).
layout(location = 0) out vec4 outNormal;
// Beside the ID, in a frame of a lamp's soft shadows, what a ray to one starts by (PackLeave).
layout(location = 1) out vec2 outObject;
#endif
#ifndef OBJECT_ID
layout(location = 3) in vec3 fragMoved;
layout(location = 5) in vec2 fragPrepassLeave;
layout(location = 6) in vec3 fragPrepassNormal;
#ifndef OVERLAID
layout(location = 2) out vec4 outMotion;
#endif

// The least of a pixel a fringe covers for the pixel to be taken to move as it does.
const float kLeastFringeMoved = 0.1;

// A plant's normals are its own whichever side is seen (plant.vert).
bool Fronts()
{
#ifdef WHOLE
	return true;
#else
	return gl_FrontFacing;
#endif
}

// As the lit programs have it of the same surface (lighting.glsl's LeaveSurface, light_reach.glsl's RayStart).
vec3 ViewPointHere()
{
	return ViewPointAtDepth(
	    gl_FragCoord.xy - jitter.xy, frame.clusterTile.zw,
	    vec2(frame.projection[0][0], frame.projection[1][1]),
	    ViewDepthOfReversed(gl_FragCoord.z, frame.clusterDepth.x));
}

// On the side of the surface the camera sees.
float ShadowBulge(vec3 at)
{
	return (Fronts() ? 1.0 : -1.0) * (fragPrepassLeave.y - dot(at, fragPrepassNormal));
}

float ShadowLift()
{
	vec3 at = ViewPointHere();
	vec3 face = cross(dFdx(at), dFdy(at));
	face = normalize(dot(face, fragPrepassNormal) < 0.0 ? -face : face);
	float side = Fronts() ? 1.0 : -1.0;
	return RayLift(
	    fragPrepassLeave.x, ShadowBulge(at), side * dot(face, mat3(frame.view) * frame.sunDirection.xyz),
	    length(at), frame.environment.z);
}
#endif

void main()
{
#ifndef OVERLAID
	outObject = vec2(float(PrepassObject(fragInstance)), 0.0);
#endif

	// The same pixels the opaque pass will leave out.
#ifndef WHOLE
	if (FadedOut(PrepassShare(fragInstance)))
		discard;
#endif
#ifdef OVERLAID
#ifdef ALPHA_TEST
	if (MaterialMaskedCoverage(
	        MaterialTexture(kAlphaTestBaseColorTexture, MaterialTexCoord(kAlphaTestBaseColorTexture)),
	        fragColor) < kLeastFringeMoved)
		discard;
#endif
	outMotion = Overlaid(MotionOf(
	    gl_FragCoord.xy - jitter.xy, gl_FragCoord.z, frame.clusterTile.zw,
	    vec2(frame.projection[0][0], frame.projection[1][1]), frame.clusterDepth.x,
	    transpose(mat3(frame.view)), fragMoved, lastViewProjection, PrepassFrames(fragInstance)));
#elif !defined(OBJECT_ID)
	vec3 normal = normalize(fragViewNormal);
	// Facing the camera, as the shading bends it: a back face seen through a gap is still a surface.
	if (!Fronts())
		normal = -normal;
	const bool leaves = (kVertexReads & kReadsLeave) != 0u;
	outNormal = vec4(normal * 0.5 + 0.5, leaves && frame.sunDisc.w != 0.0 ? ShadowLift() : 1.0);
	if (leaves && frame.clusterDepth.z != 0.0)
		outObject.y = PackLeave(fragPrepassLeave.x, ShadowBulge(ViewPointHere()));
#ifdef ALPHA_TEST
	if (LaidCoverage(
	        MaterialMaskedCoverage(
	            MaterialTexture(
	                kAlphaTestBaseColorTexture, MaterialTexCoord(kAlphaTestBaseColorTexture)),
	            fragColor),
	        MaterialParameter(kAlphaTestCutoff).xy, frame.environment.y / gl_FragCoord.w) == 0.0)
		discard;
#endif
	outMotion = MotionOf(
	    gl_FragCoord.xy - jitter.xy, gl_FragCoord.z, frame.clusterTile.zw,
	    vec2(frame.projection[0][0], frame.projection[1][1]), frame.clusterDepth.x,
	    transpose(mat3(frame.view)), fragMoved, lastViewProjection, PrepassFrames(fragInstance));
#endif
}
