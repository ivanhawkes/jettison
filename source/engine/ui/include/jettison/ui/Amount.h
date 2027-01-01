#pragma once

#include <span>
#include <string_view>

#include <entt/entt.hpp>

namespace Jettison::Ui
{
// A value with the least and the most it may be, for a document to show as a part of them
// (docs/ui.md, "What a game publishes"): {{health.now}}, health.most, and health.share, 0 at the least
// and 1 at the most, which is worked out as it is read.
struct Amount
{
	double now{0.0};
	double least{0.0};
	double most{0.0};

	bool operator==(const Amount &) const = default;
};

// A wait, by when it began and when it ends on the game's clock (UiSystem::SetGameTime): told once, and
// a document has dash.left, the seconds left, and dash.share, 1 as it begins and 0 as it ends, move by
// themselves. One that has ended, or that never was, has nothing left.
struct Wait
{
	double began{0.0};
	double ends{0.0};

	bool operator==(const Wait &) const = default;
};

// The text field that a list's row is known by, whatever its place: {{abilities.dash.wait.left}}.
inline constexpr std::string_view kRowName = "id";

// What a document reads of a type beside its fields: none but for the two above.
struct WorkedOut
{
	std::string_view name;
	double (*of)(const void *pValue, double gameSeconds);
};

std::span<const WorkedOut> WorkedOutOf(const entt::meta_type &type);

// Registers the two with Reflect, as Ui.Amount and Ui.Wait: before a type that holds one is bound.
// Published and UiSystem do as they are made.
void RegisterAmountTypes();
} // namespace Jettison::Ui
