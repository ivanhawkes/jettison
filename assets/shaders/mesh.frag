#version 460
#extension GL_GOOGLE_include_directive : require
#extension GL_EXT_nonuniform_qualifier : require
#ifdef RAY_QUERY
#extension GL_EXT_buffer_reference : require
#extension GL_EXT_buffer_reference_uvec2 : require
#extension GL_EXT_ray_query : require
#define REFLECTIONS
#endif
#ifdef SHOWS_VIEW
#extension GL_EXT_buffer_reference : require
#extension GL_EXT_buffer_reference_uvec2 : require
#define COSTS
#endif

#include "alpha_test.glsl"
#include "draw.glsl"
#include "eye.glsl"
#include "fade_in.glsl"
#include "frame.glsl"
#include "hazed.glsl"
#include "material.glsl"
#include "normal_map.glsl"
#ifdef RAY_QUERY
#include "vertex_streams.glsl"
#include "rays.glsl"
#endif
#include "lighting.glsl"
#include "decal_marks.glsl"
#include "mesh_tex_coords.glsl"
#include "through.glsl"
#include "wrinkles.glsl"
#ifdef GROUND
#include "ground.glsl"
#endif

// Built with TRIPLANAR it is mesh_triplanar, and with GROUND too, ground, which has the triplanar's inputs and
// of whose own material there is only what ground.glsl gives.
#ifndef GROUND
// The texture slots (mesh.program.yaml, and mesh_triplanar.program.yaml).
const uint kBaseColorTexture = 0u;
const uint kEmissiveTexture = 1u;
// The orm map, glTF's packing: occlusion in red, roughness in green, metallic in blue.
const uint kOrmTexture = 2u;
// The tangent-space normal map (not read by the triplanar program).
const uint kNormalTexture = 3u;
#ifndef TRIPLANAR
// The principled lobes' maps, as glTF's extensions pack them (mesh.program.yaml).
const uint kSpecularTexture = 4u;
const uint kSpecularColorTexture = 5u;
const uint kClearcoatTexture = 6u;
const uint kClearcoatRoughnessTexture = 7u;
const uint kClearcoatNormalTexture = 8u;
const uint kSheenColorTexture = 9u;
const uint kSheenRoughnessTexture = 10u;
const uint kAnisotropyTexture = 11u;
const uint kTransmissionTexture = 12u;
const uint kThicknessTexture = 13u;
// The WRINKLES variant's maps, masks and colour maps, each the first of its run (wrinkles.glsl).
const uint kWrinkleMapTexture = 14u;
const uint kWrinkleMaskTexture = 17u;
const uint kWrinkleColourTexture = 27u;
// The hair variant's strand directions (mesh.program.yaml's hairTangent).
const uint kHairTangentTexture = 30u;
// The skin variant's scattering map (mesh.program.yaml's skin).
const uint kSkinTexture = 31u;
#endif

// The parameters, in the descriptor's order.
const uint kBaseColor = 0u;
// rgb: colour, a: luminance in nits, multiplied by the emissive texture.
const uint kEmissive = 1u;
// x: metallic, y: perceptual roughness, multiplied by the texture's blue and green.
const uint kMetallicRoughness = 2u;
#endif
#ifndef TRIPLANAR
// x: the normal map's scale, glTF's normalTexture.scale.
const uint kNormalScale = 3u;
// x: KHR_materials_emissive_strength, which multiplies the emissive's luminance.
const uint kEmissiveStrength = 4u;
// The extensions' parameters the lobes read, with their channels as mesh.program.yaml has them.
const uint kIor = 5u;
const uint kSpecular = 6u;
const uint kClearcoat = 7u;
const uint kSheen = 8u;
const uint kAnisotropy = 9u;
const uint kTransmission = 10u;
const uint kThickness = 11u;
const uint kVolume = 12u;

// The opaque surfaces as the opaque pass left them, with their mips (Renderer::RecordOpaqueCopy),
// which the transmission variant, drawn refractive, reads what it lets through from.
layout(set = 0, binding = 18) uniform sampler2D opaqueCopy;
// The masks each wrinkle map reads, as bits, by map: the wrinkleMapMasks parameter.
const uint kWrinkleMapMasks = 13u;
// Pre-integrated skin's: rgb the scattering radius by colour in metres, a the share that scatters.
const uint kSkin = 14u;
// The eye's (eye.glsl): x the iris's radius in texture coordinates, y in metres, z the cornea's
// height above it at its centre in metres; and its limbal ring's half-width in texture coordinates and
// strength.
const uint kIris = 15u;
const uint kLimbus = 16u;
// The tint on the light skin lets through (J105), after the variants' own parameters.
const uint kSkinTint = 20u;
// The hair's: x its surface reflection's strength, y its light through from behind's, z the share of
// the light scattered among the strands.
const uint kHair = 21u;
// The skin's two specular lobes: x and y their roughnesses over the surface's, z the second's share.
const uint kSkinLobes = 22u;
// x: the roughness its reflections are traced up to (reflections.glsl).
const uint kReflectionRoughness = 23u;
// x: one where the colour's red is the share of the light from all round that is seen from there.
const uint kSkySeen = 25u;
// x: the share of the light on its back that comes through the surface (through.glsl).
const uint kThrough = 26u;
// x: how much of a decal over it it takes.
const uint kTakesDecals = 27u;
// rgb: what colour the light through it has, over its own.
const uint kThroughColour = 28u;

