#include <jettison/app/AppArguments.h>

#include <doctest/doctest.h>

#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>
#include <unistd.h>
#include <vector>

#include <jettison/test/LogCapture.h>

using namespace Jettison::App;

namespace
{
std::optional<AppArguments> Parse(std::vector<std::string> words)
{
	words.insert(words.begin(), "/opt/jettison/render_test");
	std::vector<char *> argv;
	argv.reserve(words.size());
	for (std::string &word : words)
		argv.push_back(word.data());
	return ParseAppArguments(static_cast<int>(argv.size()), argv.data(), "assets");
}


// A line to run before the first frame (frame 0), on a frame, or at a simulation time.
RunCommand Line(std::string line, std::uint64_t frame = 0, std::optional<double> seconds = {})
{
	return {.line = std::move(line), .frame = frame, .simulationSeconds = seconds};
}
} // namespace


TEST_CASE("a screenshot is asked for with the frames before it, a fixed step and console lines")
{
	const auto arguments = Parse(
	    {"--screenshot", "/tmp/shots/orbit.png", "--after-frames", "12", "--frame-step", "0.02",
	     "--run", "orbit 0.5 -0.2 2000", "--run", "quit"});
	REQUIRE(arguments);
	CHECK(arguments->screenshotPath == "/tmp/shots/orbit.png");
	CHECK(arguments->screenshotAfterFrames == 12);
	CHECK(arguments->frameStep == doctest::Approx(0.02));
	CHECK(arguments->commands == std::vector<RunCommand>{Line("orbit 0.5 -0.2 2000"), Line("quit")});

	const auto defaults = Parse({});
	REQUIRE(defaults);
	CHECK(defaults->screenshotPath.empty());
	CHECK(defaults->frameStep == 0.0);
	CHECK(defaults->commands.empty());
}


TEST_CASE("a run listens for console lines only when asked, and never in a shipped build")
{
	const auto defaults = Parse({});
	REQUIRE(defaults);
	CHECK_FALSE(defaults->listen);
	const auto asked = Parse({"--listen"});
#ifdef NDEBUG
	CHECK_FALSE(asked);
#else
	REQUIRE(asked);
	CHECK(asked->listen);
#endif
}


TEST_CASE("a recording is of a stretch of the run, a picture a frame step, offscreen and unheard")
{
	const auto arguments = Parse(
	    {"--frame-step", "1/60", "--record", "2.5", "4", "--record-pictures", "/tmp/a.raw",
	     "--record-sound", "/tmp/a.wav"});
	REQUIRE(arguments);
	REQUIRE(arguments->record);
	CHECK(arguments->frameStep == 1.0 / 60.0);
	CHECK(arguments->record->from == 2.5);
	CHECK(arguments->record->to == 4.0);
	CHECK(arguments->record->pictures == "/tmp/a.raw");
	CHECK(arguments->record->sound == "/tmp/a.wav");
	CHECK(arguments->offscreen);
	CHECK(arguments->noSound);
	CHECK(Parse({"--frame-step", "1001/60000"})->frameStep == 1001.0 / 60000.0);
	CHECK_FALSE(Parse({"--frame-step", "1/0"}));
	CHECK_FALSE(Parse({"--frame-step", "/60"}));
	CHECK_FALSE(Parse({})->record);
	CHECK(arguments->record->samples == 1);
	const auto with = [](const std::string &samples, const std::string &shutter)
	{
		return Parse(
		    {"--frame-step", "1/60", "--record", "0", "1", "--record-pictures", "a", "--record-samples",
		     samples, "--record-shutter", shutter});
	};
	REQUIRE(with("16", "0.25"));
	CHECK(with("16", "0.25")->record->samples == 16);
	CHECK(with("16", "0.25")->record->shutter == 0.25);
	CHECK_FALSE(with("16", "0.25")->record->careful);
	CHECK(
	    Parse({"--frame-step", "1/60", "--record", "0", "1", "--record-sound", "a", "--record-careful"})
	        ->record->careful);
	CHECK_FALSE(with("0", "0.5"));
	CHECK_FALSE(with("4000", "0.5"));
	CHECK_FALSE(with("16", "0"));
	CHECK_FALSE(with("16", "1.5"));

	// Of nothing, with no step, backwards, of neither, or beside a run of another kind.
	CHECK(Parse({"--frame-step", "1/60", "--record", "0", "1", "--record-sound", "a.wav"}));
	CHECK_FALSE(Parse({"--frame-step", "1/60", "--record-sound", "a.wav"}));
	CHECK_FALSE(Parse({"--record", "0", "1", "--record-sound", "a.wav"}));
	CHECK_FALSE(Parse({"--frame-step", "1/60", "--record", "1", "1", "--record-sound", "a.wav"}));
	CHECK_FALSE(Parse({"--frame-step", "1/60", "--record", "-1", "1", "--record-sound", "a.wav"}));
	CHECK_FALSE(Parse({"--frame-step", "1/60", "--record", "0", "1"}));
	CHECK_FALSE(Parse(
	    {"--frame-step", "1/60", "--record", "0", "1", "--record-sound", "a.wav", "--screenshot",
	     "a.png"}));
}


