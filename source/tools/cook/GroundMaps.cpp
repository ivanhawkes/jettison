#include "GroundMaps.h"

#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <glm/vec3.hpp>
#include <glm/vec4.hpp>
#include <glm/vector_relational.hpp>
#include <stb_image.h>

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <format>
#include <limits>
#include <mutex>
#include <stdexcept>
#include <utility>

#include <jettison/core/Hash.h>
#include <jettison/math/Colour.h>

namespace Jettison::Cook
{
namespace
{
constexpr std::array kMapWords{
    std::pair{std::string_view{"-color"}, MapKind::Color},
    std::pair{std::string_view{"-normal"}, MapKind::Normal}};
constexpr std::string_view kWholeMap = "whole";
constexpr std::string_view kClusterMaps = "clusters/";
constexpr std::string_view kTileMaps = "tiles/";

constexpr int kChannels = 4;
constexpr double kByteMost = 255.0;

// The metres over which a map ends beside ground that has none, so that there is no line.
constexpr double kMapFade = 8.0;

// How far a map's texels may be from whole ones of the tile's, as a share of one, and still be them.
constexpr double kTexelSlack = 1.0e-3;

// A map is judged at every so many squares.
constexpr std::int64_t kJudgedEvery = 2;

// The luminance ground is of, from wet peat to fresh snow, and the share of a map outside it that is
// more than a stray.
constexpr double kDarkestGround = 0.015;
constexpr double kLightestGround = 0.9;
constexpr double kStrayShare = 0.1;

// The share of a map's light and dark that goes by which way the ground faces, over which light is
// likely baked in; and the least the ground has to lean, as a variance of its normal, to tell.
constexpr double kBakedShare = 0.5;
constexpr double kLeastLean = 1.0e-3;

// The least length a normal is divided by.
constexpr double kLeastLength = 1.0e-6;

// The least its light and dark have to vary for the same, as a variance over its mean's square: by 3%.
constexpr double kLeastVaried = 1.0e-3;

// Added to how much it leans either way, which may be not at all.
constexpr double kLeanSlack = 1.0e-6;

// How much of the way the ground faces a normal map has to follow, as the slope of the one against the
// other, not to flatten its hills; and as much the other way is a map upside down.
constexpr double kFollowed = 0.3;

// How far two maps may be from each other along the line they meet on, as a share of how light they are
// there or of a normal's length, and still be cut from one picture.
constexpr double kMeetingShare = 0.15;

// The share of a map that may be lighter than it can be shown with nothing said.
constexpr double kCutShare = 0.02;


const std::array<double, 256> &LinearBytes()
{
	static const std::array<double, 256> table = []
	{
		std::array<double, 256> values{};
		for (std::size_t byte = 0; byte < values.size(); ++byte)
			values[byte] =
			    Math::SrgbToLinear(static_cast<float>(static_cast<double>(byte) / kByteMost));
		return values;
	}();
	return table;
}


// The way the ground faces by the world's axes: red is along its image's rows, +X, green up or down its
// columns, which run along +Z, and blue up from the ground. Nought is the middle one of a channel's
// steps, 128 of 256.
template <typename Channel> glm::dvec4 NormalOf(const Channel *pTexel, bool isGreenDown)
{
	constexpr double kMost = std::numeric_limits<Channel>::max();
	constexpr double kNought = (kMost + 1.0) / 2.0;
	const glm::dvec3 way = (glm::dvec3{pTexel[0], pTexel[2], pTexel[1]} - kNought) / (kNought - 1.0);
	const double alpha = pTexel[3] / kMost;
	const double length = std::max(glm::length(way), kLeastLength);
	return {glm::dvec3{way.x, way.y, isGreenDown ? way.z : -way.z} * (alpha / length), alpha};
}


struct Picture
{
	std::int64_t width{0};
	std::int64_t height{0};
	MapKind kind{MapKind::Color};
	bool isGreenDown{false};

	// Of 16 bits for a normal map that has them, and else of 8.
	std::int64_t texel{kChannels};
	std::vector<std::uint8_t> texels;

