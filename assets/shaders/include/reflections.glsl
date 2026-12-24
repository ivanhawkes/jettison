// Sharp reflections by rays (docs/rendering.md, "Reflections by rays"): what a surface smooth enough to
// show it mirrors of the scene, by one ray to the nearest thing drawn, lit there by the sun, the local
// lights, the environment and its own glow. lighting.glsl includes it, where the RAY_QUERY variant of a
// program that reflects defines REFLECTIONS and has included vertex_streams.glsl, rays.glsl, material.glsl
// and normal_map.glsl.
//
// Kept out of the GLSL that also compiles as C++, which has no rays.

#ifndef JETTISON_REFLECTIONS_GLSL
#define JETTISON_REFLECTIONS_GLSL

// A surface is mirrored whole up to this share of the roughness its material traces to
// (reflectionRoughness), and from there gives way evenly to the environment's cube, so no line shows
// where a roughness map crosses it.
const float kMirroredWhole = 0.5;

// What the program sets of its surface before it is lit (Mirror): the roughness it traces to, 0 for none;
// the share of the light the material's own occlusion map lets in, which a ray does not see the cavities
// of; and how far the shaded normal, and the coat's, turn from a pixel to the next, in radians
// (mirrorTurn and mirrorCoatTurn, which lighting.glsl reads before this is included).
float mirrorRoughness = 0.0;
float mirrorCavity = 1.0;

// How far what a ray meets is, in metres, where it is infinitely far: within a half float, in which the
// frame's alpha has where it is seen (view.glsl's MirroredBehind).
const float kMirroredFar = 60000.0;

float NormalTurn(vec3 normal)
{
	return max(length(dFdx(normal)), length(dFdy(normal)));
}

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

// A surface is taken as seen at least this squarely by the breadth of what a ray takes in of it, or a
// texture seen edge on would be one colour.
const float kLeastHitFacing = 0.1;

// The least twice a triangle's area is, in square metres, so a sliver's texture has a level.
const float kLeastHitArea = 1.0e-12;

// What a hit's textures are read by: its triangle, and twice that triangle's area; and the breadth of what
// the pixel sees there, in metres.
struct HitPoint
{
	RayInstance instance;
	RayHit hit;
	uvec3 vertices;
	uint material;
	float area;
	float breadth;
};

// A texture at a place, at the level whose texels are as broad as the breadth given in its coordinates: a
// ray has no neighbours to take derivatives with (Akenine-Moller et al., "Texture Level of Detail
// Strategies for Real-Time Ray Tracing", Ray Tracing Gems, 2019).
vec4 HitTexel(uint word, vec2 uv, float breadth)
{
	uint index = word & kMaterialIndexMask;
	vec2 texels =
	    vec2(textureSize(sampler2D(materialTextures[nonuniformEXT(index)], materialSampler), 0)) * breadth;
	float level = 0.5 * log2(max(texels.x * texels.y, 1.0));
	return textureLod(
	    sampler2D(materialTextures[nonuniformEXT(index)], materialSampler), uv,
	    max(level, MaterialWordMinLod(word)));
}

vec4 HitTexture(HitPoint point, uint slot)
{
	uint word = MaterialTextureWordOf(point.material, slot);
	uint set = MaterialSlotSetOf(point.material, slot);
	if (set == kMaterialNoSet)
		return HitTexel(word, vec2(0.0), 0.0);
	vec2 first = FetchTexCoord(point.instance.streams, set, point.vertices.x);
	vec2 along = FetchTexCoord(point.instance.streams, set, point.vertices.y) - first;
	vec2 across = FetchTexCoord(point.instance.streams, set, point.vertices.z) - first;
	vec2 uv = first + along * point.hit.barycentrics.x + across * point.hit.barycentrics.y;
	float perMetre = sqrt(abs(along.x * across.y - along.y * across.x) / point.area);
	return HitTexel(word, uv, perMetre * point.breadth);
}

