// The one lighting implementation (docs/rendering.md): every lit program
// shades a surface through ShadeSurfaceSunlit, which adds the sun, the local lights of the cluster the
// fragment falls in and the environment, all through brdf.glsl. The sun is shadowed through its
// cascades (shadows.glsl), or, in the programs' RAY_QUERY variants (Render::DevicePaths::rayShadows), by
// a ray (rays.glsl), as the local lights that cast are, which nothing shadows otherwise.
//
// Fragment stages only, since it finds the cluster from gl_FragCoord. Needs frame.glsl.

#ifndef JETTISON_LIGHTING_GLSL
#define JETTISON_LIGHTING_GLSL

#include "brdf.glsl"
#include "canopy_map.glsl"
#include "clusters.glsl"
#include "debug_view.glsl"
#include "light_list.glsl"
#include "post.glsl"
#include "ray_start.glsl"
#include "shadows.glsl"
#include "soft_shadows.glsl"
#ifdef RAY_QUERY
#include "rays.glsl"
#endif

// The star system's environment (Render::Environment): the sky's radiance prefiltered for GGX at
// one roughness per level, its cosine-weighted irradiance over pi, and the lookup table by n.v and
// roughness: the split sum's scale and bias, and the sheen's albedo (brdf_lut.frag). The irradiance and
// the table have one level each, read at it explicitly (textureLod), so the lighting takes no
// derivatives and a pixel may skip it on its own, as mesh.frag's surface that only darkens does.
layout(set = 0, binding = 4) uniform samplerCube environmentSpecular;
layout(set = 0, binding = 5) uniform samplerCube environmentIrradiance;
layout(set = 0, binding = 6) uniform sampler2D brdfLut;

// Pre-integrated skin's lookup table (skin_lut.frag): IntegrateSkinDiffusion by n.l across and by the
// square root of the curvature over kSkinMaxCurvature down.
layout(set = 0, binding = 19) uniform sampler2D skinLut;

// The share of the ambient light that reaches the opaque surface in this pixel, as the ambient
// occlusion passes left it (docs/rendering-effects.md, "Ambient occlusion"), or 1 in a frame without them.
// The image is of the opaque surfaces, so only their programs read it.
layout(set = 0, binding = 16) uniform sampler2D ambientAccessMap;

float SurfaceAmbientAccess()
{
	if (frame.effects.x == 0u)
		return 1.0;
	return texelFetch(ambientAccessMap, ivec2(gl_FragCoord.xy), 0).r;
}

// The radiance prefiltered for a lobe of a roughness, along a direction, in nits, which the cubes hold as whites
// (sky.frag's CAPTURE).
vec3 PrefilteredRadiance(vec3 direction, float roughness)
{
	return textureLod(environmentSpecular, direction, roughness * frame.environment.x).rgb * kNitsPerWhite;
}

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

// The one way in for light that comes straight from no lamp and not from the sun, in nits: over pi on a surface that
// faces a way at a place, with a share under trees of what falls on its back; and as a lobe of a roughness mirrors it
// along a direction. The cubes and the shelter are in whites (sky.frag's CAPTURE), and are made nits after they meet: a
// compiler that rounds the two another way would have the open's light differ by a step for there being a wood elsewhere.
vec3 SurroundingIrradiance(Shelter shelter, vec3 normal, float through)
{
	vec3 light = textureLod(environmentIrradiance, normal, 0.0).rgb;
	if (shelter.cover > 0.0)
	{
		light = ShelteredLight(shelter, normal, light);
		if (through > 0.0)
			light += ShelteredLight(shelter, -normal, textureLod(environmentIrradiance, -normal, 0.0).rgb) *
			         (through * shelter.cover);
	}
	return light * kNitsPerWhite;
}

vec3 SurroundingRadiance(Shelter shelter, vec3 direction, float roughness)
{
	vec3 light = textureLod(environmentSpecular, direction, roughness * frame.environment.x).rgb;
	if (shelter.cover > 0.0)
		light = ShelteredLight(shelter, direction, light);
	return light * kNitsPerWhite;
}

// The share of the light that falls on the back of the surface that comes through it, for a leaf's under trees: set
// before it is lit. In the open a leaf is lit by what falls on its front alone, as it was before there were trees.
float leafThrough = 0.0;

// Whether the surface is a tree's leaf, among the others of its branch.
bool leafOfTree = false;

// The environment's light on a surface: the base's by the split sum (EnvironmentBase), the specular
// lobe's prefiltered radiance along the reflection, about its bent normal where it is anisotropic. The
// sheen is the radiance prefiltered at its roughness, by its colour and albedo, over what it leaves the
// base; the coat is a second specular sample, along its own reflection at its own roughness, over
// what its Fresnel term leaves of both. The ambient access dims them all, each specular by as much
// of it as its lobe is wide, but the light let through from behind. Where the program is built with
// REFLECTIONS, what the base's lobe and the coat's mirror is the scene's, by a ray each
// (reflections.glsl's MirrorScene).
// How rough hair's lobes are at least under the sky: light from a hemisphere of directions blurs its
// highlights into a sheen, as a lobe this wide does.
const float kHairSkyRoughness = 0.6;

// Hair has no mirror to sample the sky by. The sky's light on it is the irradiance from across the
// fibre, towards the viewer, through the fibre's own scattering of a light from there (HairScattering),
// its lobes widened to the sky's and nothing through from behind, taken over the half of the directions
// that side (2 pi) and at most all of it.
vec3 HairEnvironment(Surface surface, Lobes lobes, Shelter shelter, vec3 toViewer, float access)
{
	vec3 t = lobes.hairTangent;
	vec3 across = toViewer - t * dot(t, toViewer);
	vec3 facing = dot(across, across) > 1e-6 ? normalize(across) : toViewer;
	Surface sky = surface;
	sky.roughness = max(surface.roughness, kHairSkyRoughness);
	Lobes front = lobes;
	front.hairBacklit = 0.0;
	vec3 response = min(HairScattering(sky, front, toViewer, facing) * (2.0 * kPi), vec3(1.0));
	return SurroundingIrradiance(shelter, facing, 0.0) * response * access;
}

#ifdef RAY_QUERY
// The share of the sun that reaches the opaque surface in this pixel, as the soft shadows' passes left it
// (docs/rendering.md, "Soft shadows"), in a frame that has them (frame.sunDisc's w). The image is of the opaque
// surfaces, so a program says before it lights one (readsShadowMasks).
layout(set = 0, binding = 28) uniform sampler2D sunShadowMask;
bool readsShadowMasks = false;

