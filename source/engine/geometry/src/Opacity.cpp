#include <jettison/geometry/Opacity.h>

#include <fastgltf/core.hpp>
#include <fastgltf/glm_element_traits.hpp>
#include <fastgltf/tools.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstring>
#include <format>
#include <stdexcept>
#include <utility>

#include <jettison/core/Bytes.h>
#include <jettison/core/Hash.h>
#include <jettison/geometry/GltfFile.h>
#include <jettison/geometry/Material.h>

// The shaders' own source, as C++: whether a ray is stopped at an alpha. Not in an unnamed namespace,
// whose unused functions are warned of.
namespace Jettison::Geometry::OpacityGlsl
{
using namespace glm;
#define precise
#include "alpha_test.glsl"
#undef precise
} // namespace Jettison::Geometry::OpacityGlsl

namespace Jettison::Geometry
{
namespace
{
constexpr std::string_view kMagic{"JOPC"};

// VkOpacityMicromapStateEXT's.
constexpr std::uint8_t kEmpty = 0;
constexpr std::uint8_t kThere = 1;
constexpr std::uint8_t kUndecided = 3;
constexpr std::uint32_t kStates = 4;
constexpr std::uint32_t kStateBits = 2;
constexpr std::uint32_t kStatesPerByte = 4;

constexpr std::size_t kCorners = 3;
constexpr std::size_t kWord = sizeof(std::uint32_t);
constexpr std::size_t kLong = sizeof(std::uint64_t);

// The breadth of the coarsest level baked for, in metres: the least a light's ray to hair is
// (lighting.glsl's kHairShadowBreadth).
constexpr float kOpacityBreadth = 0.0016f;

// How far apart the places read are, in texels of the level read.
constexpr float kSampleTexels = 0.5f;

// How near either of LeastAlphas a place is left undecided: what the device's block compression and its
// filter's weights may differ by from the texels read here.
constexpr float kAlphaMargin = 4.0f / 255.0f;

// A micro-triangle with an edge longer than this, in the finest level's texels, is left undecided: one
// so broad is nearly always partly there, and a texture repeated over a wall would take minutes to
// read.
constexpr float kMostTexels = 64.0f;

// The triangles a thread takes at a time.
constexpr std::size_t kChunk = 64;

// Halving the range so often finds the least alpha to a float's precision.
constexpr int kHalvings = 32;


// The least alphas of the texture that stop any of a ray, and the whole of it: over 1 where none does,
// under 0 where every one does.
struct LeastAlphas
{
	float any{0.0f};
	float whole{0.0f};
};


LeastAlphas LeastAlphasOf(const CutOut &cutOut)
{
	const auto least = [&](const auto &stops)
	{
		const auto at = [&](float alpha)
		{ return stops(OpacityGlsl::StoppedShare(alpha * cutOut.alpha, cutOut.test)); };
		if (!at(1.0f))
			return 2.0f;
		if (at(0.0f))
			return -1.0f;
		float under = 0.0f;
		float over = 1.0f;
		for (int halving = 0; halving < kHalvings; ++halving)
		{
			const float middle = (under + over) * 0.5f;
			(at(middle) ? over : under) = middle;
		}
		return over;
	};
	return {
	    least([](float share) { return share > 0.0f; }),
	    least([](float share) { return share >= 1.0f; })};
}


std::int64_t Wrap(std::int64_t at, std::int64_t size)
{
	const std::int64_t left = at % size;
	return left < 0 ? left + size : left;
}


struct Range
{
	float lowest{1.0f};
	float highest{0.0f};
};


Range Mix(const Range &finer, const Range &coarser, float share)
{
	return {
	    glm::mix(finer.lowest, coarser.lowest, share), glm::mix(finer.highest, coarser.highest, share)};
}


// A level, and the least and most of the four texels the filter reads about each place between texel
// centres.
class Filtered
{
  public:
	explicit Filtered(const AlphaLevel &level)
	    : m_level{level}, m_size{level.width, level.height}, m_least(level.alpha.size()),
	      m_most(level.alpha.size())
	{
		for (std::uint32_t y = 0; y < level.height; ++y)
			for (std::uint32_t x = 0; x < level.width; ++x)
			{
				const std::uint32_t right = x + 1 == level.width ? 0 : x + 1;
				const std::uint32_t below = y + 1 == level.height ? 0 : y + 1;
				const auto [least, most] =
				    std::minmax({Texel(x, y), Texel(right, y), Texel(x, below), Texel(right, below)});
				m_least[At(x, y)] = least;
				m_most[At(x, y)] = most;
			}
	}


