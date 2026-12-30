// What light reaches a place: the sky's past the trees, and the sun's and lamps' past what stands before them
// (docs/rendering.md). lighting.glsl shades a surface by it. It takes nothing that is a fragment stage's own, for a
// program that lights from its vertices. Needs frame.glsl.

#ifndef JETTISON_LIGHT_REACH_GLSL
#define JETTISON_LIGHT_REACH_GLSL

#extension GL_EXT_texture_shadow_lod : require

#include "canopy_map.glsl"
#include "light_list.glsl"
#include "probes.glsl"
#include "ray_start.glsl"
#include "shadows.glsl"
#include "far_hills_map.glsl"
#ifdef RAY_QUERY
#include "rays.glsl"
#endif

// The sky's cosine-weighted irradiance over pi (Render::Environment), of one level, read at it explicitly.
layout(set = 0, binding = 5) uniform samplerCube environmentIrradiance;

// What stands between a place and the sky: the trees over it and beside it (docs/rendering.md, "Light under trees").
// As the camera sees it, or as a ray that comes to it does.
Shelter ShelterAt(vec3 renderPosition, bool seen)
{
	Shelter shelter;
	shelter.cover = 0.0;
	if (!HasCanopy())
		return shelter;
	vec2 at = renderPosition.xz;
	float height = renderPosition.y - frame.canopy[0].y;
	float beside = frame.canopyBeside.x;
	vec3 here = CanopyAt(at);
	vec3 sides[4] = vec3[4](
	    CanopyAt(at + vec2(beside, 0.0)), CanopyAt(at - vec2(beside, 0.0)), CanopyAt(at + vec2(0.0, beside)),
	    CanopyAt(at - vec2(0.0, beside)));
	vec4 whole = vec4(sides[0].r, sides[1].r, sides[2].r, sides[3].r);
	if (here.r + dot(whole, vec4(1.0)) <= 0.0)
		return shelter;
	vec4 above = vec4(
	    LeavesAbove(sides[0], height), LeavesAbove(sides[1], height), LeavesAbove(sides[2], height),
	    LeavesAbove(sides[3], height));
	float sunHeight = max(frame.sunDirection.y, 0.0) * frame.sunDirection.w;
	shelter = ShelterOf(
	    LeavesAbove(here, height), above, here.r, whole,
	    textureLod(environmentIrradiance, vec3(0.0, 1.0, 0.0), 0.0).rgb,
	    frame.sunColorLux.rgb * (frame.sunColorLux.a * sunHeight / (kPi * kNitsPerWhite)), sunHeight);
	if (seen)
		shelter = SeenShelter(shelter, -normalize(renderPosition), frame.canopyBeside.y);
	return shelter;
}

// All that says what surrounds a place: the trees, and the probes of the rooms it is in (probes.glsl).
struct Surroundings
{
	Shelter shelter;
	ProbesAbout probes;
	// Whether the probes' light is laid already with the rest that falls on the surface (lighting.glsl's LaidProbes).
	bool laid;
};

// The share of the light on its back that comes through a thin surface, by colour, 0 for any other: set before one is lit,
// by a program for what it draws and by a ray for what it hits.
vec3 backThrough = vec3(0.0);

// Of a surface with a normal, or of a place alone, whose normal is 0, for the light on what faces a way, and along another
// where a lobe mirrors: the probes are read for the two at once. For a thin surface they are read for its back in place of
// what it mirrors, which is as what falls on its front.
#if PROBE_WAYS == 2
Surroundings SurroundingsAt(vec3 renderPosition, vec3 normal, vec3 facing, vec3 mirrored, bool seen)
{
	bool thin = backThrough != vec3(0.0);
	ProbesAbout probes = ProbesAt(renderPosition, normal, facing, thin ? -facing : mirrored);
	if (thin)
		probes = ProbesAbout(probes.share, probes.facing + probes.mirrored * backThrough, probes.facing);
	return Surroundings(ShelterAt(renderPosition, seen), probes, false);
}
#endif