// The same of the one lamp whose shadow is soft there, in a frame that has them (frame.clusterDepth's z), and which
// lamp that is with how far the mask stands in for its hard ray (soft_shadows.glsl's PackLamp).
layout(set = 0, binding = 29) uniform sampler2D lampShadowMask;
layout(set = 0, binding = 30) uniform sampler2D shadowLamps;
#endif

#ifdef REFLECTIONS
#include "glossy.glsl"

// Whether the material may mirror the scene, by a ray (PipelineCache.h's kMirrorsConstant): what traces
// one and lights what it hits is three quarters of a plain surface's program.
layout(constant_id = 3) const bool kMirrors = true;

// reflections.glsl's, once the rays' start is defined.
float mirrorTurn = 0.0;
float mirrorCoatTurn = 0.0;

// How far behind the surface what the last ray met is seen to stand, in metres, 0 where the lobe mirrors
// nothing sharp; and the same of what the surface shows most of, 0 for its own colour, which temporal
// anti-aliasing follows (temporal.glsl's MirroredMotionOf).
float mirroredBehind = 0.0;
float shownBehind = 0.0;

#ifdef GLOSSY
// Glossy reflections (docs/rendering.md, "Glossy reflections"): whether the lobe MirrorScene is given may be marked for
// the pass that traces them, and of one that is: how far its rays are spread towards the whole of it, 0 for none, the
// share of it they are taken for, and how far off the surface they start; and from those, what the pixel leaves for the
// passes after: what is to be traced from it (glossy.glsl's PackGlossyPixel) and the weight its reflection is
// multiplied by.
bool spreadsLobe = false;
float spreadLobe = 0.0;
float spreadShare = 0.0;
float spreadLift = 0.0;
uvec2 glossyPixel = uvec2(0u);
vec3 glossyWeight = vec3(0.0);
#endif
void MirrorScene(
    vec3 reflected, vec3 normal, float roughness, float turn, vec3 renderPosition,
    inout vec3 radiance, inout float access);
#endif

