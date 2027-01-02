#include "DisplayControl.h"
#include "Fixture.h"
#include "FramePacer.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <chrono>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <jettison/core/Config.h>
#include <jettison/ui/StringTable.h>
#include <jettison/vfs/FileSystem.h>

using namespace Jettison;
using namespace Jettison::App;
using Render::Vsync;

namespace
{
// A run of the settings file and the command line on a device, started.
struct Run
{
	explicit Run(const Core::Config &settings, AppArguments arguments = {}, QuietRenderer device = {})
	    : renderer{std::move(device)}, display{arguments, settings}
	{
		display.Fill(options);
		renderer.Start(options);
		display.Started(renderer);
	}


	DisplaySetting Of(std::string_view key) const
	{
		const std::vector<DisplaySetting> settings = display.Settings(renderer);
		const auto found = std::ranges::find(settings, key, &DisplaySetting::key);
		REQUIRE(found != settings.end());

		// A screen marks the value among the choices.
		CHECK(std::ranges::count(found->choices, found->value, &DisplayChoice::value) == 1);
		return *found;
	}


	std::string WhyNot(std::string_view key, std::string_view value) const
	{
		const DisplaySetting setting = Of(key);
		const auto choice = std::ranges::find(setting.choices, value, &DisplayChoice::value);
		REQUIRE(choice != setting.choices.end());
		return choice->why;
	}

	QuietRenderer renderer;
	Render::RendererOptions options;
	DisplayControl display;
};


Core::Config Settings(std::vector<std::pair<std::string_view, std::string>> values)
{
	Core::Config config;
	for (auto &[key, value] : values)
		config.Set(key, std::move(value));
	return config;
}
} // namespace


TEST_CASE("Display settings: with none kept, a run is as it was before there were any")
{
	const Run run{Core::Config{}};
	CHECK_FALSE(run.options.vsync);
	CHECK_FALSE(run.options.fullscreen);
	CHECK(run.options.geometryBudget == 0);
	CHECK(run.options.textureBudget == 0);
	CHECK(run.options.paths.meshlets);
	CHECK(run.options.paths.rayTracing);
	CHECK(run.options.paths.opacityMicromaps);
	CHECK(run.options.paths.megaGeometry);
	CHECK_FALSE(run.options.paths.rayShadows);
	CHECK(run.display.FrameLimit() == 0.0);
	for (const DisplaySetting &setting : run.display.Settings(run.renderer))
	{
		INFO(setting.key);
		CHECK(setting.value == setting.current);
		CHECK(setting.why.empty());
	}
	CHECK(run.Of(kVsyncKey).value == "mailbox");
	CHECK(run.Of(kGeometryBudgetKey).value == "1024");
	CHECK(run.Of(kTextureBudgetKey).value == "2048");
}


