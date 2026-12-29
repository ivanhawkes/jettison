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
	// x: 1 in a frame with something in a body's air.
	vec4 air;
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