vec3 EnvironmentLighting(
    Surface surface, Lobes lobes, vec3 normal, vec3 renderPosition, vec3 toViewer, float access)
{
	Shelter shelter = ShelterAt(renderPosition, true);
	if ((lobes.mask & kLobeHair) != 0u)
		return HairEnvironment(surface, lobes, shelter, toViewer, access);
	float nDotV = clamp(dot(normal, toViewer), 0.0001, 1.0);
	vec3 reflected = reflect(-toViewer, normal);
	if ((lobes.mask & kLobeAnisotropy) != 0u)
		reflected = reflect(
		    -toViewer, AnisotropicBentNormal(
		                   normal, toViewer, cross(normal, lobes.anisotropyDirection),
		                   lobes.anisotropy, surface.roughness));
	vec2 scaleBias = textureLod(brdfLut, vec2(nDotV, surface.roughness), 0.0).rg;
	vec3 mirrored = SurroundingRadiance(shelter, reflected, surface.roughness);
	float mirroredAccess = SpecularAccess(nDotV, access, surface.roughness);
#ifdef REFLECTIONS
	// An anisotropic lobe is as rough as it is where it is roughest, so a brushed surface keeps the cube.
	float roughest = surface.roughness;
	if ((lobes.mask & kLobeAnisotropy) != 0u)
		roughest = sqrt(
		    mix(roughest * roughest, 1.0, lobes.anisotropy * lobes.anisotropy));
#ifdef GLOSSY
	spreadsLobe = (lobes.mask & kLobeAnisotropy) == 0u;
#endif
	MirrorScene(reflected, normal, roughest, mirrorTurn, renderPosition, mirrored, mirroredAccess);

	// By what it reflects, not by how bright that is: an edge in a mirror is between the two.
	float own = dot(surface.baseColor, vec3(1.0)) * (1.0 - surface.metallic);
	float base = dot(SpecularColor(surface) * scaleBias.x + scaleBias.y, vec3(1.0));
	shownBehind = base > own ? mirroredBehind : 0.0;
#ifdef GLOSSY
	spreadsLobe = false;
	if (spreadLobe > 0.0)
	{
		glossyPixel = PackGlossyPixel(normal, surface.roughness, base > own, spreadLobe, spreadLift);
		glossyWeight =
		    (SpecularF0(surface, lobes) * scaleBias.x + vec3(SpecularF90(surface, lobes) * scaleBias.y)) *
		    lobes.energyCompensation * spreadShare;
		shownBehind = 0.0;
	}
#endif
#endif
	if (leafOfTree && shelter.cover > 0.0)
		access = AccessAmongLeaves(shelter, access);
	vec3 radiance = EnvironmentBase(
	    surface, lobes, SurroundingIrradiance(shelter, normal, leafThrough), mirrored, scaleBias, access,
	    mirroredAccess);
	if ((lobes.mask & kLobeSheen) != 0u)
	{
		float albedo = textureLod(brdfLut, vec2(nDotV, lobes.sheenRoughness), 0.0).b;
		radiance = radiance * lobes.sheenScaling +
		           SurroundingRadiance(shelter, reflect(-toViewer, normal), lobes.sheenRoughness) *
		               lobes.sheenColor * (albedo * access);
#ifdef GLOSSY
		glossyWeight *= lobes.sheenScaling;
#endif
	}
	if ((lobes.mask & kLobeClearcoat) != 0u)
	{
		vec3 coatNormal = lobes.clearcoatNormal;
		float coatDotV = clamp(dot(coatNormal, toViewer), 0.0001, 1.0);
		float coatWeight =
		    lobes.clearcoat * (kDielectricF0 + (1.0 - kDielectricF0) * FresnelWeight(coatDotV));
		vec2 coatScaleBias = textureLod(brdfLut, vec2(coatDotV, lobes.clearcoatRoughness), 0.0).rg;
		vec3 coatReflected = reflect(-toViewer, coatNormal);
		vec3 coatMirrored = SurroundingRadiance(shelter, coatReflected, lobes.clearcoatRoughness);
		float coatAccess = SpecularAccess(coatDotV, access, lobes.clearcoatRoughness);
#ifdef REFLECTIONS
		if (coatWeight > 0.0)
			MirrorScene(
			    coatReflected, coatNormal, lobes.clearcoatRoughness, mirrorCoatTurn, renderPosition,
			    coatMirrored, coatAccess);
		if (coatWeight * 3.0 > max(own, base))
			shownBehind = mirroredBehind;
#ifdef GLOSSY
		if (coatWeight * 3.0 > max(own, base))
			glossyPixel.x &= ~kGlossyShown;
		glossyWeight *= 1.0 - coatWeight;
#endif
#endif
		vec3 coat = coatMirrored * ((coatScaleBias.x + coatScaleBias.y) * coatAccess);
		radiance = radiance * (1.0 - coatWeight) + coat * coatWeight;
	}
	return radiance;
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

// Sets them, before a surface is lit, from what the vertex stage hands on (mesh_stage.glsl's
// fragRayLeave) with the point and its normal, as they are interpolated. The mean, by the weights of the
// point in its triangle, of how high the tangent planes at the corners pass over it is the mean of the
// corners' own lengths along their normals less the point's along the mean normal; along which it is
// how far Hanika moves a ray's start ("Hacking the Shadow Terminator", Ray Tracing Gems II, 2021), so
// that a smooth surface lit at a grazing angle is not shadowed triangle by triangle.
void LeaveSurface(vec3 renderPosition, vec3 vertexNormal, vec2 leave)
{
	raySurface.normal = normalize(vertexNormal);
	raySurface.stray = leave.x;
	raySurface.bulge = leave.y - dot(renderPosition, vertexNormal);
	vec3 face = cross(dFdx(renderPosition), dFdy(renderPosition));
	raySurface.face = normalize(dot(face, vertexNormal) < 0.0 ? -face : face);
}
#endif

// The sun's shadow maps (Render::Renderer's sun-shadows pass): one layer per cascade, reversed
// depth, sampled with a comparison that passes where the receiver is at least as near the sun as
// what the map holds.
layout(set = 0, binding = 10) uniform sampler2DArrayShadow sunShadowMap;

// The same maps read as depths, not compared (binding 20): how far behind its casters a point lies.
layout(set = 0, binding = 20) uniform sampler2DArray sunShadowDepths;

// How far a receiver is moved along its normal before it is looked up, in texels of its cascade, at
// a surface edge-on to the sun; facing the sun, it is not moved. With the shadow pass's slope bias
// this is what keeps a lit surface from shadowing itself.
const float kShadowNormalOffset = 1.5;

// The view depth of a render-space point.
float ViewDepth(vec3 renderPosition)
{
	return -(frame.view * vec4(renderPosition, 1.0)).z;
}

// The cluster a fragment at a view depth falls in, or kClusterCount past the cluster range.
uint FragmentCluster(float depth)
{
	return ClusterAt(
	    gl_FragCoord.xy, depth, frame.clusterTile.xy, frame.clusterDepth.x, frame.clusterDepth.y);
}

// How much of a light reaches a surface: as its shadow has it; by colour, as skin has it; and how far it
// has come through hair (HairScatteringShadowed), 0 for what is not hair.
struct LightReach
{
	float lit;
	vec3 colours;
	float past;
};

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

// How much of the sun reaches a place at a view depth, by one ray: all or none of it, but across the end
// of the range the shadow fades out over. One where it casts no shadow, as the cascades have it: past the
// range, and for a surface facing away.
float SunShadow(vec3 renderPosition, vec3 normal, float depth)
{
	float away = length(renderPosition);
	vec3 toSun = frame.sunDirection.xyz;
	if (dot(normal, toSun) <= 0.0 || away >= kShadowRayRange)
		return 1.0;
	vec3 origin = RayStart(renderPosition, normal, toSun, away, 0.0);
	float lit = LightReaching(origin, toSun, kNoEnd);
	return mix(lit, 1.0, ShadowCascadeBlend(away, kShadowRayRange));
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
// range as the sun's does.
float LocalShadow(vec3 renderPosition, vec3 normal, Light light, float past)
{
	LightRay ray;
	if (!LocalRay(renderPosition, normal, light, past, ray))
		return 1.0;
	float lit = LightReaching(ray.origin, ray.way, ray.end);
	return mix(lit, 1.0, ShadowCascadeBlend(length(renderPosition), kShadowRayRange));
}

// The least a light's ray to hair or skin is broad, in metres: twice the close shadow map's texel with a face
// filling the view, as a card's texture is finer across its strands than along them, and a texel is taken by the
// mean of both (CutOutStops). Finer, it passes between strands that together stop the
// light, and hair is lit a sixth brighter; and on skin a strand's shadow is a line of steps.
const float kHairShadowBreadth = 0.0016;

// The deepest hair's fibres are counted by a ray, in metres: thirty of them, past which even fair hair lets
// under a hundredth of the light through.
const float kMostHairDepth = 0.03;

// A depth into hair that is not known (HairScatteringShadowed).
const float kUnknownDepth = -1.0;

// How a light reaches a surface by rays: the first, given, which says how much of it nothing stands in the
// way of, a strand finer than the ray stopping its share; and then, only where some was stopped,
// - for hair that nothing but what is cut out stopped it for (stoppedByCutOut), how far the light has
//   come through the strands: one more ray that only what is whole stops, and one back from the light's
//   side, which meets the outermost strand first. The most where anything whole is in the way, or they
//   are further off;
// - for skin where it spreads, one from as far off it as it scatters, which carries light into the edge of a
//   solid caster's shadow; a strand's lies nearer than that, and is as soft as the ray is broad. Where it does
//   not, light still comes round what stops the ray within that far, or the fold of a lid is a black line.
// The rays after the first leave `from`, towards the light, no further than `end`. All are traced at one
// place: a trace is most of a lit program, inlined wherever it is called, and is paid for where none is
// made.
LightReach ReachByRays(
    Lobes lobes, vec3 from, vec3 normal, vec3 toLight, float end, LightRay ray, float away, bool spreads)
{
	bool hair = (lobes.mask & kLobeHair) != 0u;
	bool skin = !hair && (lobes.mask & kLobeSkin) != 0u && lobes.skinWeight > 0.0;
	spreads = spreads && skin;
	float fade = ShadowCascadeBlend(away, kShadowRayRange);
	LightReach reach = LightReach(1.0, vec3(1.0), 0.0);
	uint flags = gl_RayFlagsTerminateOnFirstHitEXT;
	float breadth = ShadowBreadth(ray.origin);
	float most = min(kMostHairDepth, end);
	vec3 origin = vec3(0.0);
	for (uint traced = 0u;; ++traced)
	{
		stoppedByCutOut = false;
		cameThrough = 1.0;
		RayHit hit;
		hit.distance = kFarthestRay;
		bool met = !(hair && traced > 0u) && BodyBlocks(ray.origin, ray.way, ray.end);
		if (!met)
			met = TraceRay(
			    ray.origin, ray.way, 0.0, min(ray.end, kFarthestRay), flags, breadth, 0.0, hit);
		float lit = mix(met ? 0.0 : cameThrough, 1.0, fade);
		if (traced == 0u)
		{
			reach.lit = lit;
			reach.colours = vec3(lit);
			if (lit >= 1.0)
				return reach;
			bool strands = met ? stoppedByCutOut : cameThrough < 1.0;
			if (hair)
				reach.past = kMostHairDepth;
			if (skin && !spreads && met && !strands)
				reach.colours = max(
				    reach.colours,
				    lobes.skinSoftening * max(1.0 - hit.distance / lobes.skinRadius, 0.0));
			// As deep as what its one ray met lies off, which is seldom the outermost strand: a fair
			// strand taken for less glows beside the solid hair about it, which counts its own. By the
			// constant and not `most`, by which either quality took 2% longer or more by a lamp.
			if (hair && blendedStrand)
				reach.past = !strands ? kMostHairDepth
				             : met    ? min(hit.distance, kMostHairDepth)
				                      : kUnknownDepth;
			if (blendedStrand || (hair ? !strands : strands || !spreads))
				return reach;
			ray = LightRay(
			    RayStart(from, normal, toLight, length(from), hair ? 0.0 : lobes.skinRadius), toLight, end);
			origin = ray.origin;
			breadth = ShadowBreadth(ray.origin);
			if (hair)
				flags = gl_RayFlagsTerminateOnFirstHitEXT | gl_RayFlagsCullNoOpaqueEXT;
		}
		else if (!hair)
		{
			reach.colours = mix(reach.colours, vec3(max(reach.lit, lit)), lobes.skinSoftening);
			return reach;
		}
		else if (traced == 1u && !met)
		{
			ray = LightRay(origin + toLight * most, -toLight, most);
			flags = gl_RayFlagsNoneEXT;
		}
		else
		{
			if (traced > 1u && met)
				reach.past = most - hit.distance;
			return reach;
		}
	}
	return reach;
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
			corners += textureGrad(
			    sunShadowMap,
			    vec4(
			        coordinate.xy + (2.0 * vec2(corner & 1u, corner >> 1u) - 1.0) * texel,
			        float(cascade), coordinate.z),
			    vec2(0.0), vec2(0.0));
		return 0.25 * corners;
	}
#endif
	float lit = 0.0;
	// With explicit gradients: the lookups are in control flow that differs between fragments, where
	// implicit ones are undefined, and the maps have one level.
	for (int y = -1; y <= 1; ++y)
		for (int x = -1; x <= 1; ++x)
			lit += textureGrad(
			    sunShadowMap,
			    vec4(coordinate.xy + vec2(x, y) * texel, float(cascade), coordinate.z), vec2(0.0),
			    vec2(0.0));
	return lit / 9.0;
}

#ifdef RAY_QUERY
// How much of the sun's shadow at a view depth is the close map's, in a frame that traces: all of it on hair
// and skin, whose strands its filter blurs as light scatters in both, giving way to the ray's across the end
// of the map. It is drawn only where either is near enough (Render::Renderer::ChooseRays).
float CloseMapShare(Lobes lobes, float depth)
{
	if ((lobes.mask & (kLobeSkin | kLobeHair)) == 0u || depth >= frame.closeShadow.x)
		return 0.0;
	return 1.0 - ShadowCascadeBlend(depth, frame.closeShadow.x);
}

// SunShadow by the close map alone.
float SunShadowClose(vec3 renderPosition, vec3 normal, float spread)
{
	float nDotL = dot(normal, frame.sunDirection.xyz);
	if (nDotL <= 0.0)
		return 1.0;
	return CascadeShadow(
	    kCloseShadowMap, renderPosition, normal, sqrt(max(1.0 - nDotL * nDotL, 0.0)), spread);
}
#else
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

#endif

#ifndef RAY_QUERY
float SunShadow(vec3 renderPosition, vec3 normal, float depth)
{
	return SunShadow(renderPosition, normal, depth, 0.0);
}
#endif

// The cascade view's colour for a view depth: red, green, blue and yellow for the four cascades,
// mixed across the bands where one blends into the next, and grey past the shadow distance; cyan for
// the close map, mixed likewise into the cascades' across the end of it.
vec3 CascadesColor(float depth)
{
	const vec3 colors[5] = vec3[5](
	    vec3(1.0, 0.25, 0.2), vec3(0.25, 1.0, 0.25), vec3(0.3, 0.45, 1.0), vec3(1.0, 0.9, 0.2),
	    vec3(0.35));
	uint cascade = ShadowCascadeAt(depth, frame.shadowSplits);
	if (frame.counts.z == 0u || cascade >= kShadowCascades)
		return colors[kShadowCascades];
	return mix(
	    colors[cascade], colors[cascade + 1u],
	    ShadowCascadeBlend(depth, frame.shadowSplits[cascade]));
}

vec3 CascadeColor(float depth)
{
	const vec3 close = vec3(0.2, 0.9, 1.0);
	if (frame.counts.z == 0u || depth >= frame.closeShadow.x)
		return CascadesColor(depth);
	return mix(close, CascadesColor(depth), ShadowCascadeBlend(depth, frame.closeShadow.x));
}

// The cosine to the light under which skin is near its terminator (SkinDiffusion).
const float kSkinGrazing = 0.4;

// What a light along l gives pre-integrated skin's diffuse lobe in place of n.l, by colour (Lobes::
// skinDiffusion): the lookup table at each colour's own n.l, its normal softened towards the vertex's,
// and at its own curvature, weighed by the skin's share against n.l at the shaded normal, or at an
// eye's iris's. At the first
// level, since it is read in control flow that differs between fragments.
vec3 SkinDiffusion(Lobes lobes, vec3 normal, vec3 l)
{
	vec3 diffusion = vec3(0.0);
	for (int channel = 0; channel < 3; ++channel)
	{
		vec3 softened = normalize(mix(normal, lobes.skinNormal, lobes.skinSoftening[channel]));
		vec2 at = vec2(
		    dot(softened, l) * 0.5 + 0.5,
		    sqrt(clamp(lobes.skinCurvature[channel] / kSkinMaxCurvature, 0.0, 1.0)));
		diffusion[channel] = textureLod(skinLut, at, 0.0)[channel];
	}
	// Near the terminator a bump facing the light past where the softened surface does would show the
	// colours that scatter least alone, a teal fleck: there, each is at least the next one's.
	float grazing = 1.0 - smoothstep(0.0, kSkinGrazing, dot(lobes.skinNormal, l));
	diffusion.g = max(diffusion.g, diffusion.b * grazing);
	diffusion.r = max(diffusion.r, diffusion.g * grazing);
	float plain = mix(max(dot(normal, l), 0.0), max(dot(lobes.irisNormal, l), 0.0), lobes.iris);
	return mix(vec3(plain), diffusion, lobes.skinWeight);
}

// How much of the sun reaches the side of the flesh facing it, for the light let through skin
// (J105): looked up from the point moved towards the sun past its thickness, and the receiver's offset
// besides, since the flesh itself would otherwise shadow its own far side. One bilinear comparison in
// the point's cascade, not CascadeShadow's nine nor the blend into the next: light through flesh is
// diffuse already, and the nine cost a face filling the frame 0.14 ms on the 5060 Ti (2026-12-06).
// One where the sun casts no shadow, as SunShadow has it.
float MapShadowThroughSkin(uint map, vec3 renderPosition, float thickness, float texel)
{
	vec3 past = renderPosition + frame.sunDirection.xyz * (thickness + texel * kShadowNormalOffset);
	vec3 coordinate = ShadowMapCoordinate(frame.shadowMatrices[map], past);
	// With explicit gradients: the lookup is in control flow that differs between fragments.
	return textureGrad(
	    sunShadowMap, vec4(coordinate.xy, float(map), coordinate.z), vec2(0.0), vec2(0.0));
}

#ifndef RAY_QUERY
float SunShadowThroughSkin(vec3 renderPosition, float thickness, float depth)
{
	if (frame.counts.z == 0u)
		return 1.0;
	uint cascade = ShadowCascadeAt(depth, frame.shadowSplits);
	if (cascade >= kShadowCascades)
		return 1.0;
	return MapShadowThroughSkin(cascade, renderPosition, thickness, frame.shadowTexels[cascade]);
}
#endif

// How far the sun's light has come through casters to reach a point, in metres along it: the nearest
// to the sun of the close map's four texels about the point, less the point's own depth, since the map
// is orthographic and spans a texel's size times its resolution of depth; -1 where it is not known,
// past the close map's end, whose depths are too coarse to count fibres by (HairScatteringShadowed). By
// rays, ReachByRays.
float SunDepthPastCasters(vec3 renderPosition, float depth)
{
	if (depth >= frame.closeShadow.x)
		return -1.0;
	vec3 coordinate = ShadowMapCoordinate(frame.shadowMatrices[kCloseShadowMap], renderPosition);
	vec4 casters = textureGather(sunShadowDepths, vec3(coordinate.xy, float(kCloseShadowMap)), 0);
	float nearest = max(max(casters.x, casters.y), max(casters.z, casters.w));
	float metresPerDepth = frame.closeShadow.y * float(textureSize(sunShadowDepths, 0).x);
	return max(nearest - coordinate.z, 0.0) * metresPerDepth;
}

// One local light's share.
vec3 LocalLighting(
    Surface surface, Lobes lobes, vec3 normal, vec3 toViewer, vec3 renderPosition, Light light)
{
	LightArrival arrival = ArrivalOf(light, renderPosition);
	if ((lobes.mask & kLobeSkin) != 0u)
		lobes.skinDiffusion = SkinDiffusion(lobes, normal, arrival.direction);
	return (EvaluatePrincipled(surface, lobes, normal, toViewer, arrival.direction) +
	        SkinThrough(surface, lobes, toViewer, arrival.direction)) *
	       light.colorCandelas.rgb * (light.colorCandelas.a * arrival.attenuation);
}

// The normal a light's shadow on a surface is looked up by, where the light is behind the surface but
// lights it still: one that lets light through is shadowed by what blocks it on that side; past skin's
// terminator, where its light carries round (SkinDiffusion), by what blocks it there, the normal mirrored
// to face the light, so skin in a shadow stays in it; and a hair card, lit from either side, so,
// whichever way it faces.
vec3 ShadowNormal(Lobes lobes, vec3 normal, vec3 toLight)
{
	float nDotL = dot(normal, toLight);
	if ((lobes.mask & kLobeTransmission) != 0u && nDotL < 0.0)
		return -normal;
	if ((lobes.mask & (kLobeSkin | kLobeHair)) != 0u && nDotL < 0.0)
		return normal - 2.0 * nDotL * toLight;
	return normal;
}

#ifdef RAY_QUERY
// The lobes light from behind the surface shows through.
const uint kLobesLitThrough = kLobeTransmission | kLobeSkin | kLobeHair;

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
	if (light.colorCandelas.a * arrival.attenuation <= 0.0 || dot(horizon, arrival.direction) < 0.0)
		return kNoLight;
	vec3 toLight = light.positionRange.xyz - renderPosition;
	shadowed = KeepNearest(shadowed, index, dot(toLight, toLight));
	return shadowed.left;
}