TEST_CASE("Display settings: each set is the run's at once, or says it takes a restart, and the next's")
{
	Core::Config kept;
	Run run{kept};
	const auto set = [&](std::string_view key, std::string_view value)
	{ kept.Set(key, run.display.Set(key, value, run.renderer)); };
	set(kVsyncKey, "off");
	set(kFullscreenKey, "true");
	set(kFrameLimitKey, "72.5");
	set(kTextureBudgetKey, "4096");
	set(kRayReflectionsKey, "off");
	CHECK(run.renderer.state.vsync == Vsync::Off);
	CHECK(run.renderer.state.fullscreen);
	CHECK(run.display.FrameLimit() == 72.5);
	CHECK(run.renderer.state.textureBudget == std::uint64_t{4} << 30);
	CHECK_FALSE(run.renderer.drawn.rayReflections.enabled);
	CHECK(run.renderer.drawn.rayShadows.enabled);
	for (const std::string_view key :
	     {kVsyncKey, kFullscreenKey, kFrameLimitKey, kTextureBudgetKey, kRayReflectionsKey})
	{
		INFO(key);
		CHECK_FALSE(run.Of(key).restart);
		CHECK(run.Of(key).value == run.Of(key).current);
	}

	// And on again, as the renderer made them.
	set(kRayReflectionsKey, "true");
	CHECK(run.renderer.drawn.rayReflections.enabled);

	// A shot that has hair at its best for a while leaves the player's own as it is shown.
	CHECK_FALSE(run.display.CinematicHair());
	run.renderer.SetCinematicHair(true);
	CHECK(run.Of(kCinematicHairKey).current == "false");
	CHECK(run.Of(kCinematicHairKey).why.empty());
	set(kCinematicHairKey, "true");
	CHECK(run.display.CinematicHair());
	CHECK_FALSE(run.Of(kCinematicHairKey).restart);
	CHECK(run.Of(kCinematicHairKey).current == "true");

	CHECK_FALSE(run.renderer.fineOcclusion);
	set(kFineOcclusionKey, "true");
	CHECK(run.renderer.fineOcclusion);
	CHECK_FALSE(run.Of(kFineOcclusionKey).restart);

	CHECK_FALSE(run.renderer.fineSmoke);
	set(kFineSmokeKey, "true");
	CHECK(run.renderer.fineSmoke);
	CHECK_FALSE(run.Of(kFineSmokeKey).restart);

	CHECK_FALSE(run.renderer.fineWater);
	CHECK(run.display.ClothesMove());
	set(kClothesKey, "false");
	CHECK_FALSE(run.display.ClothesMove());
	CHECK_FALSE(run.Of(kClothesKey).restart);
	set(kFineWaterKey, "true");
	CHECK(run.renderer.fineWater);
	CHECK_FALSE(run.Of(kFineWaterKey).restart);

	CHECK_FALSE(run.renderer.motionBlur);
	set(kMotionBlurKey, "true");
	CHECK(run.renderer.motionBlur);
	CHECK_FALSE(run.Of(kMotionBlurKey).restart);

	// Plants grow until the player turns them off, and in three amounts.
	CHECK(run.renderer.plants == Render::PlantDetail::On);
	CHECK(run.Of(kPlantsKey).choices.size() == 3);
	set(kPlantsKey, "high");
	CHECK(run.renderer.plants == Render::PlantDetail::High);
	CHECK_FALSE(run.Of(kPlantsKey).restart);
	CHECK_THROWS_AS(run.display.Set(kPlantsKey, "true", run.renderer), std::invalid_argument);
	set(kPlantsKey, "off");
	CHECK(run.renderer.plants == Render::PlantDetail::Off);

	// A room's bounced light follows its lamps until then, and at two levels.
	CHECK(run.renderer.probeUpdates == Render::ProbeUpdates::On);
	CHECK(run.Of(kProbeUpdatesKey).choices.size() == 3);
	set(kProbeUpdatesKey, "high");
	CHECK(run.renderer.probeUpdates == Render::ProbeUpdates::High);
	CHECK_FALSE(run.Of(kProbeUpdatesKey).restart);
	CHECK_THROWS_AS(run.display.Set(kProbeUpdatesKey, "true", run.renderer), std::invalid_argument);
	set(kProbeUpdatesKey, "off");
	CHECK(run.renderer.probeUpdates == Render::ProbeUpdates::Off);

	// Light shafts are off until the player asks for them.
	CHECK(run.renderer.lightShafts == Render::LightShafts::Off);
	set(kLightShaftsKey, "high");
	CHECK(run.renderer.lightShafts == Render::LightShafts::High);
	CHECK_FALSE(run.Of(kLightShaftsKey).restart);

	// Flashing is as it is until the player asks, and held down at once.
	CHECK(run.Of(kReduceFlashingKey).value == "false");
	CHECK_FALSE(run.renderer.reduceFlashing);
	set(kReduceFlashingKey, "true");
	CHECK(run.renderer.reduceFlashing);
	CHECK_FALSE(run.Of(kReduceFlashingKey).restart);

	set(kMeshletsKey, "false");
	set(kGeometryBudgetKey, "512");
	CHECK(run.Of(kSmoothUiKey).value == "true");
	set(kSmoothUiKey, "false");
	for (const std::string_view key : {kMeshletsKey, kSmoothUiKey, kGeometryBudgetKey})
	{
		INFO(key);
		CHECK(run.Of(key).restart);
		CHECK(run.Of(key).value != run.Of(key).current);
		CHECK(run.Of(key).why == kWhyRestart);
	}

	const Run next{kept};
	CHECK(next.options.vsync == Vsync::Off);
	CHECK(next.options.fullscreen);
	CHECK(next.display.FrameLimit() == 72.5);
	CHECK_FALSE(next.options.paths.meshlets);
	CHECK(next.options.paths.smoothUi == false);
	CHECK(next.options.cinematicHair);
	CHECK(next.options.fineOcclusion);
	CHECK(next.options.fineSmoke);
	CHECK(next.options.fineWater);
	CHECK(next.options.motionBlur);
	CHECK(next.options.plants == Render::PlantDetail::Off);
	CHECK(next.options.probeUpdates == Render::ProbeUpdates::Off);
	CHECK(next.options.lightShafts == Render::LightShafts::High);
	CHECK(next.options.reduceFlashing);
	CHECK(next.options.geometryBudget == std::uint64_t{512} << 20);
	CHECK(next.options.textureBudget == std::uint64_t{4} << 30);
	for (const DisplaySetting &setting : next.display.Settings(next.renderer))
	{
		INFO(setting.key);
		CHECK(setting.value == setting.current);
		CHECK(setting.value == run.Of(setting.key).value);
	}
}