	float Alpha(const glm::vec2 &uv) const
	{
		const glm::vec2 at = (uv * m_size) - 0.5f;
		const glm::vec2 first = glm::floor(at);
		const glm::vec2 share = at - first;
		const auto x =
		    static_cast<std::uint32_t>(Wrap(static_cast<std::int64_t>(first.x), m_level.width));
		const auto y =
		    static_cast<std::uint32_t>(Wrap(static_cast<std::int64_t>(first.y), m_level.height));
		const std::uint32_t right = x + 1 == m_level.width ? 0 : x + 1;
		const std::uint32_t below = y + 1 == m_level.height ? 0 : y + 1;
		const float alpha = glm::mix(
		    glm::mix(float(Texel(x, y)), float(Texel(right, y)), share.x),
		    glm::mix(float(Texel(x, below)), float(Texel(right, below)), share.x), share.y);
		return alpha / 255.0f;
	}


	// No less and no more than what is read anywhere in the box.
	Range Bounds(const glm::vec2 &least, const glm::vec2 &most) const
	{
		const glm::vec2 from = glm::floor((least * m_size) - 0.5f);
		const glm::vec2 to = glm::floor((most * m_size) - 0.5f);
		std::uint8_t lowest = 255;
		std::uint8_t highest = 0;
		for (auto row = static_cast<std::int64_t>(from.y); row <= static_cast<std::int64_t>(to.y);
		     ++row)
		{
			const auto y = static_cast<std::uint32_t>(Wrap(row, m_level.height));
			auto x = static_cast<std::uint32_t>(Wrap(static_cast<std::int64_t>(from.x), m_level.width));
			for (auto column = static_cast<std::int64_t>(from.x);
			     column <= static_cast<std::int64_t>(to.x); ++column)
			{
				lowest = std::min(lowest, m_least[At(x, y)]);
				highest = std::max(highest, m_most[At(x, y)]);
				x = x + 1 == m_level.width ? 0 : x + 1;
			}
		}
		return {float(lowest) / 255.0f, float(highest) / 255.0f};
	}

  private:
	std::size_t At(std::uint32_t x, std::uint32_t y) const
	{
		return (std::size_t{y} * m_level.width) + x;
	}


	std::uint8_t Texel(std::uint32_t x, std::uint32_t y) const
	{
		return m_level.alpha[At(x, y)];
	}

	const AlphaLevel &m_level;
	glm::vec2 m_size;
	std::vector<std::uint8_t> m_least;
	std::vector<std::uint8_t> m_most;
};


// A level a ray may read at: a whole one, and how far it is towards the next.
struct ReadLevel
{
	std::size_t finer{0};
	float share{0.0f};
};


// A triangle's states packed, and its one state where it has one.
struct BakedTriangle
{
	std::uint32_t subdivision{0};
	std::vector<std::byte> states;
	std::optional<std::uint8_t> one;
};


class Baker
{
  public:
	Baker(std::span<const AlphaLevel> levels, float coarsest, const LeastAlphas &least)
	    : m_size{levels.front().width, levels.front().height}, m_least{least}
	{
		m_coarsest = std::clamp(coarsest, 0.0f, static_cast<float>(levels.size() - 1));

		// Between two whole levels the alpha is a mix of theirs, so the ends and the whole ones bound
		// it. The coarsest first, which decides most.
		const auto whole = static_cast<std::size_t>(m_coarsest);
		const float share = m_coarsest - static_cast<float>(whole);
		if (share > 0.0f)
			m_read.push_back({whole, share});
		for (std::size_t level = whole + 1; level-- > 0;)
			m_read.push_back({level, 0.0f});
		m_levels.reserve(whole + 2);
		for (std::size_t level = 0; level <= whole + (share > 0.0f ? 1 : 0); ++level)
			m_levels.emplace_back(levels[level]);
	}


