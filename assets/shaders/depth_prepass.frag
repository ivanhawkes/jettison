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
#ifdef MOTION
#include "frame.glsl"
#include "motion.glsl"
#include "ray_start.glsl"
#include "temporal.glsl"
#endif

// The opaque depth prepass's colour (docs/rendering.md, "The frame"): beside the depth, each
// surface's view-space normal, which ambient occlusion reads, and its object's ID, which the outlines
// read. The normal is the mesh's, interpolated, without its material's normal map: occlusion is of the
// shape. Its multisampled targets are read at sample zero, as the depth is, rather than resolved.
// Built with ALPHA_TEST as depth_prepass_masked, for an alpha-tested material: its alpha is its
// coverage of the samples, as the opaque pass's is, so both cover the same ones (alpha_test.glsl).
// Built with MOTION as depth_prepass_motion and depth_prepass_masked_motion, where the frame is temporally
// anti-aliased, at one sample a pixel: the surface's movement too (temporal.glsl's MotionOf), and an
// alpha-tested one is there where it covers half its pixel, there being no samples to cover a share of.
// Built with OBJECT_ID as object_id, for an outlined transparent draw: its ID alone, the one target.
// Built with OVERLAID too as overlaid_motion, for a surface drawn over what is behind it that laid no depth, a
// refractive one, and with ALPHA_TEST as overlaid_motion_masked, for the fringe of soft coverage
// (alpha_test.glsl): its movement alone, the one target.
layout(location = 2) in vec3 fragViewNormal;
layout(location = 1) flat in uint fragObject;
#ifdef ALPHA_TEST
layout(location = 0) in vec4 fragColor;
#endif
// The share of the dither's range the draw draws, which leaves out the pixels the opaque pass will
// (fade_in.glsl).
layout(location = 14) flat in vec2 fragFade;

// A float that holds the ID as a whole number, exact to 2^24: a device need not have multisampled
// integer targets, and lavapipe does not.
#ifdef OBJECT_ID
layout(location = 0) out float outObject;
#elif defined(OVERLAID)
layout(location = 0) out vec4 outMotion;
#else
// A2B10G10R10: the unit normal from [-1, 1] to [0, 1]. In a frame of soft shadows, floats, and in the alpha how
// far off the surface a ray towards the sun starts, in metres (ShadowLift).
layout(location = 0) out vec4 outNormal;
layout(location = 1) out float outObject;
#endif
#ifdef MOTION
layout(location = 3) in vec3 fragMoved;
layout(location = 4) flat in float fragFrames;
layout(location = 5) in vec2 fragPrepassLeave;
layout(location = 6) in vec3 fragPrepassNormal;
#ifndef OVERLAID
layout(location = 2) out vec4 outMotion;
#endif

// The least coverage of its pixel an alpha-tested surface is drawn at.
const float kLeastCoverage = 0.5;

// The least of a pixel a fringe covers for the pixel to be taken to move as it does.
const float kLeastFringeMoved = 0.1;

// As the lit programs have it of the same surface (lighting.glsl's LeaveSurface and RayStart).
float ShadowLift()
{
	vec3 at = ViewPointAtDepth(
	    gl_FragCoord.xy - jitter.xy, frame.clusterTile.zw,
	    vec2(frame.projection[0][0], frame.projection[1][1]),
	    ViewDepthOfReversed(gl_FragCoord.z, frame.clusterDepth.x));
	vec3 face = cross(dFdx(at), dFdy(at));
	face = normalize(dot(face, fragPrepassNormal) < 0.0 ? -face : face);
	float bulge = fragPrepassLeave.y - dot(at, fragPrepassNormal);
	float side = gl_FrontFacing ? 1.0 : -1.0;
	return RayLift(
	    fragPrepassLeave.x, side * bulge, side * dot(face, mat3(frame.view) * frame.sunDirection.xyz),
	    length(at), frame.environment.z);
}
#endif

void main()
{
#ifndef OVERLAID
	outObject = float(fragObject);
#endif
	if (FadedOut(fragFade))
		discard;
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
	    transpose(mat3(frame.view)), fragMoved, lastViewProjection, fragFrames));
#elif !defined(OBJECT_ID)
	vec3 normal = normalize(fragViewNormal);
	// Facing the camera, as the shading bends it: a back face seen through a gap is still a surface.
	if (!gl_FrontFacing)
		normal = -normal;
	float coverage = 1.0;
#ifdef ALPHA_TEST
	coverage = LaidCoverage(
	    MaterialMaskedCoverage(
	        MaterialTexture(kAlphaTestBaseColorTexture, MaterialTexCoord(kAlphaTestBaseColorTexture)),
	        fragColor),
	    MaterialParameter(kAlphaTestCutoff).xy, frame.environment.y / gl_FragCoord.w);
#endif
	outNormal = vec4(normal * 0.5 + 0.5, coverage);
#ifdef MOTION
	if (frame.sunDisc.w != 0.0)
		outNormal.a = ShadowLift();
	if (coverage < kLeastCoverage)
		discard;
	outMotion = MotionOf(
	    gl_FragCoord.xy - jitter.xy, gl_FragCoord.z, frame.clusterTile.zw,
	    vec2(frame.projection[0][0], frame.projection[1][1]), frame.clusterDepth.x,
	    transpose(mat3(frame.view)), fragMoved, lastViewProjection, fragFrames);
#endif
#endif
}
