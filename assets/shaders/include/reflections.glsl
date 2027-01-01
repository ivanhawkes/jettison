// Sharp reflections by rays (docs/rendering.md, "Reflections by rays"): what a surface smooth enough to
// show it mirrors of the scene, by one ray to the nearest thing drawn, lit there by the sun, the local
// lights, the environment and its own glow. lighting.glsl includes it, where the RAY_QUERY variant of a
// program that reflects defines REFLECTIONS and has included vertex_streams.glsl, rays.glsl, material.glsl
// and normal_map.glsl.
//
// Kept out of the GLSL that also compiles as C++, which has no rays.

#ifndef JETTISON_REFLECTIONS_GLSL
#define JETTISON_REFLECTIONS_GLSL

// glossy.glsl, whose names this shares, comes with lighting.glsl.
#include "ground.glsl"
#include "decal_marks.glsl"
#include "hazed.glsl"

// What the program sets of its surface before it is lit (Mirror): the roughness it traces to, 0 for none;
// the share of the light the material's own occlusion map lets in, which a ray does not see the cavities
// of; and how far the shaded normal, and the coat's, turn from a pixel to the next, in radians
// (mirrorTurn and mirrorCoatTurn, which lighting.glsl reads before this is included).
float mirrorRoughness = 0.0;
float mirrorCavity = 1.0;

#ifdef GLOSSY_RAYS
// The lobe a ray is one of, set before what it meets is lit: its middle, and its breadth, as GGX's alpha.
vec3 lobeMiddle = vec3(0.0);
float lobeBreadth = 0.0;

// The least of a surface's normal the middle is seen along: the rays about it meet what it passes by.
const float kLeastLobeFacing = 0.02;
#endif

// The least rough what a ray meets is taken to be, where the program says no other.
#ifndef LEAST_HIT_ROUGHNESS
#define LEAST_HIT_ROUGHNESS 0.0
#endif

// How far what a ray meets is, in metres, where it is infinitely far: within a half float, in which the
// frame's alpha has where it is seen (view.glsl's MirroredBehind).
const float kMirroredFar = 60000.0;

float NormalTurn(vec3 normal)
{
	return max(length(dFdx(normal)), length(dFdy(normal)));
}

#ifdef MIRRORS_SCATTERED
// The normal the ray goes by, which is not the one the surface is lit by.
vec3 mirrorsBy = vec3(0.0);

// The mean of a value over those of the two by two pixels shaded together that are the surface's own: beside its edge the
// others are shaded for their derivatives alone, and what they read or trace may be anything.
vec4 QuadMean(vec4 value)
{
	vec2 other = 0.5 - vec2(ivec2(gl_FragCoord.xy) & 1);
	float own = gl_HelperInvocation ? 0.0 : 1.0;
	value = gl_HelperInvocation ? vec4(0.0) : value;
	value += other.x * dFdxFine(value);
	own += other.x * dFdxFine(own);
	value += other.y * dFdyFine(value);
	own += other.y * dFdyFine(own);
	return value / own;
}
#endif

// Takes derivatives, so it is called where the whole quad calls it.
void Mirror(float roughness, float cavity, vec3 normal, vec3 coatNormal)
{
	mirrorRoughness = roughness;
	mirrorCavity = cavity;
	mirrorTurn = NormalTurn(normal);
	mirrorCoatTurn = NormalTurn(coatNormal);
}

// How much of a lobe of a roughness is taken from the ray rather than the environment's cube.
float MirroredShare(float roughness)
{
	if (roughness >= mirrorRoughness)
		return 0.0;
	return 1.0 - smoothstep(kMirroredWhole * mirrorRoughness, mirrorRoughness, roughness);
}

// Where the layouts of mesh and mesh_triplanar agree, and unlit's one of each (their program.yaml).
const uint kHitBaseColor = 0u;
const uint kHitEmissive = 1u;
const uint kHitMetallicRoughness = 2u;
const uint kHitOrmTexture = 2u;

// mesh's alone, and mesh_triplanar's.
const uint kHitNormalScale = 3u;
const uint kHitNormalTexture = 3u;
const uint kHitEmissiveStrength = 4u;
const uint kHitTriplanarParameter = 3u;
const uint kHitThrough = 26u;
const uint kHitThroughColour = 28u;

