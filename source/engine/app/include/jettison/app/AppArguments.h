#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include <jettison/render/LightShafts.h>
#include <jettison/render/PathSettings.h>
#include <jettison/render/Plants.h>
#include <jettison/render/Probes.h>

namespace Jettison::App
{
// The geometry and texture budgets' bound in MiB, 4 TiB, for --geometry-budget, --texture-budget and
// their settings alike.
inline constexpr double kMaxBudgetMiB = 4.0 * 1024.0 * 1024.0;

// A console line given with --run, and when it runs: before the first frame, or, written
// "@<frame> <line>", at the start of that frame (the first is 1), or, written "@<seconds>s <line>",
// at the start of the first frame the run's own elapsed seconds have reached that time.
struct RunCommand
{
	std::string line;
	std::uint64_t frame{0};
	std::optional<double> simulationSeconds;

	friend bool operator==(const RunCommand &, const RunCommand &) = default;
};

// A stretch of the run written out as it is drawn (--record and the flags beside it),
// docs/recording.md.
struct RecordArguments
{
	// In the run's own seconds: the first picture is of the first, and there is none of the second.
	double from{0.0};
	double to{0.0};

	// Where the pictures go (--record-pictures), a file or a pipe, each raw and whole after the last:
	// four bytes a pixel, blue first; and the sound (--record-sound), a WAV file. Empty for neither,
	// though not both.
	std::filesystem::path pictures{};
	std::filesystem::path sound{};

	// How many frames are drawn for each picture, which is their mean (--record-samples), at times
	// spread over this share of its step from its start (--record-shutter): a camera's shutter at 180
	// degrees.
	std::uint32_t samples{1};
	double shutter{0.5};

	// The seconds before the first picture that are drawn and not written (--record-lead), for what
	// builds up over frames to have settled: a history, or a plume of smoke, which takes as long as its
	// particles live.
	double lead{5.0};

	// Every sample waited for as it is drawn (--record-careful), which is slower: for a stretch that
	// ended for one found wanting late (Recorder::Take).
	bool careful{false};
};

// What the executable was asked to run. argv is read once, here, so the app shell is handed a
// description of the run instead of a command line: render_test and the samples share
// the shell, and none of them has to know how the flags are spelled.
struct AppArguments
{
	// The headless render test: the sequence of stages the shell hands to SmokeSequence.
	bool smokeTest{false};

	// The text the engine and its game read, told on the standard output from their registrations, with
	// no window, device or sound (--describe).
	bool describe{false};

	// All that is wrong with the text the program reads told on the standard output, the world started
	// and nothing drawn (--check); the run fails if anything is. With --scene, that scene in place of
	// the content's.
	bool check{false};

	// Console lines taken from other programs of the user's while the run goes on (--listen,
	// ConsoleSocket.h); never set in a shipped build, which refuses the flag.
	bool listen{false};

	// The engine's assets, its shaders, fonts and the shell's own screens and strings: a directory, or
	// a pack of one (vfs/Pack.h), mounted as "engine" at the bottom. Defaults to the tree the build
	// stages beside the executable, or, where there is none, the pack of the same name beside it, as
	// a shipped build has; --assets names either.
	std::filesystem::path assets;

	// The game's content over them, its definitions, scenes, models and sounds, mounted as "base"
	// under the user's mods: found as the assets are, from the program's own subdirectory, and named
	// with --content. Empty for none: the engine with no game's content.
	std::filesystem::path content;

	// The scene graph file loaded at start-up (--scene), and an optional second file to write it back
	// to. Empty for the game's own (Game::DefaultScene), read through the mounts.
	std::filesystem::path scenePath;
	std::filesystem::path saveScenePath;

	// A measurement of the frame: this many frames timed after a warm-up, the GPU's time in each pass
	// and the frame's counts printed, and the window closed. None when zero.
	std::uint32_t benchmarkFrames{0};

	// The window's size, in place of the default; the smoke test's own wins over it.
	std::optional<std::uint32_t> windowWidth;
	std::optional<std::uint32_t> windowHeight;

	// Ambient occlusion (--ambient-occlusion, --no-ambient-occlusion; the renderer's choice for the
	// device without either) and bloom's strength (--bloom, 0 for none), as the renderer starts; the
	// dev tools change both.
	std::optional<bool> ambientOcclusion;
	float bloom{0.04f};