TEST_CASE("Display settings: subtitles are on and captions off, and each is kept and the run's at once")
{
	Core::Config kept;
	Run run{kept};
	CHECK(run.display.Subtitles().speech);
	CHECK_FALSE(run.display.Subtitles().captions);
	CHECK(run.display.Subtitles().size == 1.0);
	CHECK(run.display.Subtitles().backing == 0.75);
	for (const auto &[key, value] :
	     {std::pair{kSubtitlesKey, "off"},
	      {kCaptionsKey, "on"},
	      {kSubtitleSizeKey, "150"},
	      {kSubtitleBackingKey, "0"}})
	{
		INFO(key);
		kept.Set(key, run.display.Set(key, value, run.renderer));
		CHECK_FALSE(run.Of(key).restart);
		CHECK(run.Of(key).value == run.Of(key).current);
	}
	CHECK(run.display.Subtitles().size == 1.5);
	const SubtitleSettings next = Run{kept}.display.Subtitles();
	CHECK_FALSE(next.speech);
	CHECK(next.captions);
	CHECK(next.size == 1.5);
	CHECK(next.backing == 0.0);

	// No backing at all is a share of one, not a limit of none.
	const DisplaySetting backing = run.Of(kSubtitleBackingKey);
	CHECK(backing.choices.front().text == "display.value.percent");
	CHECK_THROWS_AS(
	    (void)run.display.Set(kSubtitleSizeKey, "500", run.renderer), std::invalid_argument);

	AppArguments held;
	held.frameStep = 1.0 / 60.0;
	CHECK(Run{kept, held}.display.Subtitles().speech);

	// A recording shows its words as the player has them, and is held in all else.
	held.record.emplace();
	kept.Set(kCinematicHairKey, "true");
	Run recorded{kept, held};
	CHECK_FALSE(recorded.display.Subtitles().speech);
	CHECK(recorded.display.Subtitles().captions);
	CHECK(recorded.Of(kCinematicHairKey).value == "false");
}


TEST_CASE("Display settings: gamepads shake in full until the player says less, down to not at all")
{
	Core::Config kept;
	Run run{kept};
	CHECK(run.display.Rumble() == 1.0f);
	CHECK(run.Of(kRumbleKey).choices.front().value == "0");
	for (const auto &[value, strength] : {std::pair{"0", 0.0f}, {"75", 0.75f}})
	{
		kept.Set(kRumbleKey, run.display.Set(kRumbleKey, value, run.renderer));
		CHECK(run.display.Rumble() == strength);
		CHECK_FALSE(run.Of(kRumbleKey).restart);
	}
	CHECK(Run{kept}.display.Rumble() == 0.75f);
	CHECK_THROWS_AS(run.display.Set(kRumbleKey, "101", run.renderer), std::invalid_argument);
}


