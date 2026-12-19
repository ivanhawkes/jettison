#pragma once

#include <imgui.h>

#include <array>
#include <cstddef>
#include <cstdint>

#include <jettison/devtools/Theme.h>

namespace Jettison::Console
{
struct ConsoleLine;
} // namespace Jettison::Console

namespace Jettison::DevTools
{
// The style's colour roles, named as a Tailwind/shadcn stylesheet names them, so a palette is a
// table of colour and not a scattering of literals, and the same word means the same thing in the
// style, the console's lines and the dev tools' own controls (docs/ui.md, "The dev tools' theme").
// Every role is one of Catppuccin's colours; which one is the palette's business.
enum class Token : std::uint8_t
{
	Background,   // the panel's ground, as bg-background is
	Surface,      // a raised panel, a menu, a title bar: bg-card, bg-popover
	Sunken,       // the code block's ground, where text is read rather than written
	Foreground,   // text-foreground
	Muted,        // text-muted-foreground
	Faint,        // a further step down, for what is there to orient by
	Border,       // border-input, the hairline on a resting control
	BorderStrong, // the hairline a hovered or active control takes
	Subtle,       // bg-secondary, a control's resting ground
	Hover,        // hover:bg-accent
	Primary,      // bg-primary: the one colour a control wears when it is the action
	OnPrimary,    // text-primary-foreground, what sits on Primary and must contrast with it
	Focus,        // ring-ring, the outline a control takes as the keyboard reaches it
	Success,
	Warning,
	Danger,
	Info,
	Accent, // a category, a heading: mauve, the palette's other signature
	Peach,
	Teal,
	Flamingo,
	Pink, // the accents a plot, a drag target or a console category picks
	Count
};

inline constexpr std::size_t kTokenCount = static_cast<std::size_t>(Token::Count);

// One of the palette's colours as the palette publishes it.
struct Rgb
{
	std::uint8_t r{0};
	std::uint8_t g{0};
	std::uint8_t b{0};
};

// The palette's colours, in the order Token names them. Every palette holds every role: the roles
// are not optional, so a variety is a table and not a set of fallbacks.
const std::array<Rgb, kTokenCount> &PaletteTokens(Palette palette);

// The colour a role is on a palette, at an alpha, encoded as the palette publishes it. The style is
// built from it as it is: ImGui packs a vertex colour into 8-bit bytes, which then hold the
// palette's own, and the UI's fragment stage decodes them where the attachment encodes sRGB itself
// (render/src/vulkan/imgui/ImGuiRenderer.cpp), so a hex lands on the frame as written.
ImVec4 PaletteColour(Palette palette, Token token, float alpha);

// A console line's colour, as a log's severity and the line's kind: an echoed command in Primary,
// a refusal in Danger, a warning in Warning, what is only there to orient by in Faint. Total:
// every kind and every severity has a role.
Token LineToken(const Console::ConsoleLine &line);

// A role in the palette last applied: what a view draws with, so the console's lines
// and the style cannot drift apart.
ImVec4 ColourOf(Token token, float alpha = 1.0f);
} // namespace Jettison::DevTools
