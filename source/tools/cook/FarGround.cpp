#include "FarGround.h"

#include <glm/exponential.hpp>
#include <glm/geometric.hpp>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <numbers>
#include <optional>
#include <stdexcept>
#include <utility>

#include <jettison/core/Hash.h>
#include <jettison/math/Colour.h>
#include <jettison/math/Random.h>

namespace Jettison::Cook
{
namespace
{
// The shaders' own source, as C++: which of the materials show at a place.
namespace Glsl
{
using namespace glm;
#define inout
#include "ground_blend.glsl"
#undef inout
} // namespace Glsl

static_assert(Glsl::kGroundMaterials == kMostTileMaterials);

// The materials blended at a place, as the program does without its variant for a fourth.
constexpr std::uint32_t kBlended = 3;

// The samples taken along a texel's side.
constexpr std::uint32_t kSamples = 4;

// The least texels of a material's texture to a sample.
constexpr double kLeastTexels = 2.0;

constexpr float kByteMost = 255.0f;

// The byte of nought in a vector's part.
constexpr float kNoVector = 128.0f;

// A material is laid in patches, each from another place of its texture, or its repeats would be in the
// image too: hexagons whose middles are this many repeats apart (after Mikkelsen, "Practical Real-Time
// Hex-Tiling"). They are cut and not faded into each other, which would leave less contrast along the
// edges than within, and so show them.
constexpr double kPatchRepeats = 1.0;

// How far the ground that hides the sky is looked for, in metres; from how many squares away, how much
// further each step, and in how many directions.
constexpr double kSkyReach = 256.0;
constexpr double kSkyFirst = 2.0;
constexpr double kSkyGrowth = 1.5;
constexpr int kSkyWays = 16;


// How far a material's texture is moved, in texels, in the patch a place is in, given over the whole
// terrain and in metres.
glm::i64vec2 PatchMoved(const FarMaterial &material, const glm::dvec2 &place, std::uint64_t seed)
{
	// The middles are the corners of triangles, along two of whose sides the place is counted: of the
	// triangle it is in, the nearest.
	const glm::dvec2 at = place / (material.repeat * kPatchRepeats);
	const double down = at.y * 2.0 / std::numbers::sqrt3;
	const glm::dvec2 skewed{at.x - (down / 2.0), down};
	const glm::dvec2 corner = glm::floor(skewed);
	const glm::dvec2 in = skewed - corner;
	const bool upper = in.x + in.y >= 1.0;
	const double own = upper ? in.x + in.y - 1.0 : 1.0 - in.x - in.y;
	const double along = upper ? 1.0 - in.y : in.x;
	const double across = upper ? 1.0 - in.x : in.y;
	glm::i64vec2 patch{corner};
	if (own >= along && own >= across)
		patch += upper ? 1 : 0;
	else
		patch += along >= across ? glm::i64vec2{1, 0} : glm::i64vec2{0, 1};
	auto random = Math::Random::FromKeys(
	    std::bit_cast<std::uint64_t>(patch.x),
	    Core::HashCombine(seed, std::bit_cast<std::uint64_t>(patch.y)));
	return {random.NextU32() % material.width, random.NextU32() % material.height};
}


const glm::vec4 &TexelAt(
    const FarMaterial &material, const glm::dvec2 &place, const glm::i64vec2 &moved)
{
	const auto within = [](double repeats, std::uint32_t texels, std::int64_t by)
	{
		const std::int64_t texel = static_cast<std::int64_t>(std::floor(repeats * texels)) + by;
		return static_cast<std::size_t>(((texel % texels) + texels) % texels);
	};
	const std::size_t column = within(place.x / material.repeat, material.width, moved.x);
	const std::size_t row = within(place.y / material.repeat, material.height, moved.y);
	return material.texels[(row * material.width) + column];
}


// The mean of what shows of a tile's materials over a texel, given its middle and its breadth in metres
// over the whole terrain, what the maps over it have there (LaidTint), and their shares there.
glm::vec3 Blended(
    std::span<const std::uint8_t> materials, std::span<const FarMaterial *const> made,
    const glm::dvec2 &middle, double breadth, const glm::vec4 &laid, Glsl::uint *pChosen,
    float *pShares)
{
	std::array<const FarMaterial *, kBlended> own{};
	std::array<glm::vec3, kBlended> tints{};
	std::array<glm::i64vec2, kBlended> moved{};
	float relief = 0.0f;
	for (std::uint32_t index = 0; index < kBlended; ++index)
		if (pShares[index] > 0.0f)
		{
			const std::uint8_t which = materials[pChosen[index]];
			own[index] = made[which];
			moved[index] = PatchMoved(*own[index], middle, which);
			tints[index] = Glsl::LaidTint(laid, own[index]->mean);
			relief += pShares[index] * own[index]->relief;
		}
	glm::vec3 mean{0.0f};
	for (std::uint32_t sample = 0; sample < kSamples * kSamples; ++sample)
	{
		const glm::dvec2 within{sample % kSamples, sample / kSamples};
		const glm::dvec2 place = middle + (((within + 0.5) / double{kSamples} - 0.5) * breadth);
		std::array<glm::vec3, Glsl::kGroundMost> colours{};
		std::array<float, Glsl::kGroundMost> heights{};
		std::array<float, Glsl::kGroundMost> shows{};
		for (std::uint32_t index = 0; index < kBlended; ++index)
			if (own[index] != nullptr)
			{
				const glm::vec4 &texel = TexelAt(*own[index], place, moved[index]);
				colours[index] = glm::vec3{texel} * tints[index];
				heights[index] = (texel.a - 1.0f) * own[index]->relief;
			}
		Glsl::ShowHighest(heights.data(), pShares, relief, kBlended, shows.data());
		glm::vec3 colour{0.0f};
		float shown = 0.0f;
		for (std::uint32_t index = 0; index < kBlended; ++index)
		{
			colour += colours[index] * shows[index];
			shown += shows[index];
		}
		mean += colour / shown;
	}
	return mean / static_cast<float>(kSamples * kSamples);
}


glm::vec4 LinearTexel(const TextureLevel &level, std::size_t texel)
{
	const std::uint8_t *pTexel = &level.pixels[texel * kWeightChannels];
	return {
	    Math::SrgbToLinear(static_cast<float>(pTexel[0]) / kByteMost),
	    Math::SrgbToLinear(static_cast<float>(pTexel[1]) / kByteMost),
	    Math::SrgbToLinear(static_cast<float>(pTexel[2]) / kByteMost),
	    static_cast<float>(pTexel[3]) / kByteMost};
}
} // namespace


FarMaterial ReadFarMaterial(
    const GroundLayer &layer, std::span<const std::byte> colorMap, std::span<const std::byte> ormMap,
    double paintTexel)
{
	const glm::vec4 tint{glm::vec3{layer.baseColor}, 1.0f};
	FarMaterial material{double{layer.repeat}, layer.relief, 1, 1, {tint}, 1.0f, glm::vec3{tint}};
	if (!ormMap.empty())
	{
		// Its coarsest level is what the program reads for its mean.
		const TextureLevel coarsest = ColourLevels(ormMap, layer.ormMap).back();
		double sum = 0.0;
		for (std::size_t texel = 0; texel < coarsest.pixels.size(); texel += kWeightChannels)
			sum += coarsest.pixels[texel];
		material.occlusion = static_cast<float>(
		    sum * kWeightChannels / (static_cast<double>(coarsest.pixels.size()) * kByteMost));
	}
	if (colorMap.empty())
		return material;

	// The coarsest level of at least two texels to a sample, which is near what the program reads where
	// the far image takes over. An encoded map's levels stray from each other's colour, by a twentieth
	// in the blue of one, so of another the ground would change its colour there.
	const std::vector<TextureLevel> levels = ColourLevels(colorMap, layer.colorMap);
	material.mean = glm::vec3{0.0f};
	for (std::size_t texel = 0; texel < std::size_t{levels.back().width} * levels.back().height;
	     ++texel)
		material.mean += glm::vec3{LinearTexel(levels.back(), texel) * tint} /
		                 static_cast<float>(levels.back().width * levels.back().height);
	const double wanted = kLeastTexels * double{layer.repeat} * kSamples / paintTexel;
	std::size_t taken = 0;
	while (taken + 1 < levels.size() && levels[taken + 1].width >= wanted)
		++taken;
	const TextureLevel &level = levels[taken];
	material.width = level.width;
	material.height = level.height;
	material.texels.clear();
	for (std::size_t texel = 0; texel < std::size_t{level.width} * level.height; ++texel)
		material.texels.push_back(LinearTexel(level, texel) * tint);
	return material;
}


std::vector<float> SkySeen(
    const TerrainSource &source, const TerrainField &field, const GridPlace &tile)
{
	const std::int64_t squares = source.squares;
	const double spacing = source.spacing;
	const double reach = std::min(kSkyReach / spacing, static_cast<double>(squares));

	// Where it is looked for from a corner, in squares.
	std::vector<std::vector<glm::i64vec2>> ways(kSkyWays);
	for (int way = 0; way < kSkyWays; ++way)
	{
		const double angle = 2.0 * std::numbers::pi * way / kSkyWays;
		for (double away = kSkyFirst; away <= reach; away *= kSkyGrowth)
			ways[static_cast<std::size_t>(way)].emplace_back(
			    std::llround(away * std::cos(angle)), std::llround(away * std::sin(angle)));
	}

	const std::vector<std::optional<std::uint16_t>> samples = field.Tile(tile, squares);
	const Physics::HeightField range{0, source.spacing, source.lowest, source.highest, {}};
	const std::int64_t side = (3 * squares) + 1;
	const auto at = [&](std::int64_t row, std::int64_t column) -> std::optional<double>
	{
		const std::optional<std::uint16_t> &sample =
		    samples[static_cast<std::size_t>(((row + squares) * side) + column + squares)];
		return sample ? std::optional{double{Physics::HeightOf(range, *sample)}} : std::nullopt;
	};
	const Geometry::TerrainPatch patch = field.Patch(tile);
	std::vector<float> sky;
	sky.reserve(static_cast<std::size_t>((squares + 1) * (squares + 1)));
	for (std::int64_t row = 0; row <= squares; ++row)
		for (std::int64_t column = 0; column <= squares; ++column)
		{
			const double here = at(row, column).value_or(0.0);
			const glm::dvec3 normal{Geometry::NormalAt(patch, row, column)};
			double seen = 0.0;
			for (const std::vector<glm::i64vec2> &way : ways)
			{
				// The sine of the highest that stands above the slope, whose square is the share of the
				// light from that way which it hides.
				double highest = 0.0;
				for (const glm::i64vec2 &step : way)
					if (const std::optional<double> there = at(row + step.y, column + step.x))
						highest = std::max(
						    highest,
						    glm::dot(
						        normal, glm::normalize(
						                    glm::dvec3{
						                        static_cast<double>(step.x) * spacing, *there - here,
						                        static_cast<double>(step.y) * spacing})));
				seen += 1.0 - (highest * highest);
			}
			sky.push_back(static_cast<float>(seen / kSkyWays));
		}
	return sky;
}


std::vector<TextureLevel> LevelsOf(std::vector<glm::vec4> texels, std::uint32_t side, ColourSpace space)
{
	std::vector<TextureLevel> levels;
	for (;;)
	{
		TextureLevel &level = levels.emplace_back(TextureLevel{side, side, {}});
		level.pixels.reserve(texels.size() * kWeightChannels);
		for (const glm::vec4 &texel : texels)
		{
			for (int channel = 0; channel < 3; ++channel)
				level.pixels.push_back(
				    space == ColourSpace::Srgb
				        ? Math::UnitToByte(Math::LinearToSrgb(texel[channel]))
				        : static_cast<std::uint8_t>(std::lround(
				              kNoVector +
				              (std::clamp(texel[channel], -1.0f, 1.0f) * (kNoVector - 1.0f)))));
			level.pixels.push_back(Math::UnitToByte(texel.a));
		}
		if (!HasLevelBelow(side))
			return levels;
		const std::uint32_t below = side / 2;
		std::vector<glm::vec4> halved;
		halved.reserve(std::size_t{below} * below);
		for (std::uint32_t row = 0; row < below; ++row)
			for (std::uint32_t column = 0; column < below; ++column)
			{
				const auto [top, bottom] = HalvedFrom(row, side);
				const auto [left, right] = HalvedFrom(column, side);
				const auto at = [&](std::uint32_t down, std::uint32_t along)
				{ return texels[(std::size_t{down} * side) + along]; };
				halved.push_back(
				    (at(top, left) + at(top, right) + at(bottom, left) + at(bottom, right)) / 4.0f);
			}
		texels = std::move(halved);
		side = below;
	}
}


const float kMostLaidTint = Glsl::kGroundMostTint;


std::vector<TextureLevel> FarImage(
    const TerrainSource &source, const GridPlace &tile, const TileWeights &weights,
    std::span<const std::uint8_t> materials, std::span<const FarMaterial *const> made,
    std::span<const float> sky, std::span<const glm::vec4> laid)
{
	const std::int64_t squares = source.squares;
	std::vector<glm::vec4> texels;
	texels.reserve(std::size_t{weights.side} * weights.side);
	for (std::int64_t row = 0; row < weights.side; ++row)
		for (std::int64_t column = 0; column < weights.side; ++column)
		{
			std::array<float, Glsl::kGroundMaterials> texel{};
			for (std::size_t index = 0; index < materials.size(); ++index)
				texel[index] =
				    static_cast<float>(weights.weights
				                           [(static_cast<std::size_t>((row * weights.side) + column) *
				                             weights.materials) +
				                            materials[index]]) /
				    kByteMost;
			std::array<Glsl::uint, Glsl::kGroundKept> chosen{};
			std::array<float, Glsl::kGroundKept> shares{};
			Glsl::KeepStrongest(
			    texel.data(), static_cast<Glsl::uint>(materials.size()), kBlended, chosen.data(),
			    shares.data());

			// In squares over the whole terrain, so that two tiles have a place they share alike.
			const glm::dvec2 middle{PlaceOfTexel(column, squares), PlaceOfTexel(row, squares)};
			const glm::dvec2 corner{
			    static_cast<double>(tile.column * squares), static_cast<double>(tile.row * squares)};
			const double spacing = source.spacing;
			const glm::vec3 colour = Blended(
			    materials, made, (corner + middle) * spacing, spacing / kPaintTexels,
			    laid.empty() ? glm::vec4{0.0f} : laid[texels.size()], chosen.data(), shares.data());
			float occlusion = 0.0f;
			for (std::uint32_t index = 0; index < kBlended; ++index)
				if (shares[index] > 0.0f)
					occlusion += shares[index] * made[materials[chosen[index]]]->occlusion;
			const auto nearest = static_cast<std::size_t>(
			    (std::llround(middle.y) * (squares + 1)) + std::llround(middle.x));
			texels.emplace_back(colour, occlusion * sky[nearest]);
		}
	return LevelsOf(std::move(texels), weights.side);
}


std::vector<TextureLevel> ClusterFarImage(
    std::span<const std::vector<TextureLevel>> tiles, std::uint32_t across)
{
	const std::vector<TextureLevel> &first = tiles.front();
	std::size_t taken = 0;
	while (taken + 1 < first.size() && first[taken].width * across > kClusterFarTexels)
		++taken;
	const std::uint32_t side = first[taken].width;
	for (const std::vector<TextureLevel> &tile : tiles)
		if (tile.size() != first.size() || tile[taken].width != side || tile[taken].height != side)
			throw std::runtime_error("a cluster's tiles have far images that are not of one size");
	std::vector<glm::vec4> texels;
	const std::uint32_t whole = side * across;
	texels.reserve(std::size_t{whole} * whole);
	for (std::uint32_t row = 0; row < whole; ++row)
		for (std::uint32_t column = 0; column < whole; ++column)
			texels.push_back(LinearTexel(
			    tiles[(std::size_t{row / side} * across) + (column / side)][taken],
			    (std::size_t{row % side} * side) + (column % side)));
	return LevelsOf(std::move(texels), whole);
}
} // namespace Jettison::Cook