// Where the iris's centre is in the eyeball's base colour map, as MetaHuman paints it.
const vec2 kIrisCentre = vec2(0.5);

// The least the surface can move across a pixel that the skin's curvature is measured over, in
// metres: a floor that keeps the quotient finite, far below a pixel's footprint at any distance a
// face is drawn from.
const float kMinSkinFootprint = 1.0e-9;

// The scattering map's value the skin scatters whole from: less, at a painted garment's edge, the skin
// gives way to a plain surface.
const float kSkinScattersWhole = 0.1;

// The lobes this variant of the program is built with (brdf.glsl's kLobe*): the mask the material's
// variants make (Geometry::ProgramVariant), set when the pipeline is built, so the lobes it is built
// without are left out of the shader altogether.
layout(constant_id = 0) const uint kVariants = 0u;

// The variant after the opaque and transmissive lobes (mesh.program.yaml's sixth): the wrinkles, which
// are no lobe; the skin after it is brdf.glsl's kLobeSkin. Then the eye, glTF's BLEND, its MASK and its
// doubleSided, no lobes either; the last is the pipeline's alone, since a back face is drawn only where
// a material has it.
const uint kVariantWrinkles = 1u << 5u;
const uint kVariantEye = 1u << 7u;
const uint kVariantAlphaBlend = 1u << 8u;
// glTF's MASK's bit, a specialisation constant the engine reads and never sets: the material cache
// pairs this stage with the masked depth programs only where it is the bit of the descriptor's masked
// variant (docs/rendering.md, "Alpha-tested materials").
layout(constant_id = 2) const uint kAlphaTestVariant = 9u;
const uint kVariantAlphaTest = 1u << kAlphaTestVariant;
const uint kVariantDoubleSided = 1u << 10u;
const uint kVariantThrough = 1u << 12u;
const uint kVariantsNotLobes = kVariantWrinkles | kVariantEye | kVariantAlphaBlend | kVariantAlphaTest |
                               kVariantDoubleSided | kVariantThrough;
#endif
#if defined(TRIPLANAR) && !defined(GROUND)
// x: texture repeats per metre, y: how sharply the three projections blend.
const uint kTriplanar = 3u;
// x: the roughness its reflections are traced up to (reflections.glsl).
const uint kReflectionRoughness = kTriplanar + 1u;
// x: how much of a decal over it it takes.
const uint kTakesDecals = kReflectionRoughness + 1u;
#endif

layout(location = 0) in vec4 fragColor;
layout(location = 2) in vec3 fragNormal;
#ifndef TRIPLANAR
layout(location = 6) in vec4 fragTangent;
layout(location = 7) flat in uint fragWrinkles;
// The skin's thickness behind the point in metres, as the cook baked it, or below 0 for none (J105).
layout(location = 15) in float fragThickness;
#endif
#ifdef TRIPLANAR
layout(location = 4) in vec3 fragObjectPosition;
layout(location = 5) in vec3 fragObjectNormal;
#endif
layout(location = 9) flat in vec4 fragEmissiveScale;
// The share of the dither's range the draw draws (fade_in.glsl).
layout(location = 14) flat in vec2 fragFade;
#ifdef RAY_QUERY
layout(location = 1) in vec2 fragRayLeave;
#endif
#ifdef SHOWS_VIEW
layout(location = 1) flat in uint fragObject;
#endif

// Where the surface is, by its depth: a vertex costs by how much it hands on (vertex_reads.glsl), and this is had
// without.
vec3 renderPosition;

vec3 RenderPositionHere()
{
	// The projection's third column is how far the frame is drawn off the pixels' middles (Render::Jittered).
	vec2 pixel = gl_FragCoord.xy + 0.5 * frame.clusterTile.zw * frame.projection[2].xy;
	return transpose(mat3(frame.view)) *
	       ViewPointAtDepth(
	           pixel, frame.clusterTile.zw, vec2(frame.projection[0][0], frame.projection[1][1]),
	           ViewDepthOfReversed(gl_FragCoord.z, frame.clusterDepth.x));
}

#ifdef LENS_LAYER
#include "lens_layer.glsl"
#else
layout(location = 0) out vec4 outColor;
#endif
#ifdef GLOSSY
// What the glossy reflections' passes take from the opaque pass (lighting.glsl): what is to be traced from the pixel, and
// the root of the weight its reflection is multiplied by. No blended surface is built so.
layout(location = 1) out uvec2 outGlossyPixel;
layout(location = 2) out vec4 outGlossyWeight;
#elif !defined(TRIPLANAR) && !defined(LENS_LAYER) && !defined(SHOWS_VIEW)
// What a blended surface lets through of what is behind it (ALPHA_BLEND), which the transparent pass's
// blend multiplies it by (BlendMode::Transmissive); no other pipeline blends with it.
layout(location = 0, index = 1) out vec4 outThrough;
#endif