	BakedTriangle Bake(const std::array<glm::vec2, kCorners> &corners) const
	{
		const glm::vec2 along = corners[1] - corners[0];
		const glm::vec2 across = corners[2] - corners[0];
		const float edge = std::max(
		    {glm::length(along * m_size), glm::length(across * m_size),
		     glm::length((across - along) * m_size)});
		BakedTriangle baked;
		while (baked.subdivision < kMostOpacitySubdivision &&
		       edge > std::exp2(m_coarsest + static_cast<float>(baked.subdivision)))
			++baked.subdivision;
		const std::uint32_t side = 1u << baked.subdivision;
		const float micro = 1.0f / static_cast<float>(side);
		baked.states.resize(OpacityBytes(baked.subdivision));
		std::array<std::uint32_t, kStates> counts{};

		// The micro-triangle at a corner's barycentrics, whose edges go this way along both.
		const auto settle = [&](float u, float v, float way)
		{
			const std::uint8_t state = State(
			    corners[0] + (along * u) + (across * v), along * (way * micro), across * (way * micro),
			    edge * micro);
			const float middle = way * micro / 3.0f;
			const std::uint32_t index = MicroTriangleIndex(u + middle, v + middle, baked.subdivision);
			baked.states[index / kStatesPerByte] |=
			    static_cast<std::byte>(state << ((index % kStatesPerByte) * kStateBits));
			++counts[state];
		};
		for (std::uint32_t row = 0; row < side; ++row)
			for (std::uint32_t column = 0; row + column < side; ++column)
			{
				const float u = static_cast<float>(column) * micro;
				const float v = static_cast<float>(row) * micro;
				settle(u, v, 1.0f);
				if (row + column + 1 < side)
					settle(u + micro, v + micro, -1.0f);
			}
		for (std::uint8_t state = 0; state < kStates; ++state)
			if (counts[state] == side * side)
				baked.one = state;
		return baked;
	}

  private:
	bool Undecided(const Range &range) const
	{
		return range.lowest < m_least.whole + kAlphaMargin &&
		       range.highest >= m_least.any - kAlphaMargin;
	}


	std::uint8_t State(
	    const glm::vec2 &corner, const glm::vec2 &along, const glm::vec2 &across, float edge) const
	{
		if (!(edge <= kMostTexels))
			return kUndecided;
		const glm::vec2 second = corner + along;
		const glm::vec2 third = corner + across;
		const glm::vec2 lowest = glm::min(corner, glm::min(second, third));
		const glm::vec2 highest = glm::max(corner, glm::max(second, third));
		Range all;
		for (const ReadLevel &read : m_read)
		{
			Range range = m_levels[read.finer].Bounds(lowest, highest);
			if (read.share > 0.0f)
				range = Mix(range, m_levels[read.finer + 1].Bounds(lowest, highest), read.share);

			// The box is broader than the triangle, so one it does not decide is read place by place.
			if (Undecided(range))
				range = Sampled(read, corner, along, across, edge);
			all.lowest = std::min(all.lowest, range.lowest);
			all.highest = std::max(all.highest, range.highest);
			if (Undecided(all))
				return kUndecided;
		}
		return all.lowest >= m_least.whole + kAlphaMargin ? kThere : kEmpty;
	}


	Range Sampled(
	    const ReadLevel &read, const glm::vec2 &corner, const glm::vec2 &along, const glm::vec2 &across,
	    float edge) const
	{
		const float texels = edge / std::exp2(static_cast<float>(read.finer) + read.share);
		const auto steps =
		    static_cast<std::uint32_t>(std::ceil(std::max(texels / kSampleTexels, 1.0f)));
		const float step = 1.0f / static_cast<float>(steps);
		Range range;
		for (std::uint32_t i = 0; i <= steps; ++i)
			for (std::uint32_t j = 0; i + j <= steps; ++j)
			{
				const glm::vec2 uv = corner + (along * (static_cast<float>(i) * step)) +
				                     (across * (static_cast<float>(j) * step));
				float alpha = m_levels[read.finer].Alpha(uv);
				if (read.share > 0.0f)
					alpha = glm::mix(alpha, m_levels[read.finer + 1].Alpha(uv), read.share);
				range.lowest = std::min(range.lowest, alpha);
				range.highest = std::max(range.highest, alpha);
				if (Undecided(range))
					return range;
			}
		return range;
	}