// The one way in for light that comes straight from no lamp and not from the sun, in nits: over pi on a surface that
// faces a way at a place, with a share under trees of what falls on its back; and as a lobe of a roughness mirrors it
// along a direction. The cubes and the shelter are in whites (sky.frag's CAPTURE), and are made nits after they meet: a
// compiler that rounds the two another way would have the open's light differ by a step for there being a wood elsewhere.
// The probes' is of the ways that the surroundings were asked for.
vec3 SurroundingIrradiance(Surroundings around, vec3 normal, float through)
{
	Shelter shelter = around.shelter;
	if (around.laid)
	{
		vec3 whole = around.probes.facing;
		if (through > 0.0 && shelter.cover > 0.0)
			whole += ShelteredLight(shelter, -normal, textureLod(environmentIrradiance, -normal, 0.0).rgb) *
			         (through * shelter.cover * (1.0 - around.probes.share));
		return whole * kNitsPerWhite;
	}
	if (around.probes.share >= 1.0)
		return around.probes.facing * kNitsPerWhite;
	vec3 light = textureLod(environmentIrradiance, normal, 0.0).rgb;
	if (shelter.cover > 0.0)
	{
		light = ShelteredLight(shelter, normal, light);
		if (through > 0.0)
			light += ShelteredLight(shelter, -normal, textureLod(environmentIrradiance, -normal, 0.0).rgb) *
			         (through * shelter.cover);
	}
	if (around.probes.share > 0.0)
		light = mix(light, around.probes.facing, around.probes.share);
	return light * kNitsPerWhite;
}

#ifdef RAY_QUERY
// The surface a ray towards a light starts from (LeaveSurface, or a reflection's hit): its vertices'
// normal; the triangle's own, on the vertices' side; how far the triangles traced may stray from those
// drawn, in metres (GpuInstance::meshlet's w); and how far along the normal the smooth surface the
// triangle stands for is from it. A particle has no surface, and a planet no triangles that are traced,
// and they leave all four.
struct RaySurface
{
	vec3 normal;
	vec3 face;
	float stray;
	float bulge;
};
RaySurface raySurface = RaySurface(vec3(0.0), vec3(0.0), 0.0, 0.0);
#endif

// The sun's shadow maps (Render::Renderer's sun-shadows pass): one layer per cascade, reversed
// depth, sampled with a comparison that passes where the receiver is at least as near the sun as
// what the map holds.
layout(set = 0, binding = 10) uniform sampler2DArrayShadow sunShadowMap;

// How far a receiver is moved along its normal before it is looked up, in texels of its cascade, at
// a surface edge-on to the sun; facing the sun, it is not moved. With the shadow pass's slope bias
// this is what keeps a lit surface from shadowing itself.
const float kShadowNormalOffset = 1.5;

// The view depth of a render-space point.
float ViewDepth(vec3 renderPosition)
{
	return -(frame.view * vec4(renderPosition, 1.0)).z;
}

#ifdef RAY_QUERY
// Where a ray from a surface towards a light starts: off the surface, on the side of it the normal is,
// by what the triangles traced may stray from those drawn, so neither shadows the other: what the
// instance's levels of detail are out by, and some pixels' breadth there (frame.environment.z), which a
// cut of meshlets is out by at most and the float positions far less; and to where the smooth surface
// is, if that is further out than the triangle. That last only as the light sinks to the triangle's
// plane: one the light is well over is not shadowed by its neighbours, and a flat face whose vertices'
// normals are bent, as a panel's with soft edges, would have the shadows that fall on it bent as they
// are. The spread, skin's, lifts it further, to where the light that scatters back under the shadow's
// edge comes in.
vec3 RayStart(vec3 renderPosition, vec3 normal, vec3 toLight, float away, float spread)
{
	float side = dot(raySurface.normal, normal) < 0.0 ? -1.0 : 1.0;
	float lift = RayLift(
	                 raySurface.stray, side * raySurface.bulge, side * dot(raySurface.face, toLight), away,
	                 frame.environment.z) +
	             spread;
	return renderPosition + raySurface.normal * (side * lift);
}