#if defined(TRIPLANAR) && !defined(GROUND)
// The texture projected along each object axis, weighted by how squarely the surface faces it.
vec4 SampleTriplanar(uint slot, vec3 position, vec3 weights)
{
	return MaterialTexture(slot, position.zy) * weights.x +
	       MaterialTexture(slot, position.xz) * weights.y +
	       MaterialTexture(slot, position.xy) * weights.z;
}
#endif

#ifndef TRIPLANAR
// The veil before a surface drawn over the opaque ones, which the pass over those is behind.
Veil veil = Veil(vec3(0.0), vec3(1.0));
bool Veils()
{
#ifdef GLOSSY
	return false;
#else
	return kHazed && (kVariants & (kLobeTransmission | kVariantAlphaBlend)) != 0u;
#endif
}

vec4 LobeTexture(uint slot)
{
	return MaterialTexture(slot, MaterialTexCoord(slot));
}

// The opaque copy where a render-space point falls on the screen, at the level the glTF Sample Viewer
// reads for a roughness: the copy's width in levels times the roughness the IOR leaves the light let
// through (TransmissionRoughness). In nits, as the light it is added to is: the copy is of what is exposed. What lies
// before the surface is taken off it, to be laid over all the surface shows.
vec3 OpaqueBehind(vec3 renderPosition, float roughness, float ior)
{
#ifdef LENS_LAYER
	// Its own light alone.
	return vec3(0.0);
#endif
	vec4 clip = frame.projection * frame.view * vec4(renderPosition, 1.0);
	vec2 coordinate = clamp(clip.xy / clip.w * 0.5 + 0.5, vec2(0.0), vec2(1.0));
	float level =
	    log2(float(textureSize(opaqueCopy, 0).x)) * TransmissionRoughness(roughness, ior);
	vec3 behind = textureLod(opaqueCopy, coordinate, level).rgb / exposure.scale;
	if (Veils())
		behind = max(behind - veil.light, vec3(0.0)) / max(veil.through, vec3(kLeastVeilThrough));
	return behind;
}