	glm::vec2 m_size;
	LeastAlphas m_least;
	float m_coarsest{0.0f};
	std::vector<ReadLevel> m_read;
	std::vector<Filtered> m_levels;
};


// The texture coordinates of the role's set at each of the primitive's corners, and how many of them a
// metre of it spans (the renderer's MeanCoordinatesPerUnit).
struct Corners
{
	std::vector<glm::vec2> uvs;
	float perMetre{0.0f};
};


std::optional<Corners> ReadCorners(
    const GltfFile &model, std::uint32_t mesh, const fastgltf::Primitive &primitive,
    const std::string &named)
{
	const fastgltf::Asset &asset = model.Asset();
	const std::vector<TexCoordSet> &sets = model.Sets(mesh).texCoords;
	const std::string_view role = named.empty() ? kDefaultTexCoordRole : std::string_view{named};
	const auto set = std::ranges::find(sets, role, &TexCoordSet::role);
	if (set == sets.end() || !primitive.indicesAccessor)
		return std::nullopt;
	const auto coordinates = primitive.findAttribute(std::format("TEXCOORD_{}", set - sets.begin()));
	const auto positions = primitive.findAttribute("POSITION");
	if (coordinates == primitive.attributes.end() || positions == primitive.attributes.end())
		return std::nullopt;

	// A colour that thins the surface is the vertices', which no bake of the texture has.
	for (const auto &attribute : primitive.attributes)
	{
		const fastgltf::Accessor &accessor = asset.accessors[attribute.accessorIndex];
		if (!std::string_view{attribute.name}.starts_with("COLOR_") ||
		    accessor.type != fastgltf::AccessorType::Vec4)
			continue;
		bool thin = false;
		fastgltf::iterateAccessor<glm::vec4>(
		    asset, accessor, [&](const glm::vec4 &colour) { thin = thin || colour.a < 1.0f; });
		if (thin)
			return std::nullopt;
	}

	std::vector<glm::vec2> uvs(asset.accessors[coordinates->accessorIndex].count);
	fastgltf::copyFromAccessor<glm::vec2>(
	    asset, asset.accessors[coordinates->accessorIndex], uvs.data());
	std::vector<glm::vec3> places(asset.accessors[positions->accessorIndex].count);
	fastgltf::copyFromAccessor<glm::vec3>(
	    asset, asset.accessors[positions->accessorIndex], places.data());
	std::vector<std::uint32_t> indices(asset.accessors[*primitive.indicesAccessor].count);
	fastgltf::copyFromAccessor<std::uint32_t>(
	    asset, asset.accessors[*primitive.indicesAccessor], indices.data());
	Corners corners;
	corners.uvs.reserve(indices.size());
	const glm::vec2 offset{set->offset[0], set->offset[1]};
	const glm::vec2 scale{set->scale[0], set->scale[1]};
	for (const std::uint32_t index : indices)
		corners.uvs.push_back(offset + (scale * uvs.at(index)));
	double surface = 0.0;
	double spanned = 0.0;
	for (std::size_t first = 0; first + 2 < indices.size(); first += kCorners)
	{
		const glm::vec3 place = places.at(indices[first]);
		surface += glm::length(
		    glm::cross(places.at(indices[first + 1]) - place, places.at(indices[first + 2]) - place));
		const glm::vec2 along = corners.uvs[first + 1] - corners.uvs[first];
		const glm::vec2 across = corners.uvs[first + 2] - corners.uvs[first];
		spanned += std::abs((along.x * across.y) - (along.y * across.x));
	}
	corners.perMetre = surface > 0.0 ? static_cast<float>(std::sqrt(spanned / surface)) : 0.0f;
	return corners;
}


std::runtime_error Error(std::string_view name, std::string_view what)
{
	return std::runtime_error(std::format("Opacity file {}: {}", name, what));
}


class Reader
{
  public:
	Reader(std::span<const std::byte> bytes, std::string_view name) : m_bytes{bytes}, m_name{name}
	{
	}


	std::span<const std::byte> Take(std::uint64_t size)
	{
		if (size > m_bytes.size())
			throw Error(m_name, "is cut short");
		const std::span<const std::byte> taken = m_bytes.first(size);
		m_bytes = m_bytes.subspan(size);
		return taken;
	}


	std::uint64_t Number(std::size_t width)
	{
		return Core::LoadLittleEndian(Take(width), width);
	}


	std::uint32_t Word()
	{
		return static_cast<std::uint32_t>(Number(kWord));
	}


	bool Done() const
	{
		return m_bytes.empty();
	}

