#include "MaterialValues.h"

#include <fastgltf/types.hpp>

#include <algorithm>

#include <jettison/geometry/MaterialTextures.h>

namespace Jettison::Cook
{
namespace
{
// The mesh program's names (assets/shaders/mesh.program.yaml).
constexpr std::string_view kNormalScale = "normalScale";
constexpr std::string_view kEmissiveStrength = "emissiveStrength";
constexpr std::string_view kIor = "ior";
constexpr std::string_view kSpecular = "specular";
constexpr std::string_view kClearcoat = "clearcoat";
constexpr std::string_view kSheen = "sheen";
constexpr std::string_view kAnisotropy = "anisotropy";
constexpr std::string_view kTransmission = "transmission";
constexpr std::string_view kThickness = "thickness";
constexpr std::string_view kVolume = "volume";
constexpr std::string_view kSkin = "skin";
constexpr std::string_view kAlphaBlend = "alphaBlend";
constexpr std::string_view kAlphaTest = "alphaTest";
constexpr std::string_view kDoubleSided = "doubleSided";
constexpr std::string_view kBaseColor = "baseColor";
constexpr std::string_view kMetallicRoughness = "metallicRoughness";
constexpr std::string_view kEmissive = "emissive";
constexpr std::string_view kThrough = "through";
constexpr std::string_view kThroughColor = "throughColor";

// The mesh program's default base colour, white, which a glTF material equal to it leaves as it is.
constexpr std::array kDefaultBaseColor{1.0f, 1.0f, 1.0f, 1.0f};

// emissive's intensity, by which its colour, the glTF's emissiveFactor, is lit.
constexpr float kEmissiveIntensity = 1.0f;

// The glTF specification's defaults for what has no extension of its own to say it is used.
constexpr float kDefaultEmissiveStrength = 1.0f;
constexpr float kDefaultIor = 1.5f;

// A vec4's unused channels.
constexpr float kUnused = 0.0f;

// The most of a surface's diffuse light that is taken to come through it: `through` is for what the
// surface sends back, and is 1 at the most, so what lets through more than half is as one of a half.
constexpr float kMostThrough = 0.5f;

// alphaBlend's x for a material that blends, and doubleSided's for one whose back faces are drawn.
constexpr float kBlends = 1.0f;
constexpr float kBothFaces = 1.0f;

// The most alphaTest's cutoff takes (mesh.program.yaml's range): glTF's has no upper bound, and one
// past 1, which no alpha reaches, draws nothing (alpha_test.glsl), so it is held past 1, at no more
// than 2. Held to 1 it would draw an alpha of 1 at half its coverage and cast it a shadow.
constexpr float kMostCutoff = 2.0f;
} // namespace


std::vector<MaterialValue> MaterialValues(
    const fastgltf::Material &material, const std::optional<Geometry::MaterialSubsurface> &subsurface)
{
	std::vector<MaterialValue> values;
	const auto &pbr = material.pbrData;
	std::array baseColor{
	    pbr.baseColorFactor[0], pbr.baseColorFactor[1], pbr.baseColorFactor[2], pbr.baseColorFactor[3]};
	const auto &diffuse = material.diffuseTransmission;
	const float through = diffuse ? std::min(diffuse->diffuseTransmissionFactor, kMostThrough) : 0.0f;
	if (through > 0.0f)
		for (std::size_t channel = 0; channel < 3; ++channel)
			baseColor.at(channel) *= 1.0f - through;
	if (baseColor != kDefaultBaseColor)
		values.push_back({kBaseColor, baseColor, {}, {}});
	if (pbr.metallicFactor != kDefaultMetallic || pbr.roughnessFactor != kDefaultRoughness)
		values.push_back(
		    {kMetallicRoughness, {pbr.metallicFactor, pbr.roughnessFactor, kUnused, kUnused}, {}, {}});
	const auto &emissive = material.emissiveFactor;
	if (emissive[0] != 0.0f || emissive[1] != 0.0f || emissive[2] != 0.0f)
		values.push_back(
		    {kEmissive, {emissive[0], emissive[1], emissive[2], kEmissiveIntensity}, {}, {}});
	if (material.normalTexture)
		values.push_back(
		    {kNormalScale,
		     {static_cast<float>(material.normalTexture->scale), kUnused, kUnused, kUnused},
		     Geometry::kNormalSlot,
		     {}});
	if (material.emissiveStrength != kDefaultEmissiveStrength)
		values.push_back(
		    {kEmissiveStrength, {material.emissiveStrength, kUnused, kUnused, kUnused}, {}, {}});
	if (material.ior != kDefaultIor)
		values.push_back({kIor, {material.ior, kUnused, kUnused, kUnused}, {}, {}});
	if (const auto &specular = material.specular)
		values.push_back(
		    {kSpecular,
		     {specular->specularColorFactor[0], specular->specularColorFactor[1],
		      specular->specularColorFactor[2], specular->specularFactor},
		     {},
		     {}});
	if (const auto &coat = material.clearcoat)
	{
		values.push_back(
		    {kClearcoat,
		     {coat->clearcoatFactor, coat->clearcoatRoughnessFactor, kUnscaled, kUnused},
		     {},
		     {}});
		MaterialValue &value = values.back();
		if (const auto &map = coat->clearcoatNormalTexture)
		{
			value.value[kClearcoatNormalScale] = static_cast<float>(map->scale);
			value.slot = Geometry::kClearcoatNormalSlot;
			value.slotComponent = kClearcoatNormalScale;
		}
	}
	if (const auto &sheen = material.sheen)
		values.push_back(
		    {kSheen,
		     {sheen->sheenColorFactor[0], sheen->sheenColorFactor[1], sheen->sheenColorFactor[2],
		      sheen->sheenRoughnessFactor},
		     {},
		     {}});
	if (const auto &anisotropy = material.anisotropy)
		values.push_back(
		    {kAnisotropy,
		     {anisotropy->anisotropyStrength, anisotropy->anisotropyRotation, kUnused, kUnused},
		     {},
		     {}});
	if (const auto &transmission = material.transmission)
		values.push_back(
		    {kTransmission, {transmission->transmissionFactor, kUnused, kUnused, kUnused}, {}, {}});
	if (const auto &volume = material.volume)
	{
		values.push_back({kThickness, {volume->thicknessFactor, kUnused, kUnused, kUnused}, {}, {}});
		values.push_back(
		    {kVolume,
		     {volume->attenuationColor[0], volume->attenuationColor[1], volume->attenuationColor[2],
		      volume->attenuationDistance},
		     {},
		     {}});
	}
	if (through > 0.0f)
	{
		values.push_back({kThrough, {through / (1.0f - through), kUnused, kUnused, kUnused}, {}, {}});
		const auto &colour = diffuse->diffuseTransmissionColorFactor;
		values.push_back({kThroughColor, {colour[0], colour[1], colour[2], 1.0f}, {}, {}});
	}
	if (subsurface && subsurface->weight > 0.0f)
		values.push_back(
		    {kSkin,
		     {subsurface->radius[0] * subsurface->scale, subsurface->radius[1] * subsurface->scale,
		      subsurface->radius[2] * subsurface->scale, subsurface->weight},
		     {},
		     {}});
	if (material.alphaMode == fastgltf::AlphaMode::Blend)
		values.push_back({kAlphaBlend, {kBlends, kUnused, kUnused, kUnused}, {}, {}});

	// A cutoff of 0 passes every pixel, as OPAQUE does, which is the program's default.
	if (material.alphaMode == fastgltf::AlphaMode::Mask && material.alphaCutoff != 0.0f)
		values.push_back(
		    {kAlphaTest,
		     {std::min(material.alphaCutoff, kMostCutoff), kUnused, kUnused, kUnused},
		     {},
		     {}});
	if (material.doubleSided)
		values.push_back({kDoubleSided, {kBothFaces, kUnused, kUnused, kUnused}, {}, {}});
	return values;
}
} // namespace Jettison::Cook