	// Part of the name of the GPU to draw with, in place of the one the renderer chooses (the one
	// with the monitor on it, then a discrete one): "5060", "llvmpipe". Start-up fails, listing the
	// GPUs, when no usable one has it.
	std::string gpu;

	// An optional render path turned off (--no-meshlets, --no-ray-tracing, --no-opacity-micromaps,
	// --no-mega-geometry), over the settings render.meshlets, render.rayTracing,
	// render.opacityMicromaps and render.megaGeometry, which turn one off with false; the device's own
	// lack of one is the renderer's to report.
	bool noMeshlets{false};
	bool noRayTracing{false};
	bool noOpacityMicromaps{false};
	bool noMegaGeometry{false};

	// The sun's and the local lights' shadows by rays (--ray-shadows, --no-ray-shadows), over the
	// setting render.rayShadows; the renderer's choice for the device without either
	// (Render::PathSettings::rayShadows).
	std::optional<bool> rayShadows;

	// Ambient occlusion by rays (--ray-occlusion, --no-ray-occlusion), over the setting
	// render.rayOcclusion; the renderer's choice for the device without either
	// (Render::PathSettings::rayOcclusion).
	std::optional<bool> rayOcclusion;

	// Reflections by rays (--ray-reflections, --no-ray-reflections), over the setting
	// render.rayReflections; the renderer's choice for the device without either
	// (Render::PathSettings::rayReflections).
	std::optional<bool> rayReflections;

	// The sun's shadow as wide at its edge as the sun's disc makes it (--soft-shadows,
	// --no-soft-shadows), over the setting render.softShadows; hard without either
	// (Render::PathSettings::softShadows).
	std::optional<bool> softShadows;

	// What rougher surfaces mirror by rays, blurred as they are rough (--glossy-reflections), over the
	// setting render.glossyReflections; the environment's cube without either
	// (Render::PathSettings::glossyReflections).
	std::optional<Render::GlossyReflections> glossyReflections;

	// The game UI's curves and slopes blended with what is behind them (--smooth-ui, --no-smooth-ui),
	// over the setting render.smoothUi; the renderer's choice for the device without either
	// (Render::PathSettings::smoothUi).
	std::optional<bool> smoothUi;

	// Ambient occlusion found for every pixel or for one in four (--fine-occlusion,
	// --no-fine-occlusion), over the setting render.fineOcclusion; empty for the setting's
	// (Render::IRenderer::SetFineOcclusion).
	std::optional<bool> fineOcclusion;

	// Hair at its best or everyday (--cinematic-hair, --no-cinematic-hair), over the setting
	// render.cinematicHair; empty for the setting's (Render::IRenderer::SetCinematicHair).
	std::optional<bool> cinematicHair;

	// Smoke's light worked out at each pixel or once for each puff (--fine-smoke, --no-fine-smoke),
	// over the setting render.fineSmoke; empty for the setting's (Render::IRenderer::SetFineSmoke).
	std::optional<bool> fineSmoke;

	// Water's rays traced at each pixel or for one in four (--fine-water, --no-fine-water), over
	// the setting render.fineWater; empty for the setting's (Render::IRenderer::SetFineWater).
	std::optional<bool> fineWater;

	// What moves blurred in play (--motion-blur, --no-motion-blur), over the setting render.motionBlur;
	// empty for the setting's (Render::IRenderer::SetMotionBlur). A look and no quality, so --best
	// leaves it.
	std::optional<bool> motionBlur;

	// How much of a terrain's plants is drawn (--plants off, on or high), over the setting
	// render.plants; empty for the setting's (Render::IRenderer::SetPlants).
	std::optional<Render::PlantDetail> plants;

	// How a room's bounced light follows what changes (--probe-updates off, on or high), over the
	// setting render.probeUpdates; empty for the setting's (Render::IRenderer::SetProbeUpdates).
	std::optional<Render::ProbeUpdates> probeUpdates;

	// The probes filled by the one program (--one-step-probes; Render::RendererOptions::oneStepProbes).
	bool oneStepProbes{false};

	// How well the light a haze scatters is drawn (--light-shafts), over the setting
	// render.lightShafts; empty for the setting's (Render::IRenderer::SetLightShafts).
	std::optional<Render::LightShafts> lightShafts;

