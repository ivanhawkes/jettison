#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace Jettison::App
{
// The display settings a player has (Shell::DisplaySettings), by their keys in settings.yaml, for a
// game that sets one by name, as a preset does. A switch is "true" or "false"; vsync "on", "mailbox"
// or "off" (Render::Vsync); a limit is in frames a second, "0" for none; a budget in MiB; a size or a
// backing in percent.
inline constexpr std::string_view kVsyncKey = "render.vsync";
inline constexpr std::string_view kFrameLimitKey = "render.frameLimit";
inline constexpr std::string_view kFullscreenKey = "render.fullscreen";
inline constexpr std::string_view kRayTracingKey = "render.rayTracing";
inline constexpr std::string_view kRayShadowsKey = "render.rayShadows";
inline constexpr std::string_view kRayOcclusionKey = "render.rayOcclusion";
inline constexpr std::string_view kRayReflectionsKey = "render.rayReflections";
inline constexpr std::string_view kSoftShadowsKey = "render.softShadows";
inline constexpr std::string_view kGlossyReflectionsKey = "render.glossyReflections";
inline constexpr std::string_view kCinematicHairKey = "render.cinematicHair";
inline constexpr std::string_view kFineOcclusionKey = "render.fineOcclusion";
inline constexpr std::string_view kFineSmokeKey = "render.fineSmoke";
inline constexpr std::string_view kFineWaterKey = "render.fineWater";
inline constexpr std::string_view kMotionBlurKey = "render.motionBlur";
inline constexpr std::string_view kClothesKey = "render.clothes";
inline constexpr std::string_view kPlantsKey = "render.plants";
inline constexpr std::string_view kProbeUpdatesKey = "render.probeUpdates";
inline constexpr std::string_view kLightShaftsKey = "render.lightShafts";
inline constexpr std::string_view kReduceFlashingKey = "render.reduceFlashing";
inline constexpr std::string_view kMeshletsKey = "render.meshlets";
inline constexpr std::string_view kSmoothUiKey = "render.smoothUi";
inline constexpr std::string_view kGeometryBudgetKey = "render.geometryBudget";
inline constexpr std::string_view kTextureBudgetKey = "render.textureBudget";

// Of the subtitles (docs/ui.md, "Subtitles"): speech in words, sounds named, how large, and how solid
// what is behind them. Listed for a game whose content has the document that shows them.
inline constexpr std::string_view kSubtitlesKey = "ui.subtitles";
inline constexpr std::string_view kCaptionsKey = "ui.captions";
inline constexpr std::string_view kSubtitleSizeKey = "ui.subtitleSize";
inline constexpr std::string_view kSubtitleBackingKey = "ui.subtitleBacking";

// How strongly the player's gamepad shakes, in percent, 0 for not at all (docs/ui.md, "Rumble"). Listed
// for a game whose content has shakes.
inline constexpr std::string_view kRumbleKey = "pad.rumble";

// Why a run is not in a value, as the key of its words in the engine's string tables
// (strings/<language>/display.yaml), which a game may word again: the device lacks what it needs; the
// device is a CPU, too slow for it; it is drawn on ray tracing, or on ray-traced shadows or
// reflections, which is off; the display has no such mode; the run has no display; it is more memory
// than the device has; the command line holds the setting for this run; or it takes a restart.
inline constexpr std::string_view kWhyDevice = "display.why.device";
inline constexpr std::string_view kWhyCpu = "display.why.cpu";
inline constexpr std::string_view kWhyRayTracing = "display.why.ray_tracing";
inline constexpr std::string_view kWhyRayShadows = "display.why.ray_shadows";
inline constexpr std::string_view kWhyRayReflections = "display.why.ray_reflections";
inline constexpr std::string_view kWhySurface = "display.why.surface";
inline constexpr std::string_view kWhyNoDisplay = "display.why.no_display";
inline constexpr std::string_view kWhyMemory = "display.why.memory";
inline constexpr std::string_view kWhyCommandLine = "display.why.command_line";
inline constexpr std::string_view kWhyRestart = "display.why.restart";

struct DisplayChoice
{
	std::string value;

	// The key of its words, which take the value as {0} ("{0} MiB").
	std::string text;

	// Why this run cannot have it, one of the reasons above; empty where it can.
	std::string why;

	// The same in the log's English, naming what the device lacks; empty where there is no more to say.
	std::string detail;
};

struct DisplaySetting
{
	std::string key;

	// The key of its name's words.
	std::string name;

	// What the player chose, or the default; always among the choices.
	std::string value;

	// What this run draws with, and why that is not the value: empty where they are the same.
	std::string current;
	std::string why;

	// Whether a change waits for the next start.
	bool restart{false};

	// What to offer, in order. A number may be set to any between least and most too, which are 0 for
	// a setting of its choices alone.
	std::vector<DisplayChoice> choices;
	double least{0.0};
	double most{0.0};
};
} // namespace Jettison::App
