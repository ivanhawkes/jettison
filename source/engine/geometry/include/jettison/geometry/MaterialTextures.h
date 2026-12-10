#pragma once

#include <array>
#include <cstddef>
#include <string_view>
#include <vector>

namespace fastgltf
{
struct Material;
} // namespace fastgltf

namespace Jettison::Geometry
{
// The material extensions the cook takes, and the reader enables; it refuses a model that uses any
// other. _diffuse_transmission is taken and ignored, so a file carrying it reads.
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

// The mesh program's slots for the normal maps (assets/shaders/mesh.program.yaml), which the cook
// tool's material values name too.
inline constexpr std::string_view kNormalSlot = "normal";

inline constexpr std::string_view kClearcoatNormalSlot = "clearcoatNormal";

// A texture a material reads through a slot: its glTF texture, the texture coordinate set it reads,
// and whether it holds colour (sRGB) rather than data.
struct MaterialTextureUse
{
	std::string_view slot;
	std::size_t textureIndex{0};
	std::size_t texCoord{0};
	bool colour{false};
};

// The textures of the normal map and of the extensions, in a fixed order; not the core's others (base
// colour, metallic-roughness, occlusion, emissive), which the library material holds.
std::vector<MaterialTextureUse> MaterialTextures(const fastgltf::Material &material);
} // namespace Jettison::Geometry