// How much of a decal over it it takes.
const uint kHitTakesDecals = 27u;
const uint kHitTriplanarTakesDecals = 5u;

// A surface is taken as seen at least this squarely by the breadth of what a ray takes in of it, or a
// texture seen edge on would be one colour.
const float kLeastHitFacing = 0.1;

// As mesh.frag's SampleTriplanar.
vec4 HitTriplanar(HitPoint point, uint slot, vec3 position, vec3 weights, float breadth)
{
	uint word = MaterialTextureWordOf(point.material, slot);
	return HitTexel(word, position.zy, breadth) * weights.x +
	       HitTexel(word, position.xz, breadth) * weights.y +
	       HitTexel(word, position.xy, breadth) * weights.z;
}

// The ground at a place on its tile: its colour, and its occlusion, roughness and metallic (ground.glsl). By its
// far image, or where it has none by its strongest material, laid flat.
void HitGround(HitPoint point, vec3 position, out vec3 color, out vec3 orm)
{
	vec4 ground = MaterialParameterOf(point.material, kGround);
	if (ground.z > 0.0)
	{
		uint word = MaterialTextureWordOf(point.material, kGroundFar);
		vec4 image = textureLod(
		    sampler2D(materialTextures[nonuniformEXT(word & kMaterialIndexMask)], edgeSampler),
		    position.xz * ground.x, HitLevel(word, point.breadth * ground.x));
		color = image.rgb;
		orm = vec3(image.a, kGroundFarRoughness, 0.0);
		return;
	}
	uint strongest = 0u;
	float most = 0.0;
	for (uint material = 0u; ground.y > 1.0 && material < uint(ground.y); material += 4u)
	{
		vec4 weights = HitTexel(
		    MaterialTextureWordOf(point.material, kGroundWeights + material / 4u), position.xz * ground.x,
		    point.breadth * ground.x);
		for (uint channel = 0u; channel < 4u && material + channel < uint(ground.y); ++channel)
			if (weights[channel] > most)
			{
				most = weights[channel];
				strongest = material + channel;
			}
	}
	vec4 layer = MaterialParameterOf(point.material, kGroundLayers + 2u * strongest);
	vec4 tint = MaterialParameterOf(point.material, kGroundLayers + 2u * strongest + 1u);
	vec2 at = position.xz * layer.x;
	float breadth = point.breadth * layer.x;
	color = tint.rgb *
	        HitTexel(MaterialTextureWordOf(point.material, kGroundColor + strongest), at, breadth).rgb;
	orm = HitTexel(MaterialTextureWordOf(point.material, kGroundOrm + strongest), at, breadth).rgb *
	      vec3(1.0, layer.w, tint.a);
}

// Whether the lights' rays from a hit take the colour of panes: where a program defines TINTED_HITS, as what fills the
// probes does, and not in a mirror, which shows such a light as if the pane were clear.
#ifdef TINTED_HITS
const bool kTintedHits = kPanes;
#else
const bool kTintedHits = false;
#endif
const uint kHitLightInstances = kTintedHits ? kLightInstances : kEveryInstance;

