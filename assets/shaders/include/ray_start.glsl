// How far off a surface a ray towards a light starts (lighting.glsl's RayStart), for the lit programs, which
// trace from it, and the depth prepass, which leaves it for the soft shadows' pass.
//
// It is written in the subset of GLSL that GLM also compiles as C++, as post.glsl is.

#ifndef JETTISON_RAY_START_GLSL
#define JETTISON_RAY_START_GLSL

// The sine of a light's height over a triangle from which its ray's start is not moved to the smooth
// surface.
const float kBulgeSine = 0.25f;

// Along the surface's normal, in metres: stray, how far the triangles traced may be from those drawn; bulge, how
// far off its triangle the smooth surface is, by as much as the light is sunk to it, whose sine over it is
// height; and so much for each metre it is away.
float RayLift(float stray, float bulge, float height, float away, float perMetre)
{
	float sunken = clamp(1.0f - height / kBulgeSine, 0.0f, 1.0f);
	return stray + max(bulge, 0.0f) * sunken + away * perMetre;
}

#endif