TEST_CASE("Display settings: what is drawn on a ray path goes and comes back with it")
{
	Run run{Core::Config{}};
	run.display.Set(kRayTracingKey, "false", run.renderer);
	CHECK_FALSE(run.renderer.drawn.rayShadows.enabled);
	CHECK(run.WhyNot(kRayShadowsKey, "true") == kWhyRayTracing);
	CHECK(run.WhyNot(kRayReflectionsKey, "true") == kWhyRayShadows);
	CHECK_THROWS_AS(run.display.Set(kRayShadowsKey, "true", run.renderer), std::invalid_argument);
	run.display.Set(kRayTracingKey, "true", run.renderer);
	CHECK(run.renderer.drawn.rayReflections.enabled);

	// Off as the run starts, it was not made, and takes a restart; what is drawn on it with it.
	Run off{Settings({{kRayTracingKey, "false"}, {kRayShadowsKey, "true"}})};
	CHECK(off.Of(kRayShadowsKey).value == "true");
	CHECK(off.Of(kRayShadowsKey).current == "false");
	CHECK(off.Of(kRayShadowsKey).why == kWhyRayTracing);
	off.display.Set(kRayTracingKey, "true", off.renderer);
	CHECK(off.Of(kRayTracingKey).restart);
	CHECK(off.Of(kRayTracingKey).why == kWhyRestart);
	CHECK(off.Of(kRayShadowsKey).why == kWhyRestart);
	CHECK_FALSE(off.renderer.drawn.rayTracing.enabled);
}


TEST_CASE("Display settings: soft shadows are off, and need ray-traced shadows")
{
	Core::Config kept;
	Run run{kept};
	CHECK(run.Of(kSoftShadowsKey).value == "false");

	// Chosen, they wait for the next start, which has them.
	kept.Set(kSoftShadowsKey, run.display.Set(kSoftShadowsKey, "true", run.renderer));
	CHECK(run.Of(kSoftShadowsKey).current == "false");
	CHECK(run.Of(kSoftShadowsKey).restart);
	CHECK(run.Of(kSoftShadowsKey).why == kWhyRestart);
	Run next{kept};
	CHECK(next.renderer.drawn.softShadows.enabled);

	// There they go and come back at once, alone or with the shadows they soften.
	next.display.Set(kSoftShadowsKey, "false", next.renderer);
	CHECK_FALSE(next.renderer.drawn.softShadows.enabled);
	CHECK(next.renderer.drawn.rayShadows.enabled);
	next.display.Set(kSoftShadowsKey, "true", next.renderer);
	CHECK(next.renderer.drawn.softShadows.enabled);
	next.display.Set(kRayShadowsKey, "false", next.renderer);
	CHECK_FALSE(next.renderer.drawn.softShadows.enabled);
	CHECK(next.Of(kSoftShadowsKey).why == kWhyRayShadows);
	next.display.Set(kRayShadowsKey, "true", next.renderer);

	AppArguments arguments;
	arguments.softShadows = false;
	CHECK_FALSE(Run{kept, arguments}.renderer.drawn.softShadows.enabled);
	arguments.softShadows = true;
	CHECK(Run{Core::Config{}, arguments}.renderer.drawn.softShadows.enabled);
}


