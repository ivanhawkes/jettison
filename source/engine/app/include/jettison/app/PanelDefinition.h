#pragma once

#include <cstdint>
#include <string>
#include <string_view>

namespace Jettison::App
{
// Where a mod's panels with no code are defined, apart from the world's definitions, so that a mod for
// the client alone may have them (docs/ui.md, "A HUD mod with no code").
inline constexpr std::string_view kPanelDirectory = "ui/panels";
inline constexpr std::uint32_t kPanelVersion = 1;

struct PanelDefinition
{
	// Of the mod's own.
	std::string document;

	// A place the game gives mods (App::Shell::GiveModsPlace), or nothing for the HUD.
	std::string place;
};

void RegisterPanelTypes();
} // namespace Jettison::App
