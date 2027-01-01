#include "Shapes.h"

#include <RmlUi/Core/DataModelHandle.h>
#include <RmlUi/Core/Log.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <format>
#include <optional>
#include <string>

namespace Jettison::Ui::Detail
{
namespace
{
constexpr double kCircle = 360.0;


// The numbers from the one at first on; none where there are fewer, or one is not a number.
template <std::size_t Count>
std::optional<std::array<double, Count>> Numbers(const Rml::VariantList &arguments, std::size_t first)
{
	std::array<double, Count> numbers{};
	if (arguments.size() < first + Count)
		return std::nullopt;
	for (std::size_t each = 0; each < Count; ++each)
		if (!arguments[first + each].GetInto(numbers[each]) || !std::isfinite(numbers[each]))
			return std::nullopt;
	return numbers;
}


Rml::Variant Refused(const char *how)
{
	Rml::Log::Message(Rml::Log::LT_WARNING, "It is written %s", how);
	return {};
}


// A mask image that shows a share of the arc from one angle to another, about a centre.
Rml::Variant Arc(const Rml::VariantList &arguments)
{
	const auto given = Numbers<3>(arguments, 0);
	const auto centre = Numbers<2>(arguments, 3);
	if (!given || (arguments.size() != 3 && (!centre || arguments.size() != 5)))
		return Refused(
		    "share | arc(from, to), in degrees clockwise from the top, or share | arc(from, to, x, y) "
		    "with the centre in percent of the element");
	const auto [share, from, to] = *given;
	const auto [x, y] = centre.value_or(std::array{50.0, 50.0});
	const double shown = std::clamp(share, 0.0, 1.0) * std::clamp(to - from, -kCircle, kCircle);
	const std::string about = std::format(
	    "conic-gradient(from {:.3f}deg at {:.3f}% {:.3f}%, ", std::min(from, from + shown), x, y);
	if (shown == 0.0)
		return Rml::Variant{about + "#fff0, #fff0)"};
	return Rml::Variant{
	    about + std::format("#ffff 0deg, #ffff {0:.3f}deg, #fff0 {0:.3f}deg)", std::abs(shown))};
}


// A decorator that covers a share of the element, the last of the circle clockwise from its top.
Rml::Variant Sweep(const Rml::VariantList &arguments)
{
	const auto share = Numbers<1>(arguments, 0);
	if (!share || arguments.size() != 2)
		return Refused("share | sweep(colour), as dash.share | sweep('#000a')");
	if (share->front() <= 0.0)
		return Rml::Variant{Rml::String{"none"}};
	return Rml::Variant{std::format(
	    "conic-gradient(#0000 0deg, #0000 {0:.3f}deg, {1} {0:.3f}deg)",
	    (1.0 - std::min(share->front(), 1.0)) * kCircle, arguments[1].Get<Rml::String>())};
}


// A transform to the place of one of a number of elements, spaced evenly along an arc, each upright.
Rml::Variant Along(const Rml::VariantList &arguments)
{
	const auto given = Numbers<5>(arguments, 0);
	if (!given || arguments.size() != 5)
		return Refused(
		    "place | along(how many, from, to, radius), as i | along(abilities.size, 210, 330, 120)");
	const auto [place, count, from, to, radius] = *given;
	const double angle = from + (to - from) * (count > 1.0 ? place / (count - 1.0) : 0.5);
	return Rml::Variant{std::format(
	    "rotate({0:.3f}deg) translateY({1:.3f}dp) rotate({2:.3f}deg)", angle, -radius, -angle)};
}
} // namespace


void AddShapes(Rml::Context &context)
{
	// RmlUi gives a context's functions out by way of a model, and keeps them when it goes.
	constexpr const char *kModel = "shapes";
	Rml::DataModelConstructor model = context.CreateDataModel(kModel);
	model.RegisterTransformFunc("arc", Arc);
	model.RegisterTransformFunc("sweep", Sweep);
	model.RegisterTransformFunc("along", Along);
	context.RemoveDataModel(kModel);
}
} // namespace Jettison::Ui::Detail