// As mesh.frag's SampleTriplanar.
vec4 HitTriplanar(HitPoint point, uint slot, vec3 position, vec3 weights, float breadth)
{
	uint word = MaterialTextureWordOf(point.material, slot);
	return HitTexel(word, position.zy, breadth) * weights.x +
	       HitTexel(word, position.xz, breadth) * weights.y +
	       HitTexel(word, position.xy, breadth) * weights.z;
}

// The local lights' share of what a hit sends back, as a surface seen directly has it (ShadeSurfaceSunlit):
// every light that reaches it, so none jumps in or out as another comes nearer, and of those that cast the
// nearest few by a ray each. The clusters hold what lights the view alone, so the reflections' own list is
// walked (frame.glsl's LightList).
// shortcut: every hit tests every light the rays' range holds, to be put in a grid over the world when a
// frame holds many hundreds.
vec3 HitLocalLighting(
    Surface surface, Lobes lobes, vec3 normal, vec3 toViewer, vec3 at, RaySurface leaves)
{
	// Put back for the ray a coat traces after this one.
	RaySurface drawn = raySurface;
	raySurface = leaves;
	vec3 radiance = vec3(0.0);
	ShadowedLights shadowed = NoShadowedLights();
	vec3 horizon = SurfaceHorizon(lobes, normal);
	uint end = frame.counts.x + frame.effects.w - 1u;
	for (uint index = frame.counts.x; index < end; ++index)
	{
		vec4 reach = lights[index].positionRange;
		vec3 toLight = reach.xyz - at;
		if (dot(toLight, toLight) >= reach.w * reach.w)
			continue;
		uint light = SortLight(index, at, horizon, shadowed);
		if (light != kNoLight)
			radiance += LocalLighting(surface, lobes, normal, toViewer, at, lights[light]);
	}
	for (uint index = 0u; index < shadowed.count; ++index)
		radiance += ShadowedLocalLighting(
		    surface, lobes, normal, toViewer, at, lights[shadowed.light[index]]);
	raySurface = drawn;
	return radiance;
}

// The light the surface a ray hits sends back along it, the pixel's view there so many metres broad. It
// is lit as mesh.frag's plain surface is, whatever lobes its material has besides, by the sun, shadowed by
// a ray of its own, the local lights, the environment, whose cube is all it mirrors, and what it glows with.
vec3 HitRadiance(vec3 origin, vec3 direction, RayHit hit, float breadth)
{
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
		return HitTexture(point, kHitBaseColor).rgb * color.rgb * color.a;
	}

	vec4 emissive = vec4(0.0);
	vec4 orm = vec4(1.0);
	vec2 metallicRoughness = vec2(0.0, 1.0);
	if (sets.w == kHitPlain)
		color *= HitTexture(point, kHitBaseColor);
	else
	{
		emissive = MaterialParameterOf(point.material, kHitEmissive) * point.instance.emissiveScale;
		metallicRoughness = MaterialParameterOf(point.material, kHitMetallicRoughness).xy;
	}
	if (sets.w == kHitTriplanar)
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
		vec4 triplanar = MaterialParameterOf(point.material, kHitTriplanarParameter);
		vec3 weights = pow(abs(normalize(leans)), vec3(max(triplanar.y, 1.0)));
		weights /= max(weights.x + weights.y + weights.z, 0.0001);
		position *= vec3(length(hit.toRender[0]), length(hit.toRender[1]), length(hit.toRender[2])) *
		            triplanar.x;
		float across = point.breadth * triplanar.x;
		color *= HitTriplanar(point, kHitBaseColor, position, weights, across);
		emissive.rgb *= HitTriplanar(point, kHitEmissive, position, weights, across).rgb;
		orm = HitTriplanar(point, kHitOrmTexture, position, weights, across);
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
	    clamp(metallicRoughness.y * orm.g, 0.0, 1.0));

	// A double-sided draw's back face is lit from its own side.
	if (squarely < 0.0)
	{
		normal = -normal;
		smoothNormal = -smoothNormal;
		face = -face;
		bulge = -bulge;
	}
	vec3 toViewer = -direction;
	normal = FacingNormal(normalize(normal), toViewer);
	float nDotV = clamp(dot(normal, toViewer), 0.0001, 1.0);
	vec2 scaleBias = textureLod(brdfLut, vec2(nDotV, surface.roughness), 0.0).rg;
	Lobes lobes = NoLobes();
	lobes.energyCompensation =
	    EnergyCompensation(SpecularF0(surface, lobes), scaleBias.x + scaleBias.y);
	vec3 radiance =
	    emissive.rgb * emissive.a +
	    EnvironmentBase(
	        surface, lobes, textureLod(environmentIrradiance, normal, 0.0).rgb,
	        PrefilteredRadiance(reflect(direction, normal), surface.roughness), scaleBias, orm.r,
	        SpecularAccess(nDotV, orm.r, surface.roughness));

	// The triangle the lights' rays leave is the very one hit, so nothing strays from it.
	if (frame.effects.w > 1u)
		radiance += HitLocalLighting(
		    surface, lobes, normal, toViewer, at, RaySurface(smoothNormal, face, 0.0, bulge));

	// The shadow's ray leaves the very triangle hit, so only for the smooth surface it stands for and a
	// pixel's breadth, as RayStart has them.
	vec3 toSun = frame.sunDirection.xyz;
	if (frame.sunDirection.w == 0.0 || dot(normal, toSun) <= 0.0)
		return radiance;
	float sunken = clamp(1.0 - dot(face, toSun) / kBulgeSine, 0.0, 1.0);
	float lift = max(bulge, 0.0) * sunken + length(at) * frame.environment.z;
	if (LightBlocked(at + face * lift, toSun, kNoEnd))
		return radiance;
	return radiance + EvaluatePrincipled(surface, lobes, normal, toViewer, toSun) *
	                      frame.sunColorIntensity.rgb * frame.sunColorIntensity.a;
}