// The end of the range a light's ray is taken over, across which its shadow fades out, and what panes made of it.
float FadeOutOfRange(float lit, float away)
{
	float fade = ShadowCascadeBlend(away, kShadowRayRange);
	if (kPanes)
		paneTint = mix(paneTint, vec3(1.0), fade);
	return mix(lit, 1.0, fade);
}

// How much of the sun reaches a place at a view depth, by one ray: all or none of it, but across the end
// of the range the shadow fades out over; what panes leave of that is in paneTint. One where it casts no shadow, as the
// cascades have it: past the range, and for a surface facing away.
float SunShadow(vec3 renderPosition, vec3 normal, float depth)
{
	paneTint = vec3(1.0);
	float away = length(renderPosition);
	vec3 toSun = frame.sunDirection.xyz;
	if (dot(normal, toSun) <= 0.0 || away >= kShadowRayRange)
		return 1.0;
	vec3 origin = RayStart(renderPosition, normal, toSun, away, 0.0);
	return FadeOutOfRange(LightReaching(origin, toSun, kNoEnd, kLightInstances), away);
}

// A light's ray: where it starts, its way, unit length, and how far it goes.
struct LightRay
{
	vec3 origin;
	vec3 way;
	float end;
};

// The ray from a surface to a local light, which goes no further than the light; false where the light
// casts no shadow there: past the range, or as near as the light's own breadth. It starts `past` metres
// nearer the light than the surface is, past flesh the light has come through.
bool LocalRay(vec3 renderPosition, vec3 normal, Light light, float past, out LightRay ray)
{
	float away = length(renderPosition);
	vec3 toLight = light.positionRange.xyz - renderPosition;
	float distance = length(toLight);
	if (away >= kShadowRayRange || distance <= past + kLampRadius)
		return false;
	toLight /= distance;
	ray.origin = RayStart(renderPosition + toLight * past, normal, toLight, away, 0.0);
	ray.way = light.positionRange.xyz - ray.origin;
	distance = length(ray.way);
	if (distance <= kLampRadius)
		return false;
	ray.way /= distance;
	ray.end = distance - kLampRadius;
	return true;
}

// How much of a local light reaches a place, by one ray: all or none of it, fading out at the end of the
// range as the sun's does, and paneTint as there.
float LocalShadow(vec3 renderPosition, vec3 normal, Light light, float past)
{
	paneTint = vec3(1.0);
	LightRay ray;
	if (!LocalRay(renderPosition, normal, light, past, ray))
		return 1.0;
	return FadeOutOfRange(
	    LightReaching(ray.origin, ray.way, ray.end, kLightInstances), length(renderPosition));
}

// A light of a surface's cluster sorted by its shadow: the light to add now, unshadowed, or kNoLight. One
// that does not cast is added; one that does joins the nearest, whose rays are traced once every light is
// sorted, and the one it leaves without a ray, if there is one, is added. One that casts and cannot reach
// the surface takes no ray from one that does: out of its range or cone, or below the horizon, the plane
// the horizon's normal gives, where the surface itself is in its way. That is the vertices' normal, not the
// shaded one, which a normal map and the camera move, or none for what has no side to be behind.
uint SortLight(uint index, vec3 renderPosition, vec3 horizon, inout ShadowedLights shadowed)
{
	Light light = lights[index];
	if (!LightCastsShadows(light.directionType.w))
		return index;
	LightArrival arrival = ArrivalOf(light, renderPosition);
	// Of a light with a shape, a part may be over the horizon that its middle is under.
	bool dark = ShapeOf(light) == kShapeNone && dot(horizon, arrival.direction) < 0.0;
	if (light.colorCandelas.a * arrival.attenuation <= 0.0 || dark)
		return kNoLight;
	vec3 toLight = light.positionRange.xyz - renderPosition;
	shadowed = KeepNearest(shadowed, index, dot(toLight, toLight));
	return shadowed.left;
}
#endif

