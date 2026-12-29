// What lies between two places of the frame (docs/rendering.md, "Haze"): the scene's haze, before the air of
// the bodies. All that is seen through it asks here: the pass over the opaque surfaces (haze.frag), each
// transparent draw and particle for the way to itself, and a reflection's ray for its own. Needs frame.glsl.

#ifndef JETTISON_HAZED_GLSL
#define JETTISON_HAZED_GLSL

#include "fits.glsl"
#include "shafts.glsl"
#include "shafts_light.glsl"

// Whether there is any: what a program does for it, it does under this, to cost nothing where there is none.
const bool kHazed = (kFitsLights & (kFitsHaze | kFitsAir)) != 0u;

// The least let through that what is behind is worked out from.
const float kLeastVeilThrough = 1.0e-4;

// The object ID of nothing.
const float kNoBody = 0.0;

// The grid of a view's lit haze (docs/rendering.md, "Light shafts"): the light added up from the camera to each cell's
// far side, as the mean of what is seen of it, and what each cell sends, in nits.
layout(set = 0, binding = 48) uniform sampler3D shaftsBefore;
layout(set = 0, binding = 49) uniform sampler3D shaftsLight;

// How many places along a way that is not the camera's the light of the haze is taken at.
const uint kShaftsAlong = 6u;

// Where in the grid a place in render space is.
vec3 PlaceInShafts(vec3 place)
{
	return ShaftsPlace(mat3(frame.view) * place, vec2(frame.projection[0][0], frame.projection[1][1]));
}

// The light added up to a place, smoothly across the view: by cubic B-splines in four reads (Sigg and Hadwiger, "Fast
// Third-Order Texture Filtering", GPU Gems 2, 2005), for between straight lines a shaft's edge shows the cells' corners.
vec3 LightBefore(vec3 place)
{
	vec2 cells = frame.haze.cells.xy;
	vec2 at = place.xy * cells - 0.5;
	vec2 low = floor(at);
	vec2 f = at - low;
	vec2 g = 1.0 - f;
	vec2 first = g * g * g / 6.0;
	vec2 last = f * f * f / 6.0;
	vec2 second = 2.0 / 3.0 - 0.5 * f * f * (2.0 - f);
	vec2 third = 1.0 - first - second - last;
	vec2 lowShare = first + second;
	vec2 near = (low - 0.5 + second / lowShare) / cells;
	vec2 far = (low + 1.5 + last / (third + last)) / cells;
	return mix(
	    mix(textureLod(shaftsBefore, vec3(far, place.z), 0.0).rgb,
	        textureLod(shaftsBefore, vec3(near.x, far.y, place.z), 0.0).rgb, lowShare.x),
	    mix(textureLod(shaftsBefore, vec3(far.x, near.y, place.z), 0.0).rgb,
	        textureLod(shaftsBefore, vec3(near, place.z), 0.0).rgb, lowShare.x),
	    lowShare.y);
}

// What the lit haze adds to the way from the camera, its share let through being the closed form's: to where the grid
// ends by the grid, and past that as the grid's far end has it.
Veil ShaftsFromEye(vec3 way, float distance)
{
	float through = exp(-HazeThicknessInBox(frame.haze, vec3(0.0), way, distance));
	float ahead = -(mat3(frame.view) * way).z;
	float within = min(distance, kShaftsReach / max(ahead, 1.0e-6));
	vec3 place = PlaceInShafts(way * within);

	// A cell has the light to its far side, so its near side's is the cell before's.
	place.z -= 0.5 / frame.haze.cells.z;
	vec3 light = LightBefore(place);
	if (within >= distance)
		return Veil(light * (1.0 - through), vec3(through));
	float left = exp(-HazeThicknessInBox(frame.haze, vec3(0.0), way, within));
	return Veil(light * (1.0 - left) + LightBeyondShafts(way) * (left - through), vec3(through));
}

// The same of a way from elsewhere, a mirror's: by the cells it goes through, each part of it by how much it is seen, and
// by the cell it starts in for what is out of the view.
Veil ShaftsFrom(vec3 from, vec3 way, float distance)
{
	float through = exp(-HazeThicknessInBox(frame.haze, from, way, distance));
	float within = min(distance, kShaftsReach);
	vec3 start = textureLod(shaftsLight, PlaceInShafts(from), 0.0).rgb;
	vec3 light = vec3(0.0);
	float left = 1.0;
	for (uint part = 1u; part <= kShaftsAlong; ++part)
	{
		float to = within * float(part) / float(kShaftsAlong);
		vec3 at = PlaceInShafts(from + way * (to - 0.5 * within / float(kShaftsAlong)));
		bool seen = all(greaterThanEqual(at, vec3(0.0))) && all(lessThanEqual(at, vec3(1.0))) &&
		            dot(way * to + from, vec3(frame.view[0][2], frame.view[1][2], frame.view[2][2])) < 0.0;
		float after = exp(-HazeThicknessInBox(frame.haze, from, way, to));
		light += (seen ? textureLod(shaftsLight, at, 0.0).rgb : start) * (left - after);
		left = after;
	}
	return Veil(light + LightBeyondShafts(way) * (left - through), vec3(through));
}

// The scene's haze along a way, by the grid of its light in a view that has one.
Veil SceneHazeAlong(vec3 from, vec3 way, float distance)
{
	if ((kFitsLights & kFitsShafts) != 0u && frame.haze.albedo.a != 0.0)
		return from == vec3(0.0) ? ShaftsFromEye(way, distance) : ShaftsFrom(from, way, distance);
	if ((kFitsLights & kFitsHazeBox) != 0u && frame.haze.air.y != 0.0)
	{
		float through = exp(-HazeThicknessInBox(frame.haze, from, way, distance));
		return Veil(frame.haze.light.rgb * (1.0 - through), vec3(through));
	}
	return HazeVeil(frame.haze, from, way, distance);
}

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
		veil = VeilBefore(SceneHazeAlong(from, way, distance), veil);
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
	return SceneHazeAlong(from, way, kHazeFarthest);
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