TEST_CASE("Display settings: glossy reflections are off, and need ray-traced reflections")
{
	Core::Config kept;
	CHECK(Run{kept}.Of(kGlossyReflectionsKey).value == "off");
	kept.Set(kGlossyReflectionsKey, "high");
	Run run{kept};
	CHECK(run.renderer.drawn.glossyReflections.enabled);
	CHECK(run.renderer.drawn.glossyLevel == Render::GlossyReflections::High);
	CHECK(run.Of(kGlossyReflectionsKey).current == "high");
	CHECK(run.Of(kGlossyReflectionsKey).choices.size() == 3);
	run.display.Set(kGlossyReflectionsKey, "on", run.renderer);
	CHECK(run.renderer.drawn.glossyLevel == Render::GlossyReflections::On);
	CHECK(run.Of(kGlossyReflectionsKey).current == "on");
	run.display.Set(kRayReflectionsKey, "false", run.renderer);
	CHECK_FALSE(run.renderer.drawn.glossyReflections.enabled);
	CHECK(run.Of(kGlossyReflectionsKey).why == kWhyRayReflections);

	AppArguments arguments;
	arguments.glossyReflections = Render::GlossyReflections::Off;
	CHECK_FALSE(Run{kept, arguments}.renderer.drawn.glossyReflections.enabled);
	arguments.glossyReflections = Render::GlossyReflections::High;
	CHECK(Run{Core::Config{}, arguments}.renderer.drawn.glossyReflections.enabled);
}


TEST_CASE("Display settings: what the device and the display lack is said, and refused")
{
	QuietRenderer plain;
	plain.tracesRays = false;
	plain.offered = {Vsync::On, Vsync::Mailbox};
	Run run{Settings({{kVsyncKey, "off"}, {kRayTracingKey, "true"}}), {}, plain};
	for (const std::string_view key :
	     {kRayTracingKey, kRayShadowsKey, kRayOcclusionKey, kRayReflectionsKey})
		CHECK(run.WhyNot(key, "true") == kWhyDevice);

	// Never silently another: the value kept, what the run has, and why.
	CHECK(run.Of(kVsyncKey).value == "off");
	CHECK(run.Of(kVsyncKey).current == "on");
	CHECK(run.Of(kVsyncKey).why == kWhySurface);
	CHECK(run.Of(kRayTracingKey).why == kWhyDevice);

	const auto before = run.Of(kRayShadowsKey);
	CHECK_THROWS_WITH_AS(
	    run.display.Set(kRayShadowsKey, "true", run.renderer),
	    "render.rayShadows cannot be true in this run: the device lacks rayQuery",
	    std::invalid_argument);
	CHECK(run.Of(kRayShadowsKey).value == before.value);
	CHECK_THROWS_AS(run.display.Set(kTextureBudgetKey, "8192", run.renderer), std::invalid_argument);
	CHECK(run.WhyNot(kTextureBudgetKey, "8192") == kWhyMemory);
	CHECK(run.Of(kTextureBudgetKey).most == 6144.0);

	// Offscreen there is no display to present to or to fill.
	QuietRenderer offscreen;
	offscreen.offered.clear();
	offscreen.state.canFullscreen = false;
	const Run hidden{Core::Config{}, {}, offscreen};
	CHECK(hidden.WhyNot(kVsyncKey, "mailbox") == kWhyNoDisplay);
	CHECK(hidden.WhyNot(kFullscreenKey, "true") == kWhyNoDisplay);
}


TEST_CASE("Display settings: rays kept on are not asked for on a CPU, where the command line's are")
{
	const std::vector<std::string_view> parts{kRayShadowsKey, kRayOcclusionKey, kRayReflectionsKey};
	const Core::Config kept =
	    Settings({{kRayShadowsKey, "true"}, {kRayOcclusionKey, "true"}, {kRayReflectionsKey, "true"}});
	QuietRenderer slow;
	slow.cpu = true;
	Run run{kept, {}, slow};
	for (const std::string_view key : parts)
	{
		INFO(key);
		CHECK(run.Of(key).value == "true");
		CHECK(run.Of(key).current == "false");
		CHECK(run.Of(key).why == kWhyCpu);
		CHECK_THROWS_AS(run.display.Set(key, "true", run.renderer), std::invalid_argument);

		// Off is the player's to choose, and says no less of on.
		run.display.Set(key, "false", run.renderer);
		CHECK(run.Of(key).why.empty());
		CHECK(run.WhyNot(key, "true") == kWhyCpu);
	}
	const Run card{kept};
	for (const std::string_view key : parts)
		CHECK(card.Of(key).current == "true");

	AppArguments arguments;
	arguments.rayShadows = true;
	const Run asked{Core::Config{}, arguments, slow};
	CHECK(asked.Of(kRayShadowsKey).current == "true");
	CHECK(asked.WhyNot(kRayShadowsKey, "true").empty());
	CHECK(asked.Of(kRayOcclusionKey).current == "false");
}