// The horizon of a surface shaded with a normal (SortLight).
vec3 SurfaceHorizon(Lobes lobes, vec3 normal)
{
	if ((lobes.mask & kLobesLitThrough) != 0u)
		return vec3(0.0);
	if (raySurface.normal == vec3(0.0))
		return normal;
	return dot(raySurface.normal, normal) < 0.0 ? -raySurface.normal : raySurface.normal;
}

#endif

// A heat map's colour for a count: dark blue for none, through cyan, green and yellow to red at the
// full count, and magenta past it.
vec3 HeatColor(uint count, uint full)
{
	if (count == 0u)
		return vec3(0.01, 0.01, 0.08);
	if (count > full)
		return vec3(1.0, 0.0, 1.0);
	float heat = float(count) / float(full);
	vec3 cold = vec3(0.0, 0.2, 1.0);
	vec3 cool = vec3(0.0, 0.9, 0.9);
	vec3 warm = vec3(0.1, 0.9, 0.1);
	vec3 hot = vec3(1.0, 0.9, 0.0);
	vec3 hottest = vec3(1.0, 0.05, 0.0);
	if (heat < 0.25)
		return mix(cold, cool, heat * 4.0);
	if (heat < 0.5)
		return mix(cool, warm, heat * 4.0 - 1.0);
	if (heat < 0.75)
		return mix(warm, hot, heat * 4.0 - 2.0);
	return mix(hot, hottest, heat * 4.0 - 3.0);
}