	// The UI stencil's format forced (--ui-stencil s8, d24 or d32), for a run that draws a fallback
	// the device would not choose (Render::PathSettings::uiStencil); empty for the renderer's
	// choice.
	std::string uiStencil;

	// The meshlet page pool's slots (--meshlet-pool), 0 for the renderer's default: a small pool
	// shows the streaming give way (Render::RendererOptions::meshletPoolSlots).
	std::uint32_t meshletPoolSlots{0};

	// The geometry budget in MiB (--geometry-budget), a fraction of one too, over the setting
	// render.geometryBudget; 0 for the setting's or the renderer's default
	// (Render::RendererOptions::geometryBudget). Less than kMaxBudgetMiB.
	double geometryBudgetMiB{0.0};

	// The texture budget in MiB (--texture-budget), as the geometry budget's, over the setting
	// render.textureBudget (Render::RendererOptions::textureBudget).
	double textureBudgetMiB{0.0};

	// A frame written to a PNG and the run ended (--screenshot): the frame after this many in a row
	// drawn with nothing loading (--after-frames), so what the scene streams in is in it. Empty for
	// none. The console's screenshot command writes one without ending the run.
	std::filesystem::path screenshotPath;
	std::uint32_t screenshotAfterFrames{30};

	// Seconds each frame moves the clocks on, the simulation's and presentation's, however long it
	// took to draw, and none while anything is loading (--frame-step): with a screenshot, the frame
	// is then the same in every run. Zero for the wall clock.
	double frameStep{0.0};

	// With a frame step, offscreen and unheard, which a recording is without being told.
	std::optional<RecordArguments> record;

	// Every costly part of the picture at its best (--best), each but where a flag of its own says
	// otherwise: the ray-traced ones too on a CPU, soft shadows, glossy reflections, hair, the finest
	// levels of detail and the largest budgets. For a recording, or a card with time to spare.
	bool best{false};

	// Console lines run as if typed (--run), in the order given among those due on one frame: a
	// camera placed for a screenshot, say, or a vehicle moved and a screenshot some frames later. And
	// the debug views and overlays shown from the first frame (--view), each as the console's "view".
	std::vector<RunCommand> commands;

	// Sound played to miniaudio's null backend, in place of the machine's device: everything sounds
	// as it would, at the pace it would, and nothing is heard or touches the sound system. The smoke
	// test always plays so, and --offscreen sets it: a run nobody sees is one nobody expects to hear.
	bool noSound{false};

	// Sound out and in by the machine's JACK (--jack), as the setting audio.output has it for every
	// run. No sound (noSound) goes before it.
	bool jack{false};

	// The world's systems run side by side where their declared access lets them (--parallel-systems,
	// Sim::SimWorld::SetParallelSystems), for a profile of a step; one after another without.
	bool parallelSystems{false};

	// Drawn offscreen, with no display or surface (render/IRenderer.h, RendererOptions::offscreen):
	// a GPU run with no window on any desktop. The console takes lines through --run alone.
	bool offscreen{false};

	// Where the user's files go, in place of the XDG directories: settings under <dir>/config, saves
	// under <dir>/data. The headless run with none named uses a directory of its own it removes as it
	// ends, so a test neither reads nor writes the settings and saves of whoever runs it.
	std::optional<std::filesystem::path> userDirectory;
};

// Resolves the default assets and content - each the tree beside the executable, or its pack; no
// content for no subdirectory - then reads the flags. Returns nothing, having printed the usage line,
// when an argument is not understood; the caller exits with failure.
std::optional<AppArguments> ParseAppArguments(
    int argc, char **argv, const std::filesystem::path &assetSubdirectory,
    const std::filesystem::path &contentSubdirectory = {});

// Removes from pending, and returns in their order, the lines due on this frame: those at or after
// their frame, or at or after their time, in the run's elapsed seconds. Each is taken once.
std::vector<std::string> TakeDueCommands(
    std::vector<RunCommand> &pending, std::uint64_t frame, double runSeconds);

// Whether TakeDueCommands would take any.
bool AnyCommandDue(std::span<const RunCommand> pending, std::uint64_t frame, double runSeconds);
} // namespace Jettison::App
