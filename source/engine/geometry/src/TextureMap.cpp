#include <jettison/geometry/TextureMap.h>

#include <array>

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
} // namespace Jettison::Geometry
