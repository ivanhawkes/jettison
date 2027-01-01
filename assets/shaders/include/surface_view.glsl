// What a lit program's variant built with SHOWS_VIEW, under its name with _view (Render::kViewVariantSuffix), gives in
// place of a surface's light (docs/rendering.md, "The views of cost" and "A surface's own values"): all it made of the
// surface up to there is its own, so a view cannot differ from what is lit. Needs lighting.glsl's, which includes it, and
// material.glsl.

#ifndef JETTISON_SURFACE_VIEW_GLSL
#define JETTISON_SURFACE_VIEW_GLSL

#include "checker.glsl"
#include "colour.glsl"
#include "cost.glsl"

// Set before the surface is shaded: its object ID, its vertices' normal, how much its metal changes over a pixel, and the
// colour its checker has.
uint viewObject = 0u;
vec3 viewNormal = vec3(0.0);
float viewMetalTurns = 0.0;
vec3 viewChecker = vec3(0.0);

// A blended surface is shown where it covers as much: a hair under half, which is what a sheet of glass often has all over.
const float kViewCovered = 0.49;

// The lamps' rays as dots, in pixels from one to the next and across.
const float kRayDotEvery = 10.0;
const float kRayDotRadius = 3.0;

// A metal that changes by more than this from a pixel to the next is at an edge, or dirt's.
const float kMetalTurns = 1.0 / 512.0;

// What no real surface has is striped with this, in pixels from one stripe to the next and across.
const vec3 kFaultColour = vec3(1.0, 0.0, 1.0);
const float kFaultEvery = 12.0;
const float kFaultWide = 3.0;

uint SurfaceFaults(Costs costs, Surface surface, Lobes lobes)
{
	vec3 colour = surface.baseColor;
	uint faults = 0u;
	if (max(colour.r, max(colour.g, colour.b)) < costs.mark.x)
		faults |= kFaultDark;

	// Silver is whiter than snow by right, and clear glass has no colour of its own.
	if (min(colour.r, min(colour.g, colour.b)) > costs.mark.y && surface.metallic < costs.mark.z &&
	    lobes.transmission == 0.0)
		faults |= kFaultBright;
	if (surface.metallic > costs.mark.z && surface.metallic < costs.mark.w && viewMetalTurns < kMetalTurns)
		faults |= kFaultHalfMetal;
	return faults;
}

// How many lamps' rays the lit program traces here.
uint LampRays(Lobes lobes, vec3 normal, vec3 renderPosition, uint cluster)
{
	ShadowedLights shadowed = NoShadowedLights();
	if (cluster >= kClusterCount)
		return 0u;
	uvec2 entry = clusterLights[cluster];
	uint count = ClusterLightCount(entry);
	vec3 horizon = SurfaceHorizon(lobes, normal);
	for (uint index = 0u; index < count; ++index)
		SortLight(ClusterLight(entry, index), renderPosition, horizon, shadowed);
	return shadowed.count;
}

vec3 SurfaceView(
    Surface surface, Lobes lobes, vec3 normal, vec3 renderPosition, vec3 toViewer, uint cluster)
{
	Costs costs = Costs(frame.costs);
	float shape = mix(kCostEdge, 1.0, abs(dot(viewNormal, toViewer)));
	uint element = 0u;
	float amount = 0.0;
	vec3 colour = vec3(0.0);
	if (costs.view == kCostShadows)
	{
		uint rays = costs.lampRays != 0u ? LampRays(lobes, normal, renderPosition, cluster) : 0u;
		uint thing = ShadowThing(costs, viewObject, draw.shadowCascade);
		colour = ShadowWhyColour(costs, thing);
		if (rays != 0u && length(mod(gl_FragCoord.xy, kRayDotEvery) - 0.5 * kRayDotEvery) < kRayDotRadius)
			colour = HeatColor(rays, kShadowedLightsPerPixel);
		colour *= shape;
		element = thing | rays << kShadowRaysShift;
	}
	else if (costs.view == kCostChecker)
	{
		colour = viewChecker * shape;
		amount = viewSquare;
	}
	else
	{
		uint faults = SurfaceFaults(costs, surface, lobes);
		element = packUnorm4x8(vec4(LinearToSrgb(clamp(surface.baseColor, 0.0, 1.0)), surface.roughness));
		amount = surface.metallic + 2.0 * float(faults);
		uint shown = kFaultDark | kFaultBright;
		if (costs.view == kCostAlbedo)
			colour = surface.baseColor;
		else
		{
			// As a grey that is its number on the screen, which encodes what it is given.
			colour = SrgbToLinear(vec3(costs.view == kCostMetal ? surface.metallic : surface.roughness));
			shown = costs.view == kCostMetal ? kFaultHalfMetal : 0u;
		}
		if ((faults & shown) != 0u && mod(gl_FragCoord.x + gl_FragCoord.y, kFaultEvery) < kFaultWide)
			colour = kFaultColour;
	}
	if (uvec2(gl_FragCoord.xy) == costs.pointer)
	{
		costs.under.draw = draw.shadowCascade + 1u;
		costs.under.object = viewObject;
		costs.under.element = element;
		costs.under.amount = amount;
	}
	return colour;
}

#endif