TEST_CASE("a run at its best has every costly part on, but what a flag of its own says")
{
	const auto best = Parse({"--best"});
	REQUIRE(best);
	CHECK(best->best);
	CHECK(best->rayShadows == true);
	CHECK(best->rayOcclusion == true);
	CHECK(best->rayReflections == true);
	CHECK(best->softShadows == true);
	CHECK(best->ambientOcclusion == true);
	CHECK(best->fineOcclusion == true);
	CHECK(best->cinematicHair == true);
	CHECK(best->fineSmoke == true);
	CHECK(best->fineWater == true);
	CHECK_FALSE(best->motionBlur);
	CHECK(best->glossyReflections == Jettison::Render::GlossyReflections::High);
	CHECK(best->plants == Jettison::Render::PlantDetail::High);
	CHECK(best->probeUpdates == Jettison::Render::ProbeUpdates::High);
	CHECK(best->lightShafts == Jettison::Render::LightShafts::High);
	CHECK(best->geometryBudgetMiB > 1024.0);
	CHECK(best->textureBudgetMiB > 2048.0);
	const auto some =
	    Parse({"--no-soft-shadows", "--best", "--glossy-reflections", "on", "--texture-budget", "512"});
	REQUIRE(some);
	CHECK(some->softShadows == false);
	CHECK(some->glossyReflections == Jettison::Render::GlossyReflections::On);
	CHECK(some->textureBudgetMiB == 512.0);
	CHECK(some->rayShadows == true);
	CHECK_FALSE(Parse({})->rayShadows);
}