// The principled lobes this variant is built with, from the material's parameters and maps, over
// the shaded normal and the base's perceptual roughness; each parameter multiplied by its map's
// channels as the extension packs them.
Lobes PrincipledLobes(vec3 normal, float roughness)
{
	Lobes lobes = NoLobes();
	lobes.mask = kVariants & ~kVariantsNotLobes;
	if ((kVariants & kLobeSpecular) != 0u)
	{
		vec4 specular = MaterialParameter(kSpecular) *
		                vec4(LobeTexture(kSpecularColorTexture).rgb, LobeTexture(kSpecularTexture).a);
		lobes.dielectricF0 = DielectricF0(MaterialParameter(kIor).x, specular.rgb, specular.a);
		lobes.dielectricF90 = specular.a;
	}
	if ((kVariants & kLobeClearcoat) != 0u)
	{
		vec4 clearcoat = MaterialParameter(kClearcoat);
		lobes.clearcoat = clamp(clearcoat.x * LobeTexture(kClearcoatTexture).r, 0.0, 1.0);
		lobes.clearcoatRoughness =
		    clamp(clearcoat.y * LobeTexture(kClearcoatRoughnessTexture).g, 0.0, 1.0);

		// The coat has a normal of its own, the vertex's where it has no map, not the base's.
		// Its map is turned by the vertices' tangents where it reads the set they were made on (its base's
		// normal map's, or set 0: Geometry's TangentSet), and by a frame of its own set's derivatives
		// where it reads another, whose axes may turn against that one's.
		lobes.clearcoatNormal = normalize(fragNormal);
		if (MaterialTextureIndex(kClearcoatNormalTexture) != kFlatNormalTexture)
		{
			uint tangentSet = MaterialTextureIndex(kNormalTexture) != kFlatNormalTexture
			                      ? MaterialSlotSet(kNormalTexture)
			                      : 0u;
			vec4 tangent = fragTangent;
			if (MaterialSlotSet(kClearcoatNormalTexture) != tangentSet)
			{
				vec2 coord = MaterialTexCoord(kClearcoatNormalTexture);
				tangent = GradientTangent(
				    normalize(fragNormal), dFdx(renderPosition), dFdy(renderPosition),
				    dFdx(coord), dFdy(coord));
			}
			lobes.clearcoatNormal = MappedNormal(
			    fragNormal, tangent, LobeTexture(kClearcoatNormalTexture).xyz, clearcoat.z);
		}
	}
	if ((kVariants & kLobeSheen) != 0u)
	{
		vec4 sheen = MaterialParameter(kSheen);
		lobes.sheenColor = sheen.rgb * LobeTexture(kSheenColorTexture).rgb;
		lobes.sheenRoughness = clamp(sheen.a * LobeTexture(kSheenRoughnessTexture).a, 0.0, 1.0);
	}

	// Hair: the strand's direction in the card's tangent space, from its map or, with none, up the
	// texture, turned into render space by the card's frame; its surface reflection weighed strand by
	// strand by the orm map's blue, which a fibre, having no metal, does not otherwise read. Read before the interpolated tangent
	// decides anything, so its derivatives are taken with the whole quad; a vertex with no tangent has
	// no frame, and draws as the principled surface.
	if ((kVariants & kLobeHair) != 0u)
	{
		vec4 hair = MaterialParameter(kHair);
		vec3 local = vec3(0.0, 1.0, 0.0);
		if (MaterialTextureIndex(kHairTangentTexture) != kWhiteTexture)
			local = LobeTexture(kHairTangentTexture).xyz * 2.0 - 1.0;
		if (dot(fragTangent.xyz, fragTangent.xyz) == 0.0)
			lobes.mask &= ~kLobeHair;
		else
		{
			vec3 vertexNormal = normalize(fragNormal);
			vec3 tangent = normalize(fragTangent.xyz);
			vec3 bitangent = Bitangent(vertexNormal, vec4(tangent, fragTangent.w));
			vec3 along = FromTangentSpace(local, vertexNormal, vec4(tangent, fragTangent.w));
			lobes.hairTangent = dot(along, along) > 0.0 ? normalize(along) : bitangent;
			lobes.hairSpecular = max(hair.x, 0.0) * LobeTexture(kOrmTexture).b;
			lobes.hairBacklit = max(hair.y, 0.0);
			lobes.hairScatter = clamp(hair.z, 0.0, 1.0);
		}
	}

	// The light let through is what the opaque copy shows where the view, refracted, leaves the volume
	// (thickness zero for a thin surface, which is left where it is entered), attenuated over the way.
	if ((kVariants & kLobeTransmission) != 0u)
	{
		lobes.transmission =
		    clamp(MaterialParameter(kTransmission).x * LobeTexture(kTransmissionTexture).r, 0.0, 1.0);
		lobes.transmissionIor = max(MaterialParameter(kIor).x, 1.0);
		float thickness =
		    max(MaterialParameter(kThickness).x * LobeTexture(kThicknessTexture).g, 0.0);
		vec4 volume = MaterialParameter(kVolume);
		vec3 ray = VolumeTransmissionRay(
		    normal, normalize(-renderPosition), thickness, lobes.transmissionIor);
		lobes.transmittance = VolumeAttenuation(volume.rgb, volume.a, thickness);
		lobes.transmitted =
		    OpaqueBehind(renderPosition + ray, roughness, lobes.transmissionIor) *
		    lobes.transmittance;
	}

	// The curvature is how fast the vertex's normal turns across the pixel over how far the surface
	// moves across it, so it follows the mesh as the deform pass bends it; times each colour's radius,
	// it is in the units the lookup table is read in. Each colour's normal is softened by its radius
	// over the widest, red's the vertex's own where it scatters furthest.
	if ((kVariants & kLobeSkin) != 0u)
	{
		vec4 skin = MaterialParameter(kSkin);
		float scatters = LobeTexture(kSkinTexture).r;
		vec3 radius = max(skin.rgb, vec3(0.0)) * scatters;
		vec4 skinLobes = MaterialParameter(kSkinLobes);
		vec3 vertexNormal = normalize(fragNormal);
		float curvature = length(fwidth(vertexNormal)) /
		                  max(length(fwidth(renderPosition)), kMinSkinFootprint);
		float widest = max(max(radius.r, radius.g), radius.b);
		lobes.skinWeight = clamp(skin.a, 0.0, 1.0) * min(scatters / kSkinScattersWhole, 1.0);
		lobes.skinLobeRoughness = max(skinLobes.xy, vec2(0.0));
		lobes.skinLobeMix = clamp(skinLobes.z, 0.0, 1.0);
		lobes.skinRadius = widest;
		lobes.skinTint = clamp(MaterialParameter(kSkinTint).rgb, 0.0, 1.0);
#ifndef TRIPLANAR
		lobes.skinThickness = fragThickness;
#endif
		lobes.skinCurvature = curvature * radius;
		lobes.skinNormal = vertexNormal;
		lobes.skinSoftening = widest > 0.0 ? radius / widest * lobes.skinWeight : vec3(0.0);
	}

	// The direction is the tangent's, turned by the rotation, or the map's in the tangent space;
	// a vertex with no tangent has no direction, and draws isotropic. The map is read before the
	// interpolated tangent decides anything, so its derivatives are taken with the whole quad.
	if ((kVariants & kLobeAnisotropy) != 0u)
	{
		vec4 anisotropy = MaterialParameter(kAnisotropy);
		vec2 direction = vec2(1.0, 0.0);
		float strength = anisotropy.x;
		if (MaterialTextureIndex(kAnisotropyTexture) != kWhiteTexture)
		{
			vec3 texel = LobeTexture(kAnisotropyTexture).rgb;
			direction = texel.rg * 2.0 - 1.0;
			strength *= texel.b;
		}
		if (dot(fragTangent.xyz, fragTangent.xyz) == 0.0)
		{
			lobes.mask &= ~kLobeAnisotropy;
			return lobes;
		}
		float c = cos(anisotropy.y);
		float s = sin(anisotropy.y);
		direction = vec2(c * direction.x - s * direction.y, s * direction.x + c * direction.y);
		vec3 tangent = normalize(fragTangent.xyz);
		vec3 bitangent = Bitangent(normalize(fragNormal), vec4(tangent, fragTangent.w));
		vec3 along = tangent * direction.x + bitangent * direction.y;
		along -= normal * dot(normal, along);
		if (dot(along, along) == 0.0)
			lobes.mask &= ~kLobeAnisotropy;
		else
		{
			lobes.anisotropy = clamp(strength, 0.0, 1.0);
			lobes.anisotropyDirection = normalize(along);
		}
	}
	return lobes;
}