// The heat map of a cluster's light count. Grey is past the cluster range, where no local light is
// assigned.
const uint kHeatMapFull = 16u;

vec3 ClusterHeat(uint cluster)
{
	if (cluster >= kClusterCount)
		return vec3(0.12);
	return HeatColor(ClusterLightCount(clusterLights[cluster]), kHeatMapFull);
}

// An interpolated normal can lean away from a viewer that can still see its triangle; it is bent
// back to the silhouette rather than shaded black.
vec3 FacingNormal(vec3 normal, vec3 toViewer)
{
	return normalize(normal - toViewer * min(dot(normal, toViewer) - 0.001, 0.0));
}

#ifdef REFLECTIONS
#include "reflections.glsl"
#endif

// By the maps. Skin carries light into a shadow's edge, each colour as far as it scatters: the shadow by
// colour, from the sharp one towards one spread over the widest radius, where that is lighter, since spread
// it also shadows a lit surface by its own slope.
LightReach SunReachByMaps(Lobes lobes, vec3 renderPosition, vec3 shadowNormal, float depth)
{
#ifdef RAY_QUERY
	float lit = SunShadowClose(renderPosition, shadowNormal, 0.0);
#else
	float lit = SunShadow(renderPosition, shadowNormal, depth, 0.0);
#endif
	LightReach sun = LightReach(lit, vec3(lit), 0.0);
	if ((lobes.mask & kLobeHair) != 0u)
		sun.past = SunDepthPastCasters(renderPosition, depth);
	else if ((lobes.mask & kLobeSkin) != 0u && lobes.skinWeight > 0.0)
	{
#ifdef RAY_QUERY
		float spread = SunShadowClose(renderPosition, shadowNormal, lobes.skinRadius);
#else
		float spread = SunShadow(renderPosition, shadowNormal, depth, lobes.skinRadius);
#endif
		sun.colours = mix(sun.colours, vec3(max(lit, spread)), lobes.skinSoftening);
	}
	return sun;
}

