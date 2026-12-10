#include <jettison/app/Fonts.h>

#include <array>
#include <string_view>
#include <utility>

#include <jettison/ui/UiSystem.h>

namespace Jettison::App
{
namespace
{
// RmlUi gives a style no face of a family that lacks its style, so an em with no italic would draw
// as nothing; the last is the fallback face.
constexpr std::array<std::pair<std::string_view, bool>, 4> kUiFonts{{
    {"fonts/Roboto-Medium.ttf", false},
    {"fonts/Roboto-Italic.ttf", false},
    {"fonts/Hack-Regular.ttf", false},
    {"fonts/DroidSans.ttf", true},
}};

// The faces a game or a mod supplies are fallback faces after the engine's; the engine's assets are
// the bottom mount (Mounts.h), so its own fonts there are not read again.
constexpr std::string_view kGameFontDirectory = "fonts";
constexpr std::size_t kFirstGameMount = 1;
} // namespace


std::size_t LoadShellFonts(Ui::UiSystem &ui)
{
	for (const auto &[font, fallback] : kUiFonts)
		ui.LoadFont(font, fallback);
	return ui.LoadFallbackFonts(kGameFontDirectory, kFirstGameMount);
}
} // namespace Jettison::App
