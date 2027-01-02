#include <jettison/app/AppArguments.h>

#include <algorithm>
#include <cstddef>
#include <iostream>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include <jettison/core/Log.h>
#include <jettison/core/Text.h>
#include <jettison/platform/Paths.h>
#include <jettison/vfs/Pack.h>

#include "ViewList.h"

namespace Jettison::App
{
namespace
{
constexpr Core::Category kArguments{"arguments"};

// The asset tree the build stages beside the executable, or where there is none the pack of it a
// shipped build has. The executable the platform names wins over argv[0] where it can name one:
// argv[0] is the name the caller used, so a symlink - a launcher, an installed wrapper - points the
// default at a directory the assets are not in.
std::filesystem::path DefaultAssets(const char *argv0, const std::filesystem::path &assetSubdirectory)
{
	std::filesystem::path executable;
	try
	{
		executable = Platform::ExecutablePath();
	}
	catch (const std::filesystem::filesystem_error &)
	{
		executable = std::filesystem::absolute(argv0);
	}
	const std::filesystem::path directory =
	    (executable.parent_path() / assetSubdirectory).lexically_normal();
	std::filesystem::path pack = directory;
	pack += Vfs::kPackExtension;
	std::error_code missing;
	return !std::filesystem::is_directory(directory, missing) &&
	               std::filesystem::is_regular_file(pack, missing)
	           ? pack
	           : directory;
}


// A positive whole number, all of the text, or nothing.
std::optional<std::uint32_t> ParseCount(std::string_view text)
{
	const std::optional<std::uint32_t> value = Core::ParseNumber<std::uint32_t>(text);
	if (!value || *value == 0)
		return std::nullopt;
	return value;
}


// A positive number (of seconds, of MiB), all of the text, or nothing.
std::optional<double> ParsePositive(std::string_view text)
{
	const std::optional<double> value = Core::ParseNumber<double>(text);
	if (!value || !(*value > 0.0))
		return std::nullopt;
	return value;
}


bool IsDue(const RunCommand &command, std::uint64_t frame, double runSeconds)
{
	return command.simulationSeconds ? runSeconds >= *command.simulationSeconds
	                                 : frame >= command.frame;
}


// The most frames drawn for one picture: past any that show.
constexpr std::uint32_t kMostRecordSamples = 1024;


// A positive number, or a ratio of two, as a frame's share of a second is best given: "1/60",
// "1001/60000".
std::optional<double> ParseStep(std::string_view text)
{
	const std::size_t slash = text.find('/');
	if (slash == std::string_view::npos)
		return ParsePositive(text);
	const std::optional<double> above = ParsePositive(text.substr(0, slash));
	const std::optional<double> below = ParsePositive(text.substr(slash + 1));
	return above && below ? std::optional{*above / *below} : std::nullopt;
}


// The budgets of a run at its best, in MiB: with the rest of what the renderer holds at 3840 x 2160,
// within a card of 16 GiB.
constexpr double kBestGeometryMiB = 4096.0;
constexpr double kBestTextureMiB = 6144.0;


// What --best turns on of what no flag of its own has said.
void TakeBest(AppArguments &arguments)
{
	for (std::optional<bool> *pPart :
	     {&arguments.ambientOcclusion, &arguments.rayShadows, &arguments.rayOcclusion,
	      &arguments.rayReflections, &arguments.softShadows, &arguments.fineOcclusion,
	      &arguments.cinematicHair, &arguments.fineSmoke, &arguments.fineWater})
		*pPart = pPart->value_or(true);
	if (!arguments.glossyReflections)
		arguments.glossyReflections = Render::GlossyReflections::High;
	if (!arguments.plants)
		arguments.plants = Render::PlantDetail::High;
	if (!arguments.probeUpdates)
		arguments.probeUpdates = Render::ProbeUpdates::High;
	if (!arguments.lightShafts)
		arguments.lightShafts = Render::LightShafts::High;
	if (arguments.geometryBudgetMiB == 0.0)
		arguments.geometryBudgetMiB = kBestGeometryMiB;
	if (arguments.textureBudgetMiB == 0.0)
		arguments.textureBudgetMiB = kBestTextureMiB;
}


// Why the flags together ask for no recording there can be, or nothing.
std::string_view RecordingProblem(const AppArguments &arguments)
{
	const RecordArguments &record = *arguments.record;
	if (!(record.to > record.from))
		return "--record takes two times of the run, in seconds, the second after the first";
	if (record.pictures.empty() && record.sound.empty())
		return "--record takes --record-pictures, --record-sound or both";
	if (arguments.frameStep <= 0.0)
		return "--record takes --frame-step, a picture's share of a second";
	if (arguments.smokeTest || arguments.benchmarkFrames != 0 || !arguments.screenshotPath.empty())
		return "--record is a run of its own, with no test, benchmark or --screenshot";
	return {};
}


// "@<frame> <line>", "@<seconds>s <line>" or a line to run before the first frame; nothing for a
// when that is not a positive frame or time followed by a line.
std::optional<RunCommand> ParseRunCommand(std::string_view text)
{
	if (!text.starts_with('@'))
		return RunCommand{.line = std::string{text}, .frame = 0, .simulationSeconds = std::nullopt};
	const std::size_t space = text.find(' ');
	if (space == std::string_view::npos || space + 1 == text.size())
		return std::nullopt;
	const std::string_view when = text.substr(1, space - 1);
	RunCommand command;
	command.line = std::string{text.substr(space + 1)};
	if (when.ends_with('s'))
	{
		command.simulationSeconds = ParsePositive(when.substr(0, when.size() - 1));
		if (!command.simulationSeconds)
			return std::nullopt;
	}
	else
	{
		const auto frame = ParseCount(when);
		if (!frame)
			return std::nullopt;
		command.frame = *frame;
	}
	return command;
}


// The usage line names the flags this file reads, and goes to the stream the failure report
// uses, so the two halves of one exit path arrive together.
void PrintUsage(const char *argv0)
{
	std::cerr << "Usage: " << argv0
	          << " [--describe] [--check] [--smoke-test] [--assets <directory | pack>] [--content "
	             "<directory | pack>] "
	             "[--scene <file>]"
	             " [--save-scene <file>] [--benchmark <frames>] [--window <width>x<height>]"
	             " [--[no-]ambient-occlusion] [--bloom <strength>]"
	             " [--user-dir <directory>]"
	             " [--gpu <name>] [--no-meshlets] [--meshlet-pool <slots>] "
	             "[--geometry-budget <MiB>] [--texture-budget <MiB>] [--no-ray-tracing] "
	             "[--[no-]ray-shadows] [--[no-]ray-occlusion] [--[no-]ray-reflections] "
	             "[--[no-]soft-shadows] [--glossy-reflections <off | on | high>] "
	             "[--[no-]fine-occlusion] [--[no-]cinematic-hair] [--[no-]fine-smoke] "
	             "[--[no-]fine-water] "
	             "[--[no-]motion-blur] [--plants <off | on | high>] "
	             "[--probe-updates <off | on | high>] [--one-step-probes] "
	             "[--light-shafts <off | on | high>] "
	             "[--no-opacity-micromaps] [--no-mega-geometry] [--ui-stencil <s8 | d24 | d32>] "
	             "[--[no-]smooth-ui]"
	             " [--no-sound] [--jack] "
	             "[--screenshot <file.png> [--after-frames <n>]]"
	             " [--frame-step <seconds | ratio>] [--record <from> <to> [--record-pictures <file>] "
	             "[--record-sound <file.wav>] [--record-samples <n>] [--record-shutter <share>] "
	             "[--record-lead <seconds>] [--record-careful]] [--best] [--run [@<frame> | "
	             "@<seconds>s] <console command>]... [--view <name>[,<name>]...]"
	             " [--offscreen] [--parallel-systems]"
#ifndef NDEBUG
	             " [--listen]"
#endif
	             "\n";
}
} // namespace


std::optional<AppArguments> ParseAppArguments(
    int argc, char **argv, const std::filesystem::path &assetSubdirectory,
    const std::filesystem::path &contentSubdirectory)
{
	AppArguments arguments;
	RecordArguments record;
	arguments.assets = DefaultAssets(argv[0], assetSubdirectory);
	if (!contentSubdirectory.empty())
		arguments.content = DefaultAssets(argv[0], contentSubdirectory);
	for (int index = 1; index < argc; ++index)
	{
		const std::string argument = argv[index];
		if (argument == "--smoke-test")
			arguments.smokeTest = true;
		else if (argument == "--describe")
			arguments.describe = true;
		else if (argument == "--check")
			arguments.check = true;
#ifndef NDEBUG
		else if (argument == "--listen")
			arguments.listen = true;
#endif
		else if (argument == "--assets" && index + 1 < argc)
			arguments.assets = std::filesystem::absolute(argv[++index]);
		else if (argument == "--content" && index + 1 < argc)
			arguments.content = std::filesystem::absolute(argv[++index]);
		else if (argument == "--scene" && index + 1 < argc)
			arguments.scenePath = std::filesystem::absolute(argv[++index]);
		else if (argument == "--save-scene" && index + 1 < argc)
			arguments.saveScenePath = std::filesystem::absolute(argv[++index]);
		else if (argument == "--ambient-occlusion")
			arguments.ambientOcclusion = true;
		else if (argument == "--no-ambient-occlusion")
			arguments.ambientOcclusion = false;
		else if (argument == "--bloom" && index + 1 < argc)
		{
			const std::string_view text = argv[++index];
			const std::optional<float> strength = Core::ParseNumber<float>(text);
			if (!strength || !(*strength >= 0.0f) || !(*strength <= 1.0f))
			{
				PrintUsage(argv[0]);
				return std::nullopt;
			}
			arguments.bloom = *strength;
		}
		else if (argument == "--no-meshlets")
			arguments.noMeshlets = true;
		else if (argument == "--meshlet-pool" && index + 1 < argc)
		{
			const auto slots = ParseCount(argv[++index]);
			if (!slots)
			{
				PrintUsage(argv[0]);
				return std::nullopt;
			}
			arguments.meshletPoolSlots = *slots;
		}
		else if (
		    (argument == "--geometry-budget" || argument == "--texture-budget") && index + 1 < argc)
		{
			const auto mebibytes = ParsePositive(argv[++index]);
			if (!mebibytes || *mebibytes >= kMaxBudgetMiB)
			{
				PrintUsage(argv[0]);
				return std::nullopt;
			}
			(argument == "--geometry-budget" ? arguments.geometryBudgetMiB
			                                 : arguments.textureBudgetMiB) = *mebibytes;
		}
		else if (argument == "--no-ray-tracing")
			arguments.noRayTracing = true;
		else if (argument == "--ray-shadows")
			arguments.rayShadows = true;
		else if (argument == "--no-ray-shadows")
			arguments.rayShadows = false;
		else if (argument == "--ray-occlusion")
			arguments.rayOcclusion = true;
		else if (argument == "--no-ray-occlusion")
			arguments.rayOcclusion = false;
		else if (argument == "--ray-reflections")
			arguments.rayReflections = true;
		else if (argument == "--no-ray-reflections")
			arguments.rayReflections = false;
		else if (argument == "--soft-shadows")
			arguments.softShadows = true;
		else if (argument == "--no-soft-shadows")
			arguments.softShadows = false;
		else if (argument == "--glossy-reflections" && index + 1 < argc)
		{
			const auto level = std::ranges::find(
			    Render::kGlossyReflectionsNames, std::string_view{argv[++index]},
			    [](const auto &named) { return named.first; });
			if (level == Render::kGlossyReflectionsNames.end())
			{
				PrintUsage(argv[0]);
				return std::nullopt;
			}
			arguments.glossyReflections = level->second;
		}
		else if (argument == "--plants" && index + 1 < argc)
		{
			const auto detail = std::ranges::find(
			    Render::kPlantDetailNames, std::string_view{argv[++index]},
			    [](const auto &named) { return named.first; });
			if (detail == Render::kPlantDetailNames.end())
			{
				PrintUsage(argv[0]);
				return std::nullopt;
			}
			arguments.plants = detail->second;
		}
		else if (argument == "--one-step-probes")
			arguments.oneStepProbes = true;
		else if (argument == "--probe-updates" && index + 1 < argc)
		{
			const auto level = std::ranges::find(
			    Render::kProbeUpdatesNames, std::string_view{argv[++index]},
			    [](const auto &named) { return named.first; });
			if (level == Render::kProbeUpdatesNames.end())
			{
				PrintUsage(argv[0]);
				return std::nullopt;
			}
			arguments.probeUpdates = level->second;
		}
		else if (argument == "--light-shafts" && index + 1 < argc)
		{
			const auto level = std::ranges::find(
			    Render::kLightShaftsNames, std::string_view{argv[++index]},
			    [](const auto &named) { return named.first; });
			if (level == Render::kLightShaftsNames.end())
			{
				PrintUsage(argv[0]);
				return std::nullopt;
			}
			arguments.lightShafts = level->second;
		}
		else if (argument == "--fine-occlusion")
			arguments.fineOcclusion = true;
		else if (argument == "--no-fine-occlusion")
			arguments.fineOcclusion = false;
		else if (argument == "--cinematic-hair")
			arguments.cinematicHair = true;
		else if (argument == "--no-cinematic-hair")
			arguments.cinematicHair = false;
		else if (argument == "--smooth-ui")
			arguments.smoothUi = true;
		else if (argument == "--no-smooth-ui")
			arguments.smoothUi = false;
		else if (argument == "--fine-smoke")
			arguments.fineSmoke = true;
		else if (argument == "--no-fine-smoke")
			arguments.fineSmoke = false;
		else if (argument == "--fine-water")
			arguments.fineWater = true;
		else if (argument == "--no-fine-water")
			arguments.fineWater = false;
		else if (argument == "--motion-blur")
			arguments.motionBlur = true;
		else if (argument == "--no-motion-blur")
			arguments.motionBlur = false;
		else if (argument == "--no-opacity-micromaps")
			arguments.noOpacityMicromaps = true;
		else if (argument == "--no-mega-geometry")
			arguments.noMegaGeometry = true;
		else if (argument == "--antialiasing" && index + 1 < argc)
		{
			// Retired with MSAA: a launcher or a script that still gives it starts the program all the
			// same.
			++index;
			Core::Log(
			    Core::Severity::Warning, kArguments,
			    "--antialiasing is ignored: anti-aliasing is temporal, and there is no other");
		}
		else if (argument == "--ui-stencil" && index + 1 < argc)
			arguments.uiStencil = argv[++index];
		else if (argument == "--no-sound")
			arguments.noSound = true;
		else if (argument == "--jack")
			arguments.jack = true;
		else if (argument == "--gpu" && index + 1 < argc)
			arguments.gpu = argv[++index];
		else if (argument == "--user-dir" && index + 1 < argc)
			arguments.userDirectory = std::filesystem::absolute(argv[++index]);
		else if (argument == "--screenshot" && index + 1 < argc)
			arguments.screenshotPath = std::filesystem::absolute(argv[++index]);
		else if (argument == "--run" && index + 1 < argc)
		{
			auto command = ParseRunCommand(argv[++index]);
			if (!command)
			{
				PrintUsage(argv[0]);
				return std::nullopt;
			}
			arguments.commands.push_back(std::move(*command));
		}
		else if (argument == "--view" && index + 1 < argc)
		{
			const std::vector<std::string> names = SplitNames(argv[++index]);
			if (names.empty())
			{
				PrintUsage(argv[0]);
				return std::nullopt;
			}
			for (const std::string &name : names)
				arguments.commands.push_back(
				    {.line = "view " + name + " on", .frame = 0, .simulationSeconds = std::nullopt});
		}
		else if (argument == "--offscreen")
			arguments.offscreen = arguments.noSound = true;
		else if (argument == "--parallel-systems")
			arguments.parallelSystems = true;
		else if (argument == "--after-frames" && index + 1 < argc)
		{
			const auto frames = ParseCount(argv[++index]);
			if (!frames)
			{
				PrintUsage(argv[0]);
				return std::nullopt;
			}
			arguments.screenshotAfterFrames = *frames;
		}
		else if (argument == "--frame-step" && index + 1 < argc)
		{
			const auto seconds = ParseStep(argv[++index]);
			if (!seconds)
			{
				PrintUsage(argv[0]);
				return std::nullopt;
			}
			arguments.frameStep = *seconds;
		}
		else if (argument == "--record" && index + 2 < argc)
		{
			const auto from = Core::ParseNumber<double>(argv[++index]);
			const auto to = ParsePositive(argv[++index]);
			if (!from || !(*from >= 0.0) || !to)
			{
				PrintUsage(argv[0]);
				return std::nullopt;
			}
			record.from = *from;
			record.to = *to;
		}
		else if (argument == "--record-samples" && index + 1 < argc)
		{
			const auto samples = Core::ParseNumber<std::uint32_t>(argv[++index]);
			if (!samples || *samples == 0 || *samples > kMostRecordSamples)
			{
				PrintUsage(argv[0]);
				return std::nullopt;
			}
			record.samples = *samples;
		}
		else if (argument == "--record-shutter" && index + 1 < argc)
		{
			const auto shutter = ParsePositive(argv[++index]);
			if (!shutter || *shutter > 1.0)
			{
				PrintUsage(argv[0]);
				return std::nullopt;
			}
			record.shutter = *shutter;
		}
		else if (argument == "--record-lead" && index + 1 < argc)
		{
			const auto lead = Core::ParseNumber<double>(argv[++index]);
			if (!lead || !(*lead >= 0.0))
			{
				PrintUsage(argv[0]);
				return std::nullopt;
			}
			record.lead = *lead;
		}
		else if (argument == "--record-careful")
			record.careful = true;
		else if (argument == "--best")
			arguments.best = true;
		else if (argument == "--record-pictures" && index + 1 < argc)
			record.pictures = std::filesystem::absolute(argv[++index]);
		else if (argument == "--record-sound" && index + 1 < argc)
			record.sound = std::filesystem::absolute(argv[++index]);
		else if (argument == "--benchmark" && index + 1 < argc)
		{
			const auto frames = ParseCount(argv[++index]);
			if (!frames)
			{
				PrintUsage(argv[0]);
				return std::nullopt;
			}
			arguments.benchmarkFrames = *frames;
		}
		else if (argument == "--window" && index + 1 < argc)
		{
			const std::string_view size{argv[++index]};
			const std::size_t cross = size.find('x');
			const auto width =
			    cross == std::string_view::npos ? std::nullopt : ParseCount(size.substr(0, cross));
			const auto height =
			    cross == std::string_view::npos ? std::nullopt : ParseCount(size.substr(cross + 1));
			if (!width || !height)
			{
				PrintUsage(argv[0]);
				return std::nullopt;
			}
			arguments.windowWidth = width;
			arguments.windowHeight = height;
		}
		else
		{
			PrintUsage(argv[0]);
			return std::nullopt;
		}
	}
	if (arguments.best)
		TakeBest(arguments);
	if (record.to > 0.0 || !record.pictures.empty() || !record.sound.empty())
	{
		arguments.record = std::move(record);
		arguments.offscreen = true;
		arguments.noSound = true;
		if (const std::string_view problem = RecordingProblem(arguments); !problem.empty())
		{
			std::cerr << problem << '\n';
			PrintUsage(argv[0]);
			return std::nullopt;
		}
	}
	return arguments;
}


std::vector<std::string> TakeDueCommands(
    std::vector<RunCommand> &pending, std::uint64_t frame, double runSeconds)
{
	std::vector<std::string> due;
	std::erase_if(
	    pending,
	    [&](RunCommand &command)
	    {
		    const bool now = IsDue(command, frame, runSeconds);
		    if (now)
			    due.push_back(std::move(command.line));
		    return now;
	    });
	return due;
}


bool AnyCommandDue(std::span<const RunCommand> pending, std::uint64_t frame, double runSeconds)
{
	return std::ranges::any_of(
	    pending, [&](const RunCommand &command) { return IsDue(command, frame, runSeconds); });
}
} // namespace Jettison::App
