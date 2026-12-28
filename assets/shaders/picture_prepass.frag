#version 460
#extension GL_GOOGLE_include_directive : require
#extension GL_EXT_nonuniform_qualifier : require

// A far picture's depth, normal, object and motion (picture.glsl), as depth_prepass.frag has a mesh's.
#define DEPTH_PREPASS
#include "draw.glsl"
#include "fade_in.glsl"
#include "frame.glsl"
#include "material.glsl"
#include "motion.glsl"
#include "picture.glsl"
#include "ray_start.glsl"

// Its square is before all of it, so what is behind something nearer goes before the shader runs.
layout(depth_less) out float gl_FragDepth;
layout(location = 0) out vec4 outNormal;
layout(location = 1) out vec2 outObject;
layout(location = 2) out vec4 outMotion;

void main()
{
	Seen seen;
	if (FadedOut(fragFade) || !SeePicture(seen))
		discard;
	gl_FragDepth = min(seen.depth, gl_FragCoord.z);

	// What the soft shadows' rays start by, in a frame that has them (depth_prepass.frag).
	float lift = frame.sunDisc.w == 0.0
	                 ? 1.0
	                 : RayLift(
	                       fragStray, 0.0, dot(seen.normal, frame.sunDirection.xyz), length(seen.at),
	                       frame.environment.z);
	outNormal = vec4(mat3(frame.view) * seen.normal * 0.5 + 0.5, lift);
	outObject = vec2(float(fragObject), frame.clusterDepth.z == 0.0 ? 0.0 : PackLeave(fragStray, 0.0));
	outMotion = MotionOf(
	    gl_FragCoord.xy - jitter.xy, seen.depth, frame.clusterTile.zw,
	    vec2(frame.projection[0][0], frame.projection[1][1]), frame.clusterDepth.x,
	    transpose(mat3(frame.view)), fragMoved.xyz + seen.lastCarried - seen.carried, lastViewProjection,
	    fragMoved.w);
}