// Adds what the lights send back from a hit, as a surface seen directly has it (ShadeSurfaceSunlit): every
// local light that reaches it, so none jumps in or out as another comes nearer, and of those that cast the
// nearest few by a ray each, and the sun, where it faces it, by one from the place given. The clusters hold
// what lights the view alone, so the reflections' own list is walked (frame.glsl's LightList). The rays are
// traced at one place, as ReachByRays has it.
// shortcut: every hit tests every light the rays' range holds, to be put in a grid over the world when a
// frame holds many hundreds.
void AddHitLights(
    Surface surface, Lobes lobes, vec3 normal, vec3 toViewer, vec3 at, RaySurface leaves, bool sunFaces,
    vec3 sunStart, inout vec3 radiance)
{
	// Put back for the ray a coat traces after this one.
	RaySurface drawn = raySurface;
	raySurface = leaves;

#ifdef GLOSSY_RAYS
	// A highlight sharper than the lobe is lit as the whole lobe sees it, as broad as that and from its middle: few of
	// its rays would find it, and each would be a spark. The nearer to as broad, the more it is seen as the ray has it.
	float sharp = surface.roughness * surface.roughness;
	float found = min(sharp / max(lobeBreadth, 1e-6), 1.0);
	surface.roughness = sqrt(max(sharp, lobeBreadth));
	toViewer = normalize(mix(-lobeMiddle, toViewer, found));
	toViewer = normalize(toViewer + normal * max(kLeastLobeFacing - dot(normal, toViewer), 0.0));
#endif
	vec3 local = vec3(0.0);
	ShadowedLights shadowed = NoShadowedLights();
	vec3 horizon = SurfaceHorizon(lobes, normal);
	uint end = frame.counts.x + frame.probes.z;

	// The lights with no ray first, then a ray for each of the nearest, and the sun's: in one loop, so that the whole of a
	// lamp's shading is in the program once. With a loop for each, NVIDIA's driver 620.85.02 made a probe_fill that never
	// ended in a room with a posed mesh and shaped lamps that cast shadows, with every loop in it held to a constant too.
	// Why, within the driver, is not known (docs/decisions.md, "Rendering", J201).
	vec3 toSun = frame.sunDirection.xyz;
	float sunLit = sunFaces ? 1.0 : 0.0;
	vec3 sunTint = vec3(1.0);
	for (uint index = frame.counts.x; index < end + shadowed.count + (sunFaces ? 1u : 0u); ++index)
	{
		uint light = kNoLight;
		float lit = 1.0;
		vec3 tint = vec3(1.0);
		if (index < end)
		{
			vec4 reach = lights[index].positionRange;
			vec3 toLight = reach.xyz - at;
			if (dot(toLight, toLight) < reach.w * reach.w)
				light = SortLight(index, at, horizon, shadowed);
		}
		else
		{
			bool sun = index - end == shadowed.count;
			LightRay ray = LightRay(sunStart, toSun, kNoEnd);
			bool casts = sun;
			if (!sun)
			{
				light = shadowed.light[index - end];
				casts = LocalRay(
				    at, ShadowNormal(lobes, normal, lights[light].positionRange.xyz - at), lights[light], 0.0, ray);
			}
			float reaching = casts ? LightReaching(ray.origin, ray.way, ray.end, kHitLightInstances) : 1.0;
			if (kTintedHits && casts)
				tint = sun ? paneTint
				           : mix(paneTint, vec3(1.0), ShadowCascadeBlend(length(at), kShadowRayRange));
			if (sun)
			{
				sunLit = reaching;
				sunTint = tint;
			}
			else if (reaching < 1.0)
				lit = mix(reaching, 1.0, ShadowCascadeBlend(length(at), kShadowRayRange));
		}
		if (light != kNoLight && lit > 0.0)
			local += LocalLighting(surface, lobes, normal, toViewer, at, lights[light]) * lit * tint;
	}
	raySurface = drawn;
	radiance += local;
	if (sunLit > 0.0)
		radiance += (EvaluatePrincipled(surface, lobes, normal, toViewer, toSun) +
		             EvaluateThrough(surface, backThrough, normal, toSun)) *
		            frame.sunColorLux.rgb * sunTint * (frame.sunColorLux.a * sunLit * SunPastHills(at));
}

// How far past a lamp's shape, in metres, what glows is still its fitting.
const float kFittingReach = 0.02;

// Whether a place is on a lamp's fitting: its lens or its bulb, which glows as brightly as the lamp shines.
bool OnFitting(Light light, vec3 at)
{
	vec3 from = at - light.positionRange.xyz;
	vec3 along = light.along.xyz;
	from -= along * clamp(dot(from, along), -light.along.w, light.along.w);
	return length(from) <= max(light.lamp.x, light.lamp.z) + kFittingReach;
}

// What of a glow is not a lamp's with a shape, whose highlight on the surface the ray left has it already: what glows and is
// no lamp stays whole, and a fitting as far as the lamp's light does not reach that surface, by its range or for what hides
// its middle, by which the highlight is shadowed.
vec3 GlowPastLamps(vec3 glow, vec3 at, vec3 seenFrom)
{
	if ((kFitsLights & kFitsShapes) == 0u || glow == vec3(0.0))
		return glow;
	uint end = frame.counts.x + frame.probes.z;
	uint index = frame.counts.x;
	while (index < end && (ShapeOf(lights[index]) == kShapeNone || !OnFitting(lights[index], at)))
		++index;
	if (index == end)
		return glow;
	Light light = lights[index];
	float nits = light.colorCandelas.a * ShapeBrightness(light, OutlineSeen(light, seenFrom), seenFrom);
	if (nits > 0.0 && LightCastsShadows(light.directionType.w))
		nits *= LocalShadow(seenFrom, at - seenFrom, light, 0.0);
	return max(glow - light.colorCandelas.rgb * nits, vec3(0.0));
}