TEST_CASE("each optional render path has a flag that turns it off")
{
	const auto defaults = Parse({});
	REQUIRE(defaults);
	CHECK_FALSE(defaults->noMeshlets);
	CHECK_FALSE(defaults->noRayTracing);
	CHECK_FALSE(defaults->noOpacityMicromaps);
	CHECK_FALSE(defaults->noMegaGeometry);

	const auto arguments = Parse({"--no-meshlets", "--no-mega-geometry"});
	REQUIRE(arguments);
	CHECK(arguments->noMeshlets);
	CHECK_FALSE(arguments->noRayTracing);
	CHECK(arguments->noMegaGeometry);
	CHECK(Parse({"--no-ray-tracing"})->noRayTracing);
	CHECK(Parse({"--no-opacity-micromaps"})->noOpacityMicromaps);
	CHECK_FALSE(defaults->rayShadows);
	CHECK(Parse({"--ray-shadows"})->rayShadows == true);
	CHECK(Parse({"--no-ray-shadows"})->rayShadows == false);
	CHECK_FALSE(defaults->rayOcclusion);
	CHECK(Parse({"--ray-occlusion"})->rayOcclusion == true);
	CHECK(Parse({"--no-ray-occlusion"})->rayOcclusion == false);
	CHECK_FALSE(defaults->rayReflections);
	CHECK(Parse({"--ray-reflections"})->rayReflections == true);
	CHECK(Parse({"--no-ray-reflections"})->rayReflections == false);
	CHECK_FALSE(defaults->softShadows);
	CHECK(Parse({"--soft-shadows"})->softShadows == true);
	CHECK(Parse({"--no-soft-shadows"})->softShadows == false);
	CHECK_FALSE(defaults->glossyReflections);
	using Jettison::Render::GlossyReflections;
	CHECK(Parse({"--glossy-reflections", "high"})->glossyReflections == GlossyReflections::High);
	CHECK(Parse({"--glossy-reflections", "on"})->glossyReflections == GlossyReflections::On);
	CHECK(Parse({"--glossy-reflections", "off"})->glossyReflections == GlossyReflections::Off);
	CHECK_FALSE(Parse({"--glossy-reflections", "true"}));

	CHECK_FALSE(defaults->plants);
	CHECK(Parse({"--plants", "off"})->plants == Jettison::Render::PlantDetail::Off);
	CHECK(Parse({"--plants", "high"})->plants == Jettison::Render::PlantDetail::High);
	CHECK_FALSE(Parse({"--plants", "some"}));

	CHECK_FALSE(defaults->probeUpdates);
	CHECK_FALSE(defaults->oneStepProbes);
	CHECK(Parse({"--one-step-probes"})->oneStepProbes);
	CHECK(Parse({"--probe-updates", "off"})->probeUpdates == Jettison::Render::ProbeUpdates::Off);
	CHECK(Parse({"--probe-updates", "high"})->probeUpdates == Jettison::Render::ProbeUpdates::High);
	CHECK_FALSE(Parse({"--probe-updates", "some"}));
	CHECK_FALSE(defaults->lightShafts);
	CHECK(Parse({"--light-shafts", "on"})->lightShafts == Jettison::Render::LightShafts::On);
	CHECK_FALSE(Parse({"--light-shafts", "some"}));

	CHECK_FALSE(defaults->fineOcclusion);
	CHECK(Parse({"--fine-occlusion"})->fineOcclusion == true);
	CHECK(Parse({"--no-fine-occlusion"})->fineOcclusion == false);

	CHECK_FALSE(defaults->cinematicHair);
	CHECK(Parse({"--cinematic-hair"})->cinematicHair == true);
	CHECK(Parse({"--no-cinematic-hair"})->cinematicHair == false);

	CHECK_FALSE(defaults->fineSmoke);
	CHECK(Parse({"--fine-smoke"})->fineSmoke == true);
	CHECK(Parse({"--no-fine-smoke"})->fineSmoke == false);

	CHECK_FALSE(defaults->smoothUi);
	CHECK(Parse({"--smooth-ui"})->smoothUi == true);
	CHECK(Parse({"--no-smooth-ui"})->smoothUi == false);

	CHECK_FALSE(defaults->fineWater);
	CHECK(Parse({"--fine-water"})->fineWater == true);
	CHECK(Parse({"--no-fine-water"})->fineWater == false);
	CHECK_FALSE(defaults->motionBlur);
	CHECK(Parse({"--motion-blur"})->motionBlur == true);
	CHECK(Parse({"--no-motion-blur"})->motionBlur == false);

	// A retired flag is taken with its word and starts the program.
	{
		const Jettison::Test::LogCapture log{"arguments"};
		const auto retired = Parse({"--antialiasing", "msaa", "--no-meshlets"});
		REQUIRE(retired);
		CHECK(retired->noMeshlets);
		CHECK(log.Contains("--antialiasing is ignored"));
	}

	// The UI stencil's fallback is forced by name; the renderer checks the name.
	CHECK(defaults->uiStencil.empty());
	CHECK(Parse({"--ui-stencil", "d24"})->uiStencil == "d24");
}


