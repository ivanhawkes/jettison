#include <jettison/geometry/TextureMap.h>

#include <algorithm>
#include <array>
#include <type_traits>
#include <utility>

#include <jettison/math/Colour.h>

namespace Jettison::Geometry
{
namespace
{
constexpr std::array kMapWords{
    std::string_view{"color"},    std::string_view{"normal"},    std::string_view{"orm"},
    std::string_view{"emissive"}, std::string_view{"height"},    std::string_view{"mask"},
    std::string_view{"mask-b"},   std::string_view{"roughness"}, std::string_view{"metallic"}};

constexpr std::array kColourMapWords{std::string_view{"color"}, std::string_view{"emissive"}};

// What comes before a detail layer's map word, between the asset's name and it.
constexpr std::string_view kDetailInfix = "-detail-";

// An sRGB image's fourth channel, alpha, which is linear.
constexpr int kAlphaChannel = 3;

constexpr float kByteMax = 255.0f;

// The 256 sRGB-encoded bytes as linear values, built once: the box filter reads four of them for
// every channel of every pixel of every level.
const std::array<float, 256> &SrgbTable()
{
	static const std::array<float, 256> table = []
	{
		std::array<float, 256> values{};
		for (std::size_t index = 0; index < values.size(); ++index)
			values[index] = Math::SrgbToLinear(static_cast<float>(index) / kByteMax);
		return values;
	}();
	return table;
}


// The pixels above a pixel at `index` of the level below averages along one axis: its first, and two,
// or three for the last of an odd side.
std::pair<std::uint32_t, std::uint32_t> Footprint(
    std::uint32_t index, std::uint32_t source, std::uint32_t destination)
{
	if (source == 1)
		return {0, 1};
	const std::uint32_t count = (index + 1 == destination && source % 2 == 1) ? 3 : 2;
	return {index * 2, count};
}


// The length along one axis that a pixel of an image shares with a pixel of the smaller one made of it,
// in parts so fine that each is a whole number of them, toSize long and size long: so they add up.
std::uint64_t Covered(
    std::uint64_t above, std::uint64_t below, std::uint64_t size, std::uint64_t toSize)
{
	return std::min((above + 1) * toSize, (below + 1) * size) - std::max(above * toSize, below * size);
}
} // namespace


std::optional<std::string_view> MapWord(std::string_view path)
{
	const std::size_t slash = path.rfind('/');
	const std::string_view name = slash == std::string_view::npos ? path : path.substr(slash + 1);
	const std::string_view stem = name.substr(0, name.find('.'));
	for (const std::string_view word : kMapWords)
	{
		// The word and the hyphen before it, after at least one character of the asset's name.
		if (stem.size() <= word.size() + 1 || !stem.ends_with(word) ||
		    stem[stem.size() - word.size() - 1] != '-')
			continue;
		const std::string_view rest = stem.substr(0, stem.size() - word.size());
		const bool detail = rest.size() > kDetailInfix.size() && rest.ends_with(kDetailInfix);
		const std::size_t start = detail ? rest.size() - kDetailInfix.size() + 1 : rest.size();
		return stem.substr(start);
	}
	return std::nullopt;
}


bool IsColourMap(std::string_view word)
{
	for (const std::string_view colour : kColourMapWords)
		if (word == colour)
			return true;
	return false;
}


template <typename Sample>
std::vector<Sample> HalveImage(
    std::span<const Sample> pixels, std::uint32_t width, std::uint32_t height, int channels, bool srgb)
{
	const std::uint32_t halfWidth = std::max(width / 2, 1u);
	const std::uint32_t halfHeight = std::max(height / 2, 1u);
	const auto stride = static_cast<std::size_t>(channels);
	std::vector<Sample> half(std::size_t{halfWidth} * halfHeight * stride);
	const auto &table = SrgbTable();
	for (std::uint32_t y = 0; y < halfHeight; ++y)
	{
		const auto [firstRow, rows] = Footprint(y, height, halfHeight);
		for (std::uint32_t x = 0; x < halfWidth; ++x)
		{
			const auto [firstColumn, columns] = Footprint(x, width, halfWidth);
			const std::uint32_t count = rows * columns;
			for (int channel = 0; channel < channels; ++channel)
			{
				const bool linear =
				    std::is_same_v<Sample, std::uint8_t> && srgb && channel != kAlphaChannel;
				std::uint32_t sum = 0;
				float linearSum = 0.0f;
				for (std::uint32_t row = firstRow; row < firstRow + rows; ++row)
					for (std::uint32_t column = firstColumn; column < firstColumn + columns; ++column)
					{
						const Sample value = pixels
						    [((std::size_t{row} * width + column) * stride) +
						     static_cast<std::size_t>(channel)];
						sum += value;
						if constexpr (std::is_same_v<Sample, std::uint8_t>)
							if (linear)
								linearSum += table[value];
					}
				half[((std::size_t{y} * halfWidth + x) * stride) + static_cast<std::size_t>(channel)] =
				    linear ? static_cast<Sample>(Math::UnitToByte(
				                 Math::LinearToSrgb(linearSum / static_cast<float>(count))))
				           : static_cast<Sample>((sum + (count / 2)) / count);
			}
		}
	}
	return half;
}


template std::vector<std::uint8_t> HalveImage(
    std::span<const std::uint8_t>, std::uint32_t, std::uint32_t, int, bool);

template std::vector<std::uint16_t> HalveImage(
    std::span<const std::uint16_t>, std::uint32_t, std::uint32_t, int, bool);


std::vector<std::uint8_t> ShrinkImage(
    std::span<const std::uint8_t> pixels, std::uint32_t width, std::uint32_t height,
    std::uint32_t toWidth, std::uint32_t toHeight)
{
	constexpr std::size_t kChannels = 3;
	std::vector<std::uint8_t> shrunk;
	shrunk.reserve(std::size_t{toWidth} * toHeight * kChannels);
	const auto &table = SrgbTable();
	const double area = static_cast<double>(width) * height;
	for (std::uint64_t y = 0; y < toHeight; ++y)
		for (std::uint64_t x = 0; x < toWidth; ++x)
		{
			std::array<double, kChannels> sum{};
			for (std::uint64_t row = y * height / toHeight; row * toHeight < (y + 1) * height; ++row)
				for (std::uint64_t column = x * width / toWidth; column * toWidth < (x + 1) * width;
				     ++column)
				{
					const auto weight = static_cast<double>(
					    Covered(row, y, height, toHeight) * Covered(column, x, width, toWidth));
					for (std::size_t channel = 0; channel < kChannels; ++channel)
						sum[channel] +=
						    weight * table[pixels[(row * width + column) * kChannels + channel]];
				}
			for (const double channel : sum)
				shrunk.push_back(
				    Math::UnitToByte(Math::LinearToSrgb(static_cast<float>(channel / area))));
		}
	return shrunk;
}
} // namespace Jettison::Geometry
