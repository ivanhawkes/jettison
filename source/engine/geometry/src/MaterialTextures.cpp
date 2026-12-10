#include <jettison/geometry/MaterialTextures.h>

#include <fastgltf/types.hpp>

namespace Jettison::Geometry
{
std::vector<MaterialTextureUse> MaterialTextures(const fastgltf::Material &material)
{
	std::vector<MaterialTextureUse> uses;
	const auto add = [&](std::string_view slot, const auto &texture, bool colour)
	{
		if (texture)
			uses.push_back({slot, texture->textureIndex, texture->texCoordIndex, colour});
	};
	constexpr bool kColour = true;
	constexpr bool kData = false;
	add(kNormalSlot, material.normalTexture, kData);
	if (const auto &specular = material.specular)
	{
		add("specular", specular->specularTexture, kData);
		add("specularColor", specular->specularColorTexture, kColour);
	}
	if (const auto &coat = material.clearcoat)
	{
		add("clearcoat", coat->clearcoatTexture, kData);
		add("clearcoatRoughness", coat->clearcoatRoughnessTexture, kData);
		add(kClearcoatNormalSlot, coat->clearcoatNormalTexture, kData);
	}
	if (const auto &sheen = material.sheen)
	{
		add("sheenColor", sheen->sheenColorTexture, kColour);
		add("sheenRoughness", sheen->sheenRoughnessTexture, kData);
	}
	if (const auto &anisotropy = material.anisotropy)
		add("anisotropy", anisotropy->anisotropyTexture, kData);
	if (const auto &transmission = material.transmission)
		add("transmission", transmission->transmissionTexture, kData);
	if (const auto &volume = material.volume)
		add("thickness", volume->thicknessTexture, kData);
	return uses;
}
} // namespace Jettison::Geometry
