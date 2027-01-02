#include "DisplayControl.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
#include <set>
#include <span>
#include <stdexcept>
#include <utility>

#include <jettison/core/Bytes.h>
#include <jettison/core/Config.h>
#include <jettison/core/Log.h>
#include <jettison/core/Text.h>
#include <jettison/render/GeometryBudget.h>
#include <jettison/render/IRenderer.h>
#include <jettison/render/Texture.h>

namespace Jettison::App
{
namespace
{
constexpr Core::Category kDisplay{"display"};

// Clusters on the ray tracing path's structures, which nothing traces yet: a setting of the file's
// alone, since a player's switch over it would do nothing.
constexpr std::string_view kMegaGeometryKey = "render.megaGeometry";

// The file's alone too: the picture is the same either way, so a player has nothing to choose.
constexpr std::string_view kOpacityMicromapsKey = "render.opacityMicromaps";

// What the subtitles' and the captions' settings begin with.
constexpr std::string_view kWordsKeys = "ui.";

constexpr std::string_view kOn = "true";
constexpr std::string_view kOnByName = "on";
constexpr std::string_view kShaftsOff = "off";
constexpr std::string_view kOff = "false";
constexpr std::string_view kNoLimit = "0";

// The slowest limit a game is still playable at, and the fastest, a millisecond a frame, near what a
// sleep can keep.
constexpr double kLeastFrameLimit = 30.0;
constexpr double kMostFrameLimit = 1000.0;

// The refresh rates displays are sold at, and none.
constexpr std::array kFrameLimits{0.0, 30.0, 60.0, 90.0, 120.0, 144.0, 165.0, 240.0};

// The page pool's eighth of this holds the benchmark scene's pages (docs/rendering.md, "The geometry
// budget"), and an eighth of 16 MiB does not. The command line's budgets go lower, for a test.
constexpr double kLeastBudgetMiB = 64.0;
constexpr std::array kGeometryBudgets{512.0, 1024.0, 2048.0, 4096.0};
constexpr std::array kTextureBudgets{1024.0, 2048.0, 4096.0, 8192.0};

// In percent, each of the document's own size and of a solid backing.
constexpr double kWhole = 100.0;
constexpr double kLeastSubtitleSize = 50.0;
constexpr double kMostSubtitleSize = 200.0;
constexpr std::array kSubtitleSizes{75.0, 100.0, 125.0, 150.0, 200.0};
constexpr std::array kSubtitleBackings{0.0, 25.0, 50.0, 75.0, 100.0};
constexpr std::array kRumbles{0.0, 25.0, 50.0, 75.0, 100.0};

constexpr std::array<std::pair<std::string_view, Render::Vsync>, 3> kVsyncNames{
    {{"on", Render::Vsync::On}, {"mailbox", Render::Vsync::Mailbox}, {"off", Render::Vsync::Off}}};

enum class Kind : std::uint8_t
{
	Switch,
	Vsync,
	Glossy,
	Plants,
	Probes,
	Shafts,
	Number
};

struct Rule
{
	std::string_view key;
	std::string_view name;
	Kind kind{Kind::Switch};

	// A number's steps to offer, and the key of their words.
	std::span<const double> steps{};
	std::string_view text{};
	double least{0.0};
	double most{0.0};

	// A render path's state, and where PathSettings has it.
	Render::PathState Render::RenderPaths::*path{nullptr};

