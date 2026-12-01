#version 450
#extension GL_GOOGLE_include_directive : require
#extension GL_EXT_nonuniform_qualifier : require

#include "draw.glsl"
#include "frame.glsl"
#include "lighting.glsl"
#include "material.glsl"
#include "mesh_tex_coords.glsl"
#include "normal_map.glsl"

// The texture slots (mesh.program.yaml, and mesh_triplanar.program.yaml, which is this file built
// with TRIPLANAR defined).
const uint kBaseColorTexture = 0u;
const uint kEmissiveTexture = 1u;
// The orm map, glTF's packing: occlusion in red, roughness in green, metallic in blue.
const uint kOrmTexture = 2u;
// The tangent-space normal map (not read by the triplanar program).
const uint kNormalTexture = 3u;

// The parameters, in the descriptor's order.
const uint kBaseColor = 0u;
// rgb: colour, a: intensity, multiplied by the emissive texture.
const uint kEmissive = 1u;
// x: metallic, y: perceptual roughness, multiplied by the texture's blue and green.
const uint kMetallicRoughness = 2u;
#ifndef TRIPLANAR
// x: the normal map's scale, glTF's normalTexture.scale.
const uint kNormalScale = 3u;
// x: KHR_materials_emissive_strength, which multiplies the emissive's intensity. The extensions' other
// parameters follow it (mesh.program.yaml); no lobe reads them yet.
const uint kEmissiveStrength = 4u;
#endif
#ifdef TRIPLANAR
// x: texture repeats per metre, y: how sharply the three projections blend.
const uint kTriplanar = 3u;
#endif

layout(location = 0) in vec3 fragColor;
layout(location = 2) in vec3 fragNormal;
layout(location = 3) in vec3 fragRenderPosition;
#ifndef TRIPLANAR
layout(location = 6) in vec4 fragTangent;
#endif
#ifdef TRIPLANAR
layout(location = 4) in vec3 fragObjectPosition;
layout(location = 5) in vec3 fragObjectNormal;
#endif
layout(location = 9) flat in vec4 fragEmissiveScale;

layout(location = 0) out vec4 outColor;

#ifdef TRIPLANAR
// The texture projected along each object axis, weighted by how squarely the surface faces it.
vec4 SampleTriplanar(uint slot, vec3 position, vec3 weights)
{
	return MaterialTexture(slot, position.zy) * weights.x +
	       MaterialTexture(slot, position.xz) * weights.y +
	       MaterialTexture(slot, position.xy) * weights.z;
}
#endif

void main()
{
	vec4 emissive = MaterialParameter(kEmissive) * fragEmissiveScale;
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
	vec4 baseTexel = MaterialTexture(kBaseColorTexture, MaterialTexCoord(kBaseColorTexture));
	vec3 emissiveTexel = MaterialTexture(kEmissiveTexture, MaterialTexCoord(kEmissiveTexture)).rgb;
	vec4 surfaceTexel = MaterialTexture(kOrmTexture, MaterialTexCoord(kOrmTexture));
#endif
	vec3 normal = normalize(fragNormal);
#ifndef TRIPLANAR
	// A slot that holds the flat fallback has no map, and its surface keeps the vertex normal as it was.
	if (MaterialTextureIndex(kNormalTexture) != kFlatNormalTexture)
		normal = MappedNormal(
		    fragNormal, fragTangent,
		    MaterialTexture(kNormalTexture, MaterialTexCoord(kNormalTexture)).xyz,
		    MaterialParameter(kNormalScale).x);
#endif
	vec4 albedo = baseTexel * MaterialParameter(kBaseColor) * vec4(fragColor, 1.0);
	Surface surface = Surface(
	    albedo.rgb, clamp(metallicRoughness.x * surfaceTexel.b, 0.0, 1.0),
	    clamp(metallicRoughness.y * surfaceTexel.g, 0.0, 1.0));
	// The map's occlusion holds the cavities the geometry cannot show, beneath the ambient occlusion
	// passes' larger ones, so the two multiply (Manifest's art standards, "Materials").
	vec3 lit = ShadeSurfaceSunlit(
	    surface, normal, fragRenderPosition, vec3(1.0),
	    SurfaceAmbientAccess() * surfaceTexel.r);
	outColor = vec4(lit + emissiveTexel * emissive.rgb * emissive.a, albedo.a);
}
