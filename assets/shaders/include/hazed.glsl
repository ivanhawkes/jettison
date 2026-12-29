// What lies between two places of the frame (docs/rendering.md, "Haze"): the scene's haze, before the air of
// the bodies. All that is seen through it asks here: the pass over the opaque surfaces (haze.frag), each
// transparent draw and particle for the way to itself, and a reflection's ray for its own. Needs frame.glsl.

#ifndef JETTISON_HAZED_GLSL
#define JETTISON_HAZED_GLSL

#include "fits.glsl"

// Whether there is any: what a program does for it, it does under this, to cost nothing where there is none.
const bool kHazed = (kFitsLights & (kFitsHaze | kFitsAir)) != 0u;

// The least let through that what is behind is worked out from.
const float kLeastVeilThrough = 1.0e-4;

// The object ID of nothing.
const float kNoBody = 0.0;

// Along a way of so many metres, from a place in render space. What it leads to is of the draw with that object
// ID, over which the program of a body's own surface may have laid its air already (planet.frag).
Veil VeilAlong(vec3 from, vec3 way, float distance, float object)
{
	Veil veil = Veil(vec3(0.0), vec3(1.0));
	if ((kFitsLights & kFitsAir) != 0u && frame.haze.air.x != 0.0)
		for (uint index = 0u; index < frame.counts.w; ++index)
		{
			Atmosphere air = bodies[index].atmosphere;
			if (object != kNoBody && air.shell.z == object)
				continue;
			air.centreRadius.xyz -= from;
			AtmosphereRay ray =
			    TraceAtmosphereBy(air, way, distance, frame.sunDirection.xyz, kStandingAirSamples);
			veil = VeilBefore(
			    Veil(ray.inscattered * frame.sunColorLux.rgb * frame.sunColorLux.a, ray.transmittance), veil);
		}
	if ((kFitsLights & kFitsHaze) != 0u)
		veil = VeilBefore(HazeVeil(frame.haze, from, way, distance), veil);
	return veil;
}

// The way from the camera to a place.
Veil VeilTo(vec3 place)
{
	float distance = length(place);
	return VeilAlong(vec3(0.0), place / max(distance, 1.0e-6), distance, kNoBody);
}

// A way that meets nothing, whose sky has the bodies' air in it.
Veil VeilOfSky(vec3 from, vec3 way)
{
	if ((kFitsLights & kFitsHaze) == 0u)
		return Veil(vec3(0.0), vec3(1.0));
	return HazeVeil(frame.haze, from, way, kHazeFarthest);
}

// Light in nits seen through a veil.
vec3 Veiled(Veil veil, vec3 light)
{
	return veil.light + veil.through * light;
}

// What is seen through a veil of light, exposed, that lets through a share of what is behind it: that has its
// own veil already, so of this one's light only what the share hides is added.
vec3 Hazed(Veil veil, vec3 light, vec3 through)
{
	return light * veil.through + Exposed(veil.light) * (1.0 - through);
}

#endif
