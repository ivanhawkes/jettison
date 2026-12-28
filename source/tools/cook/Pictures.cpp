#include "Pictures.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <span>

#include <fastgltf/glm_element_traits.hpp>
#include <fastgltf/tools.hpp>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <jettison/geometry/Tree.h>
#include <jettison/math/Random.h>

namespace Jettison::Cook
{
namespace Frames
{
using namespace glm;
#include "picture_frames.glsl"
} // namespace Frames

namespace
{
using namespace Frames;
using namespace glm;

// The samples along a side of a texel, and the texels along a side of a picture's coarsest level.
constexpr std::uint32_t kSamples = 4;
constexpr std::uint32_t kCoarsest = 8;

constexpr std::uint64_t kSeed = 136;

// The narrowest triangle of a limb that is drawn, in metres: about a pixel at 1440 lines where a tree
// goes over to its pictures, narrower than which its parts' own cut has left its twigs out. With them
// the crown is paler, and its limbs show through it.
constexpr float kLeastLimb = 0.03f;

// The colour's alpha where a leaf is seen and where anything else is, 0 being nothing (picture.glsl).
constexpr float kLeafAlpha = 1.0f;
constexpr float kLimbAlpha = 0.6f;

// The least of a texel that is covered where something is seen in it.
constexpr float kHalfCovered = 0.5f;

struct Corner
{
	vec3 at;
	vec3 normal;
	vec2 place;
	vec3 tint;
};

struct Shape
{
	std::vector<Corner> corners;
	std::vector<std::uint32_t> indices;
	// Of each triangle.
	std::vector<std::uint8_t> materials;
	std::vector<float> levels;
};

// What one of the samples a texel covers has, and how much of the texel any covers. Never their mean:
// that of the normals of a crown faces whoever looks at it, and would be lit as a wall that does.
struct Texel
{
	vec3 colour{0.0f};
	vec3 normal{0.0f, 0.0f, 1.0f};
	bool leaf{false};
	float high{0.0f};
	float cover{0.0f};
};

// More of a texel covered: any of what covers it is kept, by how much of it each covers.
void Cover(Texel &texel, const Texel &from, float share, Math::Random &random)
{
	const float cover = texel.cover + share;
	if (random.NextFloat() * cover < share)
		texel = from;
	texel.cover = cover;
}


float Linear(float value)
{
	return value <= 0.04045f ? value / 12.92f : std::pow((value + 0.055f) / 1.055f, 2.4f);
}


std::uint8_t SrgbByte(float value)
{
	const float shown =
	    value <= 0.0031308f ? value * 12.92f : 1.055f * std::pow(value, 1.0f / 2.4f) - 0.055f;
	return static_cast<std::uint8_t>(std::lround(std::clamp(shown, 0.0f, 1.0f) * 255.0f));
}


std::uint8_t Byte(float value)
{
	return static_cast<std::uint8_t>(std::lround(std::clamp(value, 0.0f, 1.0f) * 255.0f));
}


template <typename Value>
std::vector<Value> Read(const fastgltf::Asset &asset, const fastgltf::Accessor &accessor)
{
	std::vector<Value> values(accessor.count);
	fastgltf::iterateAccessorWithIndex<Value>(
	    asset, accessor, [&](Value value, std::size_t index) { values[index] = value; });
	return values;
}


Shape Whole(const Geometry::GltfFile &tree, const std::vector<PictureMaterial> &materials)
{
	const fastgltf::Asset &asset = tree.Asset();
	Shape whole;
	for (const Geometry::TreePart &part : Geometry::ReadTree(tree))
		for (const fastgltf::Primitive &primitive : asset.meshes[part.mesh].primitives)
		{
			std::vector<vec3> positions;
			std::vector<vec3> normals;
			std::vector<vec2> places;
			std::vector<vec4> tints;
			for (const fastgltf::Attribute &attribute : primitive.attributes)
			{
				const fastgltf::Accessor &accessor = asset.accessors[attribute.accessorIndex];
				if (attribute.name == "POSITION")
					positions = Read<vec3>(asset, accessor);
				else if (attribute.name == "NORMAL")
					normals = Read<vec3>(asset, accessor);
				else if (attribute.name == "TEXCOORD_0")
					places = Read<vec2>(asset, accessor);
				else if (attribute.name == "COLOR_0")
					tints = Read<vec4>(asset, accessor);
			}
			places.resize(positions.size());
			if (!materials[*primitive.materialIndex].coloured)
				tints.clear();
			tints.resize(positions.size(), vec4{1.0f});
			const std::vector<std::uint32_t> indices =
			    Read<std::uint32_t>(asset, asset.accessors[*primitive.indicesAccessor]);
			for (const Geometry::TreePlace &place : part.places)
			{
				const auto first = static_cast<std::uint32_t>(whole.corners.size());
				for (std::size_t vertex = 0; vertex < positions.size(); ++vertex)
					whole.corners.push_back(
					    {place.at + (place.turn * (place.scale * positions[vertex])),
					     place.turn * normals[vertex], places[vertex], vec3{tints[vertex]}});
				for (std::size_t corner = 0; corner + 2 < indices.size(); corner += 3)
				{
					const std::array<std::uint32_t, 3> triangle{
					    first + indices[corner], first + indices[corner + 1],
					    first + indices[corner + 2]};
					const vec3 &a = whole.corners[triangle[0]].at;
					const vec3 &b = whole.corners[triangle[1]].at;
					const vec3 &c = whole.corners[triangle[2]].at;
					if (!materials[*primitive.materialIndex].leaf &&
					    std::min({length(b - a), length(c - b), length(a - c)}) < kLeastLimb)
						continue;
					whole.indices.insert(whole.indices.end(), triangle.begin(), triangle.end());
					whole.materials.push_back(static_cast<std::uint8_t>(*primitive.materialIndex));
				}
			}
		}
	return whole;
}


vec3 ColourAt(const TextureLevel &level, vec2 place)
{
	const auto wrap = [](float value, std::uint32_t size)
	{
		return std::min(
		    static_cast<std::uint32_t>((value - std::floor(value)) * static_cast<float>(size)),
		    size - 1);
	};
	const std::size_t at =
	    4 * ((std::size_t{wrap(place.y, level.height)} * level.width) + wrap(place.x, level.width));
	return {
	    Linear(static_cast<float>(level.pixels[at]) / 255.0f),
	    Linear(static_cast<float>(level.pixels[at + 1]) / 255.0f),
	    Linear(static_cast<float>(level.pixels[at + 2]) / 255.0f)};
}


// One picture, a texel a value.
std::vector<Texel> Draw(
    const Shape &shape, const std::vector<PictureMaterial> &materials, vec3 way, vec3 middle,
    float radius, std::uint32_t side, Math::Random &random)
{
	const std::uint32_t samples = side * kSamples;
	const vec3 right = PictureRight(way);
	const vec3 up = PictureUp(way);
	std::vector<vec3> seen(shape.corners.size());
	const float perMetre = static_cast<float>(samples) / (2.0f * radius);
	for (std::size_t corner = 0; corner < seen.size(); ++corner)
	{
		const vec3 from = shape.corners[corner].at - middle;
		seen[corner] = {
		    (dot(from, right) + radius) * perMetre, (dot(from, up) + radius) * perMetre,
		    dot(from, way)};
	}
	constexpr std::uint32_t kNone = ~0u;
	std::vector<float> highs(std::size_t{samples} * samples, -std::numeric_limits<float>::max());
	std::vector<std::uint32_t> nearest(highs.size(), kNone);
	const auto weigh = [&](std::size_t triangle, vec2 at)
	{
		const vec3 &a = seen[shape.indices[triangle * 3]];
		const vec3 &b = seen[shape.indices[(triangle * 3) + 1]];
		const vec3 &c = seen[shape.indices[(triangle * 3) + 2]];
		const float area = ((b.x - a.x) * (c.y - a.y)) - ((b.y - a.y) * (c.x - a.x));
		const float second = (((at.x - a.x) * (c.y - a.y)) - ((at.y - a.y) * (c.x - a.x))) / area;
		const float third = (((b.x - a.x) * (at.y - a.y)) - ((b.y - a.y) * (at.x - a.x))) / area;
		return vec3{1.0f - second - third, second, third};
	};
	const auto last = static_cast<float>(samples - 1);
	for (std::size_t triangle = 0; triangle < shape.materials.size(); ++triangle)
	{
		const vec3 &a = seen[shape.indices[triangle * 3]];
		const vec3 &b = seen[shape.indices[(triangle * 3) + 1]];
		const vec3 &c = seen[shape.indices[(triangle * 3) + 2]];
		if (((b.x - a.x) * (c.y - a.y)) - ((b.y - a.y) * (c.x - a.x)) == 0.0f)
			continue;
		const auto low = [&](float value)
		{ return static_cast<std::uint32_t>(std::clamp(std::ceil(value - 0.5f), 0.0f, last)); };
		const auto high = [&](float value)
		{ return static_cast<std::uint32_t>(std::clamp(std::floor(value - 0.5f), 0.0f, last)); };
		const std::uint32_t endX = high(std::max({a.x, b.x, c.x}));
		const std::uint32_t endY = high(std::max({a.y, b.y, c.y}));
		for (std::uint32_t y = low(std::min({a.y, b.y, c.y})); y <= endY; ++y)
			for (std::uint32_t x = low(std::min({a.x, b.x, c.x})); x <= endX; ++x)
			{
				const vec3 weights =
				    weigh(triangle, {static_cast<float>(x) + 0.5f, static_cast<float>(y) + 0.5f});
				if (weights.x < 0.0f || weights.y < 0.0f || weights.z < 0.0f)
					continue;
				const float at = dot(weights, vec3{a.z, b.z, c.z});
				const std::size_t sample = (std::size_t{y} * samples) + x;
				if (at <= highs[sample])
					continue;
				highs[sample] = at;
				nearest[sample] = static_cast<std::uint32_t>(triangle);
			}
	}

	std::vector<Texel> texels(std::size_t{side} * side);
	constexpr float kShare = 1.0f / static_cast<float>(kSamples * kSamples);
	for (std::uint32_t y = 0; y < samples; ++y)
		for (std::uint32_t x = 0; x < samples; ++x)
		{
			const std::size_t sample = (std::size_t{y} * samples) + x;
			const std::uint32_t triangle = nearest[sample];
			if (triangle == kNone)
				continue;
			const vec3 weights =
			    weigh(triangle, {static_cast<float>(x) + 0.5f, static_cast<float>(y) + 0.5f});
			vec3 normal{0.0f};
			vec2 place{0.0f};
			vec3 tint{0.0f};
			for (int corner = 0; corner < 3; ++corner)
			{
				const Corner &from =
				    shape.corners
				        [shape.indices[(triangle * std::size_t{3}) + static_cast<std::size_t>(corner)]];
				normal += from.normal * weights[corner];
				place += from.place * weights[corner];
				tint += from.tint * weights[corner];
			}
			const PictureMaterial &material = materials[shape.materials[triangle]];
			const auto level = static_cast<std::size_t>(std::clamp(
			    shape.levels[triangle], 0.0f, static_cast<float>(material.colour.size() - 1)));
			normal = vec3{dot(normal, right), dot(normal, up), dot(normal, way)};
			normal = normalize(normal.z < 0.0f ? -normal : normal);
			Cover(
			    texels[(std::size_t{y / kSamples} * side) + (x / kSamples)],
			    {ColourAt(material.colour[level], place) * material.tint * tint, normal, material.leaf,
			     highs[sample], 0.0f},
			    kShare, random);
		}
	return texels;
}


std::vector<Texel> Halved(const std::vector<Texel> &texels, std::uint32_t side, Math::Random &random)
{
	std::vector<Texel> halved(texels.size() / 4);
	for (std::uint32_t y = 0; y < side; ++y)
		for (std::uint32_t x = 0; x < side; ++x)
		{
			const Texel &from = texels[(std::size_t{y} * side) + x];
			if (from.cover > 0.0f)
				Cover(
				    halved[(std::size_t{y / 2} * (side / 2)) + (x / 2)], from, from.cover * 0.25f,
				    random);
		}
	return halved;
}
} // namespace


Pictures DrawPictures(
    const Geometry::GltfFile &tree, const std::vector<PictureMaterial> &materials, std::uint32_t across,
    std::uint32_t side,
    const std::function<void(std::size_t, const std::function<void(std::size_t)> &)> &parallelFor)
{
	Shape shape = Whole(tree, materials);
	vec3 least{std::numeric_limits<float>::max()};
	vec3 most{-std::numeric_limits<float>::max()};
	for (const Corner &corner : shape.corners)
	{
		least = min(least, corner.at);
		most = max(most, corner.at);
	}
	Pictures pictures;
	pictures.middle = (least + most) * 0.5f;
	pictures.half = (most - least) * 0.5f;
	for (const Corner &corner : shape.corners)
		pictures.radius = std::max(pictures.radius, length(corner.at - pictures.middle));

	const float sample = 2.0f * pictures.radius / static_cast<float>(side * kSamples);
	for (std::size_t triangle = 0; triangle < shape.materials.size(); ++triangle)
	{
		const Corner &a = shape.corners[shape.indices[triangle * 3]];
		const Corner &b = shape.corners[shape.indices[(triangle * 3) + 1]];
		const Corner &c = shape.corners[shape.indices[(triangle * 3) + 2]];
		const TextureLevel &finest = materials[shape.materials[triangle]].colour.front();
		const vec2 along = b.place - a.place;
		const vec2 other = c.place - a.place;
		const float texels = std::abs((along.x * other.y) - (along.y * other.x)) *
		                     static_cast<float>(finest.width) * static_cast<float>(finest.height);
		const float samples = length(cross(b.at - a.at, c.at - a.at)) / (sample * sample);
		shape.levels.push_back(
		    0.5f * std::log2(std::max(texels, 1.0e-6f) / std::max(samples, 1.0e-6f)));
	}

	std::vector<std::uint32_t> sides;
	for (std::uint32_t level = side; level >= kCoarsest; level /= 2)
	{
		sides.push_back(level);
		const std::uint32_t whole = level * across;
		pictures.colour.push_back(
		    {whole, whole, std::vector<std::uint8_t>(std::size_t{4} * whole * whole)});
		pictures.surface.push_back(pictures.colour.back());
	}
	parallelFor(
	    std::size_t{across} * across,
	    [&](std::size_t cell)
	    {
		    const std::size_t column = cell % across;
		    const std::size_t row = cell / across;
		    Math::Random random = Math::Random::FromKeys(kSeed, cell);
		    std::vector<std::vector<Texel>> levels{Draw(
		        shape, materials, PictureWay(vec2{column, row}, static_cast<float>(across)),
		        pictures.middle, pictures.radius, side, random)};
		    for (std::uint32_t half = side; half > 1; half /= 2)
			    levels.push_back(Halved(levels.back(), half, random));

		    // What nothing covers has what is about it, from the level below, down to one texel.
		    std::vector<Texel> filled(1);
		    std::uint32_t filledSide = 1;
		    for (std::size_t level = levels.size(); level-- > 0;)
		    {
			    std::vector<Texel> &texels = levels[level];
			    const std::uint32_t levelSide = side >> level;
			    for (std::uint32_t y = 0; y < levelSide; ++y)
				    for (std::uint32_t x = 0; x < levelSide; ++x)
					    if (Texel &texel = texels[(std::size_t{y} * levelSide) + x];
					        texel.cover == 0.0f)
					    {
						    texel = filled
						        [(std::size_t{y * filledSide / levelSide} * filledSide) +
						         (x * filledSide / levelSide)];
						    texel.cover = 0.0f;
					    }
			    filled = std::move(texels);
			    filledSide = levelSide;
			    if (level >= sides.size())
				    continue;
			    const std::size_t whole = std::size_t{levelSide} * across;
			    for (std::uint32_t y = 0; y < levelSide; ++y)
				    for (std::uint32_t x = 0; x < levelSide; ++x)
				    {
					    const Texel &texel = filled[(std::size_t{y} * levelSide) + x];
					    const std::size_t at =
					        4 * ((((row * levelSide) + y) * whole) + (column * levelSide) + x);
					    std::uint8_t *pColour = &pictures.colour[level].pixels[at];
					    std::uint8_t *pSurface = &pictures.surface[level].pixels[at];
					    for (int channel = 0; channel < 3; ++channel)
						    pColour[channel] = SrgbByte(texel.colour[channel]);
					    pColour[3] = Byte(
					        texel.cover < kHalfCovered ? 0.0f
					        : texel.leaf               ? kLeafAlpha
					                                   : kLimbAlpha);
					    pSurface[0] = Byte((texel.normal.x * 0.5f) + 0.5f);
					    pSurface[1] = Byte((texel.normal.y * 0.5f) + 0.5f);
					    pSurface[3] = Byte((texel.high / pictures.radius * 0.5f) + 0.5f);
				    }
		    }
	    });
	return pictures;
}
} // namespace Jettison::Cook