	// The default of one the run always has as it is asked for.
	std::string_view standard{};
};

// In the order a screen lists them: how frames reach the display, what is drawn, what it may hold.
constexpr std::array kRules{
    Rule{.key = kFullscreenKey, .name = "display.setting.fullscreen"},
    Rule{.key = kVsyncKey, .name = "display.setting.vsync", .kind = Kind::Vsync},
    Rule{
        .key = kFrameLimitKey,
        .name = "display.setting.frame_limit",
        .kind = Kind::Number,
        .steps = kFrameLimits,
        .text = "display.value.frames",
        .least = kLeastFrameLimit,
        .most = kMostFrameLimit},
    Rule{
        .key = kRayTracingKey,
        .name = "display.setting.ray_tracing",
        .path = &Render::RenderPaths::rayTracing},
    Rule{
        .key = kRayShadowsKey,
        .name = "display.setting.ray_shadows",
        .path = &Render::RenderPaths::rayShadows},
    Rule{
        .key = kRayOcclusionKey,
        .name = "display.setting.ray_occlusion",
        .path = &Render::RenderPaths::rayOcclusion},
    Rule{
        .key = kRayReflectionsKey,
        .name = "display.setting.ray_reflections",
        .path = &Render::RenderPaths::rayReflections},
    Rule{
        .key = kSoftShadowsKey,
        .name = "display.setting.soft_shadows",
        .path = &Render::RenderPaths::softShadows},
    Rule{
        .key = kGlossyReflectionsKey,
        .name = "display.setting.glossy_reflections",
        .kind = Kind::Glossy,
        .path = &Render::RenderPaths::glossyReflections},
    Rule{.key = kFineOcclusionKey, .name = "display.setting.fine_occlusion", .standard = kOff},
    Rule{.key = kCinematicHairKey, .name = "display.setting.cinematic_hair", .standard = kOff},
    Rule{.key = kFineSmokeKey, .name = "display.setting.fine_smoke", .standard = kOff},
    Rule{.key = kFineWaterKey, .name = "display.setting.fine_water", .standard = kOff},
    Rule{.key = kMotionBlurKey, .name = "display.setting.motion_blur", .standard = kOff},
    Rule{.key = kClothesKey, .name = "display.setting.clothes", .standard = kOn},
    Rule{
        .key = kPlantsKey,
        .name = "display.setting.plants",
        .kind = Kind::Plants,
        .standard = kOnByName},
    Rule{
        .key = kProbeUpdatesKey,
        .name = "display.setting.probe_updates",
        .kind = Kind::Probes,
        .standard = kOnByName},
    Rule{
        .key = kLightShaftsKey,
        .name = "display.setting.light_shafts",
        .kind = Kind::Shafts,
        .standard = kShaftsOff},
    Rule{.key = kReduceFlashingKey, .name = "display.setting.reduce_flashing", .standard = kOff},
    Rule{
        .key = kMeshletsKey,
        .name = "display.setting.meshlets",
        .path = &Render::RenderPaths::meshlets},
    Rule{
        .key = kSmoothUiKey,
        .name = "display.setting.smooth_ui",
        .path = &Render::RenderPaths::smoothUi},
    Rule{
        .key = kGeometryBudgetKey,
        .name = "display.setting.geometry_budget",
        .kind = Kind::Number,
        .steps = kGeometryBudgets,
        .text = "display.value.mebibytes",
        .least = kLeastBudgetMiB,
        .most = kMaxBudgetMiB},
    Rule{
        .key = kTextureBudgetKey,
        .name = "display.setting.texture_budget",
        .kind = Kind::Number,
        .steps = kTextureBudgets,
        .text = "display.value.mebibytes",
        .least = kLeastBudgetMiB,
        .most = kMaxBudgetMiB},
    Rule{.key = kSubtitlesKey, .name = "display.setting.subtitles", .standard = kOn},
    Rule{.key = kCaptionsKey, .name = "display.setting.captions", .standard = kOff},
    Rule{
        .key = kSubtitleSizeKey,
        .name = "display.setting.subtitle_size",
        .kind = Kind::Number,
        .steps = kSubtitleSizes,
        .text = "display.value.percent",
        .least = kLeastSubtitleSize,
        .most = kMostSubtitleSize,
        .standard = "100"},
    Rule{
        .key = kSubtitleBackingKey,
        .name = "display.setting.subtitle_backing",
        .kind = Kind::Number,
        .steps = kSubtitleBackings,
        .text = "display.value.percent",
        .least = 0.0,
        .most = kWhole,
        .standard = "75"},
    Rule{
        .key = kRumbleKey,
        .name = "display.setting.rumble",
        .kind = Kind::Number,
        .steps = kRumbles,
        .text = "display.value.percent",
        .least = 0.0,
        .most = kWhole,
        .standard = "100"}};


std::string NumberText(double value)
{
	return std::format("{}", value);
}


std::string SwitchText(bool value)
{
	return std::string{value ? kOn : kOff};
}


// The name of a value, and the value of a name or nothing, of a table of the two.
template <typename Value, std::size_t Count>
std::string NameOf(const std::array<std::pair<std::string_view, Value>, Count> &names, Value value)
{
	return std::string{
	    std::ranges::find(names, value, &std::pair<std::string_view, Value>::second)->first};
}


template <typename Value, std::size_t Count>
std::optional<Value> Named(
    const std::array<std::pair<std::string_view, Value>, Count> &names, std::string_view name)
{
	const auto found = std::ranges::find(names, name, &std::pair<std::string_view, Value>::first);
	return found != names.end() ? std::optional{found->second} : std::nullopt;
}


// A value as the settings keep it, or nothing for one that is none of the setting's: the one rule for
// the file and for Set.
std::optional<std::string> Read(const Rule &rule, std::string_view text)
{
	switch (rule.kind)
	{
		case Kind::Switch:
		{
			const std::optional<bool> on = Core::ParseSwitch(text);
			return on ? std::optional{SwitchText(*on)} : std::nullopt;
		}
		case Kind::Vsync:
			return Named(kVsyncNames, text) ? std::optional{std::string{text}} : std::nullopt;
		case Kind::Glossy:
			return Named(Render::kGlossyReflectionsNames, text) ? std::optional{std::string{text}}
			                                                    : std::nullopt;
		case Kind::Plants:
			return Named(Render::kPlantDetailNames, text) ? std::optional{std::string{text}}
			                                              : std::nullopt;
		case Kind::Probes:
			return Named(Render::kProbeUpdatesNames, text) ? std::optional{std::string{text}}
			                                               : std::nullopt;
		case Kind::Shafts:
			return Named(Render::kLightShaftsNames, text) ? std::optional{std::string{text}}
			                                              : std::nullopt;
		case Kind::Number:
		{
			const std::optional<double> number = Core::ParseNumber<double>(text);
			const bool none = rule.key == kFrameLimitKey && number == 0.0;

			// Written so NaN is out of range too.
			const bool within = number && *number >= rule.least && *number <= rule.most;
			return none || within ? std::optional{NumberText(none ? 0.0 : *number)} : std::nullopt;
		}
	}
	return std::nullopt;
}


double MiB(std::uint64_t bytes)
{
	return static_cast<double>(bytes) / static_cast<double>(Core::kMebibyte);
}


std::uint64_t Bytes(double mebibytes)
{
	return static_cast<std::uint64_t>(mebibytes * static_cast<double>(Core::kMebibyte));
}


// The settings with a path asked for, as the player choosing it would leave them: a ray part's on is
// the renderer's own choice (Paths).
Render::PathSettings Asking(Render::PathSettings settings, std::string_view key)
{
	const auto on = [](std::optional<bool> &part)
	{
		if (part == false)
			part.reset();
	};
	if (key == kMeshletsKey)
		settings.meshlets = true;
	else if (key == kSmoothUiKey)
		on(settings.smoothUi);
	else if (key == kRayTracingKey)
		settings.rayTracing = true;
	else if (key == kRayShadowsKey)
		on(settings.rayShadows);
	else if (key == kRayOcclusionKey)
		on(settings.rayOcclusion);
	else if (key == kRayReflectionsKey)
		on(settings.rayReflections);
	else if (key == kSoftShadowsKey)
		settings.softShadows = true;
	else if (key == kGlossyReflectionsKey)
		settings.glossyReflections = Render::GlossyReflections::On;
	return settings;
}


std::string_view WhyOff(Render::PathOff off)
{
	switch (off)
	{
		case Render::PathOff::None:
		case Render::PathOff::Switched: return {};
		case Render::PathOff::Cpu: return kWhyCpu;
		case Render::PathOff::Device: return kWhyDevice;
		case Render::PathOff::RayTracing: return kWhyRayTracing;
		case Render::PathOff::RayShadows: return kWhyRayShadows;
		case Render::PathOff::RayReflections: return kWhyRayReflections;
	}
	return {};
}


// Whether the run's frames are to be the same whatever the player's settings.
bool IsHeldRun(const AppArguments &arguments)
{
	return arguments.smokeTest || arguments.offscreen || arguments.benchmarkFrames != 0 ||
	       arguments.frameStep > 0.0 || !arguments.screenshotPath.empty();
}
} // namespace


DisplayControl::DisplayControl(const AppArguments &arguments, const Core::Config &settings)
    : m_arguments{arguments}
{
	const bool held = IsHeldRun(arguments);
	if (held && !arguments.record)
		return;
	if (!held)
	{
		m_opacityMicromaps = settings.GetBool(kOpacityMicromapsKey).value_or(true);
		m_megaGeometry = settings.GetBool(kMegaGeometryKey).value_or(true);
	}
	for (const Rule &rule : kRules)
	{
		// A recording has its words as the player has them, and the rest as every held run has it.
		if (held && !rule.key.starts_with(kWordsKeys))
			continue;
		const std::optional<std::string> text = settings.GetString(rule.key);
		if (!text)
			continue;
		if (std::optional<std::string> value = Read(rule, *text))
			m_chosen.emplace(rule.key, std::move(*value));
		else
			Core::Log(
			    Core::Severity::Warning, kDisplay,
			    "The settings' {} '{}' is not one; its default stands", rule.key, *text);
	}
}


std::optional<std::string> DisplayControl::Held(std::string_view key) const
{
	const auto off = [](bool flagged)
	{ return flagged ? std::optional{std::string{kOff}} : std::nullopt; };
	const auto either = [](const std::optional<bool> &flagged)
	{ return flagged ? std::optional{SwitchText(*flagged)} : std::nullopt; };
	const auto budget = [](double mebibytes)
	{ return mebibytes > 0.0 ? std::optional{NumberText(mebibytes)} : std::nullopt; };
	if (key == kMeshletsKey)
		return off(m_arguments.noMeshlets);
	if (key == kRayTracingKey)
		return off(m_arguments.noRayTracing);
	if (key == kRayShadowsKey)
		return either(m_arguments.rayShadows);
	if (key == kRayOcclusionKey)
		return either(m_arguments.rayOcclusion);
	if (key == kRayReflectionsKey)
		return either(m_arguments.rayReflections);
	if (key == kSoftShadowsKey)
		return either(m_arguments.softShadows);
	if (key == kSmoothUiKey)
		return either(m_arguments.smoothUi);
	if (key == kGlossyReflectionsKey)
		return m_arguments.glossyReflections
		           ? std::optional{NameOf(
		                 Render::kGlossyReflectionsNames, *m_arguments.glossyReflections)}
		           : std::nullopt;
	if (key == kFineOcclusionKey)
		return either(m_arguments.fineOcclusion);
	if (key == kCinematicHairKey)
		return either(m_arguments.cinematicHair);
	if (key == kFineSmokeKey)
		return either(m_arguments.fineSmoke);
	if (key == kFineWaterKey)
		return either(m_arguments.fineWater);
	if (key == kMotionBlurKey)
		return either(m_arguments.motionBlur);
	if (key == kPlantsKey)
		return m_arguments.plants
		           ? std::optional{NameOf(Render::kPlantDetailNames, *m_arguments.plants)}
		           : std::nullopt;
	if (key == kProbeUpdatesKey)
		return m_arguments.probeUpdates
		           ? std::optional{NameOf(Render::kProbeUpdatesNames, *m_arguments.probeUpdates)}
		           : std::nullopt;
	if (key == kLightShaftsKey)
		return m_arguments.lightShafts
		           ? std::optional{NameOf(Render::kLightShaftsNames, *m_arguments.lightShafts)}
		           : std::nullopt;
	if (key == kGeometryBudgetKey)
		return budget(m_arguments.geometryBudgetMiB);
	if (key == kTextureBudgetKey)
		return budget(m_arguments.textureBudgetMiB);

	// A window of a size asked for is a window.
	if (key == kFullscreenKey)
		return off(m_arguments.windowWidth.has_value());
	return std::nullopt;
}


std::optional<std::string> DisplayControl::Asked(std::string_view key) const
{
	if (std::optional<std::string> held = Held(key))
		return held;
	const auto found = m_chosen.find(key);
	return found != m_chosen.end() ? std::optional{found->second} : std::nullopt;
}


std::string DisplayControl::AskedOrStandard(std::string_view key) const
{
	return Asked(key).value_or(std::string{std::ranges::find(kRules, key, &Rule::key)->standard});
}


std::optional<bool> DisplayControl::AskedSwitch(std::string_view key) const
{
	const std::optional<std::string> asked = Asked(key);
	return asked ? std::optional{*asked == kOn} : std::nullopt;
}


std::uint64_t DisplayControl::AskedBytes(std::string_view key) const
{
	const std::optional<std::string> asked = Asked(key);
	return asked ? std::max<std::uint64_t>(Bytes(*Core::ParseNumber<double>(*asked)), 1) : 0;
}


Render::PathSettings DisplayControl::Paths() const
{
	// A part of ray tracing kept on, or the UI's smooth edges, may be from a run on a graphics card,
	// where it is on without a word: so it is none here, and only the command line's asks a CPU device
	// for it.
	const auto part = [this](std::string_view key)
	{
		const std::optional<bool> asked = AskedSwitch(key);
		return asked == true && !Held(key) ? std::nullopt : asked;
	};
	Render::PathSettings paths;
	paths.meshlets = AskedSwitch(kMeshletsKey).value_or(true);
	paths.rayTracing = AskedSwitch(kRayTracingKey).value_or(true);
	paths.opacityMicromaps = !m_arguments.noOpacityMicromaps && m_opacityMicromaps;
	paths.megaGeometry = !m_arguments.noMegaGeometry && m_megaGeometry;
	paths.rayShadows = part(kRayShadowsKey);
	paths.rayOcclusion = part(kRayOcclusionKey);
	paths.rayReflections = part(kRayReflectionsKey);
	paths.softShadows = AskedSwitch(kSoftShadowsKey).value_or(false);
	if (const std::optional<std::string> glossy = Asked(kGlossyReflectionsKey))
		paths.glossyReflections = *Named(Render::kGlossyReflectionsNames, *glossy);
	paths.smoothUi = part(kSmoothUiKey);
	paths.uiStencil = m_arguments.uiStencil;
	return paths;
}


void DisplayControl::Fill(Render::RendererOptions &options) const
{
	options.paths = Paths();
	options.geometryBudget = AskedBytes(kGeometryBudgetKey);
	options.textureBudget = AskedBytes(kTextureBudgetKey);
	options.fullscreen = AskedSwitch(kFullscreenKey).value_or(false);
	if (const std::optional<std::string> vsync = Asked(kVsyncKey))
		options.vsync = Named(kVsyncNames, *vsync);
	options.fineOcclusion = AskedSwitch(kFineOcclusionKey).value_or(false);
	options.cinematicHair = CinematicHair();
	options.fineSmoke = AskedSwitch(kFineSmokeKey).value_or(false);
	options.fineWater = AskedSwitch(kFineWaterKey).value_or(false);
	options.motionBlur = AskedSwitch(kMotionBlurKey).value_or(false);
	options.plants =
	    *Named(Render::kPlantDetailNames, Asked(kPlantsKey).value_or(std::string{kOnByName}));
	options.probeUpdates =
	    *Named(Render::kProbeUpdatesNames, Asked(kProbeUpdatesKey).value_or(std::string{kOnByName}));
	options.lightShafts =
	    *Named(Render::kLightShaftsNames, Asked(kLightShaftsKey).value_or(std::string{kShaftsOff}));
	options.reduceFlashing = AskedSwitch(kReduceFlashingKey).value_or(false);
}


void DisplayControl::Started(const Render::IRenderer &renderer)
{
	m_made = renderer.Paths();
	for (const DisplaySetting &setting : Settings(renderer))
		if (!setting.why.empty())
			Core::Log(
			    Core::Severity::Info, kDisplay, "{} is set to {}, and this run has {}: {}", setting.key,
			    setting.value, setting.current, setting.why);
}


double DisplayControl::FrameLimit() const
{
	const std::optional<std::string> limit = Asked(kFrameLimitKey);
	return limit ? *Core::ParseNumber<double>(*limit) : 0.0;
}


SubtitleSettings DisplayControl::Subtitles() const
{
	return {
	    AskedOrStandard(kSubtitlesKey) == kOn, AskedOrStandard(kCaptionsKey) == kOn,
	    *Core::ParseNumber<double>(AskedOrStandard(kSubtitleSizeKey)) / kWhole,
	    *Core::ParseNumber<double>(AskedOrStandard(kSubtitleBackingKey)) / kWhole};
}


bool DisplayControl::CinematicHair() const
{
	return AskedOrStandard(kCinematicHairKey) == kOn;
}


bool DisplayControl::ClothesMove() const
{
	return AskedOrStandard(kClothesKey) == kOn;
}


float DisplayControl::Rumble() const
{
	return static_cast<float>(*Core::ParseNumber<double>(AskedOrStandard(kRumbleKey)) / kWhole);
}


std::vector<DisplaySetting> DisplayControl::Settings(const Render::IRenderer &renderer) const
{
	const Render::PathSettings asked = Paths();
	const Render::RenderPaths standard = renderer.PathsFor(asked);
	const Render::RenderPaths drawn = renderer.Paths();
	const Render::DisplayState state = renderer.GetDisplayState();
	std::vector<DisplaySetting> settings;
	for (const Rule &rule : kRules)
	{
		DisplaySetting &setting = settings.emplace_back();
		setting.key = rule.key;
		setting.name = rule.name;
		setting.least = rule.least;
		setting.most = rule.most;
		const bool held = Held(rule.key).has_value();
		setting.restart = held && rule.key != kFullscreenKey;

		// What the run has, then the value where the player has not chosen one.
		std::string otherwise;
		if (rule.path != nullptr)
		{
			setting.current = SwitchText((drawn.*rule.path).enabled);
			otherwise = SwitchText((standard.*rule.path).enabled);
			if (rule.key == kMeshletsKey || rule.key == kSmoothUiKey || !(m_made.*rule.path).enabled)
				setting.restart = true;
			const Render::PathState on = renderer.PathsFor(Asking(asked, rule.key)).*rule.path;
			setting.choices = {
			    {std::string{kOn}, "display.value.on", std::string{WhyOff(on.off)}, on.why},
			    {std::string{kOff}, "display.value.off", {}, {}}};
			if (rule.kind == Kind::Glossy)
			{
				const auto level = [](const Render::RenderPaths &paths)
				{
					return NameOf(
					    Render::kGlossyReflectionsNames, paths.glossyReflections.enabled
					                                         ? paths.glossyLevel
					                                         : Render::GlossyReflections::Off);
				};
				setting.current = level(drawn);
				otherwise = level(standard);
				setting.choices.clear();
				for (const auto &[name, value] : Render::kGlossyReflectionsNames)
				{
					const bool off = value == Render::GlossyReflections::Off;
					setting.choices.push_back(
					    {std::string{name}, std::format("display.value.{}", name),
					     off ? std::string{} : std::string{WhyOff(on.off)},
					     off ? std::string{} : on.why});
				}
			}
		}
		else if (rule.key == kFullscreenKey)
		{
			setting.current = SwitchText(state.fullscreen);
			otherwise = kOff;
			setting.choices = {
			    {std::string{kOn},
			     "display.value.on",
			     std::string{state.canFullscreen ? std::string_view{} : kWhyNoDisplay},
			     {}},
			    {std::string{kOff}, "display.value.off", {}, {}}};
		}
		else if (!rule.standard.empty())
		{
			// What is asked for, which the run always has: a shot may have the hair on for a while.
			otherwise = rule.standard;
			setting.current = Asked(rule.key).value_or(otherwise);
			if (rule.kind == Kind::Switch)
				setting.choices = {
				    {std::string{kOn}, "display.value.on", {}, {}},
				    {std::string{kOff}, "display.value.off", {}, {}}};
			else if (rule.kind == Kind::Plants)
				for (const auto &[name, detail] : Render::kPlantDetailNames)
					setting.choices.push_back(
					    {std::string{name}, std::format("display.value.{}", name), {}, {}});
			else if (rule.kind == Kind::Probes)
				for (const auto &[name, level] : Render::kProbeUpdatesNames)
					setting.choices.push_back(
					    {std::string{name}, std::format("display.value.{}", name), {}, {}});
			else if (rule.kind == Kind::Shafts)
				for (const auto &[name, level] : Render::kLightShaftsNames)
					setting.choices.push_back(
					    {std::string{name}, std::format("display.value.{}", name), {}, {}});
		}
		else if (rule.key == kVsyncKey)
		{
			setting.current = otherwise = NameOf(kVsyncNames, state.vsync);
			for (const auto &[name, vsync] : kVsyncNames)
			{
				const bool offered =
				    std::ranges::find(state.vsyncOffered, vsync) != state.vsyncOffered.end();
				setting.choices.push_back(
				    {std::string{name},
				     std::format("display.value.vsync_{}", name),
				     std::string{
				         offered                      ? std::string_view{}
				         : state.vsyncOffered.empty() ? kWhyNoDisplay
				                                      : kWhySurface},
				     {}});
			}
		}
		else
		{
			const bool limit = rule.key == kFrameLimitKey;
			const bool geometry = rule.key == kGeometryBudgetKey;
			setting.current =
			    limit ? NumberText(FrameLimit())
			          : NumberText(MiB(geometry ? state.geometryBudget : state.textureBudget));
			otherwise =
			    limit ? std::string{kNoLimit}
			          : NumberText(MiB(
			                geometry ? Render::kDefaultGeometryBudget : Render::kDefaultTextureBudget));
			setting.restart |= geometry;
			if (!limit)
				setting.most = std::min(setting.most, std::floor(MiB(state.deviceMemory)));
		}
		const auto chosen = m_chosen.find(rule.key);
		setting.value = chosen != m_chosen.end() ? chosen->second : otherwise;
		if (rule.kind == Kind::Number)
		{
			// The value beside the steps, where it is none of them.
			std::set<double> offered{rule.steps.begin(), rule.steps.end()};
			offered.insert(*Core::ParseNumber<double>(setting.value));
			for (const double number : offered)
				setting.choices.push_back(
				    {NumberText(number),
				     std::string{
				         number == 0.0 && rule.key == kFrameLimitKey ? "display.value.no_limit"
				                                                     : rule.text},
				     std::string{number > setting.most ? kWhyMemory : std::string_view{}},
				     {}});
		}
		if (setting.value == setting.current)
			continue;
		const auto choice = std::ranges::find(setting.choices, setting.value, &DisplayChoice::value);
		setting.why = held                  ? std::string{kWhyCommandLine}
		              : choice->why.empty() ? std::string{kWhyRestart}
		                                    : choice->why;
	}
	return settings;
}


std::string DisplayControl::Set(
    std::string_view key, std::string_view value, Render::IRenderer &renderer)
{
	const auto rule = std::ranges::find(kRules, key, &Rule::key);
	if (rule == kRules.end())
		throw std::invalid_argument{std::format("'{}' is no display setting", key)};
	const std::optional<std::string> read = Read(*rule, value);
	if (!read)
		throw std::invalid_argument{std::format("'{}' is no value of {}", value, key)};

	// Refused as the choice of it would say, chosen for the asking and put back.
	const auto before = m_chosen;
	m_chosen.insert_or_assign(std::string{key}, *read);
	const std::vector<DisplaySetting> settings = Settings(renderer);
	const DisplaySetting &setting = *std::ranges::find(settings, key, &DisplaySetting::key);
	if (const auto choice = std::ranges::find(setting.choices, *read, &DisplayChoice::value);
	    !choice->why.empty())
	{
		m_chosen = before;
		throw std::invalid_argument{std::format(
		    "{} cannot be {} in this run: {}", key, *read,
		    choice->detail.empty() ? choice->why : choice->detail)};
	}

	// The window --window asked for was to start with.
	if (key == kFullscreenKey)
	{
		m_arguments.windowWidth.reset();
		renderer.SetFullscreen(*read == kOn);
	}
	else if (rule->path != nullptr)
		renderer.SetPaths(Paths());
	else if (key == kFineOcclusionKey)
		renderer.SetFineOcclusion(*AskedSwitch(key));
	else if (key == kFineSmokeKey)
		renderer.SetFineSmoke(*AskedSwitch(key));
	else if (key == kFineWaterKey)
		renderer.SetFineWater(*AskedSwitch(key));
	else if (key == kMotionBlurKey)
		renderer.SetMotionBlur(*AskedSwitch(key));
	else if (key == kPlantsKey)
		renderer.SetPlants(*Named(Render::kPlantDetailNames, *Asked(key)));
	else if (key == kProbeUpdatesKey)
		renderer.SetProbeUpdates(*Named(Render::kProbeUpdatesNames, *Asked(key)));
	else if (key == kLightShaftsKey)
		renderer.SetLightShafts(*Named(Render::kLightShaftsNames, *Asked(key)));
	else if (key == kReduceFlashingKey)
		renderer.SetReduceFlashing(*AskedSwitch(key));
	else if (key == kVsyncKey)
		renderer.SetVsync(*Named(kVsyncNames, *read));
	else if (key == kTextureBudgetKey)
		renderer.SetTextureBudget(AskedBytes(key));
	return *read;
}
} // namespace Jettison::App