TEST_CASE("Display settings: a value that is none is refused, and one in the file leaves the default")
{
	Run run{Settings(
	    {{kVsyncKey, "fast"},
	     {kFrameLimitKey, "-60"},
	     {kFullscreenKey, "perhaps"},
	     {kRayShadowsKey, "maybe"},
	     {kGeometryBudgetKey, "nan"},
	     {kTextureBudgetKey, "lots"},
	     // Retired with MSAA: nothing reads it, and it stops nothing.
	     {"render.antialiasing", "msaa"}})};
	CHECK_FALSE(run.options.vsync);
	CHECK(run.display.FrameLimit() == 0.0);
	CHECK_FALSE(run.options.fullscreen);
	CHECK_FALSE(run.options.paths.rayShadows);
	CHECK(run.options.geometryBudget == 0);
	CHECK(run.options.textureBudget == 0);
	for (const auto &[key, value] : std::vector<std::pair<std::string_view, std::string_view>>{
	         {kVsyncKey, "fast"},
	         {kFrameLimitKey, "29"},
	         {kFrameLimitKey, "1001"},
	         {kFrameLimitKey, "inf"},
	         {kGeometryBudgetKey, "0"},
	         {kGeometryBudgetKey, "63"},
	         {kMeshletsKey, "2"},
	         {"render.megaGeometry", "true"},
	         {"render.antialiasing", "msaa"},
	         {"ui.palette", "latte"}})
	{
		INFO(key, " ", value);
		CHECK_THROWS_AS(run.display.Set(key, value, run.renderer), std::invalid_argument);
	}
	for (const DisplaySetting &setting : run.display.Settings(run.renderer))
		CHECK(setting.why.empty());
	CHECK(run.display.Set(kFrameLimitKey, "0", run.renderer) == "0");
}


TEST_CASE("Display settings: the command line holds its own over the player's, for the run")
{
	AppArguments arguments;
	arguments.rayShadows = false;
	arguments.cinematicHair = true;
	arguments.textureBudgetMiB = 96.0;
	arguments.windowWidth = 1280;
	Run run{
	    Settings({{kRayShadowsKey, "true"}, {kTextureBudgetKey, "1024"}, {kFullscreenKey, "true"}}),
	    arguments};
	CHECK(run.options.paths.rayShadows == false);
	CHECK(run.options.cinematicHair);
	CHECK(run.options.textureBudget == std::uint64_t{96} << 20);
	CHECK_FALSE(run.options.fullscreen);
	for (const std::string_view key : {kRayShadowsKey, kTextureBudgetKey, kFullscreenKey})
	{
		INFO(key);
		CHECK(run.Of(key).why == kWhyCommandLine);
	}

	// Set, it is kept for the next start and leaves the run's; the window alone can still be filled.
	CHECK(run.display.Set(kTextureBudgetKey, "2048", run.renderer) == "2048");
	CHECK(run.Of(kTextureBudgetKey).restart);
	CHECK(run.renderer.state.textureBudget == std::uint64_t{96} << 20);
	run.display.Set(kFullscreenKey, "true", run.renderer);
	CHECK(run.renderer.state.fullscreen);
	CHECK(run.Of(kFullscreenKey).why.empty());
}