// The most texels apart the shadow's taps spread to: further, the bilinear taps no longer meet.
const float kMostShadowSpread = 2.0;

// How much of the sun reaches a point in one cascade: the share of a 4 x 4 texel neighbourhood that
// is no further from the sun than the map holds, as nine bilinear comparison taps a texel apart, or
// as many texels as the spread, in metres, makes it, at most kMostShadowSpread, if that is more.
float CascadeShadow(
    uint cascade, vec3 renderPosition, vec3 normal, float sinToSun, float spread)
{
	float texelSize = cascade == kCloseShadowMap ? frame.closeShadow.y : frame.shadowTexels[cascade];
	vec3 offset = normal * (texelSize * kShadowNormalOffset * sinToSun);
	vec3 coordinate = ShadowMapCoordinate(frame.shadowMatrices[cascade], renderPosition + offset);
	vec2 texel = clamp(spread / texelSize, 1.0, kMostShadowSpread) /
	             vec2(textureSize(sunShadowMap, 0).xy);
#ifdef RAY_QUERY
	// The four at the corners cover the same texels, as finely as shows in one layer of many.
	if (blendedStrand)
	{
		float corners = 0.0;
		for (uint corner = 0u; corner < 4u; ++corner)
			corners += textureLod(
			    sunShadowMap,
			    vec4(
			        coordinate.xy + (2.0 * vec2(corner & 1u, corner >> 1u) - 1.0) * texel,
			        float(cascade), coordinate.z),
			    0.0);
		return 0.25 * corners;
	}
#endif
	float lit = 0.0;
	// By the level, which the maps have one of: the lookups are in control flow that differs between fragments, where
	// implicit gradients are undefined, and explicit ones, of nothing, take far longer (docs/rendering.md, "Sun shadows").
	for (int y = -1; y <= 1; ++y)
		for (int x = -1; x <= 1; ++x)
			lit += textureLod(
			    sunShadowMap,
			    vec4(coordinate.xy + vec2(x, y) * texel, float(cascade), coordinate.z), 0.0);
	return lit / 9.0;
}

#ifndef RAY_QUERY
// The maps hold no panes.
const vec3 paneTint = vec3(1.0);

// How much of the sun reaches a surface at a view depth: one where it casts no shadow (none this
// frame, past the shadow distance, or a surface facing away, which the sun lights only through a
// surface that lets light through, looked up by its back's normal, or past skin's terminator, looked
// up by its normal mirrored to face the sun),
// and otherwise its cascade's answer, blended into the next cascade's, or out of shadow past the
// last, across the end of the cascade; nearer than the close map's end, the close map's, blended into
// the cascades' across the end of it.
float SunShadow(vec3 renderPosition, vec3 normal, float depth, float spread)
{
	float nDotL = dot(normal, frame.sunDirection.xyz);
	if (frame.counts.z == 0u || nDotL <= 0.0)
		return 1.0;
	uint cascade = ShadowCascadeAt(depth, frame.shadowSplits);
	if (cascade >= kShadowCascades)
		return 1.0;
	float sinToSun = sqrt(max(1.0 - nDotL * nDotL, 0.0));
	// The map looked up, and the one blended into across the end of it.
	uint map = cascade;
	uint next = cascade + 1u;
	float blend = ShadowCascadeBlend(depth, frame.shadowSplits[cascade]);
	if (depth < frame.closeShadow.x)
	{
		map = kCloseShadowMap;
		next = cascade;
		blend = ShadowCascadeBlend(depth, frame.closeShadow.x);
	}
	float lit = CascadeShadow(map, renderPosition, normal, sinToSun, spread);
	if (blend > 0.0)
	{
		float beyond = next < kShadowCascades
		                   ? CascadeShadow(next, renderPosition, normal, sinToSun, spread)
		                   : 1.0;
		lit = mix(lit, beyond, blend);
	}
	return lit;
}

float SunShadow(vec3 renderPosition, vec3 normal, float depth)
{
	return SunShadow(renderPosition, normal, depth, 0.0);
}
#endif

#endif