TEST_CASE("a console line runs before the first frame, on a frame, or at a simulation time")
{
	const auto arguments = Parse(
	    {"--offscreen", "--run", "pilot chase", "--run", "@40 undock", "--run",
	     "@2.5s screenshot out.png"});
	REQUIRE(arguments);
	CHECK(arguments->offscreen);
	CHECK(arguments->noSound);
	CHECK_FALSE(Parse({})->noSound);
	CHECK_FALSE(Parse({})->jack);
	CHECK(Parse({"--jack"})->jack);
	CHECK(
	    arguments->commands ==
	    std::vector<RunCommand>{
	        Line("pilot chase"), Line("undock", 40), Line("screenshot out.png", 0, 2.5)});
	CHECK_FALSE(Parse({})->offscreen);
	CHECK(Parse({"--parallel-systems"})->parallelSystems);
	CHECK_FALSE(Parse({})->parallelSystems);

	CHECK_FALSE(Parse({"--run", "@40"}));
	CHECK_FALSE(Parse({"--run", "@40 "}));
	CHECK_FALSE(Parse({"--run", "@0 undock"}));
	CHECK_FALSE(Parse({"--run", "@-1s undock"}));
	CHECK_FALSE(Parse({"--run", "@soon undock"}));
	CHECK_FALSE(Parse({"--run", "@ undock"}));
}


TEST_CASE("a console line is taken once, when its frame or its simulation time comes, in order")
{
	std::vector<RunCommand> pending{
	    Line("at once"), Line("frame 3", 3), Line("half a second", 0, 0.5), Line("also frame 3", 3)};
	CHECK(TakeDueCommands(pending, 1, 0.0) == std::vector<std::string>{"at once"});
	CHECK_FALSE(AnyCommandDue(pending, 2, 0.4));
	CHECK(AnyCommandDue(pending, 3, 0.4));
	CHECK(AnyCommandDue(pending, 2, 0.5));
	CHECK(TakeDueCommands(pending, 2, 0.4).empty());
	CHECK(TakeDueCommands(pending, 3, 0.4) == std::vector<std::string>{"frame 3", "also frame 3"});
	CHECK(TakeDueCommands(pending, 4, 0.5) == std::vector<std::string>{"half a second"});
	CHECK(pending.empty());
	CHECK(TakeDueCommands(pending, 5, 1.0).empty());
}


TEST_CASE("a frame count or a step that is not a positive number is not understood")
{
	CHECK_FALSE(Parse({"--after-frames", "0"}));
	CHECK_FALSE(Parse({"--after-frames", "ten"}));
	CHECK_FALSE(Parse({"--frame-step", "0"}));
	CHECK_FALSE(Parse({"--frame-step", "-0.1"}));
	CHECK_FALSE(Parse({"--frame-step", "0.1s"}));
	CHECK_FALSE(Parse({"--screenshot"}));
}


TEST_CASE("a geometry or texture budget is taken in MiB, fractions too, below its bound")
{
	CHECK(Parse({"--geometry-budget", "0.5"})->geometryBudgetMiB == 0.5);
	CHECK(Parse({"--geometry-budget", "4194303"})->geometryBudgetMiB == 4194303.0);
	CHECK_FALSE(Parse({"--geometry-budget", "4194304"}));
	CHECK_FALSE(Parse({"--geometry-budget", "0"}));
	CHECK(Parse({"--texture-budget", "96.5"})->textureBudgetMiB == 96.5);
	CHECK_FALSE(Parse({"--texture-budget", "4194304"}));
	CHECK_FALSE(Parse({"--texture-budget", "0"}));
}


TEST_CASE("the assets are the staged directory, or its pack where there is none")
{
	const std::filesystem::path root = std::filesystem::temp_directory_path() /
	                                   ("jettison-arguments-tests-" + std::to_string(getpid()));
	std::error_code error;
	std::filesystem::remove_all(root, error);
	std::filesystem::create_directories(root);

	// An absolute subdirectory is where it says, wherever the executable is.
	const auto parse = [&root]
	{
		std::string executable = "render_test";
		char *argv[] = {executable.data()};
		return ParseAppArguments(1, argv, root / "assets");
	};

	CHECK(parse()->assets == root / "assets");
	std::ofstream{root / "assets.pack"} << "a pack";
	CHECK(parse()->assets == root / "assets.pack");
	std::filesystem::create_directories(root / "assets");
	CHECK(parse()->assets == root / "assets");

	// No scene named is the assets' own, read through the mounts.
	CHECK(parse()->scenePath.empty());
	CHECK(Parse({"--assets", "/opt/jettison/base.pack"})->assets == "/opt/jettison/base.pack");
	std::filesystem::remove_all(root, error);
}
