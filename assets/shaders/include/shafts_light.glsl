// The light of a haze lit by the sun and the lamps (docs/rendering.md, "Light shafts"), in nits. Needs frame.glsl.

#ifndef JETTISON_SHAFTS_LIGHT_GLSL
#define JETTISON_SHAFTS_LIGHT_GLSL

// Of the sun's light, all that a haze that sent on all of it would send against a way, where nothing shadows it.
vec3 SunInHaze(vec3 way)
{
	return frame.sunColorLux.rgb * (frame.sunColorLux.a * frame.sunDirection.w * frame.haze.air.z *
	                                HazePhase(dot(frame.sunDirection.xyz, way)));
}

// What the haze past the end of a view's grid sends against a way: its own light and the sun's, but for one in a box, a
// room's, which the sun's does not come to without passing its walls.
vec3 LightBeyondShafts(vec3 way)
{
	return frame.haze.light.rgb +
	       (frame.haze.air.y != 0.0 ? vec3(0.0) : frame.haze.albedo.rgb * SunInHaze(way));
}

#endif