	// Held to its edges: its colour in linear light, or its normal, times its alpha, and that.
	glm::dvec4 At(std::int64_t row, std::int64_t column) const
	{
		row = std::clamp<std::int64_t>(row, 0, height - 1);
		column = std::clamp<std::int64_t>(column, 0, width - 1);
		const std::uint8_t *pTexel =
		    &texels[static_cast<std::size_t>(((row * width) + column) * texel)];
		if (texel != kChannels)
		{
			std::array<std::uint16_t, kChannels> fine{};
			std::memcpy(fine.data(), pTexel, sizeof fine);
			return NormalOf(fine.data(), isGreenDown);
		}
		if (kind == MapKind::Normal)
			return NormalOf(pTexel, isGreenDown);
		const std::array<double, 256> &linear = LinearBytes();
		const double alpha = pTexel[3] / kByteMost;
		return {linear[pTexel[0]] * alpha, linear[pTexel[1]] * alpha, linear[pTexel[2]] * alpha, alpha};
	}
};


Picture ReadPicture(
    std::span<const std::byte> image, const std::string &name, MapKind kind, bool isGreenDown)
{
	const auto *pImage = reinterpret_cast<const stbi_uc *>(image.data());
	const int length = static_cast<int>(image.size());
	const auto undecoded = [&]
	{ return std::runtime_error(std::format("Cannot decode {}: {}", name, stbi_failure_reason())); };
	int width = 0;
	int height = 0;
	int channels = 0;
	if (stbi_info_from_memory(pImage, length, &width, &height, &channels) == 0)
		throw undecoded();

	// One more where its samples are on its edges.
	if (std::min(width, height) < 2 || std::max(width, height) > static_cast<int>(kMostMapTexels) + 1)
		throw std::runtime_error(
		    std::format(
		        "{}: it is {} by {}, and a map is 2 to {} a side: cut a larger one into its clusters'",
		        name, width, height, kMostMapTexels));
	if (kind == MapKind::Normal && channels < 3)
		throw std::runtime_error(std::format("{}: it is grey, and no normal map", name));
	const bool isFine = kind == MapKind::Normal && stbi_is_16_bit_from_memory(pImage, length) != 0;
	const std::unique_ptr<void, decltype(&stbi_image_free)> pTexels{
	    isFine ? static_cast<void *>(
	                 stbi_load_16_from_memory(pImage, length, &width, &height, &channels, kChannels))
	           : stbi_load_from_memory(pImage, length, &width, &height, &channels, kChannels),
	    &stbi_image_free};
	if (!pTexels)
		throw undecoded();
	const std::int64_t texel = kChannels * (isFine ? 2 : 1);
	const auto *pBytes = static_cast<const std::uint8_t *>(pTexels.get());
	return {width,       height, kind,
	        isGreenDown, texel,  {pBytes, pBytes + (std::int64_t{width} * height * texel)}};
}


glm::dvec2 CornerOf(const GridPlace &place, double across)
{
	return glm::dvec2{place.column, place.row} * across;
}


GridPlace ClusterOf(const GridPlace &tile, std::uint32_t tiles)
{
	const auto within = [across = static_cast<double>(tiles)](std::int32_t at)
	{ return static_cast<std::int32_t>(std::floor(at / across)); };
	return {within(tile.row), within(tile.column)};
}


// Rec. 709's, of linear light.
double Luminance(const glm::dvec3 &colour)
{
	return glm::dot(colour, glm::dvec3{0.2126, 0.7152, 0.0722});
}


// What bytes that lie as a tile's weights do, one of every so many, are at a place on it in squares.
double Between(
    std::span<const std::uint8_t> values, std::size_t side, std::size_t stride, const glm::dvec2 &at)
{
	const glm::dvec2 texel = glm::clamp(
	    (at * double{kPaintTexels}) - 0.5, glm::dvec2{0.0}, glm::dvec2{static_cast<double>(side - 1)});
	const glm::dvec2 corner = glm::min(glm::floor(texel), glm::dvec2{static_cast<double>(side - 2)});
	const glm::dvec2 share = texel - corner;
	const auto value = [&](std::size_t down, std::size_t along)
	{
		const std::size_t row = static_cast<std::size_t>(corner.y) + down;
		const std::size_t column = static_cast<std::size_t>(corner.x) + along;
		return static_cast<double>(values[((row * side) + column) * stride]);
	};
	return glm::mix(
	    glm::mix(value(0, 0), value(0, 1), share.x), glm::mix(value(1, 0), value(1, 1), share.x),
	    share.y);
}


// Where a texel of so many a side of a tile is, in squares from its corner: an edge's on the edge
// itself (PlaceOfTexel).
double PlaceAlong(std::size_t texel, std::uint32_t side, std::uint32_t squares)
{
	if (texel == 0 || texel == side - 1)
		return texel == 0 ? 0.0 : static_cast<double>(squares);
	return (static_cast<double>(texel) + 0.5) * squares / side;
}
} // namespace


std::optional<std::pair<MapKind, MapPlace>> MapNamed(std::string_view name)
{
	const auto *const pWord = std::ranges::find_if(
	    kMapWords, [name](const auto &word) { return name.ends_with(word.first); });
	if (pWord == kMapWords.end())
		return std::nullopt;
	name.remove_suffix(pWord->first.size());
	if (name == kWholeMap)
		return std::pair{pWord->second, MapPlace{}};
	for (const auto &[directory, reach] :
	     {std::pair{kClusterMaps, MapReach::Cluster}, std::pair{kTileMaps, MapReach::Tile}})
		if (name.starts_with(directory))
			if (const std::optional<GridPlace> place = PlaceNamed(name.substr(directory.size())))
				return std::pair{pWord->second, MapPlace{reach, *place}};
	return std::nullopt;
}


struct GroundMaps::Map
{
	std::string file;
	MapKind kind{MapKind::Color};
	bool isGreenDown{false};
	MapReach reach{MapReach::Whole};
	GridPlace place;