// The light the surface a ray hits sends back along it, the pixel's view there so many metres broad. It
// is lit as mesh.frag's plain surface is, whatever lobes its material has besides, by the sun, shadowed by
// a ray of its own, the local lights and the environment, whose cube is all it mirrors. What it glows with is apart.
vec3 HitLit(vec3 origin, vec3 direction, RayHit hit, float breadth, out vec3 glow)
{
	glow = vec3(0.0);
	HitPoint point;
	point.instance = rayInstances[hit.draw];
	point.hit = hit;
	point.vertices = HitVertices(point.instance, hit);
	point.material = rayGeometries[point.instance.firstGeometry + hit.geometry].materialOffset;

	vec3 at = origin + direction * hit.distance;
	vec3 shares = HitShares(hit);
	vec3 corners[3];
	vec3 normal = vec3(0.0);
	float bulge = 0.0;
	for (int corner = 0; corner < 3; ++corner)
	{
		uint vertex = point.vertices[corner];
		corners[corner] = hit.toRender * vec4(HitVertexVector(point.instance, vertex, 0u), 1.0);
		vec3 leans = HitNormalToRender(hit, HitVertexNormal(point.instance, vertex));
		normal += shares[corner] * leans;
		bulge += shares[corner] * dot(corners[corner] - at, leans);
	}
	vec3 face = cross(corners[1] - corners[0], corners[2] - corners[0]);
	point.area = max(length(face), kLeastHitArea);
	face *= (dot(face, normal) < 0.0 ? -1.0 : 1.0) / point.area;
	float squarely = dot(face, -direction);
	point.breadth = breadth / max(abs(squarely), kLeastHitFacing);

	vec3 smoothNormal = normalize(normal);

	uvec4 sets = MaterialSetsOf(point.material);
	vec4 color = MaterialParameterOf(point.material, kHitBaseColor);
	if (sets.y != 0u)
		color *= HitColor(point.instance, hit, point.vertices, sets.y - 1u);
	if (sets.w == kHitGlow)
	{
		color *= point.instance.emissiveScale;
		glow = HitTexture(point, kHitBaseColor).rgb * color.rgb * color.a;
		return vec3(0.0);
	}

	// Put back for the surface that mirrors this one.
	vec3 drawnThrough = backThrough;
	backThrough = vec3(0.0);
	if (sets.w == kHitLeaf)
	{
		sets.w = kHitSurface;
		backThrough = MaterialParameterOf(point.material, kHitThroughColour).rgb *
		              MaterialParameterOf(point.material, kHitThrough).x;
	}

	vec4 emissive = vec4(0.0);
	vec4 orm = vec4(1.0);
	vec2 metallicRoughness = vec2(0.0, 1.0);
	if (sets.w == kHitPlain)
		color *= HitTexture(point, kHitBaseColor);
	else if (sets.w != kHitGround)
	{
		emissive = MaterialParameterOf(point.material, kHitEmissive) * point.instance.emissiveScale;
		metallicRoughness = MaterialParameterOf(point.material, kHitMetallicRoughness).xy;
	}
	if (sets.w == kHitTriplanar || sets.w == kHitGround)
	{
		// Along the object's axes at rest, in metres, as mesh_stage.glsl hands it on.
		RayInstance rest = point.instance;
		rest.deformed = uvec2(0u);
		vec3 position = vec3(0.0);
		vec3 leans = vec3(0.0);
		for (int corner = 0; corner < 3; ++corner)
		{
			position += shares[corner] * HitVertexVector(rest, point.vertices[corner], 0u);
			leans += shares[corner] * HitVertexNormal(rest, point.vertices[corner]);
		}
		position *= vec3(length(hit.toRender[0]), length(hit.toRender[1]), length(hit.toRender[2]));
		if (sets.w == kHitGround)
		{
			vec3 ground = vec3(1.0);
			HitGround(point, position, color.rgb, ground);
			orm.rgb = ground;
			metallicRoughness = vec2(1.0);
		}
		else
		{
			vec4 triplanar = MaterialParameterOf(point.material, kHitTriplanarParameter);
			vec3 weights = pow(abs(normalize(leans)), vec3(max(triplanar.y, 1.0)));
			weights /= max(weights.x + weights.y + weights.z, 0.0001);
			position *= triplanar.x;
			float across = point.breadth * triplanar.x;
			color *= HitTriplanar(point, kHitBaseColor, position, weights, across);
			emissive.rgb *= HitTriplanar(point, kHitEmissive, position, weights, across).rgb;
			orm = HitTriplanar(point, kHitOrmTexture, position, weights, across);
		}
	}
	else if (sets.w == kHitSurface)
	{
		color *= HitTexture(point, kHitBaseColor);
		emissive.a *= MaterialParameterOf(point.material, kHitEmissiveStrength).x;
		if (emissive.a > 0.0)
			emissive.rgb *= HitTexture(point, kHitEmissive).rgb;
		orm = HitTexture(point, kHitOrmTexture);
		uint word = MaterialTextureWordOf(point.material, kHitNormalTexture);
		if ((word & kMaterialIndexMask) != kFlatNormalTexture)
		{
			vec4 tangent = shares.x * HitVertexTangent(point.instance, point.vertices.x) +
			               shares.y * HitVertexTangent(point.instance, point.vertices.y) +
			               shares.z * HitVertexTangent(point.instance, point.vertices.z);
			mat3 turn = mat3(hit.toRender[0], hit.toRender[1], hit.toRender[2]);
			tangent = vec4(turn * tangent.xyz, sign(tangent.w) * sign(determinant(turn)));
			if (dot(tangent.xyz, tangent.xyz) > 0.0)
				tangent.xyz = normalize(tangent.xyz);
			normal = MappedNormal(
			    normal, tangent, HitTexture(point, kHitNormalTexture).xyz,
			    MaterialParameterOf(point.material, kHitNormalScale).x);
		}
	}
	Surface surface = Surface(
	    color.rgb, clamp(metallicRoughness.x * orm.b, 0.0, 1.0),
	    clamp(metallicRoughness.y * orm.g, LEAST_HIT_ROUGHNESS, 1.0));

	// A double-sided draw's back face is lit from its own side.
	if (squarely < 0.0)
	{
		normal = -normal;
		smoothNormal = -smoothNormal;
		face = -face;
		bulge = -bulge;
	}
	glow = emissive.rgb * emissive.a;
	if ((kFitsLights & kFitsDecals) != 0u && sets.w != kHitPlain)
	{
		float takes = 1.0;
		if (sets.w != kHitGround)
			takes = MaterialParameterOf(
			            point.material, sets.w == kHitTriplanar ? kHitTriplanarTakesDecals : kHitTakesDecals)
			            .x;
		if (takes > 0.0)
		{
			Marked marked =
			    Marked(surface.baseColor, surface.metallic, surface.roughness, orm.r, normalize(normal), glow);
			LayDecalsOnHit(at, smoothNormal, point.breadth, takes, marked);
			surface = Surface(marked.colour, marked.metallic, marked.roughness);
			orm.r = marked.occlusion;
			normal = marked.normal;
			glow = marked.glow;
		}
	}
	vec3 toViewer = -direction;
	normal = FacingNormal(normalize(normal), toViewer);
#ifdef MATT_HITS
	// Where it is seen too dimly to tell more: as a matt surface, by the sky and the sun, with no lamps.
	backThrough = drawnThrough;
	vec3 onIt = SurroundingIrradiance(SurroundingsAt(at, normal, normal, normal, false), normal, 0.0) * orm.r;
	float sunFalls = dot(normal, frame.sunDirection.xyz) * frame.sunDirection.w;
	if (sunFalls > 0.0)
	{
		vec3 start = at + face * (max(bulge, 0.0) + length(at) * frame.environment.z);
		float lit = LightReaching(start, frame.sunDirection.xyz, kNoEnd, kHitLightInstances) * SunPastHills(at);
		onIt += frame.sunColorLux.rgb * (frame.sunColorLux.a * sunFalls * lit / kPi);
	}
	return surface.baseColor * onIt;
#else
	float nDotV = clamp(dot(normal, toViewer), 0.0001, 1.0);
	vec2 scaleBias = textureLod(brdfLut, vec2(nDotV, surface.roughness), 0.0).rg;
	Lobes lobes = NoLobes();
	lobes.energyCompensation =
	    EnergyCompensation(SpecularF0(surface, lobes), scaleBias.x + scaleBias.y);
	vec3 reflected = reflect(direction, normal);
	Surroundings around = SurroundingsAt(at, normal, normal, reflected, false);
	vec3 radiance =
	    EnvironmentBase(
	        surface, lobes, SurroundingIrradiance(around, normal, 0.0),
	        SurroundingRadiance(around, reflected, surface.roughness), scaleBias, orm.r,
	        SpecularAccess(nDotV, orm.r, surface.roughness));

	// The triangle the lights' rays leave is the very one hit, so nothing strays from it. The sun's
	// leaves it only for the smooth surface it stands for and a pixel's breadth, as RayStart has them.
	vec3 toSun = frame.sunDirection.xyz;
	bool behind = backThrough != vec3(0.0) && dot(normal, toSun) < 0.0;
	float side = behind ? -1.0 : 1.0;
	float sunken = clamp(1.0 - side * dot(face, toSun) / kBulgeSine, 0.0, 1.0);
	float lift = side * (max(side * bulge, 0.0) * sunken + length(at) * frame.environment.z);
	AddHitLights(
	    surface, lobes, normal, toViewer, at, RaySurface(smoothNormal, face, 0.0, bulge),
	    frame.sunDirection.w != 0.0 && (dot(normal, toSun) > 0.0 || behind), at + face * lift, radiance);
	backThrough = drawnThrough;
	return radiance;
#endif
}

