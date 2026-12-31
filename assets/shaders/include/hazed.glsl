// What lies between two places of the frame (docs/rendering.md, "Haze"): the scene's haze, before the air of the bodies,
// and before both the water the camera is in. All that is seen through it asks here: the pass over the opaque surfaces
// (haze.frag), each transparent draw and particle for the way to itself, and a reflection's ray for its own. Needs
// frame.glsl.

#ifndef JETTISON_HAZED_GLSL
#define JETTISON_HAZED_GLSL

#include "environment_irradiance.glsl"
#include "fits.glsl"
#include "shafts.glsl"
#include "shafts_light.glsl"

// Whether the camera may be in water: never, for a program that draws only what is seen from over it.
#ifdef FROM_OVER_WATER
const bool kWater = false;
#else
const bool kWater = (kFitsLights & kFitsWater) != 0u;
#endif

// Whether there is any: what a program does for it, it does under this, to cost nothing where there is none.
const bool kHazed = (kFitsLights & (kFitsHaze | kFitsAir | kFitsFogs)) != 0u || kWater;
const bool kFogs = (kFitsLights & kFitsFogs) != 0u;
const bool kSceneHaze = (kFitsLights & (kFitsHaze | kFitsFogs)) != 0u;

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

// How thick the fogs the view sees are along a way from the camera, altogether.
float FogsThickness(vec3 way, float distance)
{
	float thickness = 0.0;
	if (kFogs)
		for (uint index = 0u; index < frame.fogCount.x; ++index)
			if (MeetsFog(frame.fogs[index], vec3(0.0), way, distance))
				thickness += FogAlong(frame.fogs[index], vec3(0.0), way, distance).thickness;
	return thickness;
}

// The light of a fog at a place in it: the cell's there, where a grid has it, and else its own.
vec3 LightOfFog(uint index, vec3 place)
{
	if ((kFitsLights & kFitsShafts) != 0u && frame.haze.albedo.a != 0.0)
	{
		vec3 at = PlaceInShafts(place);
		bool ahead = dot(place, vec3(frame.view[0][2], frame.view[1][2], frame.view[2][2])) < 0.0;
		if (ahead && all(greaterThanEqual(at, vec3(0.0))) && all(lessThanEqual(at, vec3(1.0))))
			return textureLod(shaftsLight, at, 0.0).rgb;
	}
	return frame.fogs[index].light.rgb;
}

// The haze's veil along a way with the first so many fogs in it. They are taken one after another into a fog of all so far,
// and of any two each is seen through what of the other lies before its middle, by that one's share of the way. So nothing
// is sorted, nothing jumps where one comes before another, and what they add up to is what the way stops altogether.
Veil AmongFogs(Veil haze, uint count, vec3 from, vec3 way, float distance)
{
	FogSpan all = FogSpan(0.0, 0.0, 0.0);
	float middle = 0.0;
	vec3 light = vec3(0.0);
	for (uint index = 0u; index < count; ++index)
	{
		if (!MeetsFog(frame.fogs[index], from, way, distance))
			continue;
		FogSpan one = FogAlong(frame.fogs[index], from, way, distance);
		if (one.thickness <= 0.0)
			continue;
		float ownMiddle = 0.5 * (one.enters + one.leaves);
		vec3 ownLight = LightOfFog(index, from + way * ownMiddle);
		if (all.thickness <= 0.0)
		{
			all = one;
			middle = ownMiddle;
			light = ownLight;
			continue;
		}
		float before = one.thickness * clamp((middle - one.enters) / (one.leaves - one.enters), 0.0, 1.0);
		float ownBefore = all.thickness * clamp((ownMiddle - all.enters) / (all.leaves - all.enters), 0.0, 1.0);
		float seen = (1.0 - exp(-all.thickness)) * exp(-before);
		float ownSeen = (1.0 - exp(-one.thickness)) * exp(-ownBefore);
		light = mix(light, ownLight, ownSeen / max(seen + ownSeen, 1.0e-20));
		middle = mix(middle, ownMiddle, one.thickness / (all.thickness + one.thickness));
		all = FogSpan(
		    all.thickness + one.thickness, min(all.enters, one.enters), max(all.leaves, one.leaves));
	}
	if (all.thickness <= 0.0)
		return haze;

	// And the haze by how much of it is before them, which it has a formula for.
	float before = HazeThicknessInBox(frame.haze, from, way, middle);
	float whole = max(HazeThicknessInBox(frame.haze, from, way, distance), 1.0e-20);
	float seen = (1.0 - exp(-all.thickness)) * exp(-before);
	float hazeSeen = exp(-all.thickness * (1.0 - min(before / whole, 1.0)));
	float through = haze.through.g * exp(-all.thickness);
	return Veil(
	    (light * seen + haze.light * hazeSeen) *
	        ((1.0 - through) / max(seen + (1.0 - haze.through.g) * hazeSeen, 1.0e-20)),
	    vec3(through));
}