// What the eye variant makes of the surface: where its base colour map is read, the iris's refracted by
// the cornea; the share of the colour the limbal ring leaves; and how much of it is sclera, which
// alone takes the skin.
struct EyeSurface
{
	vec2 coord;
	float darkening;
	float sclera;
	vec3 irisNormal;
};

EyeSurface ReadEye(vec2 coord)
{
	EyeSurface eye = EyeSurface(coord, 1.0, 1.0, normalize(fragNormal));
	vec4 iris = MaterialParameter(kIris);
	vec4 limbus = MaterialParameter(kLimbus);
	if (iris.x <= 0.0)
		return eye;
	float distance = length(coord - kIrisCentre);

	// The way to the iris, in metres along the surface, is read in texture coordinates along the
	// tangent and the bitangent, which runs up the map as v runs down it (normal_map.glsl); a vertex
	// with no tangent sees the iris where it is painted.
	if (iris.y > 0.0 && dot(fragTangent.xyz, fragTangent.xyz) != 0.0)
	{
		vec3 normal = normalize(fragNormal);
		vec3 tangent = normalize(fragTangent.xyz);
		vec3 bitangent = Bitangent(normal, vec4(tangent, fragTangent.w));
		vec3 way = IrisParallax(
		    normal, normalize(-renderPosition), CorneaHeight(distance, iris.x, iris.z),
		    max(MaterialParameter(kIor).x, 1.0));
		eye.coord += vec2(dot(way, tangent), -dot(way, bitangent)) * (iris.x / iris.y);
		distance = length(eye.coord - kIrisCentre);
		vec2 outwards = (eye.coord - kIrisCentre) / iris.x;
		eye.irisNormal = IrisNormal(
		    normal, tangent * outwards.x - bitangent * outwards.y, iris.z / iris.y);
	}
	eye.darkening = LimbalDarkening(distance, iris.x, limbus.x, limbus.y);
	eye.sclera =
	    limbus.x > 0.0 ? smoothstep(iris.x, iris.x + limbus.x, distance) : step(iris.x, distance);
	return eye;
}
#endif

// Whether this draws the fringe of soft coverage (alpha_test.glsl), blended over what is behind once the
// prepass has laid the rest. No constant: glslc (v2026.1) puts one made of these after what is made of it.
bool DrawsFringe()
{
#ifdef TRIPLANAR
	return false;
#else
	return kDepthLaid && (kVariants & kVariantAlphaBlend) != 0u && (kVariants & kVariantAlphaTest) != 0u;
#endif
}


// The least of its pixel the fringe is drawn for with hair at its best, under which nothing shows.
const float kLeastFringe = 0.01;

// FringeCoverage (alpha_test.glsl) here.
float FringeHere(float coverage)
{
	return FringeCoverage(
	    coverage, frame.environment.w != 0.0 ? kLeastFringe : kFaintCovered,
	    frame.environment.y / gl_FragCoord.w);
}