// All of it. The glow is seen to past the rest, with nothing of the hit still held: in among it, the loop cost these rays a thirtieth more.
vec3 HitRadiance(vec3 origin, vec3 direction, RayHit hit, float breadth)
{
	vec3 glow;
	vec3 lit = HitLit(origin, direction, hit, breadth, glow);
	return lit + GlowPastLamps(glow, origin + direction * hit.distance, origin);
}

// Whether a body, which is not in the structure, stands nearer along a ray than a distance.
bool BodyBefore(vec3 origin, vec3 direction, float distance)
{
	for (uint body = 0u; body < uint(rayBodies.length()); ++body)
	{
		vec3 toBody = rayBodies[body].xyz - frame.toShared.xyz - origin;
		float along = dot(toBody, direction);
		float off = length(toBody - direction * along);
		float radius = rayBodies[body].w;
		if (along > 0.0 && off < radius && along - sqrt(radius * radius - off * off) < distance)
			return true;
	}
	return false;
}

// How far off a surface what stands on it begins, as a share of how far its rays start: nearer is the surface's own
// triangle, which rounding has now before and now behind the place drawn of it.
const float kOwnTriangle = 0.05;

// The nearest thing a surface's reflection meets, along a ray that starts off the surface. Where something
// stands on the surface, closer to it than the ray starts, the ray starts inside it, and would leave by its
// far side unseen: a dark line round every contact in a mirror. So a first hit from within is looked into:
// what stands between the surface and the start is what is mirrored there, and with nothing between, the
// back face is of a thing with no thickness, which is seen through as it is drawn.
bool TraceReflection(vec3 surface, inout vec3 origin, inout vec3 direction, out RayHit hit)
{
	if (!TraceNearest(origin, direction, 0.0, kFarthestRay, gl_RayFlagsNoneEXT, hit))
		return false;
	if (hit.front)
		return true;
	vec3 lift = origin - surface;
	float height = length(lift);
	for (uint traced = height > 0.0 ? 0u : 1u; traced < 2u; ++traced)
	{
		bool toStart = traced == 0u;
		vec3 from = toStart ? surface : origin;
		vec3 way = toStart ? lift / height : direction;
		if (TraceNearest(
		        from, way, toStart ? kOwnTriangle * height : 0.0, toStart ? height : kFarthestRay,
		        gl_RayFlagsCullBackFacingTrianglesEXT, hit))
		{
			origin = from;
			direction = way;
			return true;
		}
	}
	return false;
}

