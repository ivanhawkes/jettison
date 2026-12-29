// The scene's haze (docs/rendering.md, "Haze"): a colour, a density and how fast it thins with height, and what
// a straight way through it adds and lets through, in closed form. hazed.glsl asks it for the frame, with the
// air of the bodies.
//
// Written in the subset of GLSL that GLM also compiles: render/Haze.h is this source as C++, which the render
// suite checks against sums over many small steps.

#ifndef JETTISON_HAZE_GLSL
#define JETTISON_HAZE_GLSL

// Render::GpuHaze, which PackHaze fills.
struct Haze
{
	// rgb: the light that is seen of it where nothing is seen through it, in nits; a: the share it stops a metre
	// at its base, 0 for no haze.
	vec4 light;
	// A place's height over the base, in the heights the haze thins by e over: along xyz, from the camera's, w.
	vec4 rise;
	// x: 1 in a frame with something in a body's air; y: 1 for a haze that fills its box and no more; z: how much of
	// the sun's light the haze and the fogs are lit by.
	vec4 air;
	// rgb: the share of the sun's and the lamps' light it stops that it sends on; a: 1 in a view with a grid of that
	// light (shafts.glsl), 0 in one that shows none of it.
	vec4 albedo;
	// The grid's cells across, down and deep, and w: the frame's turn.
	vec4 cells;
	// The box's axes, xyz: how many half sides a metre each way is along each, w: the camera's place, from the middle.
	vec4 toBox[3];
};

// What lies along a way: the light it adds, in nits, and the share of what is behind it that it lets through.
struct Veil
{
	vec3 light;
	vec3 through;
};

// The most a density's exponent is allowed, so that one far below the base is still a float.
const float kHazeMostExponent = 50.0f;

// The heights climbed under which a way is as good as level: a difference of two exponentials would lose
// itself in a float, and three terms of its series are good to a few parts in ten million.
const float kHazeLevel = 0.02f;

// How far a way that meets nothing goes, in metres: past any haze that thins.
const float kHazeFarthest = 1.0e9f;

// The half sides of its box a metre has to climb for a way not to be along a face.
const float kHazeAlongFace = 1.0e-9f;

// How much more of the light goes on nearly as it came than back: Henyey and Greenstein's g. A best guess, for a haze of
// dust and droplets; a thick fog's own is over 0.8, and hides all but a lamp's glare.
const float kHazeForwards = 0.35f;

// The share of the light that comes to a place that goes on a way, a steradian, by the cosine between the two.
float HazePhase(float along)
{
	const float g = kHazeForwards;
	float across = 1.0f + g * g - 2.0f * g * along;
	return (1.0f - g * g) / (4.0f * 3.14159265f * across * sqrt(across));
}

// How thick the haze is along a way: the share let through is e to the less of it.
float HazeThickness(Haze haze, vec3 from, vec3 way, float distance)
{
	float height = dot(vec3(haze.rise), from) + haze.rise.w;
	float climbed = dot(vec3(haze.rise), way) * distance;
	float here = exp(min(-height, kHazeMostExponent));
	float there = exp(min(-(height + climbed), kHazeMostExponent));
	float mean = here * (1.0f - climbed * (0.5f - climbed / 6.0f));
	if (abs(climbed) >= kHazeLevel)
		mean = max((here - there) / climbed, min(here, there));
	return haze.light.a * distance * mean;
}

// The metres along a way at which it comes into the haze's box and leaves it: none of it is where the second is no more
// than the first.
vec2 HazeInBox(Haze haze, vec3 from, vec3 way, float distance)
{
	float enters = 0.0f;
	float leaves = distance;
	for (int axis = 0; axis < 3; ++axis)
	{
		float at = dot(vec3(haze.toBox[axis]), from) + haze.toBox[axis].w;
		float goes = dot(vec3(haze.toBox[axis]), way);
		if (abs(goes) < kHazeAlongFace)
		{
			if (abs(at) > 1.0f)
				return vec2(0.0f, 0.0f);
			continue;
		}
		float low = (-1.0f - at) / goes;
		float high = (1.0f - at) / goes;
		enters = max(enters, min(low, high));
		leaves = min(leaves, max(low, high));
	}
	return vec2(enters, leaves);
}

// The same of a haze that may fill its box and no more. Apart, for the programs of one that does not are to be those
// they were, to the last bit of what they work out.
float HazeThicknessInBox(Haze haze, vec3 from, vec3 way, float distance)
{
	if (haze.air.y == 0.0f)
		return HazeThickness(haze, from, way, distance);
	vec2 inside = HazeInBox(haze, from, way, distance);
	if (inside.y <= inside.x)
		return 0.0f;
	return HazeThickness(haze, from + way * inside.x, way, inside.y - inside.x);
}

Veil HazeVeil(Haze haze, vec3 from, vec3 way, float distance)
{
	float through = exp(-HazeThickness(haze, from, way, distance));
	return Veil(vec3(haze.light) * (1.0f - through), vec3(through));
}

// One veil seen through another.
Veil VeilBefore(Veil near, Veil far)
{
	return Veil(near.light + near.through * far.light, near.through * far.through);
}

#endif