#ifdef RAY_QUERY
// What the lights that cast send a surface by rays: how the sun reaches it, whether it reaches past the
// flesh it comes through, and the local lights' light.
struct TracedLights
{
	LightReach sun;
	float through;
	vec3 local;
};

// The sun's turns in TraceLights' loop, before the local lights'.
const uint kSunTurn = 0u;
const uint kSunThroughTurn = 1u;
const uint kSunTurns = 2u;

// The sine of a lamp's height over skin from which its shadow is all by the soft shadows' mask: under nothing, its
// light comes round from past the flesh, which the mask knows nothing of.
const float kSoftSkinSine = 0.1;

// How far a local light's shadow on the surface is the soft shadows' mask of it: 0 for any but the one lamp the
// mask is of there, and for what takes its light by more than one ray, but skin where it faces the light.
float SoftShare(Lobes lobes, vec3 normal, Light light, vec3 toLight)
{
	if (!readsShadowMasks || frame.clusterDepth.z == 0.0 || light.lamp.x <= 0.0 ||
	    (lobes.mask & (kLobesLitThrough & ~kLobeSkin)) != 0u)
		return 0.0;
	vec4 lamp = texelFetch(shadowLamps, ivec2(gl_FragCoord.xy), 0);
	if (LampNumber(lamp) != uint(light.lamp.y))
		return 0.0;
	bool skin = (lobes.mask & kLobeSkin) != 0u;
	return lamp.z * (skin ? smoothstep(0.0, kSoftSkinSine, dot(normal, toLight)) : 1.0);
}

// The sun where it is asked for, its light through so many metres of skin unless that is under 0, and
// each of the local lights, a turn each about one ReachByRays, whose trace is inlined here alone. Skin
// takes a local light's one ray for all of its light, from past the flesh the light has crossed where it
// comes from behind, so its shadow's edge is not coloured as the sun's is, which takes a second, but
// where strands shadow it.
TracedLights TraceLights(
    Surface surface, Lobes lobes, vec3 normal, vec3 toViewer, vec3 renderPosition, vec3 sunNormal,
    bool sunAsked, float crossed, ShadowedLights shadowed)
{
	TracedLights traced = TracedLights(LightReach(1.0, vec3(1.0), 0.0), 1.0, vec3(0.0));
	vec3 toSun = frame.sunDirection.xyz;
	bool skin = (lobes.mask & kLobeSkin) != 0u;
	for (uint turn = sunAsked ? kSunTurn : kSunTurns; turn < kSunTurns + shadowed.count; ++turn)
	{
		if (turn == kSunThroughTurn && crossed < 0.0)
			continue;
		vec3 from = renderPosition;
		vec3 shadowNormal = sunNormal;
		vec3 toLight = toSun;
		float end = kNoEnd;
		float away = length(from);
		bool spreads = false;
		LightRay ray = LightRay(from, toSun, kNoEnd);
		bool casts;
		if (turn == kSunTurn)
		{
			// Past skin's terminator from where the light would leave the ball the surface turns away as:
			// from the point itself the ray would cross the very flesh the light is carried round.
			float nDotL = dot(normal, toSun);
			if (skin && nDotL < 0.0)
				from += toSun * SkinChord(lobes, nDotL);
			away = length(from);
			casts = dot(shadowNormal, toSun) > 0.0 && away < kShadowRayRange;
			ray.origin = RayStart(from, shadowNormal, toSun, away, 0.0);
			spreads = true;
		}
		else if (turn == kSunThroughTurn)
		{
			casts = away < kShadowRayRange;
			// Off the surface too, on the side seen: light grazing it crosses no flesh.
			float lift = raySurface.stray + max(raySurface.bulge, 0.0) + away * frame.environment.z;
			ray.origin = from + toSun * (crossed + lift) + raySurface.normal * lift;
			// All or none of it, out to the range's end.
			away = 0.0;
		}
		else
		{
			Light light = lights[shadowed.light[turn - kSunTurns]];
			toLight = ArrivalOf(light, renderPosition).direction;
			float past = 0.0;
			if (skin)
				past = max(
				    SkinCrossed(lobes, toViewer, toLight),
				    SkinChord(lobes, min(dot(normal, toLight), 0.0)));
			past = max(past, 0.0);
			shadowNormal = ShadowNormal(lobes, normal, toLight);
			from += toLight * past;
			end = distance(light.positionRange.xyz, from) - kLampRadius;
			casts = LocalRay(renderPosition, shadowNormal, light, past, ray);

			// The mask says all of it. Skin has its ray too, for the light that comes round what stops it.
			if (!skin && SoftShare(lobes, normal, light, toLight) >= 1.0)
				casts = false;
		}
		LightReach reach = LightReach(1.0, vec3(1.0), 0.0);
		if (casts)
			reach = ReachByRays(lobes, from, shadowNormal, toLight, end, ray, away, spreads);
		if (turn >= kSunTurns)
		{
			float soft = SoftShare(lobes, normal, lights[shadowed.light[turn - kSunTurns]], toLight);
			if (soft > 0.0)
			{
				float lit = texelFetch(lampShadowMask, ivec2(gl_FragCoord.xy), 0).r;
				reach.colours = mix(reach.colours, max(vec3(lit), reach.colours - reach.lit), soft);
				reach.lit = mix(reach.lit, lit, soft);
			}
		}
		if (turn == kSunTurn)
			traced.sun = reach;
		else if (turn == kSunThroughTurn)
			traced.through = reach.lit;
		else if ((lobes.mask & kLobeHair) != 0u || any(greaterThan(reach.colours, vec3(0.0))))
		{
			// Read again: held across the trace, it would take registers from every pixel.
			Light light = lights[shadowed.light[turn - kSunTurns]];
			LightArrival arrival = ArrivalOf(light, renderPosition);
			if ((lobes.mask & kLobeHair) != 0u)
				traced.local += HairScatteringShadowed(
				                    surface, lobes, toViewer, arrival.direction, reach.lit, reach.past) *
				                light.colorCandelas.rgb *
				                (light.colorCandelas.a * arrival.attenuation);
			else
				traced.local +=
				    LocalLighting(surface, lobes, normal, toViewer, renderPosition, light) *
				    reach.colours;
		}
	}
	return traced;
}
#endif