void main()
{
	renderPosition = RenderPositionHere();
#ifdef SHOWS_VIEW
	viewMetres = length(cross(dFdx(renderPosition), dFdy(renderPosition)));
#ifndef GROUND
	// Its colour's, or that of the map it has.
	viewSlot = HasTexture(kBaseColorTexture) ? kBaseColorTexture : kOrmTexture;
#ifndef TRIPLANAR
	if (!HasTexture(viewSlot))
		viewSlot = kNormalTexture;
#endif
#endif
#endif
#ifndef TRIPLANAR
	// Most of the fringe's cards show nothing, and they lie many deep. A quad none of whose pixels show
	// goes before anything else is read; one with any stays whole, for the derivatives.
	if (DrawsFringe())
	{
		float shows = sign(FringeHere(MaterialMaskedCoverage(
		    MaterialTexture(kAlphaTestBaseColorTexture, MaterialTexCoord(kAlphaTestBaseColorTexture)),
		    fragColor)));
		shows += abs(dFdxFine(shows));
		shows += abs(dFdyFine(shows));
		if (shows == 0.0)
			discard;
	}
	if (Veils())
		veil = VeilTo(renderPosition);
#endif
#ifdef GROUND
	GroundSurface ground = GroundSeen(
	    fragObjectPosition, dFdx(fragObjectPosition), dFdy(fragObjectPosition),
	    normalize(fragObjectNormal), length(renderPosition), fragColor.r);
	vec4 albedo = vec4(ground.colour, 1.0);
	// What is set into the ground has how much of the sky it sees by its corners, where a tile has it in its image.
	vec4 surfaceTexel =
	    vec4(ground.occlusion * fragColor.r, ground.roughness, ground.metallic, 1.0);
	Surface surface = Surface(
	    ground.colour, clamp(ground.metallic, 0.0, 1.0), clamp(ground.roughness, 0.0, 1.0));

	// The tile's axes are the world's.
	vec3 normal = ground.normal;
	bool showWrinkles = false;
#else
	vec4 emissive = (kVertexReads & kReadsGlow) != 0u
	                    ? MaterialParameter(kEmissive) * fragEmissiveScale
	                    : vec4(0.0);
#ifndef TRIPLANAR
	emissive.a *= MaterialParameter(kEmissiveStrength).x;
#endif
	vec4 metallicRoughness = MaterialParameter(kMetallicRoughness);
#ifdef TRIPLANAR
	vec4 triplanar = MaterialParameter(kTriplanar);
	vec3 weights = pow(abs(normalize(fragObjectNormal)), vec3(max(triplanar.y, 1.0)));
	weights /= max(weights.x + weights.y + weights.z, 0.0001);
	vec3 projected = fragObjectPosition * triplanar.x;
	vec4 baseTexel = SampleTriplanar(kBaseColorTexture, projected, weights);
	vec3 emissiveTexel = SampleTriplanar(kEmissiveTexture, projected, weights).rgb;
	vec4 surfaceTexel = SampleTriplanar(kOrmTexture, projected, weights);
#else
	EyeSurface eye = EyeSurface(MaterialTexCoord(kBaseColorTexture), 1.0, 1.0, fragNormal);
	if ((kVariants & kVariantEye) != 0u)
		eye = ReadEye(eye.coord);
	vec4 baseTexel = MaterialTexture(kBaseColorTexture, eye.coord);
	baseTexel.rgb *= eye.darkening;
	vec3 emissiveTexel = MaterialTexture(kEmissiveTexture, MaterialTexCoord(kEmissiveTexture)).rgb;
	vec4 surfaceTexel = MaterialTexture(kOrmTexture, MaterialTexCoord(kOrmTexture));
#endif
	vec3 normal = normalize(fragNormal);
	bool showWrinkles = false;
#ifndef TRIPLANAR
	// A slot that holds the flat fallback has no map, and its surface keeps the vertex normal as it was.
	// A leaf's tangent is found here, since its triangles are so small that handing one on costs more.
	const bool leaf = (kVariants & kVariantThrough) != 0u;
	if (((kVertexReads & kReadsTangent) != 0u || leaf) &&
	    MaterialTextureIndex(kNormalTexture) != kFlatNormalTexture)
	{
		vec2 at = MaterialTexCoord(kNormalTexture);
		vec4 tangent = leaf ? GradientTangent(
		                          fragNormal, dFdxFine(renderPosition),
		                          dFdyFine(renderPosition), dFdxFine(at), dFdyFine(at))
		                    : fragTangent;
		normal = MappedNormal(
		    fragNormal, tangent, MaterialTexture(kNormalTexture, at).xyz,
		    MaterialParameter(kNormalScale).x);
	}

	// The wrinkles of an instance that weighs any of its regions, their slopes and colours over the
	// base maps'. They are read, derivatives and all, wherever the draw has them, before the
	// interpolated tangent decides anything; a pixel where it has cancelled has no frame to turn their
	// slopes in, and keeps the base's surface, as one with no wrinkles does.
	Wrinkles wrinkles = Wrinkles(vec3(0.0), normal, 0.0);
	showWrinkles = (kVariants & kVariantWrinkles) != 0u && frame.counts.y == kDebugViewWrinkles;
	if ((kVariants & kVariantWrinkles) != 0u && fragWrinkles != 0u)
	{
		vec2 baseSlope = vec2(0.0);
		if (MaterialTextureIndex(kNormalTexture) != kFlatNormalTexture)
			baseSlope = NormalSlope(
			    MaterialTexture(kNormalTexture, MaterialTexCoord(kNormalTexture)).xyz,
			    MaterialParameter(kNormalScale).x);
		Wrinkles read = ReadWrinkles(
		    fragWrinkles, kWrinkleMapTexture, kWrinkleMaskTexture, MaterialParameter(kWrinkleMapMasks),
		    fragNormal, fragTangent, baseSlope, MaterialParameter(kNormalScale).x);
		vec3 wrinkledColour = WrinkleColour(read.weights, kWrinkleColourTexture, baseTexel.rgb);
		if (dot(fragTangent.xyz, fragTangent.xyz) != 0.0)
		{
			wrinkles = read;
			normal = wrinkles.normal;
			baseTexel.rgb = wrinkledColour;
		}
	}
#endif
	vec4 albedo = baseTexel * MaterialParameter(kBaseColor);
	if ((kVertexReads & kReadsColour) != 0u)
	{
#ifndef TRIPLANAR
		if (MaterialParameter(kSkySeen).x > 0.0)
			surfaceTexel.r *= fragColor.r;
		else
#endif
			albedo *= fragColor;
	}
	Surface surface = Surface(
	    albedo.rgb, clamp(metallicRoughness.x * surfaceTexel.b, 0.0, 1.0),
	    clamp(metallicRoughness.y * surfaceTexel.g, 0.0, 1.0));
#ifndef TRIPLANAR
	// The creases' variance widens alpha squared, so a sharp highlight does not shimmer over them.
	if (wrinkles.kernel > 0.0)
	{
		float alpha = surface.roughness * surface.roughness;
		surface.roughness = sqrt(sqrt(min(alpha * alpha + wrinkles.kernel, 1.0)));
	}
#endif
#endif
	// A back face, drawn where the material is double-sided (glTF's doubleSided), is lit from its own
	// side: its normals turned over, the mapped one and the lobes' own alike.
	if (!gl_FrontFacing)
		normal = -normal;
#ifdef GROUND
	vec3 glow = vec3(0.0);
#else
	vec3 glow = emissiveTexel * emissive.rgb * emissive.a;
#endif

	// What is laid over it, before any light is added. What light goes into or through takes none, and is built without.
	bool hasDecals = (kFitsLights & kFitsDecals) != 0u;
#ifndef TRIPLANAR
	hasDecals = hasDecals && (kVariants & (kLobeTransmission | kLobeSkin | kLobeHair | kVariantEye |
	                                       kVariantAlphaBlend)) == 0u;
#endif
	if (hasDecals)
	{
#ifdef GROUND
		const float takes = 1.0;
#else
		float takes = MaterialParameter(kTakesDecals).x;
#endif
		if (takes > 0.0)
		{
			Marked marked = Marked(
			    surface.baseColor, surface.metallic, surface.roughness, surfaceTexel.r, normal, glow);
			LayDecals(renderPosition, normalize(gl_FrontFacing ? fragNormal : -fragNormal), takes, marked);
			surface = Surface(marked.colour, marked.metallic, marked.roughness);
			surfaceTexel.r = marked.occlusion;
			normal = marked.normal;
			glow = marked.glow;
		}
	}
#ifdef RAY_QUERY
	LeaveSurface(renderPosition, fragNormal, fragRayLeave);
	readsShadowMasks = true;
#ifndef TRIPLANAR
	readsShadowMasks = (kVariants & (kLobeTransmission | kVariantAlphaBlend)) == 0u;
#endif
#endif
	Lobes lobes = NoLobes();
#ifndef TRIPLANAR
	lobes = PrincipledLobes(normal, surface.roughness);
	lobes.skinWeight *= eye.sclera;
	lobes.skinSoftening *= eye.sclera;
	lobes.iris = 1.0 - eye.sclera;
	lobes.irisNormal = eye.irisNormal;
	if (!gl_FrontFacing)
	{
		lobes.clearcoatNormal = -lobes.clearcoatNormal;
		lobes.skinNormal = -lobes.skinNormal;
	}

	// glTF's MASK: whether the surface is there, or with soft coverage how much of it, as the depth
	// prepass and the cascades take it, from the texel they read: the eye's refracted coordinates move
	// the colour alone, or its cut-out would lie elsewhere than its depth.
	if ((kVariants & kVariantAlphaTest) != 0u)
	{
		vec4 coverageTexel = (kVariants & kVariantEye) != 0u
		                         ? MaterialTexture(
		                               kAlphaTestBaseColorTexture,
		                               MaterialTexCoord(kAlphaTestBaseColorTexture))
		                         : baseTexel;
		albedo.a = MaterialMaskedCoverage(coverageTexel, fragColor);
		if (DrawsFringe())
			albedo.a = FringeHere(albedo.a);
	}
#endif
#if defined(RAY_QUERY) && !defined(GROUND)
	Mirror(
	    MaterialParameter(kReflectionRoughness).x, surfaceTexel.r, normal, lobes.clearcoatNormal);
#endif
	// The map's occlusion holds the cavities the geometry cannot show, beneath the ambient occlusion
	// passes' larger ones, so the two multiply (Manifest's art standards, "Materials"). A refractive or
	// blended surface is drawn over the opaque one the passes saw, so it takes none of theirs.
	float access = SurfaceAmbientAccess();
#ifndef TRIPLANAR
	if ((kVariants & (kLobeTransmission | kVariantAlphaBlend)) != 0u && !DrawsFringe())
		access = 1.0;
#endif
	// A blended surface that reflects nothing, a black dielectric with no specular and no other lobe, as
	// an eye occlusion is, only darkens what is behind it: it gathers no light, which would come to none.
	bool darkensOnly = false;
#ifndef TRIPLANAR
	darkensOnly = (kVariants & kVariantAlphaBlend) != 0u && albedo.rgb == vec3(0.0) &&
	              surface.metallic == 0.0 && lobes.dielectricF90 == 0.0 &&
	              (lobes.mask & ~kLobeSpecular) == 0u;
	if (DrawsFringe() && albedo.a <= 0.0)
		darkensOnly = true;
#ifdef LENS_LAYER
	// A blended one counts by its coverage, whatever its light.
	darkensOnly = darkensOnly || (kVariants & kVariantAlphaBlend) != 0u;
#endif
#ifdef RAY_QUERY
	blendedStrand = DrawsFringe() && !HairAtBest();
#endif
#endif
	// Whether it darkens only varies by pixel, and the lighting takes no derivatives (lighting.glsl's
	// lookups are explicit), so a pixel may skip it on its own; the debug view's choice is the frame's.
	vec3 lit = vec3(0.0);
	vec3 sunlight = vec3(1.0);
#ifndef TRIPLANAR
	if ((kVariants & kVariantThrough) != 0u)
	{
		float share = MaterialParameter(kThrough).x;
		vec3 colour = MaterialParameter(kThroughColour).rgb;
		backThrough = share * colour;
		readsLaidProbes = frame.probes.w == 0u;
		thinNormal = normal;
		thinLobes = lobes;
		float front;
		sunlight += colour * SunThrough(normal, renderPosition, frame.sunDirection.xyz, share, front);
		lobes.dielectricF0 *= front;
		lobes.dielectricF90 *= front;
		leafThrough = kLeafLetsThrough;
		leafOfTree = true;
	}
#endif
#ifdef SHOWS_VIEW
#ifndef TRIPLANAR
	// A blended surface is shown where it covers more than it lets through.
	if ((kVariants & kVariantAlphaBlend) != 0u && albedo.a < kViewCovered)
		discard;
#endif
	viewObject = fragObject;
	viewNormal = normalize(fragNormal);
	viewMetalTurns = fwidth(surface.metallic);
	raySurface.normal = viewNormal;
	darkensOnly = false;
	if (ShowsChecker())
	{
#ifdef GROUND
		viewChecker = ground.colour;
#else
		if (!HasTexture(viewSlot))
			viewChecker = kCheckerNone;
		else if (viewSlot != kNormalTexture)
			viewChecker = viewSlot == kBaseColorTexture ? baseTexel.rgb : surfaceTexel.rgb;
#ifndef TRIPLANAR
		else
			viewChecker = MaterialTexture(kNormalTexture, MaterialTexCoord(kNormalTexture)).rgb;
#endif
#endif
	}
#endif
	if (!showWrinkles && !darkensOnly)
		lit = ShadeSurfaceSunlit(
		    surface, lobes, normal, renderPosition, sunlight, access * surfaceTexel.r);
#ifdef SHOWS_VIEW
	outColor = vec4(lit, 1.0);
	return;
#endif
#ifdef GROUND
	vec3 colour = hasDecals ? lit + Exposed(glow) : lit;
#else
	vec3 colour = lit + Exposed(glow);
#endif
	// Once the colour is made, so every derivative it took was taken with the whole quad.
	if ((!kDepthLaid || DrawsFringe()) && FadedOut(fragFade))
		discard;
#ifdef LENS_LAYER
	float coverage = clamp(albedo.a, 0.0, 1.0);
	if ((kVariants & kVariantAlphaBlend) == 0u)
	{
		if ((kVariants & kVariantAlphaTest) != 0u && albedo.a < kHalfCovered)
			discard;
		// What is behind it is seen through it, but for as much as it is rough: that is seen at its surface.
		coverage = 1.0 - lobes.transmission * (1.0 - surface.metallic) *
		                     (1.0 - TransmissionRoughness(surface.roughness, lobes.transmissionIor));
	}
	LayLens(gl_FragCoord.z, colour * coverage, coverage);
#else
#ifndef TRIPLANAR
	// The wrinkles' debug view shows their weights in place of the light, through the outputs a blended
	// surface writes too, so it covers what is behind it as its shading would.
	if (showWrinkles)
		colour = wrinkles.weights;

	// glTF's BLEND: the surface covers its alpha of what is behind it, all its light taken by that share.
#if !defined(GLOSSY) && !defined(SHOWS_VIEW)
	if ((kVariants & kVariantAlphaBlend) != 0u)
	{
		float coverage = clamp(albedo.a, 0.0, 1.0);
		vec3 light = colour * coverage;
		if (Veils())
			light = Hazed(veil, light, vec3(1.0 - coverage));
		outColor = vec4(light, LaidOver(light));
		outThrough = vec4(vec3(1.0 - coverage), 1.0);
		return;
	}
#endif
#endif
#ifndef TRIPLANAR
	if (Veils())
		colour = Hazed(veil, colour, vec3(0.0));
#endif
#ifdef GLOSSY
	outGlossyPixel = glossyPixel;
	outGlossyWeight = vec4(PackWeight(glossyWeight), 0.0);
#endif
	outColor = vec4(colour, albedo.a);
	bool mirrors = true;
#ifndef TRIPLANAR
	mirrors = (kVariants & (kVariantAlphaTest | kLobeTransmission)) == 0u;
	if ((kVariants & kLobeTransmission) != 0u)
	{
		// No depth prepass has cut it out, and its alpha says what it laid, not its coverage.
		if ((kVariants & kVariantAlphaTest) != 0u && albedo.a < kHalfCovered)
			discard;
		outColor.a = 1.0 + LaidOver(colour);
	}
#endif
#ifdef RAY_QUERY
	// What the frame's alpha says (view.glsl), but for an alpha-tested surface, whose alpha is its coverage, and
	// for one seen through.
	if (mirrors && shownBehind > 0.0)
		outColor.a = -shownBehind;
#endif
#endif
}
