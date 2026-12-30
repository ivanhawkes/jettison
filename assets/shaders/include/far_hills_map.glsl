// How much of the sun gets by the far hills to a place, by the frame's map of their shadows (far_hills.glsl).
// Needs frame.glsl and shadows.glsl.

#ifndef JETTISON_FAR_HILLS_MAP_GLSL
#define JETTISON_FAR_HILLS_MAP_GLSL

#include "far_hills.glsl"

// Two turns of it, x: the height the shadow reaches, y: how far off its hill is, each a share of the most.
layout(set = 0, binding = 50) uniform sampler2DArray farHillsMap;

// All of it where there is no such hill, and where what is nearer has shadows of its own: rays meet all that
// is about the camera and the cascades hold whatever is towards the sun of what they reach.
float SunPastHills(vec3 renderPosition)
{
	vec4 corner = frame.farHills[0];
	if (corner.w == 0.0)
		return 1.0;
	vec4 map = frame.farHills[1];
	vec2 uv = (renderPosition.xz - corner.xz) * corner.w;
	vec2 shadow = textureLod(farHillsMap, vec3(uv, map.z), 0.0).rg;
	if (map.w < 1.0)
		shadow = mix(textureLod(farHillsMap, vec3(uv, 1.0 - map.z), 0.0).rg, shadow, map.w);
	float way = shadow.g * map.y;
#ifdef RAY_QUERY
	float reach = float(kShadowRayRange);
	float share = max(
	    FarHillsShare(length(renderPosition), reach),
	    FarHillsShare(length(renderPosition + frame.sunDirection.xyz * way), reach));
#else
	// None of the cascades in a frame without them.
	float share = FarHillsShare(length(renderPosition), max(frame.shadowSplits.w, 1.0));
#endif
	return mix(1.0, SunOverHill(renderPosition.y - corner.y - shadow.r * map.x, way, frame.sunDisc.y), share);
}

#endif