// How much flesh the sun's light is taken to cross where its ray is not to leave from past any.
const float kNoFlesh = -1.0;

// The light a surface sends towards the camera, which is at the render-space origin, with the
// principled lobes given, the sun's light by colour the share given of what it is above the air (the
// planet program's terminator and the shadows of rings and clouds; 1 for every other program), and
// the environment's by the ambient access given.
vec3 ShadeSurfaceSunlit(
    Surface surface, Lobes lobes, vec3 normal, vec3 renderPosition, vec3 sunlight, float access)
{
	vec3 toViewer = normalize(-renderPosition);
	normal = FacingNormal(normal, toViewer);

	float depth = ViewDepth(renderPosition);
	uint cluster = FragmentCluster(depth);
	// Flat colour, darkened as the surface turns away so the shapes still read. The material's
	// emission is still added over it, so a lit window shows through.
	if (frame.counts.y == kDebugViewClusterHeat)
		return ClusterHeat(cluster) * (0.5 + 0.5 * max(dot(normal, toViewer), 0.0));
#ifndef RAY_QUERY
	// The cascade's colour, lit by the sun alone and shadowed, over a floor that keeps the shadowed
	// side's shapes readable. A frame that shows it draws the cascades, whatever else would trace.
	if (frame.counts.y == kDebugViewShadowCascades)
	{
		float sunLight = max(dot(normal, frame.sunDirection.xyz), 0.0) *
		                 SunShadow(renderPosition, normal, depth);
		return CascadeColor(depth) * (0.15 + 0.85 * sunLight);
	}
#endif
	if (frame.counts.y == kDebugViewAmbientAccess)
		return vec3(access);
	// The normal the surface is shaded with, its normal map applied, in render space (the world's axes),
	// each axis from [-1, 1] to [0, 1].
	if (frame.counts.y == kDebugViewNormals)
		return normal * 0.5 + 0.5;

	// What every light's evaluation shares, looked up once: the specular lobe's compensation for
	// multiple scattering, and what the sheen leaves the base.
	float nDotV = clamp(dot(normal, toViewer), 0.0001, 1.0);
	vec2 scaleBias = textureLod(brdfLut, vec2(nDotV, surface.roughness), 0.0).rg;
	lobes.energyCompensation =
	    EnergyCompensation(SpecularF0(surface, lobes), scaleBias.x + scaleBias.y);
	if ((lobes.mask & kLobeSheen) != 0u)
	{
		float albedo = textureLod(brdfLut, vec2(nDotV, lobes.sheenRoughness), 0.0).b;
		lobes.sheenScaling = 1.0 - max(max(lobes.sheenColor.r, lobes.sheenColor.g),
		                               lobes.sheenColor.b) * albedo;
	}
	if ((lobes.mask & kLobeClearcoat) != 0u)
		lobes.clearcoatNormal = FacingNormal(lobes.clearcoatNormal, toViewer);
	if ((lobes.mask & kLobeSkin) != 0u)
		lobes.skinNormal = FacingNormal(lobes.skinNormal, toViewer);
#ifdef RAY_QUERY
	if ((lobes.mask & (kLobeHair | kLobeSkin)) != 0u)
		leastShadowBreadth = kHairShadowBreadth;
#endif

	vec3 radiance = vec3(0.0);
	// The sun is one direction for the whole frame: a star 150 million kilometres off subtends half
	// a degree, and its light does not fall off across a station.
	bool sunShines = frame.sunDirection.w != 0.0;
	vec3 shadowNormal = normal;
	// The light inside the skin, shadowed as the surface is where it faces the sun; where it faces away
	// or the sun is behind it, past the flesh, so a backlit rim has no seam at its terminator.
	vec3 through = vec3(0.0);
	float crossed = kNoFlesh;
	if (sunShines)
	{
		vec3 toSun = frame.sunDirection.xyz;
		if ((lobes.mask & kLobeSkin) != 0u)
			lobes.skinDiffusion = SkinDiffusion(lobes, normal, toSun);
		shadowNormal = ShadowNormal(lobes, normal, toSun);
		through = SkinThrough(surface, lobes, toViewer, toSun);
		if (any(greaterThan(through, vec3(0.0))) &&
		    min(dot(lobes.skinNormal, toSun), dot(toViewer, toSun)) < 0.0)
			crossed = SkinCrossed(lobes, toViewer, toSun);
	}
#ifdef RAY_QUERY
	ShadowedLights shadowed = NoShadowedLights();
	vec3 local = vec3(0.0);
	if (cluster < kClusterCount)
	{
		uvec2 entry = clusterLights[cluster];
		uint count = ClusterLightCount(entry);
		vec3 horizon = SurfaceHorizon(lobes, normal);
		for (uint index = 0u; index < count; ++index)
		{
			uint light = SortLight(ClusterLight(entry, index), renderPosition, horizon, shadowed);
			if (light != kNoLight)
				local += LocalLighting(
				    surface, lobes, normal, toViewer, renderPosition, lights[light]);
		}
	}
	float close = CloseMapShare(lobes, depth);
	// What lets light through takes it by more than the one ray the mask is of.
	bool masked = readsShadowMasks && frame.sunDisc.w != 0.0 && (lobes.mask & kLobesLitThrough) == 0u;
	TracedLights traced = TraceLights(
	    surface, lobes, normal, toViewer, renderPosition, shadowNormal,
	    sunShines && close < 1.0 && !masked, crossed, shadowed);
	if (masked)
	{
		traced.sun.lit = texelFetch(sunShadowMask, ivec2(gl_FragCoord.xy), 0).r;
		traced.sun.colours = vec3(traced.sun.lit);
	}
	local += traced.local;
#endif
	if (sunShines)
	{
#ifdef RAY_QUERY
		LightReach sun = traced.sun;
		if (close > 0.0)
		{
			LightReach map = SunReachByMaps(lobes, renderPosition, shadowNormal, depth);
			sun.lit = mix(sun.lit, map.lit, close);
			sun.colours = mix(sun.colours, map.colours, close);
			sun.past = mix(sun.past, map.past, close);
		}
#else
		LightReach sun = SunReachByMaps(lobes, renderPosition, shadowNormal, depth);
#endif
		if (frame.counts.y == kDebugViewSunShadow)
			return vec3(sun.lit);
		// Hair shadowed by hair still has the light scattered through the strands between
		// (HairScatteringShadowed).
		if ((lobes.mask & kLobeHair) != 0u)
			radiance += HairScatteringShadowed(
			                surface, lobes, toViewer, frame.sunDirection.xyz, sun.lit, sun.past) *
			            frame.sunColorLux.rgb * sunlight * frame.sunColorLux.a;
		else
			radiance +=
			    EvaluatePrincipled(surface, lobes, normal, toViewer, frame.sunDirection.xyz) *
			    frame.sunColorLux.rgb * sunlight * sun.colours * frame.sunColorLux.a;
		if (any(greaterThan(through, vec3(0.0))))
		{
			float reaches = sun.lit;
			if (crossed >= 0.0)
			{
#ifdef RAY_QUERY
				reaches = traced.through;
				if (close > 0.0)
					reaches = mix(
					    reaches,
					    MapShadowThroughSkin(
					        kCloseShadowMap, renderPosition, crossed, frame.shadowTexels.x),
					    close);
#else
				reaches = SunShadowThroughSkin(renderPosition, crossed, depth);
#endif
			}
			radiance += through * frame.sunColorLux.rgb * sunlight *
			            (frame.sunColorLux.a * reaches);
		}
	}
	// The cluster's lights: those whose range reaches it, and no others. Past the cluster range
	// there are none, and the surface has the sun, the sky and its own emission.
#ifdef RAY_QUERY
	radiance += local;
	uint shadowRays = shadowed.count;
#else
	uint shadowRays = 0u;
	if (cluster < kClusterCount)
	{
		uvec2 entry = clusterLights[cluster];
		uint count = ClusterLightCount(entry);
		for (uint index = 0u; index < count; ++index)
			radiance += LocalLighting(
			    surface, lobes, normal, toViewer, renderPosition,
			    lights[ClusterLight(entry, index)]);
	}
#endif
	if (frame.counts.y == kDebugViewShadowRays)
		return HeatColor(shadowRays, kShadowedLightsPerPixel) *
		       (0.5 + 0.5 * max(dot(normal, toViewer), 0.0));
	return Exposed(
	    radiance + EnvironmentLighting(surface, lobes, normal, renderPosition, toViewer, access));
}