#ifndef GLOSSY_RAYS
// What a specular lobe mirrors along its reflection, given what the environment's cube has there and the
// share of it the ambient occlusion lets in: the scene, as far as the lobe is smooth enough to be traced.
// The ray has met what stands in the way, so of the occlusion only the material's own map dims it.
//
// Built with GLOSSY, a lobe that is asked to (spreadsLobe) and is too rough for one sharp ray is only marked for a pass
// after to trace (glossy_rays.frag), its radiance left without what that will add.
void MirrorScene(
    vec3 reflected, vec3 normal, float roughness, float turn, vec3 renderPosition,
    inout vec3 radiance, inout float access)
{
	float away = length(renderPosition);
	float share = MirroredShare(roughness);
	mirroredBehind = 0.0;
#ifdef GLOSSY
	spreadLobe = 0.0;
	if (spreadsLobe && mirrorRoughness > 0.0)
		spreadLobe = LobeShare(roughness, mirrorRoughness);
	if (spreadLobe > 0.0)
	{
		share = GlossyShare(roughness, mirrorRoughness, frame.glossy.y) *
		        (1.0 - ShadowCascadeBlend(away, kShadowRayRange));
		if (frame.effects.w == 0u || share < kLeastGlossyShare)
		{
			spreadLobe = 0.0;
			return;
		}
		spreadShare = share * mirrorCavity;
		spreadLift = distance(RayStart(renderPosition, normal, reflected, away, 0.0), renderPosition);
		radiance *= access * (1.0 - share);
		access = 1.0;
		return;
	}
#endif
	if (!kMirrors || frame.effects.w == 0u || share <= 0.0 || away >= kShadowRayRange)
		return;
	share *= 1.0 - ShadowCascadeBlend(away, kShadowRayRange);

	// A bent normal may send the reflection into the triangle it leaves: it is turned back up out of it.
	vec3 face = dot(raySurface.normal, normal) < 0.0 ? -raySurface.face : raySurface.face;
#ifdef MIRRORS_SCATTERED
	reflected = reflect(renderPosition / away, mirrorsBy);
#endif
	vec3 direction = normalize(reflected - 2.0 * min(dot(reflected, face), 0.0) * face);
	vec3 origin = RayStart(renderPosition, normal, direction, away, 0.0);
	vec3 way = direction;
	RayHit hit;
	bool met = TraceReflection(renderPosition, origin, way, hit);

	// The cube has the bodies in it, as it has whatever a ray misses.
	vec3 mirrored;
	float reach = kMirroredFar;
	if (met && !BodyBefore(origin, way, hit.distance))
	{
		reach = min(hit.distance, kMirroredFar);

		// A mirror turns a view by twice what it turns itself, and a lobe opens about as wide as its alpha.
		float spread = frame.environment.y + 2.0 * turn + roughness * roughness;
		mirrored = HitRadiance(origin, way, hit, away * frame.environment.y + spread * hit.distance);
		if (kHazed)
			mirrored = Veiled(VeilAlong(origin, way, hit.distance, kNoBody), mirrored);
	}
	else
	{
#ifdef MIRRORS_SCATTERED
		mirrored = vec3(0.0);
#else
		mirrored = PrefilteredRadiance(direction, roughness);
		if (kHazed)
			mirrored = Veiled(VeilOfSky(origin, direction), mirrored);
#endif
	}
#ifdef MIRRORS_SCATTERED
	// What sky there is besides is by the normal the surface is lit by.
	laidMirror = reach < kMirroredFar ? vec4(mirrored, 1.0) * share : vec4(0.0);
#ifndef TRACED_ALONE
	laidMirror = QuadMean(laidMirror);
	radiance = radiance * access * (1.0 - laidMirror.a) + laidMirror.rgb * mirrorCavity;
	access = 1.0;
#endif
	return;
#endif
	if (share >= 0.5)
		mirroredBehind = MirroredBehind(reach, away, frame.environment.y, turn);
	radiance = mix(radiance * access, mirrored * mirrorCavity, share);
	access = 1.0;
}
#endif

#endif
