#pragma once

#include <cstdint>
#include <string>
#include <string_view>

namespace Jettison::Resource
{
class ResourceManager;
}

namespace Jettison::Animation
{
// What a garment is made of (docs/characters.md, "Clothes"), by a file at cloths/<name>.cloth.yaml,
// which a garment names:
//
//   version: 1
//   weight: 400              # grams a square metre
//   stretchStiffness: 1      # how it holds against a pull, a lean of its weave and a fold: from 0,
//   shearStiffness: 0.4      # which gives, to 1, which does not
//   bendStiffness: 0.55
//   damping: 0.6             # how soon a swing of it dies: from 0, which swings on, to 1
//   air: 0.4                 # how the air takes hold of it, from 0, a net, to 1, a sail
//   friction: 0.3            # against the body: 0 slides, 1 holds
//   thickness: 4             # millimetres it keeps from the body
//
// Read again as it changes on the disk, so it is tuned on a person who is walking.
inline constexpr std::uint32_t kClothFileVersion = 1;

struct Cloth
{
	// Kilograms a square metre.
	float weight{};

	// How much an edge, a square's diagonal and a fold give, in metres a newton.
	float stretch{};
	float shear{};
	float bend{};

	// The rest from 0 to 1, as the file has them.
	float damping{};
	float air{};
	float friction{};

	// Metres.
	float thickness{};
};

// The virtual path of the cloth of that name.
std::string ClothPath(std::string_view name);

// The file's cloth, checked: a weight and a thickness above 0, and the rest from 0 to 1. Throws
// Serialise::FormatError naming the file.
Cloth ReadCloth(std::string_view text, std::string_view name);

// Registers the loader of Animation::Cloth, from its virtual path, with the resource manager, as a
// blend space's is (RegisterBlendSpaceLoader). Once per manager.
void RegisterClothLoader(Resource::ResourceManager &resources);
} // namespace Jettison::Animation