	// What it is over, by x and z in squares, and its texels' breadth there.
	glm::dvec2 from{0.0};
	glm::dvec2 to{0.0};
	glm::dvec2 texel{0.0};

	// Its first and last samples are on its edges, and not half a texel in.
	bool shared{false};

	// Its outermost texels: its first row, its last, its first column and its last.
	std::array<std::vector<glm::dvec4>, 4> edges;

	// Of the texels each tile it lies on reads, none for one it leaves bare.
	std::map<GridPlace, std::uint64_t> hashes;

	// The picture, while anything holds it, and the whole terrain's always.
	mutable std::mutex mutex;
	mutable std::weak_ptr<const Picture> picture;
	std::shared_ptr<const Picture> kept;

	// Of the places judged, over how many what lies there cannot be made as light as it is, and at how
	// many it is of no ground's colour, or faces down; and sums, of one, the normal's x and z, the
	// luminance and their products, or of one, the ground's x and z, the map's, and their products.
	mutable double cut{0.0};
	mutable double stray{0.0};
	mutable std::array<double, 10> sums{};


	std::shared_ptr<const Picture> Hold(const Reader &read) const
	{
		const std::lock_guard lock{mutex};
		std::shared_ptr<const Picture> pPicture = picture.lock();
		if (!pPicture)
			picture = pPicture =
			    std::make_shared<const Picture>(ReadPicture(read(file), file, kind, isGreenDown));
		return pPicture;
	}


	// Counted from the middle of the first.
	glm::dvec2 TexelAt(const glm::dvec2 &at) const
	{
		return ((at - from) / texel) - (shared ? 0.0 : 0.5);
	}


	glm::dvec4 Mean(const Picture &texels, const glm::dvec2 &at, double breadth) const
	{
		const glm::dvec2 many = glm::max(glm::ceil((breadth / texel) - kTexelSlack), 1.0);
		const glm::dvec2 middle = TexelAt(at);
		glm::dvec4 sum{0.0};
		for (double down = 0.5; down < many.y; ++down)
			for (double along = 0.5; along < many.x; ++along)
			{
				const glm::dvec2 spot =
				    middle + (((glm::dvec2{along, down} / many) - 0.5) * breadth / texel);
				const glm::dvec2 corner = glm::floor(spot);
				const glm::dvec2 share = spot - corner;
				const auto row = static_cast<std::int64_t>(corner.y);
				const auto column = static_cast<std::int64_t>(corner.x);
				sum += glm::mix(
				    glm::mix(texels.At(row, column), texels.At(row, column + 1), share.x),
				    glm::mix(texels.At(row + 1, column), texels.At(row + 1, column + 1), share.x),
				    share.y);
			}
		return sum / (many.x * many.y);
	}


	// On one of its edges, by its outermost texels alone, and at a corner by that one.
	glm::dvec4 EdgeMean(const glm::dvec2 &at, double breadth) const
	{
		const bool across = at.y == from.y || at.y == to.y;
		const bool down = at.x == from.x || at.x == to.x;
		const std::vector<glm::dvec4> &line =
		    edges[across ? (at.y == from.y ? 0u : 1u) : (at.x == from.x ? 2u : 3u)];
		if (across && down)
			return at.x == from.x ? line.front() : line.back();
		const glm::length_t way = across ? 0 : 1;
		const double texels = breadth / texel[way];
		const double many = std::max(std::ceil(texels - kTexelSlack), 1.0);
		glm::dvec4 sum{0.0};
		for (double sample = 0.5; sample < many; ++sample)
		{
			const double spot = std::clamp(
			    TexelAt(at)[way] + (((sample / many) - 0.5) * texels), 0.0,
			    static_cast<double>(line.size() - 1));
			const auto first = static_cast<std::size_t>(spot);
			sum += glm::mix(
			    line[first], line[std::min(first + 1, line.size() - 1)],
			    spot - static_cast<double>(first));
		}
		return sum / many;
	}


