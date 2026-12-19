#pragma once

#include <cstdint>
#include <span>
#include <string_view>

namespace Jettison::DevTools
{
// The four Catppuccin varieties. Mocha is the default, the one the design is drawn against; the
// console's `dev.palette` and the dev tools' Theme control switch them between the others.
enum class Palette : std::uint8_t
{
	Latte, // the light one, for a projector or a bright room
	Frappe,
	Macchiato,
	Mocha
};

// What the theme is set to. The console binds these as `dev.*` variables and the dev tools' own
// controls write the same fields, so the mouse and the console cannot disagree; the shell applies
// them (ApplyThemeIfChanged), which is how a change takes effect mid-run.
struct ThemeSettings
{
	Palette palette{Palette::Mocha};

	// 1 is the design's body text of 16 px, Tailwind's text-base; the spacing and the radii are
	// set against that and scale with it. Applying it keeps it inside the band a style survives
	// (0.25 to 4), which the console's variable cannot be trusted to respect.
	float uiScale{1.0f};

	// The console's lines in a mono face, as a code block is, rather than the UI face.
	bool consoleMono{true};

	bool operator==(const ThemeSettings &other) const = default;
};

// Registers Palette and ThemeSettings with Reflect, so the console can read and set them by name.
// Idempotent, and needed before Console::BindVariables sees a ThemeSettings.
void RegisterThemeTypes();

std::string_view PaletteName(Palette palette);

// In the order the dev tools' control lists them: the darkest first, so switching one step down
// is one press of the control.
std::span<const Palette> PaletteVariants();

// Applies the theme to the current ImGui context, over its dark style, when the style is not what the
// settings ask for, which is how a console variable
// takes effect: true when this call applied one. The style is read, not remembered by the address
// of the context it belongs to, which a new context reuses. Main thread only.
bool ApplyThemeIfChanged(const ThemeSettings &settings);
} // namespace Jettison::DevTools
