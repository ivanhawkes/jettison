#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <jettison/app/AppArguments.h>
#include <jettison/app/DisplaySettings.h>
#include <jettison/render/PathSettings.h>

namespace Jettison::Core
{
class Config;
}
namespace Jettison::Render
{
class IRenderer;
struct RendererOptions;
} // namespace Jettison::Render

namespace Jettison::App
{
// The player's subtitles: which are shown, their size, 1 as the document has it, and how solid what is
// behind them is, from 0 to 1.
struct SubtitleSettings
{
	bool speech{true};
	bool captions{false};
	double size{1.0};
	double backing{1.0};
};

// The player's display settings over the renderer (docs/app-shell.md, "Display settings"): what the
// settings file asks for, what the command line holds over it, and what the renderer made of the two.
class DisplayControl
{
  public:
	// A run whose frames are not the player's to change (the smoke test, a benchmark, a capture, a
	// fixed frame step, --offscreen) reads none of the settings. A value that is none of a setting's is
	// logged, and its default stands.
	DisplayControl(const AppArguments &arguments, const Core::Config &settings);

	// What the renderer is to start with.
	void Fill(Render::RendererOptions &options) const;

	// Once the renderer has started: what it made is what can change without a restart. What it could
	// not give is logged.
	void Started(const Render::IRenderer &renderer);

	std::vector<DisplaySetting> Settings(const Render::IRenderer &renderer) const;

	// Changes the run where it can without a restart, and returns the value as settings.yaml is to
	// keep it. Throws std::invalid_argument, and changes nothing, for a key or a value that is none, or
	// a value this run cannot have, saying why.
	std::string Set(std::string_view key, std::string_view value, Render::IRenderer &renderer);

	// Frames a second at most, 0 for no limit.
	double FrameLimit() const;

	SubtitleSettings Subtitles() const;

	// Whether hair is at its best but for what a shot has. Set does not tell the renderer, for a shot
	// may have it at its best meanwhile: whoever calls it does (Shell::SetCinematicHair).
	bool CinematicHair() const;

	// Whether the clothes of those near the camera hang and swing.
	bool ClothesMove() const;

	// How strongly gamepads shake, from 0 to 1.
	float Rumble() const;

  private:
	// What the command line holds a setting at, or nothing.
	std::optional<std::string> Held(std::string_view key) const;

	// The value the run is to have: the command line's, then the player's, or nothing for the default.
	std::optional<std::string> Asked(std::string_view key) const;

	// The same of a setting whose rule has its default.
	std::string AskedOrStandard(std::string_view key) const;

	std::optional<bool> AskedSwitch(std::string_view key) const;

	// A budget in bytes, 0 for the renderer's default.
	std::uint64_t AskedBytes(std::string_view key) const;

	Render::PathSettings Paths() const;

	AppArguments m_arguments;
	bool m_opacityMicromaps{true};
	bool m_megaGeometry{true};
	std::map<std::string, std::string, std::less<>> m_chosen;

	// The paths the renderer started with.
	Render::RenderPaths m_made;
};
} // namespace Jettison::App