	// The picture's outermost texels, and a hash of what each tile under it reads.
	void Look(const Picture &read, std::span<const GridPlace> tiles, double squares)
	{
		for (std::int64_t column = 0; column < read.width; ++column)
		{
			edges[0].push_back(read.At(0, column));
			edges[1].push_back(read.At(read.height - 1, column));
		}
		for (std::int64_t row = 0; row < read.height; ++row)
		{
			edges[2].push_back(read.At(row, 0));
			edges[3].push_back(read.At(row, read.width - 1));
		}
		const glm::dvec2 last{read.width - 1, read.height - 1};
		for (const GridPlace &tile : tiles)
		{
			const glm::dvec2 corner = CornerOf(tile, squares);
			if (glm::any(glm::lessThan(corner, from)) || glm::any(glm::greaterThanEqual(corner, to)))
				continue;

			// Past the tile's edges too, by half a texel of its coarsest image and the next.
			const glm::dvec2 margin = (0.5 / kPaintTexels / texel) + 2.0;
			const glm::i64vec2 first{glm::clamp(TexelAt(corner) - margin, glm::dvec2{0.0}, last)};
			const glm::i64vec2 end{
			    glm::clamp(TexelAt(corner + squares) + margin, glm::dvec2{0.0}, last)};
			std::uint64_t hash = 0;
			bool bare = true;
			for (std::int64_t row = first.y; row <= end.y; ++row)
			{
				const std::span<const std::uint8_t> bytes = std::span{read.texels}.subspan(
				    static_cast<std::size_t>(((row * read.width) + first.x) * read.texel),
				    static_cast<std::size_t>((end.x - first.x + 1) * read.texel));
				hash = Core::HashCombine(hash, Core::Fnv1a64(std::as_bytes(bytes)));
				const auto stride = static_cast<std::size_t>(read.texel);
				for (std::size_t alpha = stride - 1; bare && alpha < bytes.size(); alpha += stride)
					bare = bytes[alpha] == 0 && (stride == kChannels || bytes[alpha - 1] == 0);
			}
			if (!bare)
				hashes.emplace(tile, hash);
		}
	}
};


// A tile's own of each reach.
struct GroundMaps::Pictures
{
	std::array<std::pair<const Map *, std::shared_ptr<const Picture>>, 3> laid;
};


GroundMaps::GroundMaps(
    MapKind kind, const TerrainSource &source, std::span<const GridPlace> tiles, const Roads &roads,
    const Files &files, Reader read, const Loop &loop)
    : m_kind{kind}, m_source{source},
      m_shows{kind == MapKind::Color ? source.over.color : source.over.normal}, m_read{std::move(read)}
{
	if (files.empty())
		return;
	const double squares = source.squares;
	const double across = squares * source.tiles;
	glm::dvec2 from{std::numeric_limits<double>::infinity()};
	glm::dvec2 to{-std::numeric_limits<double>::infinity()};
	for (const GridPlace &tile : tiles)
	{
		const glm::dvec2 corner = CornerOf(tile, squares);
		from = glm::min(from, corner);
		to = glm::max(to, corner + squares);
		m_ground.insert({MapReach::Tile, tile});
		m_ground.insert({MapReach::Cluster, ClusterOf(tile, source.tiles)});
	}

	std::vector<Map *> maps;
	for (const auto &[place, file] : files)
	{
		const bool whole = place.reach == MapReach::Whole;
		if (!whole && !m_ground.contains(place))
			throw std::runtime_error(
			    std::format(
			        "{}: it is a map of a {} the terrain does not have", file,
			        place.reach == MapReach::Tile ? "tile" : "cluster"));
		auto pMap = std::make_unique<Map>();
		pMap->file = file;
		pMap->kind = kind;
		pMap->isGreenDown = source.over.green == MapGreen::Down;
		pMap->reach = place.reach;
		pMap->place = place.place;
		const double side = place.reach == MapReach::Tile ? squares : across;
		pMap->from = whole ? from : CornerOf(place.place, side);
		pMap->to = whole ? to : pMap->from + side;
		maps.push_back(pMap.get());
		m_maps.emplace(place, std::move(pMap));
	}
	loop(
	    maps.size(),
	    [&](std::size_t index)
	    {
		    Map &map = *maps[index];
		    const std::shared_ptr<const Picture> pPicture = map.Hold(m_read);
		    if (map.reach == MapReach::Whole)
			    map.kept = pPicture;

		    // An odd number of samples can only be on both edges. An even one that is has to be said.
		    map.shared = pPicture->width % 2 == 1 || source.over.edges == MapEdges::Shared;
		    map.texel = (map.to - map.from) /
		                (glm::dvec2{pPicture->width, pPicture->height} - (map.shared ? 1.0 : 0.0));
		    map.Look(*pPicture, tiles, squares);
	    });

	std::vector<Laid> laid(tiles.size());
	std::vector<std::vector<std::uint8_t>> left(tiles.size());
	loop(
	    tiles.size(),
	    [&](std::size_t index)
	    {
		    const GridPlace &tile = tiles[index];
		    double texels = 0.0;
		    std::uint64_t key = 0;
		    for (const MapReach reach : {MapReach::Whole, MapReach::Cluster, MapReach::Tile})
			    if (const Map *pMap = At(reach, tile))
			    {
				    texels = std::max(texels, squares / std::min(pMap->texel.x, pMap->texel.y));
				    key = Core::HashCombine(key, KeyOf(*pMap, tile));
			    }
		    if (texels == 0.0 || m_shows == 0.0)
			    return;

		    // As fine as the finest of them, and no coarser than the paint, whose edges it has to
		    // follow.
		    const std::uint32_t paint = source.squares * kPaintTexels;
		    std::uint32_t side = paint;
		    while (side < texels * (1.0 - kTexelSlack) && side * 2 <= kMostLaidTexels)
			    side *= 2;

		    bool any = false;
		    std::vector<std::uint8_t> &open = left[index];
		    open.reserve(std::size_t{paint} * paint);
		    for (std::uint32_t row = 0; row < paint; ++row)
			    for (std::uint32_t column = 0; column < paint; ++column)
			    {
				    const glm::dvec2 at{
				        PlaceAlong(column, paint, source.squares),
				        PlaceAlong(row, paint, source.squares)};
				    double most = 0.0;
				    for (const RoadPlace &road :
				         roads.At((CornerOf(tile, squares) + at) * double{source.spacing}))
					    most = std::max(
					        {most, RoadLaid(road, double{source.spacing} / kPaintTexels),
					         ShoulderLaid(road)});
				    any = any || most > 0.0;
				    open.push_back(static_cast<std::uint8_t>(std::lround((1.0 - most) * kByteMost)));
			    }
		    if (any)
			    key = Core::HashCombine(key, Core::Fnv1a64(std::as_bytes(std::span{open})));
		    else
			    open.clear();
		    laid[index] = {side, Core::HashCombine(key, side)};
	    });
	for (std::size_t index = 0; index < tiles.size(); ++index)
	{
		m_laid.emplace(tiles[index], laid[index]);
		if (!left[index].empty())
			m_left.emplace(tiles[index], std::move(left[index]));
	}
}


GroundMaps::~GroundMaps() = default;


GroundMaps::Laid GroundMaps::On(const GridPlace &tile) const
{
	const auto found = m_laid.find(tile);
	return found == m_laid.end() ? Laid{} : found->second;
}


const GroundMaps::Map *GroundMaps::At(MapReach reach, const GridPlace &tile) const
{
	const GridPlace place = reach == MapReach::Whole     ? GridPlace{}
	                        : reach == MapReach::Cluster ? ClusterOf(tile, m_source.tiles)
	                                                     : tile;
	const auto found = m_maps.find({reach, place});
	return found == m_maps.end() || !found->second->hashes.contains(tile) ? nullptr
	                                                                      : found->second.get();
}


std::uint64_t GroundMaps::KeyOf(const Map &map, const GridPlace &tile) const
{
	std::uint64_t key = map.hashes.at(tile);
	for (const double value : {map.from.x, map.from.y, map.texel.x, map.texel.y, m_shows})
		key = Core::HashCombine(key, std::bit_cast<std::uint64_t>(value));
	if (m_kind == MapKind::Normal)
		key = Core::HashCombine(key, map.isGreenDown ? 1 : 0);
	if (map.reach == MapReach::Whole)
		return key;

	// Those beside it: whether they are there, and what they have on the line the tile shares with
	// them.
	const glm::dvec2 near = CornerOf(tile, m_source.squares);
	const glm::dvec2 far = near + static_cast<double>(m_source.squares);
	for (const std::int32_t row : {-1, 0, 1})
		for (const std::int32_t column : {-1, 0, 1})
		{
			const MapPlace beside{map.reach, {map.place.row + row, map.place.column + column}};
			const auto found = m_maps.find(beside);
			const bool there = found != m_maps.end();
			key = Core::HashCombine(key, (m_ground.contains(beside) ? 1 : 0) + (there ? 2 : 0));
			const bool meets = (row == 0 || (row < 0 ? near.y == map.from.y : far.y == map.to.y)) &&
			                   (column == 0 || (column < 0 ? near.x == map.from.x : far.x == map.to.x));
			if (!there || !meets || (row == 0 && column == 0))
				continue;
			const std::array<std::vector<glm::dvec4>, 4> &edges = found->second->edges;
			const std::vector<glm::dvec4> &edge =
			    edges[row != 0 ? (row > 0 ? 0u : 1u) : (column > 0 ? 2u : 3u)];
			const glm::dvec4 &corner = column > 0 ? edge.front() : edge.back();
			key = Core::HashCombine(
			    key,
			    Core::Fnv1a64(
			        std::as_bytes(row != 0 && column != 0 ? std::span{&corner, 1} : std::span{edge})));
		}
	return key;
}


double GroundMaps::Fade(const Map &map, const glm::dvec2 &place) const
{
	const double across = map.to.x - map.from.x;
	double nearest = std::numeric_limits<double>::infinity();
	for (const std::int32_t row : {-1, 0, 1})
		for (const std::int32_t column : {-1, 0, 1})
		{
			const MapPlace beside{map.reach, {map.place.row + row, map.place.column + column}};
			if (m_maps.contains(beside) || !m_ground.contains(beside))
				continue;
			const glm::dvec2 from = map.from + (glm::dvec2{column, row} * across);
			nearest = std::min(nearest, glm::distance(place, glm::clamp(place, from, from + across)));
		}
	const double spacing = m_source.spacing;
	return glm::smoothstep(0.0, std::min(kMapFade, across * spacing / 2.0), nearest * spacing);
}


GroundMaps::Pictures GroundMaps::PicturesOf(const GridPlace &tile) const
{
	Pictures pictures;
	for (const MapReach reach : {MapReach::Whole, MapReach::Cluster, MapReach::Tile})
		if (const Map *pMap = At(reach, tile))
			pictures.laid[static_cast<std::size_t>(reach)] = {pMap, pMap->Hold(m_read)};
	return pictures;
}


GroundMaps::Sample GroundMaps::LaidAt(
    const Pictures &pictures, const GridPlace &tile, const glm::dvec2 &place, double breadth) const
{
	Sample sample;
	for (const auto &[pMap, pPicture] : pictures.laid)
	{
		if (pMap == nullptr)
			continue;
		glm::dvec4 here{0.0};
		const bool across = place.y == pMap->from.y || place.y == pMap->to.y;
		const bool down = place.x == pMap->from.x || place.x == pMap->to.x;
		if (pMap->reach == MapReach::Whole || (!across && !down))
			here = pMap->Mean(*pPicture, place, breadth);
		else
		{
			// On the line, the mean of all that meet there, in an order that is the same from every
			// side.
			const std::int32_t row = pMap->place.row + (across && place.y == pMap->to.y ? 1 : 0);
			const std::int32_t column = pMap->place.column + (down && place.x == pMap->to.x ? 1 : 0);
			double count = 0.0;
			for (std::int32_t above = across ? row - 1 : row; above <= row; ++above)
				for (std::int32_t before = down ? column - 1 : column; before <= column; ++before)
					if (const auto found = m_maps.find({pMap->reach, {above, before}});
					    found != m_maps.end())
					{
						here += found->second->EdgeMean(place, breadth);
						++count;
					}
			here /= count;
		}
		here *= m_shows;
		if (pMap->reach != MapReach::Whole)
			here *= Fade(*pMap, place);
		sample.value = (sample.value * (1.0 - here.a)) + here;
		if (here.a > 0.0)
			sample.pMap = pMap;
	}
	if (const auto left = m_left.find(tile); left != m_left.end())
		sample.value *= Between(
		                    left->second, std::size_t{m_source.squares} * kPaintTexels, 1,
		                    place - CornerOf(tile, m_source.squares)) /
		                kByteMost;
	return sample;
}


std::vector<glm::vec4> GroundMaps::Lay(
    const GridPlace &tile, std::uint32_t side, const Loop &loop) const
{
	const Pictures pictures = PicturesOf(tile);
	const glm::dvec2 corner = CornerOf(tile, m_source.squares);
	const double breadth = static_cast<double>(m_source.squares) / side;
	std::vector<glm::vec4> laid(std::size_t{side} * side);
	loop(
	    side,
	    [&](std::size_t row)
	    {
		    const double down = PlaceAlong(row, side, m_source.squares);
		    for (std::size_t column = 0; column < side; ++column)
			    laid[(row * side) + column] = glm::vec4{
			        LaidAt(
			            pictures, tile,
			            corner + glm::dvec2{PlaceAlong(column, side, m_source.squares), down}, breadth)
			            .value};
	    });
	return laid;
}


void GroundMaps::Judge(
    const GridPlace &tile, const Geometry::TerrainPatch &patch, const TileWeights &weights,
    std::span<const glm::vec3> means) const
{
	const Pictures pictures = PicturesOf(tile);
	const glm::dvec2 corner = CornerOf(tile, m_source.squares);
	for (std::int64_t row = 0; row < m_source.squares; row += kJudgedEvery)
		for (std::int64_t column = 0; column < m_source.squares; column += kJudgedEvery)
		{
			const Sample laid = LaidAt(
			    pictures, tile, corner + glm::dvec2{column, row} + 0.5,
			    static_cast<double>(kJudgedEvery));
			if (laid.value.a <= 0.0)
				continue;
			const glm::dvec3 normal{Geometry::NormalAt(patch, row, column)};
			if (m_kind == MapKind::Normal)
			{
				const glm::dvec3 way = glm::dvec3{laid.value} / laid.value.a;
				const std::array<double, 9> add{
				    1.0,
				    normal.x,
				    normal.z,
				    way.x,
				    way.z,
				    normal.x * normal.x,
				    normal.z * normal.z,
				    normal.x * way.x,
				    normal.z * way.z};
				const std::lock_guard lock{laid.pMap->mutex};
				for (std::size_t sum = 0; sum < add.size(); ++sum)
					laid.pMap->sums[sum] += add[sum];
				if (way.y <= 0.0)
					++laid.pMap->stray;
				continue;
			}
			const glm::dvec3 colour = glm::dvec3{laid.value} / laid.value.a;
			const double light = Luminance(colour);

			// Whether what lies there can be made as light as it.
			double cut = 0.0;
			for (std::size_t material = 0; material < means.size(); ++material)
				if (glm::any(
				        glm::greaterThan(colour, glm::dvec3{means[material]} * double{kMostLaidTint})))
					cut += weights.weights
					           [(static_cast<std::size_t>(
					                 ((row * weights.side) + column) * std::int64_t{kPaintTexels}) *
					             weights.materials) +
					            material] /
					       kByteMost;
			const std::array<double, 10> add{
			    1.0,
			    normal.x,
			    normal.z,
			    light,
			    normal.x * normal.x,
			    normal.z * normal.z,
			    normal.x * normal.z,
			    normal.x * light,
			    normal.z * light,
			    light * light};
			const std::lock_guard lock{laid.pMap->mutex};
			for (std::size_t sum = 0; sum < add.size(); ++sum)
				laid.pMap->sums[sum] += add[sum];
			if (light < kDarkestGround || light > kLightestGround)
				++laid.pMap->stray;
			laid.pMap->cut += cut;
		}
}


std::vector<std::string> GroundMaps::Warnings() const
{
	std::vector<std::string> warnings;
	const auto vary = [](double product, double first, double second, double count)
	{ return (product - (first * second / count)) / count; };
	for (const auto &[place, pMap] : m_maps)
	{
		if (pMap->sums[0] == 0.0)
			continue;
		if (m_kind == MapKind::Normal)
		{
			const auto &[count, x, z, wayX, wayZ, xx, zz, xWay, zWay, none] = pMap->sums;
			if (pMap->stray > kStrayShare * count)
			{
				warnings.push_back(
				    std::format(
				        "{}: over {:.0f}% of it the ground would face down, so it may be no normal map",
				        pMap->file, 100.0 * pMap->stray / count));
				continue;
			}

			// How much the map turns as the ground does, along the axes the ground leans enough along.
			const double leansX = vary(xx, x, x, count);
			const double leansZ = vary(zz, z, z, count);
			const double byX = leansX < kLeastLean ? 0.0 : vary(xWay, x, wayX, count) / leansX;
			const double byZ = leansZ < kLeastLean ? 0.0 : vary(zWay, z, wayZ, count) / leansZ;
			if (byX < -kFollowed)
				warnings.push_back(
				    std::format(
				        "{}: it faces -X where the ground faces +X, so it is mirrored, or its red runs "
				        "the "
				        "other way",
				        pMap->file));
			if (byZ < -kFollowed)
				warnings.push_back(
				    std::format(
				        "{}: its green runs the other way from the ground's slopes: say 'over: "
				        "{{green: "
				        "{}}}' in the terrain's file",
				        pMap->file, pMap->isGreenDown ? "up" : "down"));
			if ((leansX >= kLeastLean || leansZ >= kLeastLean) && std::abs(byX) < kFollowed &&
			    std::abs(byZ) < kFollowed)
				warnings.push_back(
				    std::format(
				        "{}: it does not follow the ground's slopes, which will be lit as if they were "
				        "flat: it has to be the normals of the whole ground, and not of its detail "
				        "alone",
				        pMap->file));
			continue;
		}
		if (pMap->cut > kCutShare * pMap->sums[0])
			warnings.push_back(
			    std::format(
			        "{}: over {:.0f}% of what it covers it is more than {:.0f} times as light as the "
			        "materials there can be made, and is shown darker than it is: paint a lighter one "
			        "under it",
			        pMap->file, 100.0 * pMap->cut / pMap->sums[0], kMostLaidTint));
		const auto &[count, x, z, light, xx, zz, xz, xLight, zLight, lights] = pMap->sums;
		if (pMap->stray > kStrayShare * count)
			warnings.push_back(
			    std::format(
			        "{}: {:.0f}% of it is darker or lighter than ground is, so it may have light in "
			        "it, or not be sRGB",
			        pMap->file, 100.0 * pMap->stray / count));

		// The light that goes by how the ground leans, by least squares.
		const double ofX = vary(xx, x, x, count) + kLeanSlack;
		const double ofZ = vary(zz, z, z, count) + kLeanSlack;
		const double both = vary(xz, x, z, count);
		const double alongX = vary(xLight, x, light, count);
		const double alongZ = vary(zLight, z, light, count);
		const double whole = (ofX * ofZ) - (both * both);
		const double varies = vary(lights, light, light, count);
		if (ofX + ofZ < kLeastLean || varies < kLeastVaried * light * light / (count * count))
			continue;
		const double byX = ((alongX * ofZ) - (alongZ * both)) / whole;
		const double byZ = ((alongZ * ofX) - (alongX * both)) / whole;
		if ((byX * alongX) + (byZ * alongZ) > kBakedShare * varies)
			warnings.push_back(
			    std::format(
			        "{}: it is light where the ground faces one way and dark where it faces the other, "
			        "as if the sun were in it, and the game would light it again",
			        pMap->file));
	}
	for (const auto &[place, pMap] : m_maps)
		for (const bool below : {true, false})
		{
			const auto beside = m_maps.find(
			    {place.reach,
			     {place.place.row + (below ? 1 : 0), place.place.column + (below ? 0 : 1)}});
			if (place.reach == MapReach::Whole || beside == m_maps.end())
				continue;
			double apart = 0.0;
			double light = 0.0;
			for (double along = 0.5; along < pMap->to.x - pMap->from.x; ++along)
			{
				const glm::dvec2 at = below ? glm::dvec2{pMap->from.x + along, pMap->to.y}
				                            : glm::dvec2{pMap->to.x, pMap->from.y + along};
				const glm::dvec4 here{pMap->EdgeMean(at, 1.0)};
				const glm::dvec4 there{beside->second->EdgeMean(at, 1.0)};
				const glm::dvec3 off{here - there};
				const glm::dvec3 both{here + there};
				apart += m_kind == MapKind::Normal ? glm::length(off) : Luminance(glm::abs(off));
				light += (m_kind == MapKind::Normal ? here.a + there.a : Luminance(both)) / 2.0;
			}
			if (apart > kMeetingShare * light)
				warnings.push_back(
				    std::format(
				        "{} and {} are {:.0f}% apart along the line they meet on, which will show: cut "
				        "them from one picture, or let their alpha fade towards it",
				        pMap->file, beside->second->file, 100.0 * apart / light));
		}
	return warnings;
}


} // namespace Jettison::Cook