// Whether a body, which is not in the structure, stands nearer along a ray than a distance.
bool BodyBefore(vec3 origin, vec3 direction, float distance)
{
	for (uint body = 0u; body < uint(rayBodies.length()); ++body)
	{
		vec3 toBody = rayBodies[body].xyz - origin;
		float along = dot(toBody, direction);
		float off = length(toBody - direction * along);
		float radius = rayBodies[body].w;
		if (along > 0.0 && off < radius && along - sqrt(radius * radius - off * off) < distance)
			return true;
	}
	return false;
}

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
	if (height > 0.0 &&
	    TraceNearest(
	        surface, lift / height, 0.0, height, gl_RayFlagsCullBackFacingTrianglesEXT, hit))
	{
		origin = surface;
		direction = lift / height;
		return true;
	}
	return TraceNearest(
	    origin, direction, 0.0, kFarthestRay, gl_RayFlagsCullBackFacingTrianglesEXT, hit);
}

// What a specular lobe mirrors along its reflection, given what the environment's cube has there and the
// share of it the ambient occlusion lets in: the scene, as far as the lobe is smooth enough to be traced.
// The ray has met what stands in the way, so of the occlusion only the material's own map dims it.
void MirrorScene(
    vec3 reflected, vec3 normal, float roughness, float turn, vec3 renderPosition,
    inout vec3 radiance, inout float access)
{
	float away = length(renderPosition);
	float share = MirroredShare(roughness);
	mirroredBehind = 0.0;
	if (frame.effects.w == 0u || share <= 0.0 || away >= kShadowRayRange)
		return;
	share *= 1.0 - ShadowCascadeBlend(away, kShadowRayRange);

	// A bent normal may send the reflection into the triangle it leaves: it is turned back up out of it.
	vec3 face = dot(raySurface.normal, normal) < 0.0 ? -raySurface.face : raySurface.face;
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
		mirrored =
		    HitRadiance(origin, way, hit, away * frame.environment.y + spread * hit.distance);
	}
	else
		mirrored = PrefilteredRadiance(direction, roughness);
	if (share >= 0.5)
		mirroredBehind = MirroredBehind(reach, away, frame.environment.y, turn);
	radiance = mix(radiance * access, mirrored * mirrorCavity, share);
	access = 1.0;
}

#endif