// What the haze and the fogs past the end of the grid add, each by its own light and by how thick it is: from so far off
// which is before which is not told.
vec3 LightPastShafts(vec3 end, vec3 way, float distance)
{
	float whole = max(HazeThicknessInBox(frame.haze, end, way, distance), 1.0e-20);
	vec3 light = LightBeyondShafts(way) * whole;
	for (uint index = 0u; index < frame.fogCount.x; ++index)
	{
		if (!MeetsFog(frame.fogs[index], end, way, distance))
			continue;
		float thickness = FogAlong(frame.fogs[index], end, way, distance).thickness;
		light += frame.fogs[index].light.rgb * thickness;
		whole += thickness;
	}
	return light / whole;
}

// What the lit haze adds to the way from the camera, its share let through being the closed form's: to where the grid
// ends by the grid, and past that as the grid's far end has it.
Veil ShaftsFromEye(vec3 way, float distance)
{
	float through = exp(-HazeThicknessInBox(frame.haze, vec3(0.0), way, distance) - FogsThickness(way, distance));
	float ahead = -(mat3(frame.view) * way).z;
	float within = min(distance, kShaftsReach / max(ahead, 1.0e-6));
	vec3 place = PlaceInShafts(way * within);

	// A cell has the light to its far side, so its near side's is the cell before's.
	place.z -= 0.5 / frame.haze.cells.z;
	vec3 light = LightBefore(place);
	if (within >= distance)
		return Veil(light * (1.0 - through), vec3(through));
	float left = exp(-HazeThicknessInBox(frame.haze, vec3(0.0), way, within) - FogsThickness(way, within));
	vec3 past = kFogs ? LightPastShafts(way * within, way, distance - within) : LightBeyondShafts(way);
	return Veil(light * (1.0 - left) + past * (left - through), vec3(through));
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

// The scene's haze along a way with none of the fogs, which the grid has the light of too.
Veil HazeAlone(vec3 from, vec3 way, float distance)
{
	if ((kFitsLights & kFitsHazeBox) != 0u && frame.haze.air.y != 0.0)
	{
		float through = exp(-HazeThicknessInBox(frame.haze, from, way, distance));
		return Veil(frame.haze.light.rgb * (1.0 - through), vec3(through));
	}
	return HazeVeil(frame.haze, from, way, distance);
}

// The scene's haze along a way and the fogs in it, by the grid of their light in a view that has one.
Veil SceneHazeAlong(vec3 from, vec3 way, float distance)
{
	bool eye = from == vec3(0.0);
	bool lit = (kFitsLights & kFitsShafts) != 0u && frame.haze.albedo.a != 0.0;
	if (lit && eye)
		return ShaftsFromEye(way, distance);
	Veil haze = lit ? ShaftsFrom(from, way, distance) : HazeAlone(from, way, distance);
	return kFogs ? AmongFogs(haze, eye ? frame.fogCount.x : frame.fogCount.y, from, way, distance) : haze;
}

// The water the camera is in, along the part of a way that lies in it, by the open sky's light and the sun's; and the way
// from there on, which is all of it for a camera that is in none.
// shortcut: nothing shades it, so a lake in a cave is lit as one outside; by the grid of light shafts once water has them.
Veil VeilOfWater(inout vec3 from, vec3 way, inout float distance)
{
	if (!kWater || frame.underwater.stops.a == 0.0)
		return Veil(vec3(0.0), vec3(1.0));
	vec3 up = frame.underwater.depth.xyz;
	float sunHeight = max(dot(up, frame.sunDirection.xyz), 0.0) * frame.sunDirection.w;
	vec3 light = frame.sunColorLux.rgb * (frame.sunColorLux.a * sunHeight / kPi) +
	             textureLod(environmentIrradiance, up, 0.0).rgb * kNitsPerWhite;
	float inWater = WayInWater(frame.underwater, from, way, distance);
	Veil veil = WaterVeil(frame.underwater, from, way, inWater, light);
	from += way * inWater;
	distance -= inWater;
	return veil;
}

// Along a way of so many metres, from a place in render space. What it leads to is of the draw with that object
// ID, over which the program of a body's own surface may have laid its air already (planet.frag).
Veil VeilAlong(vec3 from, vec3 way, float distance, float object)
{
	Veil veil = Veil(vec3(0.0), vec3(1.0));
	Veil water = VeilOfWater(from, way, distance);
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
	if (kSceneHaze)
		veil = VeilBefore(SceneHazeAlong(from, way, distance), veil);
	return kWater ? VeilBefore(water, veil) : veil;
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
	float distance = kHazeFarthest;
	Veil water = VeilOfWater(from, way, distance);
	if (!kSceneHaze)
		return water;
	Veil veil = SceneHazeAlong(from, way, distance);
	return kWater ? VeilBefore(water, veil) : veil;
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