// A surface with none of the principled lobes.
vec3 ShadeSurfaceSunlit(
    Surface surface, vec3 normal, vec3 renderPosition, vec3 sunlight, float access)
{
	return ShadeSurfaceSunlit(surface, NoLobes(), normal, renderPosition, sunlight, access);
}

// A transparent surface, which the ambient occlusion of the opaque surface behind it does not reach.
vec3 ShadeTransparentSurface(Surface surface, vec3 normal, vec3 renderPosition)
{
	return ShadeSurfaceSunlit(surface, normal, renderPosition, vec3(1.0), 1.0);
}

// The share of the light arriving from the environment that a surface reflects towards the camera,
// by the split sum: what a transparent surface does not let through. The normal is the one
// ShadeSurfaceSunlit shades, bent back to the silhouette the same way.
vec3 SpecularReflectance(Surface surface, vec3 normal, vec3 renderPosition)
{
	vec3 toViewer = normalize(-renderPosition);
	normal = FacingNormal(normal, toViewer);
	float nDotV = clamp(dot(normal, toViewer), 0.0001, 1.0);
	vec2 scaleBias = textureLod(brdfLut, vec2(nDotV, surface.roughness), 0.0).rg;
	vec3 f0 = SpecularColor(surface);
	return (f0 * scaleBias.x + scaleBias.y) * EnergyCompensation(f0, scaleBias.x + scaleBias.y);
}

// One local light's share of a lit particle (ShadeVolume).
vec3 VolumeLocalLighting(Light light, vec3 renderPosition, vec3 toViewer)
{
	LightArrival arrival = ArrivalOf(light, renderPosition);
	return light.colorCandelas.rgb *
	       (light.colorCandelas.a * arrival.attenuation *
	        LambertSpherePhase(dot(arrival.direction, toViewer)) / kPi);
}

// The light a lit particle sends towards the camera, per unit of its albedo: a small Lambertian sphere
// (LambertSpherePhase) under the sun, shadowed as a surface is, under the lights of the cluster it is
// in, a ray towards each of the nearest that cast, and under the sky, whose irradiance on the half of
// it the camera sees is taken as the irradiance along the way to the camera.
vec3 ShadeVolume(vec3 renderPosition)
{
	vec3 toViewer = normalize(-renderPosition);
	float depth = ViewDepth(renderPosition);
	vec3 radiance = vec3(0.0);
	if (frame.sunDirection.w != 0.0)
	{
		// Looked up with the sun's own direction as the normal, so the receiver is not moved: a
		// particle has no surface to keep off.
		vec3 toSun = frame.sunDirection.xyz;
		radiance += frame.sunColorLux.rgb *
		            (frame.sunColorLux.a * SunShadow(renderPosition, toSun, depth) *
		             LambertSpherePhase(dot(toSun, toViewer)) / kPi);
	}
	uint cluster = FragmentCluster(depth);
	if (cluster < kClusterCount)
	{
		uvec2 entry = clusterLights[cluster];
		uint count = ClusterLightCount(entry);
#ifdef RAY_QUERY
		ShadowedLights shadowed = NoShadowedLights();
#endif
		for (uint index = 0u; index < count; ++index)
		{
			uint light = ClusterLight(entry, index);
#ifdef RAY_QUERY
			light = SortLight(light, renderPosition, vec3(0.0), shadowed);
			if (light == kNoLight)
				continue;
#endif
			radiance += VolumeLocalLighting(lights[light], renderPosition, toViewer);
		}
#ifdef RAY_QUERY
		for (uint index = 0u; index < shadowed.count; ++index)
		{
			Light light = lights[shadowed.light[index]];
			radiance += VolumeLocalLighting(light, renderPosition, toViewer) *
			            LocalShadow(renderPosition, vec3(0.0), light, 0.0);
		}
#endif
	}
	return Exposed(radiance + SurroundingIrradiance(ShelterAt(renderPosition, true), toViewer, 0.0));
}

#endif
