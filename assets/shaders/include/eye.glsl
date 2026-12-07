// The eye (docs/rendering.md, "Eyes"): a cornea over an iris, as MetaHuman's eyeball draws it, one
// surface, the cornea's, its base colour map the iris and the sclera painted flat about the map's
// centre. The iris is seen through the cornea by parallax: the view, refracted into the cornea at its
// IOR, travels down to the iris's plane, the cornea's height above it, and the iris is read where it
// lands (docs/decisions.md, "Rendering"). mesh.frag's EYE variant reads it.
//
// Written in the subset of GLSL that GLM also compiles as C++ (brdf.glsl says which), so the render
// suite checks this source (BrdfTests.cpp) against scripts/brdf-reference.py.

#ifndef JETTISON_EYE_GLSL
#define JETTISON_EYE_GLSL

// The least cosine at which the refracted view meets the iris's plane: a floor that keeps the way to it
// finite where the view grazes the cornea.
const float kMinIrisCosine = 0.1f;

// The cornea's height above the iris's plane at a distance from the iris's centre, the distance and
// the radius in one unit: a dome, the height at the centre falling as the square of the distance, to
// nothing at the iris's rim, the limbus, and beyond it.
float CorneaHeight(float distance, float irisRadius, float centreHeight)
{
	if (irisRadius <= 0.0f)
		return 0.0f;
	float within = distance / irisRadius;
	return centreHeight * max(1.0f - within * within, 0.0f);
}

// Where the view, refracted into the cornea at its IOR, meets the iris's plane a height below the
// surface, from the point shaded, in the surface's plane: the iris is read that far away. The normal
// and the view, towards the viewer, are unit vectors; the plane is taken parallel to the surface,
// which it is at the iris's centre, where the height is greatest.
vec3 IrisParallax(vec3 normal, vec3 view, float height, float ior)
{
	vec3 refracted = refract(-view, normal, 1.0f / ior);
	float down = max(-dot(refracted, normal), kMinIrisCosine);
	return (refracted - normal * dot(refracted, normal)) * (height / down);
}

// How steeply the iris rises to its rim, a dish under the cornea: so light from one side is brightest
// on the other. Set by Betty's beside Unreal's (2026-12-07).
const float kIrisDish = 0.42f;

// The normal an iris is lit by, from the cornea's over it, at the way outwards from the iris's centre
// along the surface, in iris radii; the cornea's dome, as high as given in iris radii, taken off it,
// and the dish put on.
vec3 IrisNormal(vec3 corneaNormal, vec3 outwards, float domeHeight)
{
	return normalize(corneaNormal - outwards * (2.0f * domeHeight + kIrisDish));
}

// The limbal ring, the iris darkened about its rim where it meets the sclera: the share of the colour
// left at a distance from the iris's centre, one less the strength at the rim, rising smoothly to all
// of it a width either side.
float LimbalDarkening(float distance, float irisRadius, float width, float strength)
{
	if (width <= 0.0f)
		return 1.0f;
	float away = abs(distance - irisRadius) / width;
	return 1.0f - strength * (1.0f - smoothstep(0.0f, 1.0f, away));
}

#endif