  private:
	std::span<const std::byte> m_bytes;
	std::string_view m_name;
};
} // namespace


std::optional<CutOut> CutOutOf(const MaterialDefinition &material)
{
	const auto find = [](const auto &list, std::string_view name) -> decltype(&list.front())
	{
		const auto found = std::ranges::find(list, name, [](const auto &entry) { return entry.name; });
		return found == list.end() ? nullptr : &*found;
	};
	const MaterialParameter *pTest = find(material.parameters, "alphaTest");
	const auto texture = std::ranges::find(material.textures, "baseColor", &MaterialTexture::slot);
	if (material.program != kMaskedProgram || pTest == nullptr ||
	    glm::vec2{pTest->value} == glm::vec2{0.0f} || texture == material.textures.end() ||
	    texture->path.empty() || find(material.animated, "alphaTest") != nullptr ||
	    find(material.animated, "baseColor") != nullptr)
		return std::nullopt;
	const MaterialParameter *pColour = find(material.parameters, "baseColor");
	return CutOut{
	    texture->path, texture->uv, pColour == nullptr ? 1.0f : pColour->value.a,
	    glm::vec2{pTest->value}};
}


std::uint64_t HashOf(const CutOut &cutOut)
{
	std::uint64_t hash = Core::HashCombine(Core::Fnv1a64(cutOut.texture), Core::Fnv1a64(cutOut.uv));
	for (const float value : {cutOut.alpha, cutOut.test.x, cutOut.test.y})
		hash = Core::HashCombine(hash, std::bit_cast<std::uint32_t>(value));
	return hash;
}


std::size_t OpacityBytes(std::uint32_t subdivision)
{
	const std::size_t micros = std::size_t{1} << (2 * subdivision);
	return (micros + kStatesPerByte - 1) / kStatesPerByte;
}


std::uint32_t MicroTriangleIndex(float u, float v, std::uint32_t subdivision)
{
	const std::uint32_t side = 1u << subdivision;
	const float across = std::clamp(u, 0.0f, 1.0f) * static_cast<float>(side);
	const float along = std::clamp(v, 0.0f, 1.0f) * static_cast<float>(side);
	auto iu = static_cast<std::uint32_t>(across);
	auto iv = static_cast<std::uint32_t>(along);
	const float uf = across - static_cast<float>(iu);
	const float vf = along - static_cast<float>(iv);
	iu = std::min(iu, side - 1);
	iv = std::min(iv, side - 1);
	const std::uint32_t iuv = iu + iv;
	if (iuv >= side)
		iu -= iuv - side + 1;
	std::uint32_t iw = ~(iu + iv);
	if (uf + vf >= 1.0f && iuv < side - 1)
		--iw;
	const std::uint32_t b0 = ~(iu ^ iw) & (side - 1);
	const std::uint32_t t = (iu ^ iv) & b0;
	std::uint32_t f = t;
	f ^= f >> 1u;
	f ^= f >> 2u;
	f ^= f >> 4u;
	f ^= f >> 8u;
	const std::uint32_t b1 = ((f ^ iu) & ~b0) | t;
	const auto spread = [](std::uint32_t bits)
	{
		bits = (bits | (bits << 8u)) & 0x00ff00ffu;
		bits = (bits | (bits << 4u)) & 0x0f0f0f0fu;
		bits = (bits | (bits << 2u)) & 0x33333333u;
		return (bits | (bits << 1u)) & 0x55555555u;
	};
	return spread(b0) | (spread(b1) << 1u);
}


std::optional<bool> OpacityAt(const OpacityPart &part, std::size_t triangle, float u, float v)
{
	const std::int32_t index = part.indices.at(triangle);
	auto state = static_cast<std::uint32_t>(~index);
	if (index >= 0)
	{
		std::size_t first = 0;
		for (std::int32_t before = 0; before < index; ++before)
			first += OpacityBytes(part.subdivisions[static_cast<std::size_t>(before)]);
		const std::uint32_t micro =
		    MicroTriangleIndex(u, v, part.subdivisions[static_cast<std::size_t>(index)]);
		state = (std::to_integer<std::uint32_t>(part.states[first + (micro / kStatesPerByte)]) >>
		         ((micro % kStatesPerByte) * kStateBits)) &
		        (kStates - 1);
	}
	return state > kThere ? std::nullopt : std::optional{state == kThere};
}


std::optional<OpacityPart> BakeOpacity(
    const GltfFile &model, std::uint32_t mesh, std::uint32_t primitive, const CutOut &cutOut,
    std::span<const AlphaLevel> levels, const ParallelFor &parallelFor)
{
	const std::optional<Corners> corners =
	    ReadCorners(model, mesh, model.Asset().meshes.at(mesh).primitives.at(primitive), cutOut.uv);
	if (!corners || levels.empty())
		return std::nullopt;

	// As rays.glsl's HitTexel has it.
	const float texels =
	    corners->perMetre *
	    std::sqrt(static_cast<float>(levels.front().width) * static_cast<float>(levels.front().height));
	const Baker baker{
	    levels, std::log2(std::max(texels * kOpacityBreadth, 1.0f)), LeastAlphasOf(cutOut)};
	const std::size_t count = corners->uvs.size() / kCorners;
	std::vector<BakedTriangle> triangles(count);
	const auto bake = [&](std::size_t chunk)
	{
		for (std::size_t index = chunk * kChunk; index < std::min((chunk + 1) * kChunk, count); ++index)
			triangles[index] = baker.Bake(
			    {corners->uvs[index * kCorners], corners->uvs[(index * kCorners) + 1],
			     corners->uvs[(index * kCorners) + 2]});
	};
	const std::size_t chunks = (count + kChunk - 1) / kChunk;
	if (parallelFor)
		parallelFor(chunks, bake);
	else
		for (std::size_t chunk = 0; chunk < chunks; ++chunk)
			bake(chunk);

	OpacityPart part{mesh, primitive, HashOf(cutOut), {}, {}, {}};
	part.indices.reserve(count);
	for (const BakedTriangle &triangle : triangles)
	{
		if (triangle.one)
		{
			part.indices.push_back(~std::int32_t{*triangle.one});
			continue;
		}
		part.indices.push_back(static_cast<std::int32_t>(part.subdivisions.size()));
		part.subdivisions.push_back(static_cast<std::uint8_t>(triangle.subdivision));
		part.states.insert(part.states.end(), triangle.states.begin(), triangle.states.end());
	}
	return part;
}


std::vector<std::byte> WriteOpacityFile(const OpacityFile &file)
{
	std::vector<std::byte> bytes;
	const auto text = [&](std::string_view written)
	{
		const std::span<const std::byte> raw = Core::AsBytes(written);
		bytes.insert(bytes.end(), raw.begin(), raw.end());
	};
	const auto word = [&](std::uint64_t value) { Core::AppendLittleEndian(bytes, value, kWord); };
	text(kMagic);
	word(file.cookKey.size());
	text(file.cookKey);
	word(file.parts.size());
	for (const OpacityPart &part : file.parts)
	{
		word(part.mesh);
		word(part.primitive);
		Core::AppendLittleEndian(bytes, part.cutOut, kLong);
		word(part.indices.size());
		word(part.subdivisions.size());
		for (const std::int32_t index : part.indices)
			word(static_cast<std::uint32_t>(index));
		const std::span<const std::byte> subdivisions = std::as_bytes(std::span{part.subdivisions});
		bytes.insert(bytes.end(), subdivisions.begin(), subdivisions.end());
		bytes.insert(bytes.end(), part.states.begin(), part.states.end());
	}
	return bytes;
}


OpacityFile ReadOpacityFile(std::span<const std::byte> bytes, std::string_view name)
{
	Reader reader{bytes, name};
	if (Core::AsText(reader.Take(kMagic.size())) != kMagic)
		throw Error(name, "is not one");
	OpacityFile file;
	file.cookKey = Core::AsText(reader.Take(reader.Word()));
	for (std::uint32_t parts = reader.Word(); parts != 0; --parts)
	{
		OpacityPart &part = file.parts.emplace_back();
		part.mesh = reader.Word();
		part.primitive = reader.Word();
		part.cutOut = reader.Number(kLong);
		const std::uint32_t triangles = reader.Word();
		const std::uint32_t mapped = reader.Word();
		std::span<const std::byte> indices = reader.Take(std::uint64_t{triangles} * kWord);
		part.indices.reserve(triangles);
		for (; !indices.empty(); indices = indices.subspan(kWord))
		{
			const auto index = static_cast<std::int32_t>(
			    static_cast<std::uint32_t>(Core::LoadLittleEndian(indices, kWord)));
			if (index < -static_cast<std::int32_t>(kStates) ||
			    std::int64_t{index} >= std::int64_t{mapped})
				throw Error(name, "has a triangle of no states");
			part.indices.push_back(index);
		}
		std::uint64_t states = 0;
		for (const std::byte subdivision : reader.Take(mapped))
		{
			part.subdivisions.push_back(std::to_integer<std::uint8_t>(subdivision));
			if (part.subdivisions.back() > kMostOpacitySubdivision)
				throw Error(name, "halves a triangle's edges too often");
			states += OpacityBytes(part.subdivisions.back());
		}
		const std::span<const std::byte> taken = reader.Take(states);
		part.states.assign(taken.begin(), taken.end());
	}
	if (!reader.Done())
		throw Error(name, "has bytes left over");
	return file;
}
} // namespace Jettison::Geometry
