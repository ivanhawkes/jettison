#pragma once

#include <array>
#include <cstddef>
#include <optional>
#include <string_view>
#include <vector>

#include <jettison/geometry/GltfFile.h>

namespace fastgltf
{
struct Material;
} // namespace fastgltf

namespace Jettison::Geometry
{
// The material extensions MaterialValues and MaterialTextures read, which the cook takes; it refuses a
// model that uses any other. _diffuse_transmission is taken and ignored, so a file carrying it reads.
inline constexpr std::array kTakenMaterialExtensions{
    std::string_view{"KHR_materials_emissive_strength"},
    std::string_view{"KHR_materials_ior"},
    std::string_view{"KHR_materials_specular"},
    std::string_view{"KHR_materials_clearcoat"},
    std::string_view{"KHR_materials_sheen"},
    std::string_view{"KHR_materials_anisotropy"},
    std::string_view{"KHR_materials_transmission"},
    std::string_view{"KHR_materials_volume"},
    std::string_view{"KHR_materials_diffuse_transmission"}};

// What a glTF material gives the library material it is bound to (docs/rendering.md, "The material
// library"): its core's base colour, metallic and roughness and emissive factors, where they are not
// the mesh program's defaults; its normalTexture and scale, and KHR_materials_emissive_strength, _ior,
// _specular, _clearcoat, _sheen, _anisotropy, _transmission and _volume (not _diffuse_transmission,
// which no shader reads), and the subsurface Blender's custom properties carry (GltfFile::Subsurface)
// as pre-integrated skin, and its alphaMode BLEND as alphaBlend, MASK and its alphaCutoff as alphaTest,
// and doubleSided as doubleSided, as the parameters and texture slots of the mesh program
// (assets/shaders/mesh.program.yaml) and a material file (MaterialDefinition) name them. Each
// parameter is a vec4, its meaning listed with the program's descriptor; a value a material lacks is
// the glTF specification's default, which is the program's too, so nothing is given for an extension
// the material does not use.
//
// A parameter to set, and the slot whose texture it belongs with (empty for none): the normal map's
// scale is set only when its map is. Where one component alone belongs with the slot's texture, its
// index: the clear coat's normal scale, which takes kUnscaled when the map is not the glTF's, the
// coat's weight and roughness standing.
struct MaterialValue
{
	std::string_view name;
	std::array<float, 4> value{};
	std::string_view slot;
	std::optional<std::size_t> slotComponent;
};

// The mesh program's metallic and roughness, which a glTF material equal to them leaves as they are: a
// dielectric of roughness 0.6. A material made to carry nothing but its name sets them.
inline constexpr float kDefaultMetallic = 0.0f;

inline constexpr float kDefaultRoughness = 0.6f;

// A normal map's scale where none is given, glTF's default.
inline constexpr float kUnscaled = 1.0f;

// The component of clearcoat that is its normal map's scale (assets/shaders/mesh.program.yaml).
inline constexpr std::size_t kClearcoatNormalScale = 2;

// A texture a material reads through a slot: its glTF texture, the texture coordinate set it reads,
// and whether it holds colour (sRGB) rather than data.
struct MaterialTextureUse
{
	std::string_view slot;
	std::size_t textureIndex{0};
	std::size_t texCoord{0};
	bool colour{false};
};

// The parameters the material's core factors set where they are not the program's defaults, those its
// extensions set, and its normal scale, in a fixed order; the skin its
// subsurface sets, a radius by colour of Blender's radius times its scale and a share of its weight,
// where its weight is above 0; alphaBlend where its alphaMode is BLEND; alphaTest, its cutoff, where it
// is MASK; and doubleSided where it is.
std::vector<MaterialValue> MaterialValues(
    const fastgltf::Material &material, const std::optional<MaterialSubsurface> &subsurface);

// The textures of the normal map and of the extensions, in a fixed order; not the core's others (base
// colour, metallic-roughness, occlusion, emissive), which the library material holds.
std::vector<MaterialTextureUse> MaterialTextures(const fastgltf::Material &material);
} // namespace Jettison::Geometry