TEST_CASE("Display settings: a run whose frames are held to a reference reads none of the player's")
{
	const Core::Config settings = Settings(
	    {{kVsyncKey, "off"},
	     {kFrameLimitKey, "30"},
	     {kFullscreenKey, "true"},
	     {kRayTracingKey, "false"},
	     {kRayShadowsKey, "true"},
	     {kMeshletsKey, "false"},
	     {"render.opacityMicromaps", "false"},
	     {"render.megaGeometry", "false"},
	     {kGeometryBudgetKey, "64"},
	     {kTextureBudgetKey, "64"}});
	std::vector<AppArguments> held(5);
	held[0].smokeTest = true;
	held[1].benchmarkFrames = 10;
	held[2].screenshotPath = "frame.png";
	held[3].frameStep = 1.0 / 60.0;
	held[4].offscreen = true;
	for (AppArguments &arguments : held)
	{
		arguments.rayOcclusion = true;
		const Run run{settings, arguments};
		CHECK_FALSE(run.options.vsync);
		CHECK_FALSE(run.options.fullscreen);
		CHECK(run.display.FrameLimit() == 0.0);
		CHECK(run.options.paths.rayTracing);
		CHECK(run.options.paths.meshlets);
		CHECK(run.options.paths.opacityMicromaps);
		CHECK(run.options.paths.megaGeometry);
		CHECK_FALSE(run.options.paths.rayShadows);
		CHECK(run.options.geometryBudget == 0);
		CHECK(run.options.textureBudget == 0);

		// The command line's own still stand.
		CHECK(run.options.paths.rayOcclusion == true);
	}
	CHECK(Run{settings}.options.fullscreen);
	CHECK_FALSE(Run{settings}.options.paths.opacityMicromaps);
	CHECK_FALSE(Run{settings}.options.paths.megaGeometry);
}


TEST_CASE("Display settings: every word a screen shows of them is in each of the engine's languages")
{
	std::set<std::string, std::less<>> keys{
	    "display.now",
	    "display.refused",
	    "display.restart",
	    std::string{kWhyDevice},
	    std::string{kWhyCpu},
	    std::string{kWhyRayTracing},
	    std::string{kWhyRayShadows},
	    std::string{kWhyRayReflections},
	    std::string{kWhySurface},
	    std::string{kWhyNoDisplay},
	    std::string{kWhyMemory},
	    std::string{kWhyCommandLine},
	    std::string{kWhyRestart}};
	const Run run{Core::Config{}};
	for (const DisplaySetting &setting : run.display.Settings(run.renderer))
	{
		keys.insert(setting.name);
		for (const DisplayChoice &choice : setting.choices)
			keys.insert(choice.text);
	}
	Vfs::FileSystem assets;
	assets.AddMount({"engine", JETTISON_ASSET_SOURCE_DIR, false});
	const std::vector<std::string> languages = Ui::StringTable::Languages(assets);
	CHECK(languages.size() == 4);
	for (const std::string &language : languages)
	{
		const auto entries = Ui::StringTable::Entries(assets, language);
		for (const std::string &key : keys)
		{
			INFO(language, " ", key);
			CHECK(entries.contains(key));
		}
		Ui::StringTable strings;
		strings.Load(assets, language);
		CHECK(strings.Problems() == 0);
	}
}


TEST_CASE("Frame pacer: frames begin a period apart, however long a sleep overshoots or a frame takes")
{
	using namespace std::chrono_literals;
	FramePacer pacer;
	const FramePacer::Clock::time_point start{};
	constexpr double kLimit = 50.0; // 20 ms

	// Each frame's sleep ends 1 ms late and its work takes 5 ms: no drift from the late sleeps.
	FramePacer::Clock::time_point now = start;
	for (int frame = 0; frame < 100; ++frame)
	{
		const auto due = pacer.Due(now, kLimit);
		CHECK(due == start + frame * 20ms);
		now = std::max(now, due) + 1ms + 5ms;
	}

	// A frame of 70 ms: the next begins at once, and those after a period apart, with no burst.
	now = start + 2000ms + 70ms;
	CHECK(pacer.Due(now, kLimit) == now);
	CHECK(pacer.Due(now + 5ms, kLimit) == now + 20ms);

	// Another limit counts from the last frame, and none waits for nothing.
	CHECK(pacer.Due(now + 25ms, 100.0) == now + 30ms);
	CHECK(pacer.Due(now + 31ms, 0.0) == now + 31ms);
	CHECK(pacer.Due(now + 32ms, kLimit) == now + 32ms);
}
