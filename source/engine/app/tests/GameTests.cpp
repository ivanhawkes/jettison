#include "Application.h"
#include "Fixture.h"
#include "RunLog.h"

#include <GLFW/glfw3.h>
#include <doctest/doctest.h>

#include <unistd.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <fstream>
#include <iostream>
#include <memory>
#include <optional>
#include <span>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include <jettison/animation/Components.h>
#include <jettison/core/Config.h>
#include <jettison/core/File.h>
#include <jettison/core/Log.h>
#include <jettison/cues/CueQueue.h>
#include <jettison/cues/Tags.h>
#include <jettison/ecs/Scheduler.h>
#include <jettison/host/Session.h>
#include <jettison/input/Actions.h>
#include <jettison/physics/Components.h>
#include <jettison/physics/PhysicsWorld.h>
#include <jettison/profile/FrameEvents.h>
#include <jettison/reflect/Reflect.h>
#include <jettison/render/IRenderer.h>
#include <jettison/scene/Components.h>
#include <jettison/scene/Scene.h>
#include <jettison/scene/Terrain.h>
#include <jettison/sim/Events.h>
#include <jettison/sim/Predictor.h>
#include <jettison/sim/SaveGame.h>
#include <jettison/sim/SimWorld.h>
#include <jettison/test/Checks.h>
#include <jettison/test/HeadlessImGui.h>
#include <jettison/test/LogCapture.h>
#include <jettison/test/Scratch.h>

#include <jettison/ui/StringTable.h>
#include <jettison/ui/UiSystem.h>
#include <jettison/vfs/FileSystem.h>

#include <RmlUi/Core/Context.h>
#include <RmlUi/Core/ElementDocument.h>

using namespace Jettison;

namespace Jettison::App
{
// The shell's stages that need no window: its user directory, resources and scene, its saves, and
// its frame's order.
struct ApplicationProbe
{
	static void Start(Application &shell)
	{
		shell.InitUser();
		shell.InitResources();
		shell.InitScene();
	}


	static void Reload(Application &shell)
	{
		shell.ReloadScene();
	}


	static void Shutdown(Application &shell)
	{
		shell.Shutdown();
	}


	// As the shell is while its frame loop runs, for one that an error takes out of it.
	static void Loop(Application &shell)
	{
		shell.m_state = Application::State::Running;
	}


	static bool Save(Application &shell, std::string_view name)
	{
		return shell.SaveTo(name);
	}


	static bool Load(Application &shell, std::string_view name)
	{
		return shell.LoadFrom(name);
	}


	static void RunLine(Application &shell, const std::string &line)
	{
		shell.RunCommandLine(line);
	}


	// The last thing the console says to the line.
	static std::string Ask(Application &shell, std::string_view line)
	{
		return shell.m_console.Ask(line).back().text;
	}


	// The run's end, as the frame loop ends it.
	static void FinishRun(Application &shell)
	{
		shell.FinishRun();
	}


	static void Judge(const Application &shell)
	{
		shell.JudgeRun();
	}


	static void Resync(Application &shell)
	{
		shell.Resync();
	}


	static std::vector<std::string> Order(const Application &shell, Ecs::TickPhase phase)
	{
		return shell.m_frame.Order(phase);
	}


	static std::vector<std::pair<std::string, std::string>> Ambiguities(
	    const Application &shell, Ecs::TickPhase phase)
	{
		return shell.m_frame.Ambiguities(phase);
	}


	static Sim::SimWorld &World(Application &shell)
	{
		return shell.m_pSession->World();
	}


	// Adds the console command `ran <word>`, which notes its word in `ran`.
	static void NoteRuns(Application &shell, std::vector<std::string> &ran)
	{
		shell.m_console.RegisterCommand(
		    "ran", "Notes that its line ran",
		    [&ran](Console::Console &, std::span<const std::string> arguments)
		    { ran.push_back(arguments.empty() ? "" : arguments[0]); });
	}


	// Gives the shell these --run lines still to run, and runs those due when the run has gone on
	// this long.
	static void RunDueAt(Application &shell, double runSeconds, std::vector<RunCommand> pending)
	{
		shell.m_pendingCommands = std::move(pending);
		shell.m_runSeconds = runSeconds;
		shell.RunDueCommands();
	}


	static void Show(Application &shell, Sim::SimWorld *world, ShownSteps steps)
	{
		shell.Show(world, std::move(steps));
	}


	// The world once any steps under way beside the frame are taken in, as a game reaches it.
	static Sim::SimWorld &FinishedWorld(Application &shell)
	{
		return shell.World();
	}


	// A frame's simulation and sync phases, after the steps of the frame before are taken in, as a
	// frame's start takes them.
	static void SimulationFrame(Application &shell, double seconds)
	{
		shell.FinishStep();
		shell.m_frame.Run(Ecs::TickPhase::Simulation, shell.m_pScene->Registry(), seconds);
		shell.m_frame.Run(Ecs::TickPhase::Sync, shell.m_pScene->Registry(), seconds);
	}


	// Whether the steps begun beside the frame are still to be taken in.
	static bool Stepping(const Application &shell)
	{
		return shell.m_stepping;
	}


	static ViewList &Views(Application &shell)
	{
		return shell.m_views;
	}


	static void ReadViews(Application &shell)
	{
		shell.ReadViews();
	}


	static void DrawOverlays(Application &shell)
	{
		shell.m_views.Draw(shell.m_debugDraw);
	}


	// Ends a frame as Tick does, the last of so many of a benchmark's. It is said to have taken so
	// long, all of it one event's, and not timed: a machine that is busy makes any frame a slow one.
	static void FinishFrameOf(
	    Application &shell, std::string name, std::chrono::duration<double> took,
	    std::uint32_t benchmarkFrame = 0)
	{
		shell.m_benchmarkFrame = benchmarkFrame;
		const std::array events{Profile::FrameEvent{"pipelines", std::move(name), took.count()}};
		shell.FinishFrame({took.count(), events});
	}


	static void Tick(Application &shell)
	{
		shell.Tick();
	}


	// When the frame last begun read its clock.
	static std::chrono::steady_clock::time_point FrameStart(const Application &shell)
	{
		return shell.m_frameStart;
	}


	static void Record(Application &shell, const RecordArguments &recording)
	{
		shell.m_recorder.emplace(recording, 1.0 / 60.0);
	}


	static void DeliverCues(Application &shell)
	{
		shell.DeliverCues(shell.m_pScene->Registry());
	}


	static void InitRumble(Application &shell)
	{
		shell.InitRumble();
	}


	static PadLevels ShakePads(Application &shell, double seconds, bool focused = true)
	{
		return shell.ShakePads(seconds, focused);
	}


	static void StreamTerrain(Application &shell)
	{
		shell.StreamTerrain();
	}


	static const Sim::Stepper &Stepper(const Application &shell)
	{
		return *shell.m_simStepper;
	}


	static void SetRenderer(Application &shell, std::unique_ptr<Render::IRenderer> renderer)
	{
		shell.m_pRenderer = std::move(renderer);
	}


	// The renderer started with the shell's settings, as InitRenderer starts it.
	static void StartRenderer(Application &shell, std::unique_ptr<QuietRenderer> renderer)
	{
		Render::RendererOptions options;
		shell.m_display->Fill(options);
		renderer->Start(options);
		shell.m_display->Started(*renderer);
		shell.m_pRenderer = std::move(renderer);
	}


	static void RenderPhase(Application &shell)
	{
		shell.m_frame.Run(Ecs::TickPhase::Render, shell.m_pScene->Registry(), 0.0);
	}


	static void ShowSequence(Application &shell)
	{
		shell.ShowSequence(shell.m_pScene->Registry());
	}


	// The game UI made over a renderer of the test's, as InitUi makes it once a window is open.
	static void OpenUi(Application &shell, std::unique_ptr<Render::IRenderer> renderer)
	{
		shell.m_pRenderer = std::move(renderer);
		shell.InitUi();
	}


	// The shell as a game composed into it reads it.
	static Shell &AsShell(Application &shell)
	{
		return shell;
	}


	static std::string Language(Application &shell)
	{
		return std::string{shell.m_pUi->Strings().Language()};
	}


	static Scene::Scene &SceneOf(Application &shell)
	{
		return *shell.m_pScene;
	}


	static bool SceneReady(const Application &shell)
	{
		return shell.SceneReady();
	}


	static Ui::UiSystem &UiOf(Application &shell)
	{
		return *shell.m_pUi;
	}


	static void BeginPrefetch(Application &shell)
	{
		shell.BeginPrefetch();
	}


	// The scene's hold begun, as if long ago by the wall clock.
	static void BeginPrefetchLongAgo(Application &shell)
	{
		shell.BeginPrefetch();
		shell.m_prefetchStart -= std::chrono::hours{1};
	}
};
} // namespace Jettison::App

namespace
{
// A game of no genre on the shell's seams alone: a frame system after the shell's sync, a save section
// and detail of its own, and the scenes it is shown.
class SeamGame final : public App::Game
{
  public:
	void RegisterFrame(Ecs::Scheduler &frame, App::Shell & /*shell*/) override
	{
		frame.Register(
		    {"test.frame", Ecs::TickPhase::Sync, {}, {after}, [](entt::registry &, double) {}});
	}


	void SceneLoaded(App::Shell &shell) override
	{
		++loaded;
		readyWhenLoaded.push_back(shell.SceneReady());
	}


	void SceneUnloading(App::Shell & /*shell*/) override
	{
		++unloading;
	}


	void WriteSave(Sim::SaveGame &save, App::Shell & /*shell*/) override
	{
		save.info.details.push_back({"test.owner", owner});
		save.AddSection("Test.Game", section);
	}


	void ReadSave(const Sim::SaveGame &save, App::Shell & /*shell*/) override
	{
		if (save.info.Detail("test.owner") != owner)
			throw std::runtime_error("not this game's save");
		const Sim::SaveSection *found = save.FindSection("Test.Game");
		read = found ? found->data : std::vector<std::byte>{};
	}


	void Loaded(App::Shell & /*shell*/) override
	{
		if (pApplication)
			restored.emplace_back(
			    App::ApplicationProbe::World(*pApplication).Clock().Now(),
			    App::ApplicationProbe::Stepper(*pApplication).Current().time);
		if (failRestore)
			throw std::runtime_error("no company to restore");
	}

	std::string after{"sim.sync"};
	std::string owner{"seams"};
	std::vector<std::byte> section{std::byte{7}, std::byte{0}, std::byte{42}};
	std::vector<std::byte> read;
	int loaded{0};
	int unloading{0};
	std::vector<bool> readyWhenLoaded;

	// The shell whose world and snapshots a restore reads, and the times it read: the world's, then
	// the snapshot's.
	App::Application *pApplication{nullptr};
	std::vector<std::pair<double, double>> restored;
	bool failRestore{false};
};


// A world of the game's own, as its server would start it: the shell's components with physics, a body
// in it, and the body shown in the snapshots already, which the shell then does not show again; or a
// content phase that fails.
class SeamWorld final : public Host::Game
{
  public:
	void LoadContent(
	    const Vfs::FileSystem & /*files*/, std::span<const Host::Package> /*packages*/,
	    Sim::DefinitionRegistry & /*definitions*/) override
	{
		if (failContent)
			throw std::runtime_error{"no market"};
	}


	void RegisterWorld(Sim::SimWorld &world, const Sim::DefinitionRegistry & /*definitions*/) override
	{
		world.RegisterComponent<Sim::Transform>();
		world.RegisterComponent<Sim::InFrame>();
		Physics::PhysicsWorld::Attach(world);
		world.RegisterComponent<Sim::ControlledBy>();
		world.ShowInSnapshots<Physics::Body>();
	}


	void CreateInitialState(Sim::SimWorld &world) override
	{
		entt::registry &registry = world.Registry();
		const entt::entity crate = registry.create();
		registry.emplace<Sim::Transform>(crate);
		registry.emplace<Physics::Body>(crate, Physics::Body{Physics::BodyKind::Static, "crate"});
	}

	bool failContent{false};
};


// A game with a definition and a component of its own.
struct Crate
{
	std::string label;
	float mass{20.0f};
	std::string holds;
};

struct Stowed
{
	std::int32_t slot{0};
};

class CrateWorld final : public Host::Game
{
  public:
	void RegisterTypes() override
	{
		static const bool registered = []
		{
			constexpr Reflect::Attribute kSaved = Reflect::Attribute::Saved;
			Reflect::RegisterType<Crate>("Seam.Crate")
			    .Field<&Crate::label>("label", kSaved)
			    .Field<&Crate::mass>("mass", kSaved, Reflect::kPositive)
			    .Field<&Crate::holds>("holds", kSaved);
			Reflect::RegisterType<Stowed>("Seam.Stowed").Field<&Stowed::slot>("slot", kSaved);
			return true;
		}();
		(void)registered;
	}


	void LoadContent(
	    const Vfs::FileSystem & /*files*/, std::span<const Host::Package> /*packages*/,
	    Sim::DefinitionRegistry &definitions) override
	{
		definitions.Load<Crate>("defs/crates", {1});
		for (const std::string &name : definitions.Names<Crate>())
			if (const std::string &holds = definitions.Find<Crate>(name)->holds;
			    !holds.empty() && definitions.Find<Crate>(holds) == nullptr)
				throw std::runtime_error{
				    std::format("defs/crates/{} holds no crate '{}'", name, holds)};
	}


	void RegisterWorld(Sim::SimWorld &world, const Sim::DefinitionRegistry & /*definitions*/) override
	{
		Physics::ComposePhysicalWorld(world);
		world.RegisterComponent<Stowed>();
	}
};


// Two rows of balls thrown at each other, so the steps have contacts to make.
class BallsWorld final : public Host::Game
{
  public:
	void RegisterWorld(Sim::SimWorld &world, const Sim::DefinitionRegistry & /*definitions*/) override
	{
		world.RegisterComponent<Sim::Transform>();
		world.RegisterComponent<Sim::InFrame>();
		Physics::PhysicsWorld &physics = Physics::PhysicsWorld::Attach(world);
		Physics::ShapeDefinition ball;
		ball.kind = Physics::ShapeKind::Sphere;
		ball.radius = 1.0f;
		physics.DefineShape("ball", ball);
	}


	void CreateInitialState(Sim::SimWorld &world) override
	{
		entt::registry &registry = world.Registry();
		for (int index = 0; index < 20; ++index)
			for (const double side : {-1.0, 1.0})
			{
				const entt::entity entity = registry.create();
				registry.emplace<Sim::Transform>(
				    entity,
				    Sim::Transform{{side * 6.0, 0.0, index * 1.5}, glm::dquat{1.0, 0.0, 0.0, 0.0}});
				registry.emplace<Sim::InFrame>(entity, Sim::FrameId("balls"));
				registry.emplace<Physics::Body>(
				    entity, Physics::Body{Physics::BodyKind::Dynamic, "ball", 100.0f});
				registry.emplace<Physics::Velocity>(
				    entity, Physics::Velocity{{static_cast<float>(-side * 8.0), 0.0f, 0.0f}, {}});
			}
	}
};


// The balls' world, whose step fails on its third step.
class FailingWorld final : public Host::Game
{
  public:
	void RegisterWorld(Sim::SimWorld &world, const Sim::DefinitionRegistry &definitions) override
	{
		m_balls.RegisterWorld(world, definitions);
		world.RegisterSystem(
		    {"test.fail",
		     Ecs::TickPhase::Simulation,
		     {},
		     {},
		     [this](entt::registry &, double)
		     {
			     if (++m_steps == 3)
				     throw std::runtime_error{"the third step fails"};
		     }});
	}

  private:
	BallsWorld m_balls;
	int m_steps{0};
};


// A game of two players, the second of whom has a gamepad: what happens is the one's the cue names.
class ShakenGame final : public App::Game
{
  public:
	std::optional<Input::PlayerDevice> Feels(const Cues::Cue &cue) const override
	{
		return cue.Get<double>("second") != nullptr ? Input::Pad(1)
		                                            : Input::PlayerDevice::KeyboardMouse;
	}
};


// A game that asks, or not, for its world to step beside the frame.
class BesideGame final : public App::Game
{
  public:
	explicit BesideGame(bool beside) : m_beside{beside}
	{
	}


	bool StepsBesideFrame() const override
	{
		return m_beside;
	}

  private:
	bool m_beside;
};


// A game that notes each time it is asked for the player's input.
class ListeningGame final : public App::Game
{
  public:
	explicit ListeningGame(std::vector<std::string> &calls) : m_calls{calls}
	{
	}


	void PollInput(const Input::InputSystem & /*input*/, App::Shell & /*shell*/) override
	{
		m_calls.push_back("input");
	}

  private:
	std::vector<std::string> &m_calls;
};


struct VehicleEvent
{
	entt::entity vehicle{entt::null};
	int count{0};
};


App::AppArguments WindowlessArguments(const std::filesystem::path &user)
{
	App::AppArguments arguments;
	arguments.assets = JETTISON_ASSET_SOURCE_DIR;
	arguments.userDirectory = user;
	arguments.noSound = true;
	return arguments;
}
} // namespace


TEST_CASE("Game: the shell with no game composed into it registers no market, trader, fleet or ship")
{
	// The shell alone, started: its own world, its commands and console's, and no game.
	// Nothing of the space-trading sample is in this suite's link, so a type of the sample's that
	// resolved would be the shell's own registering it.
	const auto user =
	    std::filesystem::temp_directory_path() / ("jettison-neutral-tests-" + std::to_string(getpid()));
	std::error_code error;
	std::filesystem::remove_all(user, error);
	App::Application shell{WindowlessArguments(user), "Neutral"};
	App::ApplicationProbe::Start(shell);
	const Sim::SimWorld &world = App::ApplicationProbe::World(shell);
	constexpr std::array<std::string_view, 9> kSample{
	    "Shell.Market", "Shell.MarketDefinition", "Shell.Good",
	    "Shell.Trade",  "Shell.Trader",           "Shell.Hold",
	    "Shell.Purse",  "Shell.BuyShip",          "Shell.ShipForSale"};
	for (const std::string_view name : kSample)
	{
		CAPTURE(name);
		CHECK_FALSE(Reflect::Resolve(name));
	}

	// The world is what the shell draws and picks with, physics alone: no component of the sample's,
	// and no service but physics.
	const std::vector<std::string> components = world.ComponentNames();
	CHECK(std::ranges::find(components, "Sim.Transform") != components.end());
	for (const std::string_view name : kSample)
		CHECK(std::ranges::find(components, name) == components.end());
	CHECK(world.ServiceNames() == std::vector<std::string>{"physics"});
	App::ApplicationProbe::Shutdown(shell);
	std::filesystem::remove_all(user, error);
}


TEST_CASE("Game: no two of the shell's systems that conflict are left to registration order")
{
	const auto user =
	    std::filesystem::temp_directory_path() / ("jettison-order-tests-" + std::to_string(getpid()));
	std::error_code error;
	std::filesystem::remove_all(user, error);
	App::Application shell{WindowlessArguments(user), "Order"};
	App::ApplicationProbe::Start(shell);
	const auto named = [](const std::vector<std::pair<std::string, std::string>> &pairs)
	{
		std::vector<std::string> names;
		names.reserve(pairs.size());
		for (const auto &[first, second] : pairs)
			names.push_back(std::format("{} / {}", first, second));
		return names;
	};
	for (const Ecs::TickPhase phase : Ecs::kTickPhases)
	{
		CAPTURE(static_cast<int>(phase));
		CHECK(named(App::ApplicationProbe::Ambiguities(shell, phase)) == std::vector<std::string>{});
	}
	CHECK(
	    named(
	        App::ApplicationProbe::World(shell).Scheduler().Ambiguities(Ecs::TickPhase::Simulation)) ==
	    std::vector<std::string>{});
	App::ApplicationProbe::Shutdown(shell);
	std::filesystem::remove_all(user, error);
}


TEST_CASE("Game: the engine's assets are the engine's, and none of the test content is in them")
{
	// What assets/CMakeLists.txt stages and packs: CMakeLists.txt itself is not staged.
	constexpr std::array<std::string_view, 7> kEngine{"audio",   "bindings", "cloths", "fonts",
	                                                  "shaders", "strings",  "ui"};
	const std::filesystem::path engine{JETTISON_ASSET_SOURCE_DIR};
	const std::filesystem::path content{JETTISON_TEST_CONTENT_DIR};
	std::size_t files = 0;
	for (const auto &entry : std::filesystem::recursive_directory_iterator{engine})
	{
		if (!entry.is_regular_file() || entry.path().filename() == "CMakeLists.txt")
			continue;
		const std::filesystem::path path = entry.path().lexically_relative(engine);
		CAPTURE(path.string());
		CHECK(std::ranges::find(kEngine, path.begin()->string()) != kEngine.end());

		// A file of the engine's the content ships again would be the content's to change, not the
		// engine's: an engine path is the content's at most to read.
		CHECK_FALSE(std::filesystem::exists(content / path));
		++files;
	}
	CHECK(files > 0);
}


TEST_CASE("Game: a state directory that cannot be written costs the crash reports, not the start")
{
	const auto user =
	    std::filesystem::temp_directory_path() / ("jettison-state-tests-" + std::to_string(getpid()));
	std::error_code error;
	std::filesystem::remove_all(user, error);
	std::filesystem::create_directories(user / "state");
	std::filesystem::permissions(
	    user / "state", std::filesystem::perms::owner_read | std::filesystem::perms::owner_exec);

	// Root writes there anyway, and the case is not made.
	if (::access((user / "state").c_str(), W_OK) != 0)
	{
		const Jettison::Test::LogCapture capture;
		App::Application shell{WindowlessArguments(user), "Read-only state"};
		CHECK_NOTHROW(App::ApplicationProbe::Start(shell));
		CHECK(capture.Contains("No crash reports: "));
		CHECK(capture.Contains("No log file: "));
		App::ApplicationProbe::Shutdown(shell);
	}
	std::filesystem::permissions(user / "state", std::filesystem::perms::owner_all);
	std::filesystem::remove_all(user, error);
}


TEST_CASE("Game: what the shell reports after its teardown is in the run's log file")
{
	// Run reports the benchmark, the GPU's timings and the cluster check once the frame loop has
	// torn the engine down: the log is still open then, and closes with the shell.
	const auto user =
	    std::filesystem::temp_directory_path() / ("jettison-log-tests-" + std::to_string(getpid()));
	std::error_code error;
	std::filesystem::remove_all(user, error);
	{
		App::Application shell{WindowlessArguments(user), "Reports"};
		App::ApplicationProbe::Start(shell);
		App::ApplicationProbe::Shutdown(shell);
		constexpr Core::Category kTest{"test"};
		Core::Log(Core::Severity::Info, kTest, "Reported after the teardown");
	}
	const std::string text = Core::ReadTextFile(user / "state" / App::kRunLogFile);
	CHECK(text.find("Reported after the teardown") != std::string::npos);
	std::filesystem::remove_all(user, error);
}


TEST_CASE("Game: a run that broke off or was killed is named on the next start, with its whole log")
{
	const Test::Scratch user{"game-broken-off"};
	constexpr Core::Category kTest{"test"};
	const auto start = [&](std::string_view line, bool breakOff)
	{
		const Test::LogCapture capture;
		App::Application shell{WindowlessArguments(user.Directory()), "Broken off"};
		App::ApplicationProbe::Start(shell);
		Core::Log(Core::Severity::Info, kTest, "{}", line);
		if (breakOff)
			App::ApplicationProbe::Loop(shell);
		std::vector<std::filesystem::path> named;
		constexpr std::string_view kNamed{"A run before this one crashed; its log is "};
		for (const std::string &message : capture.Messages())
			if (message.starts_with(kNamed))
				named.emplace_back(message.substr(kNamed.size()));
		return named;
	};
	CHECK(start("the first run's line", true).empty());
	const std::vector<std::filesystem::path> brokenOff = start("the second run's line", false);
	REQUIRE(brokenOff.size() == 1);
	CHECK(Core::ReadTextFile(brokenOff[0]).find("the first run's line") != std::string::npos);

	// The second ended as asked: its log is the one before, and the third names nothing.
	CHECK(start("the third run's line", false).empty());
	CHECK(
	    Core::ReadTextFile(user.Path("state/jettison.previous.log")).find("the second run's line") !=
	    std::string::npos);

	// A line of --run that is wrong throws out of the loop too, but is the caller's mistake.
	{
		App::Application shell{WindowlessArguments(user.Directory()), "Mistyped"};
		App::ApplicationProbe::Start(shell);
		App::ApplicationProbe::Loop(shell);
		CHECK_THROWS(App::ApplicationProbe::RunLine(shell, "no_such_command"));
	}
	CHECK(start("after the mistyped run", false).empty());

	// A process killed leaves its mark and its log, and nothing else. Its ID sorts it after the first
	// run where both are found within one second, which no player does.
	(void)user.Put("state/jettison.running", "99999999 killed\n");
	(void)user.Put("state/jettison.log", "the killed run's line");
	const std::vector<std::filesystem::path> killed = start("the fourth run's line", false);
	REQUIRE(killed.size() == 1);
	CHECK(Core::ReadTextFile(killed[0]) == "the killed run's line");
}


TEST_CASE("Game: a slow frame says what took it at debug, and one under the limit says nothing")
{
	using namespace std::chrono_literals;
	const Test::Scratch user{"game-slow-frame-tests"};
	App::Application shell{WindowlessArguments(user.Directory()), "Slow frames"};
	App::ApplicationProbe::Start(shell);
	const Test::LogCapture frames{"frames"};
	App::ApplicationProbe::RunLine(shell, "slow_frame 5");
	App::ApplicationProbe::FinishFrameOf(shell, "unsaid", 10ms);
	App::ApplicationProbe::RunLine(shell, "log frames debug");
	App::ApplicationProbe::FinishFrameOf(shell, "mesh_rays", 10ms);
	App::ApplicationProbe::RunLine(shell, "slow_frame 60000");
	App::ApplicationProbe::FinishFrameOf(shell, "quick", 10ms);
	App::ApplicationProbe::RunLine(shell, "log frames off");
	const std::vector<Test::CapturedRecord> records = frames.Records();
	REQUIRE(records.size() == 1);
	CHECK(records[0].severity == Core::Severity::Debug);
	CHECK(records[0].message.starts_with("a frame of "));
	CHECK(records[0].message.find(" at 0.00 s: pipelines ") != std::string::npos);
	CHECK(records[0].message.find("(mesh_rays ") != std::string::npos);
	CHECK_THROWS(App::ApplicationProbe::RunLine(shell, "slow_frame soon"));
	CHECK_THROWS(App::ApplicationProbe::RunLine(shell, "slow_frame -1"));
}


TEST_CASE("Game: a benchmark says its three slowest frames, the log on or not, and none of its warm-up")
{
	using namespace std::chrono_literals;
	constexpr std::uint32_t kTimed = 61;
	const Test::Scratch user{"game-benchmark-tests"};
	App::AppArguments arguments = WindowlessArguments(user.Directory());
	arguments.benchmarkFrames = 5;
	App::Application shell{arguments, "Benchmark"};
	App::ApplicationProbe::Start(shell);
	App::ApplicationProbe::FinishFrameOf(shell, "warm-up", 80ms, kTimed - 1);
	App::ApplicationProbe::FinishFrameOf(shell, "second", 40ms, kTimed);
	App::ApplicationProbe::FinishFrameOf(shell, "fourth", 1ms, kTimed + 1);
	App::ApplicationProbe::FinishFrameOf(shell, "first", 60ms, kTimed + 2);
	App::ApplicationProbe::FinishFrameOf(shell, "third", 20ms, kTimed + 3);
	const Test::LogCapture report{"shell"};
	App::ApplicationProbe::Judge(shell);
	const std::vector<std::string> messages = report.Messages();
	REQUIRE(messages.size() == 1);
	const std::size_t first = messages[0].find("(first ");
	const std::size_t second = messages[0].find("(second ");
	const std::size_t third = messages[0].find("(third ");
	CHECK(messages[0].find("The slowest frames:\n  a frame of ") < first);
	CHECK(first < second);
	CHECK(second < third);
	CHECK(third != std::string::npos);
	CHECK(messages[0].find("fourth") == std::string::npos);
	CHECK(messages[0].find("warm-up") == std::string::npos);
}


TEST_CASE("Game: a game's frame system, save section and scene hooks run on the shell's seams")
{
	const auto user =
	    std::filesystem::temp_directory_path() / ("jettison-game-tests-" + std::to_string(getpid()));
	std::error_code error;
	std::filesystem::remove_all(user, error);
	SeamGame game;
	{
		App::Application shell{WindowlessArguments(user), "Seams", &game};

		// In the phase it asked for, after the system it named.
		const std::vector<std::string> sync = App::ApplicationProbe::Order(shell, Ecs::TickPhase::Sync);
		const auto named = std::ranges::find(sync, "sim.sync");
		const auto own = std::ranges::find(sync, "test.frame");
		REQUIRE(named != sync.end());
		REQUIRE(own != sync.end());
		CHECK(named < own);

		App::ApplicationProbe::Start(shell);
		CHECK(game.loaded == 1);
		CHECK(game.unloading == 0);

		// A shell started with no renderer, and none being made, has no models to wait for: its scene
		// is ready to the game as it loads.
		CHECK(game.readyWhenLoaded == std::vector<bool>{true});
		CHECK(App::ApplicationProbe::SceneReady(shell));

		// The user's own directories are made private from the start (XDG), the crash reports' and
		// the log's among them, whatever the umask.
		for (const char *directory : {"data", "config", "state"})
			CHECK(
			    (std::filesystem::status(user / directory).permissions() &
			     std::filesystem::perms::all) == std::filesystem::perms::owner_all);
		App::ApplicationProbe::Reload(shell);
		CHECK(game.loaded == 2);
		CHECK(game.unloading == 1);

		// The section goes out and comes back as it was written.
		REQUIRE(App::ApplicationProbe::Save(shell, "seams"));
		Sim::SimWorld &world = App::ApplicationProbe::World(shell);
		const std::uint64_t saved = world.StateHash();
		world.Step();
		REQUIRE(world.StateHash() != saved);
		REQUIRE(App::ApplicationProbe::Load(shell, "seams"));
		CHECK(game.read == game.section);
		CHECK(world.StateHash() == saved);

		// A save the game refuses leaves the world as it was.
		world.Step();
		const std::uint64_t stepped = world.StateHash();
		game.owner = "another";
		game.read.clear();
		CHECK_FALSE(App::ApplicationProbe::Load(shell, "seams"));
		CHECK(game.read.empty());
		CHECK(world.StateHash() == stepped);
	}
	std::filesystem::remove_all(user, error);
}


namespace
{
// A yard's bell rung, as a simulation would raise it.
struct Rung
{
	entt::entity bell{entt::null};
	int strokes{0};
};


// A game that hears what is rung twice or more, and answers by cues of its own.
class BellGame final : public App::Game
{
  public:
	void Register(App::Shell &shell) override
	{
		shell.Cues().Listen(
		    "event.GameTests.Rung",
		    [this, &shell](const Cues::Cue &cue)
		    {
			    told.push_back(std::format("rung {}", *cue.Get<double>("strokes")));
			    shell.Cues().Send({.name = "yard.echo"});
		    });
		for (const char *name : {"yard", "tag.held"})
			shell.Cues().Listen(name, [this](const Cues::Cue &cue) { told.emplace_back(cue.name); });
	}


	bool Hears(const Sim::SimEvent &event) const override
	{
		const Rung *pRung = event.event.try_cast<Rung>();
		return pRung != nullptr && pRung->strokes > 1;
	}

	std::vector<std::string> told;
};
} // namespace


TEST_CASE("Game: what the player hears and what the scene holds are cues the game answers that frame")
{
	Reflect::RegisterType<Rung>("GameTests.Rung")
	    .Field<&Rung::bell>("bell")
	    .Field<&Rung::strokes>("strokes");
	const Test::Scratch user{"game-cues-tests"};
	BellGame game;
	App::Application shell{WindowlessArguments(user.Directory()), "Cues", &game};
	const std::vector<std::string> order =
	    App::ApplicationProbe::Order(shell, Ecs::TickPhase::Presentation);
	const auto delivered = std::ranges::find(order, "cues.deliver");
	REQUIRE(delivered != order.end());
	CHECK(std::ranges::find(order, "camera.sequence") < delivered);
	CHECK(delivered < std::ranges::find(order, "audio.update"));

	App::ApplicationProbe::Start(shell);
	Sim::EventQueue &events = App::ApplicationProbe::World(shell).Events();
	events.Emit(Rung{entt::null, 1});
	events.Emit(Rung{entt::null, 3});
	App::ApplicationProbe::SimulationFrame(shell, 1.0 / 30.0);
	CHECK(game.told.empty());

	// In the order sent, and what an answer sent after them.
	entt::registry &scene = App::ApplicationProbe::SceneOf(shell).Registry();
	Cues::HoldTag(scene, scene.create(), "body.seated");
	App::ApplicationProbe::DeliverCues(shell);
	CHECK(game.told == std::vector<std::string>{"rung 3", "tag.held.body.seated", "yard.echo"});
	App::ApplicationProbe::Shutdown(shell);
}


TEST_CASE("Game: a game's restore sees the loaded world's snapshots, and its failure ends the run")
{
	const auto user =
	    std::filesystem::temp_directory_path() / ("jettison-restore-tests-" + std::to_string(getpid()));
	std::error_code error;
	std::filesystem::remove_all(user, error);
	SeamGame game;
	{
		App::Application shell{WindowlessArguments(user), "Restores", &game};
		game.pApplication = &shell;
		App::ApplicationProbe::Start(shell);
		REQUIRE(App::ApplicationProbe::Save(shell, "restore"));
		App::ApplicationProbe::World(shell).Step();
		App::ApplicationProbe::Resync(shell);
		REQUIRE(App::ApplicationProbe::Stepper(shell).Current().time > 0.0);

		REQUIRE(App::ApplicationProbe::Load(shell, "restore"));
		REQUIRE(game.restored.size() == 1);
		CHECK(game.restored[0].first == 0.0);
		CHECK(game.restored[0].second == 0.0);

		game.failRestore = true;
		CHECK_FALSE(App::ApplicationProbe::Load(shell, "restore"));
		CHECK_THROWS_WITH_AS(
		    App::ApplicationProbe::FinishedWorld(shell),
		    doctest::Contains("the game's restore of the save 'restore' failed"), std::runtime_error);
	}
	std::filesystem::remove_all(user, error);
}


TEST_CASE("Game: a scripted run fails on a save or load refused, and on a screenshot not written")
{
	const auto user = std::filesystem::temp_directory_path() /
	                  ("jettison-scripted-tests-" + std::to_string(getpid()));
	std::error_code error;
	std::filesystem::remove_all(user, error);
	{
		App::Application shell{WindowlessArguments(user), "Scripted"};
		App::ApplicationProbe::Start(shell);
		CHECK_THROWS_WITH_AS(
		    App::ApplicationProbe::RunLine(shell, "load missing"),
		    doctest::Contains("there is no save 'missing'"), std::runtime_error);
		App::ApplicationProbe::RunLine(shell, "save kept");
		App::ApplicationProbe::RunLine(shell, "load kept");

		auto owned = std::make_unique<App::QuietRenderer>();
		owned->screenshotsFailed = 1;
		App::ApplicationProbe::SetRenderer(shell, std::move(owned));
		App::ApplicationProbe::FinishRun(shell);
		App::ApplicationProbe::Shutdown(shell);
		CHECK_THROWS_WITH_AS(
		    App::ApplicationProbe::Judge(shell), doctest::Contains("1 screenshot(s) were not written"),
		    std::runtime_error);
	}
	std::filesystem::remove_all(user, error);
}


TEST_CASE(
    "Game: a frame waits for the GPU before its clock, its lines and the input, and a recording not")
{
	const Test::Scratch user{"jettison-wait-tests"};
	const Test::HeadlessImGui imgui;
	glfwInitHint(GLFW_PLATFORM, GLFW_PLATFORM_NULL);
	REQUIRE(glfwInit() == GLFW_TRUE);
	glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);
	glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
	GLFWwindow *window = glfwCreateWindow(64, 64, "waits", nullptr, nullptr);
	REQUIRE(window != nullptr);
	{
		using Calls = std::vector<std::string>;
		Calls calls;
		ListeningGame game{calls};
		App::Application shell{WindowlessArguments(user.Path("user")), "Waits", &game};
		App::ApplicationProbe::Start(shell);
		App::ApplicationProbe::NoteRuns(shell, calls);
		auto owned = std::make_unique<App::QuietRenderer>();
		App::QuietRenderer &renderer = *owned;
		renderer.window = window;
		renderer.calls = &calls;
		App::ApplicationProbe::SetRenderer(shell, std::move(owned));
		App::ApplicationProbe::RunDueAt(
		    shell, 0.0, {{.line = "ran line", .frame = 2, .simulationSeconds = {}}});
		App::ApplicationProbe::Tick(shell);
		CHECK(calls == Calls{"wait", "line", "input", "draw"});
		CHECK(App::ApplicationProbe::FrameStart(shell) >= renderer.waited);

		// A tick of a recording that draws nothing would hold an image, and none has an input.
		calls.clear();
		App::ApplicationProbe::Record(
		    shell, {.from = 1.0, .to = 2.0, .pictures = user.Path("pictures"), .lead = 0.0});
		App::ApplicationProbe::Tick(shell);
		CHECK(calls == Calls{"input"});
		App::ApplicationProbe::Shutdown(shell);
	}
	glfwDestroyWindow(window);
	glfwTerminate();
}


TEST_CASE("Game: a run that ends before its own screenshot, or whose renderer cannot finish, fails")
{
	const auto user =
	    std::filesystem::temp_directory_path() / ("jettison-finish-tests-" + std::to_string(getpid()));
	std::error_code error;
	std::filesystem::remove_all(user, error);
	{
		App::AppArguments arguments = WindowlessArguments(user);
		arguments.screenshotPath = user / "never.png";
		App::Application shell{std::move(arguments), "Unshot"};
		App::ApplicationProbe::Start(shell);
		App::ApplicationProbe::SetRenderer(shell, std::make_unique<App::QuietRenderer>());
		App::ApplicationProbe::FinishRun(shell);
		App::ApplicationProbe::Shutdown(shell);
		CHECK_THROWS_WITH_AS(
		    App::ApplicationProbe::Judge(shell), doctest::Contains("1 screenshot(s) were not written"),
		    std::runtime_error);
	}
	{
		App::Application shell{WindowlessArguments(user), "Lost"};
		App::ApplicationProbe::Start(shell);
		auto owned = std::make_unique<App::QuietRenderer>();
		owned->failsToFinish = true;
		App::ApplicationProbe::SetRenderer(shell, std::move(owned));
		CHECK_THROWS_WITH_AS(
		    App::ApplicationProbe::FinishRun(shell), "the device was lost", std::runtime_error);

		// The teardown after it asks again, and lets nothing out.
		App::ApplicationProbe::Shutdown(shell);
	}
	std::filesystem::remove_all(user, error);
}


TEST_CASE("Game: the shell starts a game's world through a session, as its server would")
{
	const auto user =
	    std::filesystem::temp_directory_path() / ("jettison-world-tests-" + std::to_string(getpid()));
	std::error_code error;
	std::filesystem::remove_all(user, error);
	SeamGame game;
	{
		App::Application shell{
		    WindowlessArguments(user), "Worlds", &game, std::make_unique<SeamWorld>()};
		App::ApplicationProbe::Start(shell);
		Sim::SimWorld &world = App::ApplicationProbe::World(shell);
		CHECK(world.Registry().view<const Physics::Body>().size() == 1);
		CHECK(world.Shows(entt::type_hash<Physics::Body>::value()));
		CHECK(world.Shows(entt::type_hash<Physics::LocalFrame>::value()));
		CHECK(game.loaded == 1);

		// The world its server would start, alone over the same content, is the same to the byte, and
		// stays so as both step.
		Host::Session server{
		    {{{"engine", JETTISON_ASSET_SOURCE_DIR}}, 1.0 / 60.0, 0}, std::make_unique<SeamWorld>()};
		CHECK(world.Save() == server.World().Save());
		constexpr int kSteps = 5;
		for (int step = 0; step < kSteps; ++step)
		{
			world.Step();
			server.World().Step();
		}
		CHECK(world.Save() == server.World().Save());
	}
	std::filesystem::remove_all(user, error);
}


namespace
{
// Variables of the environment set for a test, or unset for null, and put back as they were when it
// ends.
class Variables
{
  public:
	explicit Variables(const std::vector<std::pair<const char *, const char *>> &values)
	{
		for (const auto &[name, value] : values)
		{
			const char *was = std::getenv(name);
			m_was.emplace_back(name, was != nullptr ? std::optional<std::string>{was} : std::nullopt);
			Set(name, value);
		}
	}


	~Variables()
	{
		for (const auto &[name, was] : m_was)
			Set(name, was ? was->c_str() : nullptr);
	}


	Variables(const Variables &) = delete;


	Variables &operator=(const Variables &) = delete;

  private:
	static void Set(const char *name, const char *value)
	{
		if (value != nullptr)
			::setenv(name, value, 1);
		else
			::unsetenv(name);
	}

	std::vector<std::pair<const char *, std::optional<std::string>>> m_was;
};


struct Locale : Variables
{
	Locale(const char *all, const char *messages, const char *lang)
	    : Variables{{{"LC_ALL", all}, {"LC_MESSAGES", messages}, {"LANG", lang}}}
	{
	}
};


// The language a windowless shell's screens are in once its UI is made, in the user directory given.
std::string LanguageOf(App::AppArguments arguments)
{
	App::Application shell{std::move(arguments), "Language"};
	App::ApplicationProbe::Start(shell);
	App::ApplicationProbe::OpenUi(shell, std::make_unique<App::QuietRenderer>());
	return App::ApplicationProbe::Language(shell);
}
} // namespace


TEST_CASE("Game: the first start takes the locale's language and keeps it; a test's run never does")
{
	const auto root =
	    std::filesystem::temp_directory_path() / ("jettison-locale-tests-" + std::to_string(getpid()));
	std::error_code error;
	std::filesystem::remove_all(root, error);
	// A run that wrote no settings has none to read.
	const auto settings = [](const std::filesystem::path &user)
	{
		const std::filesystem::path file = user / "config" / "settings.yaml";
		return std::filesystem::exists(file) ? Core::ReadTextFile(file) : std::string{};
	};

	// LC_ALL over LANG, the language's table for a region with none, and the choice kept.
	{
		const Locale locale{"de_AT.UTF-8", nullptr, "en_GB.UTF-8"};
		CHECK(LanguageOf(WindowlessArguments(root / "first")) == "de");
	}
	CHECK(settings(root / "first").find("language: de") != std::string::npos);

	// Kept: a later start in another locale reads the setting.
	{
		const Locale locale{nullptr, "en_GB.UTF-8", nullptr};
		CHECK(LanguageOf(WindowlessArguments(root / "first")) == "de");
	}

	// A run of a fixed frame step, as a reference frame's, never reads the locale.
	{
		const Locale locale{"de_DE.UTF-8", nullptr, nullptr};
		App::AppArguments arguments = WindowlessArguments(root / "fixed");
		arguments.frameStep = 1.0 / 60.0;
		CHECK(LanguageOf(arguments) == "en");
	}
	CHECK(settings(root / "fixed").find("language") == std::string::npos);

	// A settings file that cannot be written costs the choice being kept, not the start.
	{
		const Locale locale{nullptr, nullptr, "de_DE.UTF-8"};
		std::filesystem::create_directories(root / "locked" / "config");
		std::filesystem::permissions(
		    root / "locked" / "config",
		    std::filesystem::perms::owner_read | std::filesystem::perms::owner_exec);
		CHECK(LanguageOf(WindowlessArguments(root / "locked")) == "de");
		std::filesystem::permissions(root / "locked" / "config", std::filesystem::perms::owner_all);
	}
	CHECK(settings(root / "locked").empty());

	// Settings the language cannot be put in (ui a value of its own) cost it being kept, not the start.
	{
		const Locale locale{nullptr, nullptr, "de_DE.UTF-8"};
		std::filesystem::create_directories(root / "taken" / "config");
		std::ofstream{root / "taken" / "config" / "settings.yaml"} << "ui: old-setting\n";
		CHECK(LanguageOf(WindowlessArguments(root / "taken")) == "de");
	}
	CHECK(settings(root / "taken") == "ui: old-setting\n");
	std::filesystem::remove_all(root, error);
}


TEST_CASE(
    "Game: the player's palette, set by a game's screen, is the shell's and kept for later starts")
{
	const auto root =
	    std::filesystem::temp_directory_path() / ("jettison-palette-tests-" + std::to_string(getpid()));
	std::error_code error;
	std::filesystem::remove_all(root, error);
	const std::filesystem::path file = root / "player" / "config" / "settings.yaml";
	{
		App::Application shell{WindowlessArguments(root / "player"), "Palette"};
		App::ApplicationProbe::Start(shell);
		App::Shell &game = App::ApplicationProbe::AsShell(shell);
		CHECK(game.Palette() == "mocha");
		game.SetPalette("latte");
		CHECK(game.Palette() == "latte");
		CHECK(Core::ReadTextFile(file).find("palette: latte") != std::string::npos);

		// A name of no palette changes nothing.
		CHECK_THROWS_AS(game.SetPalette("sepia"), std::invalid_argument);
		CHECK(game.Palette() == "latte");
	}

	// Kept: the next start is in it.
	{
		App::Application shell{WindowlessArguments(root / "player"), "Palette"};
		App::ApplicationProbe::Start(shell);
		CHECK(App::ApplicationProbe::AsShell(shell).Palette() == "latte");
	}

	// A setting of no palette, edited by hand, leaves the default.
	{
		std::filesystem::create_directories(root / "edited" / "config");
		std::ofstream{root / "edited" / "config" / "settings.yaml"} << "ui:\n  palette: sepia\n";
		App::Application shell{WindowlessArguments(root / "edited"), "Palette"};
		App::ApplicationProbe::Start(shell);
		CHECK(App::ApplicationProbe::AsShell(shell).Palette() == "mocha");
	}

	// Settings that cannot hold it (ui a value of its own) cost it being kept, not the run's palette.
	{
		std::filesystem::create_directories(root / "taken" / "config");
		std::ofstream{root / "taken" / "config" / "settings.yaml"} << "ui: old-setting\n";
		App::Application shell{WindowlessArguments(root / "taken"), "Palette"};
		App::ApplicationProbe::Start(shell);
		App::ApplicationProbe::AsShell(shell).SetPalette("frappe");
		CHECK(App::ApplicationProbe::AsShell(shell).Palette() == "frappe");
	}
	CHECK(Core::ReadTextFile(root / "taken" / "config" / "settings.yaml") == "ui: old-setting\n");
	std::filesystem::remove_all(root, error);
}


TEST_CASE("Game: the settings' log.level is the run's from its start, and the console's log changes it")
{
	const Test::Scratch scratch{"game-log-level-tests"};
	scratch.Put("player/config/settings.yaml", "log:\n  level: warning, resource=debug\n");
	scratch.Put("wrong/config/settings.yaml", "log:\n  level: warning, resource=loud\n");
	{
		App::Application shell{WindowlessArguments(scratch.Path("player")), "Log"};
		App::ApplicationProbe::Start(shell);
		CHECK(Core::DescribeLogLevels() == "warning, resource=debug");

		App::ApplicationProbe::RunLine(shell, "log error");
		App::ApplicationProbe::RunLine(shell, "log render trace");
		CHECK(Core::DescribeLogLevels() == "error, resource=debug, render=trace");
		App::ApplicationProbe::RunLine(shell, "log resource off");
		App::ApplicationProbe::RunLine(shell, "log");
		CHECK(Core::DescribeLogLevels() == "error, render=trace");
		CHECK_THROWS_AS(App::ApplicationProbe::RunLine(shell, "log render loud"), std::runtime_error);
	}

	// A bad one is warned of, and none of it taken.
	{
		const Test::LogCapture capture{"shell", Core::Severity::Warning};
		App::Application shell{WindowlessArguments(scratch.Path("wrong")), "Log"};
		App::ApplicationProbe::Start(shell);
		CHECK(capture.Contains("log.level was not taken"));
		CHECK(Core::DescribeLogLevels() == "info");
	}
}


TEST_CASE("Game: a display setting a game's screen sets is the run's, and kept for later starts")
{
	const Test::Scratch scratch{"game-display-tests"};
	const std::filesystem::path file = scratch.Path("player/config/settings.yaml");
	{
		App::Application shell{WindowlessArguments(scratch.Path("player")), "Display"};
		App::ApplicationProbe::Start(shell);
		App::Shell &game = App::ApplicationProbe::AsShell(shell);

		// None before there is a renderer to have them.
		CHECK(game.DisplaySettings().empty());
		CHECK_THROWS_AS(game.SetDisplaySetting(App::kVsyncKey, "off"), std::invalid_argument);
		App::ApplicationProbe::StartRenderer(shell, std::make_unique<App::QuietRenderer>());
		game.SetDisplaySetting(App::kVsyncKey, "off");
		App::ApplicationProbe::RunLine(shell, "setting render.frameLimit 60");
		App::ApplicationProbe::RunLine(shell, "setting");
		CHECK_THROWS_AS(
		    App::ApplicationProbe::RunLine(shell, "setting render.vsync fast"), std::runtime_error);
		CHECK_THROWS_AS(
		    App::ApplicationProbe::RunLine(shell, "setting render.colour"), std::runtime_error);
	}
	const std::string written = Core::ReadTextFile(file);
	CHECK(written.find("vsync: ") != std::string::npos);
	CHECK(written.find("frameLimit: 60") != std::string::npos);
	CHECK(written.find("fast") == std::string::npos);
	{
		App::Application shell{WindowlessArguments(scratch.Path("player")), "Display"};
		App::ApplicationProbe::Start(shell);
		App::ApplicationProbe::StartRenderer(shell, std::make_unique<App::QuietRenderer>());
		for (const App::DisplaySetting &setting :
		     App::ApplicationProbe::AsShell(shell).DisplaySettings())
		{
			if (setting.key == App::kVsyncKey)
				CHECK(setting.current == "off");
			if (setting.key == App::kFrameLimitKey)
				CHECK(setting.current == "60");
		}
	}
}


namespace
{
// A game that keeps its player's files under a name of its own, and a setting among the shell's.
class NamedGame final : public App::Game
{
  public:
	std::string_view UserDirectoryName() const override
	{
		return "named";
	}
};
} // namespace


TEST_CASE(
    "Game: a game that names its user directory keeps the player's bindings, its own settings and "
    "its saves there, and the engine's programs keep theirs")
{
	const auto root =
	    std::filesystem::temp_directory_path() / ("jettison-named-tests-" + std::to_string(getpid()));
	std::error_code error;
	std::filesystem::remove_all(root, error);
	const std::string config = root / "config";
	const std::string data = root / "data";
	const std::string state = root / "state";
	const Variables directories{
	    {{"XDG_CONFIG_HOME", config.c_str()},
	     {"XDG_DATA_HOME", data.c_str()},
	     {"XDG_STATE_HOME", state.c_str()}}};
	App::AppArguments arguments = WindowlessArguments({});
	arguments.userDirectory.reset();
	const std::filesystem::path games = root / "config" / "named" / "settings.yaml";
	const std::filesystem::path engines = root / "config" / "jettison" / "settings.yaml";
	{
		NamedGame game;
		App::Application shell{arguments, "Named", &game};
		App::Shell &asShell = App::ApplicationProbe::AsShell(shell);
		CHECK_THROWS_AS(asShell.UserSettings(), std::logic_error);
		App::ApplicationProbe::Start(shell);
		asShell.UserSettings().Set("named.kept", "yes");
		asShell.SaveSettings();
		App::ApplicationProbe::RunLine(shell, "bind shell quicksave Key.F6");
		CHECK(App::ApplicationProbe::Save(shell, "first"));
	}
	const std::string written = Core::ReadTextFile(games);
	CHECK(written.find("kept: yes") != std::string::npos);
	CHECK(written.find("quicksave: Key.F6") != std::string::npos);
	CHECK(std::filesystem::exists(root / "data" / "named" / "saves" / "first.save"));
	CHECK(std::filesystem::exists(root / "state" / "named"));
	for (const char *directory : {"config", "data", "state"})
		CHECK_FALSE(std::filesystem::exists(root / directory / "jettison"));

	// The engine's own programs, which name none, read and write the engine's.
	{
		App::Application shell{arguments, "Engine"};
		App::ApplicationProbe::Start(shell);
		CHECK_FALSE(App::ApplicationProbe::AsShell(shell).UserSettings().GetString("named.kept"));
		App::ApplicationProbe::RunLine(shell, "bind shell quicksave Key.F7");
	}
	CHECK(Core::ReadTextFile(engines).find("quicksave: Key.F7") != std::string::npos);
	CHECK(Core::ReadTextFile(games) == written);

	// The game's next start reads its own again.
	{
		NamedGame game;
		App::Application shell{arguments, "Named", &game};
		App::ApplicationProbe::Start(shell);
		App::Shell &asShell = App::ApplicationProbe::AsShell(shell);
		CHECK(asShell.UserSettings().GetString("named.kept") == "yes");
		CHECK(asShell.UserSettings().GetString("input.shell.quicksave") == "Key.F6");
	}
	std::filesystem::remove_all(root, error);
}


namespace
{
// A game whose quick save is on a key of its own.
class KeysGame final : public App::Game
{
  public:
	void Register(App::Shell &shell) override
	{
		Input::InputSystem &input = shell.Input();
		input.SetDefaults("shell", input.Action("quicksave"), {{Input::Keys::F6}});
	}
};
} // namespace


TEST_CASE("Game: a game's own default for a shell's action gives way to the player's, and comes back")
{
	const Test::Scratch scratch{"game-keys-tests"};
	const auto quickSave = [](App::Application &shell)
	{
		Input::InputSystem &input = App::ApplicationProbe::AsShell(shell).Input();
		return Input::FormatBindings(input.Bindings("shell", input.Action("quicksave")));
	};
	const std::filesystem::path player = scratch.Directory() / "player";
	{
		KeysGame game;
		App::Application shell{WindowlessArguments(player), "Keys", &game};
		App::ApplicationProbe::Start(shell);
		CHECK(quickSave(shell) == "Key.F6");
		App::ApplicationProbe::RunLine(shell, "bind shell quicksave Key.F7");
	}
	KeysGame game;
	App::Application shell{WindowlessArguments(player), "Keys", &game};
	App::ApplicationProbe::Start(shell);
	CHECK(quickSave(shell) == "Key.F7");
	App::ApplicationProbe::RunLine(shell, "unbind shell quicksave");
	CHECK(quickSave(shell) == "Key.F6");
}


TEST_CASE("Game: every key the engine's texts name is one of the shell's actions, in each language")
{
	const Test::Scratch scratch{"shell-key-names-tests"};
	App::Application shell{WindowlessArguments(scratch.Directory()), "Key names"};
	App::ApplicationProbe::Start(shell);
	Vfs::FileSystem files;
	files.AddMount({"assets", JETTISON_ASSET_SOURCE_DIR, false});
	const std::vector<std::string> languages = Ui::StringTable::Languages(files);
	REQUIRE(languages.size() == 4);
	for (const std::string &language : languages)
	{
		CAPTURE(language);
		std::string body;
		for (const auto &[key, text] : Ui::StringTable::Entries(files, language))
			if (text.find("<key ") != std::string::npos)
				body += std::format("<p>[[{}]]</p>", key);
		REQUIRE_FALSE(body.empty());

		// With no font, whose lacking a character would be a problem of its own, and so not drawn.
		Ui::UiSystem ui{files, 400, 300};
		ui.SetInput(App::ApplicationProbe::AsShell(shell).Input());
		ui.SetLanguage(language);
		const Rml::ElementDocument *pDocument = ui.Context().LoadDocumentFromMemory(
		    std::format(
		        "<rml><head></head><body><div style=\"display: none\">{}</div></body></rml>", body));
		REQUIRE(pDocument != nullptr);
		ui.Update(0.0);
		CHECK(pDocument->GetInnerRML().find(">F5</key>") != std::string::npos);
		CHECK(ui.Problems() == 0);
	}
}


TEST_CASE("Game: a game's world that fails to start names the phase it failed in")
{
	const auto user =
	    std::filesystem::temp_directory_path() / ("jettison-failed-tests-" + std::to_string(getpid()));
	std::error_code error;
	std::filesystem::remove_all(user, error);
	{
		auto world = std::make_unique<SeamWorld>();
		world->failContent = true;
		App::Application shell{WindowlessArguments(user), "Worlds", nullptr, std::move(world)};
		try
		{
			App::ApplicationProbe::Start(shell);
			FAIL("the start did not fail");
		}
		catch (const Host::StartupError &failure)
		{
			CHECK(failure.FailedPhase() == Host::Phase::Content);
			CHECK(std::string_view{failure.what()}.find("no market") != std::string_view::npos);
		}
	}
	std::filesystem::remove_all(user, error);
}


namespace
{
// What a run prints on the standard output.
std::string Printed(App::Application &shell)
{
	std::ostringstream printed;
	std::streambuf *const pWas = std::cout.rdbuf(printed.rdbuf());
	try
	{
		shell.Run();
	}
	catch (const std::exception &error)
	{
		printed << "failed: " << error.what();
	}
	std::cout.rdbuf(pWas);
	return printed.str();
}
} // namespace


TEST_CASE(
    "Game: --describe tells the engine's components and definitions with the game's, no window made")
{
	const Test::Scratch scratch{"describe-tests"};
	scratch.Put("content/defs/crates/tin.yaml", "version: 1\nlabel: tin\n");
	scratch.Put("content/scene/main.yaml", "version: 3\nentities: []\n");
	scratch.Put("content/models/yard/post.glb", "");
	for (int name = 100; name < 202; ++name)
		scratch.Put(std::format("content/materials/{}.material.yaml", name), "version: 1\n");
	App::AppArguments arguments = WindowlessArguments(scratch.Path("user"));
	arguments.describe = true;
	arguments.content = scratch.Path("content");
	SeamGame game;
	App::Application shell{arguments, "Worlds", &game, std::make_unique<CrateWorld>()};
	const std::string text = Printed(shell);
	for (const std::string_view told :
	     {"a scene: scene/<name>.yaml, of type Scene, version 3: main\n",
	      "Geometry.MaterialDefinition, version 1: 100, 101, ", ", 199 and 2 more\n",
	      ": models/<name>.glb: yard/post\n",
	      "defs/sounds/<name>.yaml, of type Audio.EventSound, version 1: ", "\n  Physics.Body\n",
	      "\nScene.Light\n  type: one of point, spot = point\n",
	      "\n  lumens: float, 0 or more = ", "\n  model: optional string, a file's virtual path\n",
	      "\nGeometry.MaterialDefinition\n", "\n  screenshot: ", "\nPhysics.Body\n",
	      "\n  defs/crates/<name>.yaml, of type Seam.Crate, version 1: tin\n",
	      "\nSeam.Crate\n  label: string\n  mass: float, above 0 = 20\n", "\n  Seam.Stowed\n",
	      "\nSeam.Stowed\n  slot: int32_t = 0\n", "\nWhat the mods loaded offer each other: "})
	{
		CAPTURE(told);
		CHECK(Test::Contains(text, told));
	}
}


TEST_CASE("Game: --check tells every fault of the definitions and the scenes, with its file and line")
{
	const Test::Scratch scratch{"check-tests"};
	const auto checked = [&]
	{
		App::AppArguments arguments = WindowlessArguments(scratch.Path("user"));
		arguments.check = true;
		arguments.content = scratch.Path("content");
		SeamGame game;
		App::Application shell{arguments, "Worlds", &game, std::make_unique<CrateWorld>()};
		return Printed(shell);
	};
	const auto holds = [](const std::string &text, std::initializer_list<std::string_view> told)
	{
		for (const std::string_view line : told)
		{
			CAPTURE(text);
			CAPTURE(line);
			CHECK(Test::Contains(text, line));
		}
	};
	scratch.Put("content/defs/crates/tin.yaml", "version: 1\nlabel: tin\nmass: -2\ncolour: red\n");
	scratch.Put("content/scene/main.yaml", R"(version: 3
entities:
  - id: lamp
    light: {type: point, color: [1, 1, 1], lumens: -5, range: 4}
  - id: crate
    parent: nobody
    mesh: {model: models/none.glb}
  - id: placed
    group: groups/pair.yaml
)");
	scratch.Put("content/groups/pair.yaml", R"(version: 3
entities:
  - id: one
  - id: two
    parent: three
)");
	std::string text = checked();
	holds(
	    text,
	    {"defs/crates/tin.yaml", "mass: -2 is out of its limits: above 0 (line 3)", "'colour' (line 4)",
	     "lumens: -5 is out of its limits: 0 or more (line 4)",
	     "there is no file 'models/none.glb' (line 7)", "Invalid parent 'nobody' in scene (line 5)",
	     "Invalid parent 'three' in scene (line 4)", "The world was not made", "failed: Faults: 6"});

	// A part with a field that did not read is held to no rule about it, here that a mesh has a shape
	// and that rings are about one, and its entity's others are.
	scratch.Put("content/scene/main.yaml", R"(version: 3
entities:
  - id: crate
    parent: nobody
    mesh: {shape: cube}
    rings: {innerRadius: 1, outerRadius: 2}
)");
	text = checked();
	holds(
	    text,
	    {"'cube' is not a 'Scene.Shape', which is one of sphere, box, ", "Invalid parent 'nobody'"});
	CHECK_FALSE(Test::Contains(text, "needs a model or a shape"));
	CHECK_FALSE(Test::Contains(text, "need a mesh"));

	// One that is no entity moves those after it, so their own rules wait.
	scratch.Put("content/scene/main.yaml", "version: 3\nentities: [7, {id: crate, parent: nobody}]\n");
	text = checked();
	holds(text, {"entities[0]"});
	CHECK_FALSE(Test::Contains(text, "nobody"));

	// What only the game's own code refuses, told once its definitions read.
	scratch.Put("content/defs/crates/tin.yaml", "version: 1\nlabel: tin\nholds: egg\n");
	scratch.Put("content/scene/main.yaml", "version: 3\nentities:\n  - id: crate\n");
	scratch.Put("content/groups/pair.yaml", "version: 3\nentities: []\n");
	holds(checked(), {"defs/crates/tin holds no crate 'egg'", "failed: Faults: 1"});

	scratch.Put("content/defs/crates/tin.yaml", "version: 1\nlabel: tin\n");
	text = checked();
	CAPTURE(text);
	CHECK(text.starts_with("Nothing is wrong with "));
	CHECK_FALSE(Test::Contains(text, "failed"));

	// Shakes the start refuses, all of them, and not the first alone.
	scratch.Put("content/defs/shakes/arrival.yaml", "version: 1\ncue: a.arrival\nseconds: 1\n");
	scratch.Put("content/defs/shakes/still.yaml", "version: 1\ncue: a\nlow: 1\n");
	scratch.Put("content/defs/shakes/cueless.yaml", "version: 1\ncue: a..b\nlow: 1\nseconds: 1\n");
	scratch.Put(
	    "content/defs/shakes/swollen.yaml",
	    "version: 1\ncue: a\nlow: 1\nseconds: 1\nswell: {by: x, full: 0}\n");
	scratch.Put("content/defs/shakes/strong.yaml", "version: 1\ncue: a\nlow: 1.5\nseconds: 1\n");
	holds(
	    checked(), {"defs/shakes/arrival: turns neither motor", "defs/shakes/still: lasts no time",
	                "defs/shakes/cueless: answers no cue", "defs/shakes/swollen.yaml",
	                "defs/shakes/strong.yaml", "failed: Faults: 5"});
}


TEST_CASE("Game: --check and --describe read a new mod as a start would, and leave the list of mods")
{
	const Test::Scratch scratch{"inspect-tests"};
	scratch.Put("content/defs/crates/tin.yaml", "version: 1\nlabel: tin\n");
	scratch.Put("content/scene/main.yaml", "version: 3\nentities: []\n");
	scratch.Put("user/data/mods/extra/defs/crates/crude.yaml", "version: 1\nlabel: crude\nmass: -2\n");
	const std::filesystem::path list = scratch.Path("user/config/mods.yaml");
	for (const bool check : {true, false})
	{
		CAPTURE(check);
		const auto inspected = [&]
		{
			App::AppArguments arguments = WindowlessArguments(scratch.Path("user"));
			(check ? arguments.check : arguments.describe) = true;
			arguments.content = scratch.Path("content");
			SeamGame game;
			App::Application shell{arguments, "Worlds", &game, std::make_unique<CrateWorld>()};
			return Printed(shell);
		};
		CHECK(Test::Contains(inspected(), "crude"));
		CHECK_FALSE(std::filesystem::exists(list));

		// Nor is a start said to be under way, which the next would take for one that broke.
		const std::string kept = "version: 1\nmods: [{mod: gone}, {mod: extra, fresh: true}]\n";
		scratch.Put("user/config/mods.yaml", kept);
		CHECK(Test::Contains(inspected(), "crude"));
		CHECK(Core::ReadTextFile(list) == kept);
		std::filesystem::remove(list);
	}
}


TEST_CASE("Game: a game's frame system naming no system of the shell's fails the shell's start")
{
	SeamGame game;
	game.after = "no.such.system";
	CHECK_THROWS_AS(App::Application(App::AppArguments{}, "Seams", &game), std::logic_error);
}


TEST_CASE(
    "Game: a shot's hair at its best gives way, once it is over, to what the game chose meanwhile")
{
	const auto user =
	    std::filesystem::temp_directory_path() / ("jettison-hair-tests-" + std::to_string(getpid()));
	std::error_code error;
	std::filesystem::remove_all(user, error);
	{
		App::Application shell{WindowlessArguments(user), "Hair"};
		App::ApplicationProbe::Start(shell);
		auto owned = std::make_unique<App::QuietRenderer>();
		App::QuietRenderer &renderer = *owned;
		App::ApplicationProbe::SetRenderer(shell, std::move(owned));
		entt::registry &scene = App::ApplicationProbe::SceneOf(shell).Registry();
		const entt::entity camera = scene.create();
		const auto shown = [&](bool shot)
		{
			scene.emplace_or_replace<Scene::SequencePlayerComponent>(camera).cinematicHair = shot;
			App::ApplicationProbe::ShowSequence(shell);
			return renderer.cinematicHair;
		};
		CHECK_FALSE(shown(false));
		CHECK(shown(true));
		CHECK(shown(true));
		CHECK_FALSE(shown(false));

		// Chosen during a shot, it waits for the shot's end.
		CHECK(shown(true));
		App::ApplicationProbe::AsShell(shell).SetCinematicHair(true);
		CHECK(shown(false));
		CHECK(shown(true));
		App::ApplicationProbe::AsShell(shell).SetCinematicHair(false);
		CHECK(renderer.cinematicHair);
		scene.remove<Scene::SequencePlayerComponent>(camera);
		App::ApplicationProbe::ShowSequence(shell);
		CHECK_FALSE(renderer.cinematicHair);
	}
	std::filesystem::remove_all(user, error);
}


TEST_CASE("Game: hair chosen in the settings during a shot is the run's once the shot is over")
{
	const Test::Scratch scratch{"game-shot-hair-tests"};
	App::Application shell{WindowlessArguments(scratch.Path("user")), "Hair"};
	App::ApplicationProbe::Start(shell);
	auto owned = std::make_unique<App::QuietRenderer>();
	const App::QuietRenderer &renderer = *owned;
	App::ApplicationProbe::StartRenderer(shell, std::move(owned));
	entt::registry &scene = App::ApplicationProbe::SceneOf(shell).Registry();
	const entt::entity camera = scene.create();
	App::Shell &game = App::ApplicationProbe::AsShell(shell);
	for (const bool chosen : {true, false})
	{
		CAPTURE(chosen);
		scene.emplace_or_replace<Scene::SequencePlayerComponent>(camera).cinematicHair = true;
		App::ApplicationProbe::ShowSequence(shell);
		game.SetDisplaySetting(App::kCinematicHairKey, chosen ? "true" : "false");
		CHECK(renderer.cinematicHair);
		scene.remove<Scene::SequencePlayerComponent>(camera);
		App::ApplicationProbe::ShowSequence(shell);
		CHECK(renderer.cinematicHair == chosen);
	}
	game.SetDisplaySetting(App::kCinematicHairKey, "true");
	CHECK(renderer.cinematicHair);
}


TEST_CASE("Game: what the command line holds stays as a setting of it is chosen for the next start")
{
	const Test::Scratch scratch{"game-held-tests"};
	App::AppArguments arguments = WindowlessArguments(scratch.Path("user"));
	arguments.cinematicHair = true;
	arguments.plants = Render::PlantDetail::High;
	arguments.probeUpdates = Render::ProbeUpdates::High;
	arguments.lightShafts = Render::LightShafts::High;
	App::Application shell{arguments, "Held"};
	App::ApplicationProbe::Start(shell);
	auto owned = std::make_unique<App::QuietRenderer>();
	const App::QuietRenderer &renderer = *owned;
	App::ApplicationProbe::StartRenderer(shell, std::move(owned));
	App::Shell &game = App::ApplicationProbe::AsShell(shell);
	for (const std::string_view key :
	     {App::kCinematicHairKey, App::kPlantsKey, App::kProbeUpdatesKey, App::kLightShaftsKey})
	{
		CAPTURE(key);
		const std::string off{key == App::kCinematicHairKey ? "false" : "off"};
		game.SetDisplaySetting(key, off);
		const std::vector<App::DisplaySetting> settings = game.DisplaySettings();
		const auto setting = std::ranges::find(settings, key, &App::DisplaySetting::key);
		CHECK(setting->value == off);
		CHECK(setting->current != off);
	}
	CHECK(renderer.cinematicHair);
	CHECK(renderer.plants == Render::PlantDetail::High);
	CHECK(renderer.probeUpdates == Render::ProbeUpdates::High);
	CHECK(renderer.lightShafts == Render::LightShafts::High);
}


TEST_CASE("Game: a shot's exposure gives way to the console's while it holds one")
{
	const auto user =
	    std::filesystem::temp_directory_path() / std::format("jettison-exposure-tests-{}", getpid());
	std::error_code error;
	std::filesystem::remove_all(user, error);
	{
		App::Application shell{WindowlessArguments(user), "Exposure"};
		App::ApplicationProbe::Start(shell);
		auto owned = std::make_unique<App::QuietRenderer>();
		App::QuietRenderer &renderer = *owned;
		App::ApplicationProbe::SetRenderer(shell, std::move(owned));
		entt::registry &scene = App::ApplicationProbe::SceneOf(shell).Registry();
		const entt::entity camera = scene.create();
		auto &player = scene.emplace<Scene::SequencePlayerComponent>(camera);
		player.exposure = 12.0f;
		player.exposureHeld = 0.5f;
		const auto shown = [&](const char *command)
		{
			App::ApplicationProbe::RunLine(shell, command);
			App::ApplicationProbe::ShowSequence(shell);
			return glm::vec2{renderer.exposure, renderer.exposureShare};
		};
		CHECK(shown("exposure") == glm::vec2{12.0f, 0.5f});
		CHECK(shown("exposure 8") == glm::vec2{8.0f, 1.0f});
		CHECK_THROWS(shown("exposure bright"));
		CHECK_THROWS(shown("exposure 99"));
		CHECK(shown("exposure") == glm::vec2{8.0f, 1.0f});
		CHECK(shown("exposure auto") == glm::vec2{12.0f, 0.5f});

		// The water's ripples likewise, one number leaving the other.
		App::ApplicationProbe::RunLine(shell, "render.ripples 1.5 2");
		App::ApplicationProbe::RunLine(shell, "render.ripples 0.5");
		CHECK(renderer.ripples.strength == 0.5f);
		CHECK(renderer.ripples.spacing == 2.0f);
		CHECK_THROWS(App::ApplicationProbe::RunLine(shell, "render.ripples 1 0"));
		CHECK_THROWS(App::ApplicationProbe::RunLine(shell, "render.ripples strong"));
		CHECK(renderer.ripples.spacing == 2.0f);
		App::ApplicationProbe::RunLine(shell, "render.swell 0 2");
		App::ApplicationProbe::RunLine(shell, "render.swell 0.5");
		CHECK(renderer.swell.height == 0.5f);
		CHECK(renderer.swell.spacing == 2.0f);
		CHECK_THROWS(App::ApplicationProbe::RunLine(shell, "render.swell 1 0"));
		CHECK(renderer.swell.spacing == 2.0f);
		scene.remove<Scene::SequencePlayerComponent>(camera);
		CHECK(shown("exposure") == glm::vec2{0.0f, 0.0f});
	}
	std::filesystem::remove_all(user, error);
}


TEST_CASE("Game: the game's fade is back once a sequence's is over, and both give way to the hold's")
{
	const auto user =
	    std::filesystem::temp_directory_path() / ("jettison-fade-tests-" + std::to_string(getpid()));
	std::error_code error;
	std::filesystem::remove_all(user, error);
	{
		App::Application shell{WindowlessArguments(user), "Fades"};
		App::ApplicationProbe::Start(shell);
		auto owned = std::make_unique<App::QuietRenderer>();
		App::QuietRenderer &renderer = *owned;
		App::ApplicationProbe::SetRenderer(shell, std::move(owned));
		entt::registry &scene = App::ApplicationProbe::SceneOf(shell).Registry();
		const auto shown = [&shell, &renderer]
		{
			App::ApplicationProbe::ShowSequence(shell);
			App::ApplicationProbe::RenderPhase(shell);
			return renderer.fade;
		};

		// Set once, and kept through every frame.
		App::ApplicationProbe::AsShell(shell).SetFade(glm::vec3{0.0f}, 0.5f);
		CHECK(shown() == 0.5f);
		CHECK(shown() == 0.5f);

		// A sequence's over it while it is the stronger, and the game's again as it goes.
		const entt::entity camera = scene.create();
		scene.emplace<Scene::SequencePlayerComponent>(camera).fade = 0.75f;
		CHECK(shown() == 0.75f);
		scene.get<Scene::SequencePlayerComponent>(camera).fade = 0.25f;
		CHECK(shown() == 0.5f);

		// Stopped while faded, as a cancelled sequence is.
		scene.get<Scene::SequencePlayerComponent>(camera).fade = 0.75f;
		CHECK(shown() == 0.75f);
		scene.remove<Scene::SequencePlayerComponent>(camera);
		CHECK(shown() == 0.5f);

		// Behind the hold for a scene's models, and whichever is the stronger once they are in.
		renderer.settled = false;
		App::ApplicationProbe::BeginPrefetch(shell);
		CHECK(shown() == 1.0f);
		scene.emplace<Scene::SequencePlayerComponent>(camera).fade = 0.75f;
		CHECK(shown() == 1.0f);
		renderer.settled = true;
		CHECK(shown() == 0.75f);
		scene.remove<Scene::SequencePlayerComponent>(camera);
		App::ApplicationProbe::AsShell(shell).SetFade(glm::vec3{0.0f}, 0.0f);
		CHECK(shown() == 0.0f);
	}
	std::filesystem::remove_all(user, error);
}


TEST_CASE("Game: the ground comes in about where the frame is seen from, a cinematic's camera too")
{
	const Test::Scratch user{"game-terrain-tests"};
	App::Application shell{WindowlessArguments(user.Directory()), "Ground"};
	App::ApplicationProbe::Start(shell);
	Scene::Scene &scene = App::ApplicationProbe::SceneOf(shell);
	entt::registry &registry = scene.Registry();
	Geometry::TerrainIndex index;
	index.squares = 1024;
	index.tiles = 1;
	for (const std::int32_t column : {0, 8})
	{
		Geometry::TerrainCluster &cluster = index.clusters.emplace_back();
		cluster.column = column;
		cluster.far = "models/far.glb";
		cluster.tiles.push_back({0, column, "models/tile.glb"});
	}
	Scene::AddTerrain(scene, index, App::ApplicationProbe::AsShell(shell).Resources());
	const auto loaded = [&]
	{
		App::ApplicationProbe::StreamTerrain(shell);
		std::vector<std::size_t> clusters;
		for (const auto [entity, cluster] :
		     registry.view<const Scene::TerrainClusterComponent>().each())
			if (cluster.loaded)
				clusters.push_back(cluster.cluster);
		std::ranges::sort(clusters);
		return clusters;
	};
	const entt::entity camera = registry.create();
	registry.emplace<Scene::CameraComponent>(camera).active = true;
	CHECK(loaded() == std::vector<std::size_t>{0});
	auto &player = registry.emplace<Scene::SequencePlayerComponent>(camera);
	player.started = true;
	player.pose.position = {8300.0, 10.0, 0.0};
	CHECK(loaded() == std::vector<std::size_t>{1});

	// And about where it says it will be.
	player.ahead = {{8300.0, 10.0, 0.0}, {0.0, 0.0, 0.0}};
	CHECK(loaded() == std::vector<std::size_t>{0, 1});
	player.ahead.clear();
	CHECK(loaded() == std::vector<std::size_t>{1});
}


TEST_CASE("Game: a scene's console displays go with it, their places free for the next scene's")
{
	const auto user =
	    std::filesystem::temp_directory_path() / ("jettison-display-tests-" + std::to_string(getpid()));
	std::error_code error;
	std::filesystem::remove_all(user, error);
	{
		App::AppArguments arguments = WindowlessArguments(user);
		arguments.content = JETTISON_TEST_CONTENT_DIR;
		arguments.scenePath = std::filesystem::path{JETTISON_TEST_CONTENT_DIR} / "scene/screens.yaml";
		App::Application shell{std::move(arguments), "Displays"};
		App::ApplicationProbe::Start(shell);
		App::ApplicationProbe::OpenUi(shell, std::make_unique<App::QuietRenderer>());

		// A screen of the game's own, which a reload leaves to it.
		Ui::UiSystem &ui = App::ApplicationProbe::UiOf(shell);
		static_cast<void>(ui.CreateScreen(64, 64));
		REQUIRE(ui.Screens().size() == 1);
		for (int scene = 0; scene < 3; ++scene)
		{
			App::ApplicationProbe::RunLine(shell, "display text face ui/screen-text.rml 780 360");
			App::ApplicationProbe::RunLine(shell, "display dim face ui/screen-gauges.rml 1020 360");
			CHECK(ui.Screens().size() == 3);
			App::ApplicationProbe::Reload(shell);
			CHECK(ui.Screens().size() == 1);
		}
	}
	std::filesystem::remove_all(user, error);
}


TEST_CASE("Game: a cue shakes the gamepad of whom it happened to, but unfocused, paused or turned off")
{
	const Test::Scratch user{"game-rumble-tests"};
	const Test::Scratch content{"game-rumble-content"};
	ShakenGame game;
	App::AppArguments arguments = WindowlessArguments(user.Directory());
	arguments.content = content.Directory();
	for (const bool shakes : {false, true})
	{
		if (shakes)
			content.Put(
			    "defs/shakes/knock.yaml", "version: 1\ncue: craft.knock\nlow: 0.8\nseconds: 5\n");
		App::Application shell{arguments, "Rumble", &game};
		App::ApplicationProbe::Start(shell);
		App::ApplicationProbe::InitRumble(shell);
		App::ApplicationProbe::OpenUi(shell, std::make_unique<App::QuietRenderer>());
		App::Shell &seen = App::ApplicationProbe::AsShell(shell);
		CHECK(
		    std::ranges::count(seen.DisplaySettings(), App::kRumbleKey, &App::DisplaySetting::key) ==
		    (shakes ? 1 : 0));
		if (!shakes)
			continue;
		const auto knock = [&](bool second)
		{
			Cues::Cue cue{.name = "craft.knock"};
			if (second)
				cue.Add("second", 1.0);
			seen.Cues().Send(cue);
			App::ApplicationProbe::DeliverCues(shell);
		};
		const auto shaken = [&](bool focused = true)
		{ return App::ApplicationProbe::ShakePads(shell, 0.01, focused); };
		knock(false);
		CHECK(shaken() == App::PadLevels{});
		knock(true);
		App::PadLevels second{};
		second[1].low = 0.8f;
		CHECK(shaken() == second);
		seen.SetDisplaySetting(App::kRumbleKey, "50");
		CHECK(shaken()[1].low == 0.4f);
		seen.SetDisplaySetting(App::kRumbleKey, "0");
		CHECK(shaken() == App::PadLevels{});
		seen.SetDisplaySetting(App::kRumbleKey, "100");

		// Over with the focus, and not come back with it.
		CHECK(shaken() == second);
		CHECK(shaken(false) == App::PadLevels{});
		CHECK(shaken() == App::PadLevels{});

		// And with the world standing still, but not for the one frame it is waited for in.
		double pace = 0.0;
		Host::Session paced{
		    {{{"engine", JETTISON_ASSET_SOURCE_DIR}}, 1.0 / 60.0, 0}, std::make_unique<SeamWorld>()};
		App::ApplicationProbe::Show(
		    shell, &paced.World(), {[&](double seconds) { return seconds * pace; }, [] {}});
		knock(true);
		App::ApplicationProbe::SimulationFrame(shell, 1.0 / 60.0);
		CHECK(shaken() == second);
		for (int frame = 0; frame < 10; ++frame)
			App::ApplicationProbe::SimulationFrame(shell, 1.0 / 60.0);
		CHECK(shaken() == App::PadLevels{});
		pace = 1.0;
		App::ApplicationProbe::SimulationFrame(shell, 1.0 / 60.0);
		knock(true);
		CHECK(shaken() == second);
		App::ApplicationProbe::Show(shell, nullptr, {});
		App::ApplicationProbe::Shutdown(shell);
	}
}


namespace
{
class HudGame final : public App::Game
{
  public:
	void OpenUi(Ui::UiSystem &ui, App::Shell &shell) override
	{
		const Ui::DocumentHandle hud = ui.LoadDocument("ui/hud.rml");
		ui.Show(hud);
		shell.AllowPanel(hud);
	}
};
} // namespace


TEST_CASE("Game: a panel a script hides just before the run ends is hidden at the next start")
{
	const Test::Scratch scratch{"game-panels-tests"};
	scratch.Put("content/ui/hud.rml", "<rml><head><title>Speed</title></head><body/></rml>");
	App::AppArguments arguments = WindowlessArguments(scratch.Path("user"));
	arguments.content = scratch.Path("content");
	HudGame game;
	const auto shown = [&](std::string_view line)
	{
		App::Application shell{arguments, "Panels", &game};
		App::ApplicationProbe::Start(shell);
		App::ApplicationProbe::OpenUi(shell, std::make_unique<App::QuietRenderer>());
		const std::string told = App::ApplicationProbe::Ask(shell, line);
		App::ApplicationProbe::Shutdown(shell);
		return told;
	};
	CHECK(shown("panels").ends_with("at 0, 0"));
	CHECK(shown("panels hide ui/hud.rml").ends_with("hidden by the player"));
	CHECK(shown("panels").ends_with("hidden by the player"));
}


TEST_CASE("Game: subtitles are offered as settings where the content has a document that shows them")
{
	const auto user = std::filesystem::temp_directory_path() /
	                  ("jettison-subtitles-tests-" + std::to_string(getpid()));
	std::error_code error;
	std::filesystem::remove_all(user, error);
	for (const bool content : {false, true})
	{
		App::AppArguments arguments = WindowlessArguments(user);
		if (content)
			arguments.content = JETTISON_TEST_CONTENT_DIR;
		App::Application shell{std::move(arguments), "Subtitles"};
		App::ApplicationProbe::Start(shell);
		App::ApplicationProbe::OpenUi(shell, std::make_unique<App::QuietRenderer>());
		App::Shell &game = App::ApplicationProbe::AsShell(shell);
		CHECK(game.Subtitles() != nullptr);
		const std::vector<App::DisplaySetting> settings = game.DisplaySettings();
		for (const std::string_view key :
		     {App::kSubtitlesKey, App::kCaptionsKey, App::kSubtitleSizeKey, App::kSubtitleBackingKey})
			CHECK(std::ranges::count(settings, key, &App::DisplaySetting::key) == (content ? 1 : 0));
		CHECK(std::ranges::count(settings, App::kVsyncKey, &App::DisplaySetting::key) == 1);

		// One not offered is not set either, for the run or for a later one.
		const std::filesystem::path file = user / "config/settings.yaml";
		if (content)
		{
			App::ApplicationProbe::RunLine(shell, "setting ui.subtitles false");
			CHECK(Test::Contains(Core::ReadTextFile(file), "subtitles: false"));
			const std::vector<App::DisplaySetting> after = game.DisplaySettings();
			CHECK(
			    std::ranges::find(after, App::kSubtitlesKey, &App::DisplaySetting::key)->current ==
			    "false");
			continue;
		}
		const std::string before = Core::ReadTextFile(file);
		CHECK_THROWS_WITH(
		    App::ApplicationProbe::RunLine(shell, "setting ui.subtitles false"),
		    doctest::Contains("'ui.subtitles' is no display setting"));
		CHECK_THROWS_AS(game.SetDisplaySetting(App::kRumbleKey, "0"), std::invalid_argument);
		CHECK(Core::ReadTextFile(file) == before);
	}
	std::filesystem::remove_all(user, error);
}


TEST_CASE(
    "Game: a scene's hold for its models lasts the run's frames with a frame step, not the wall's")
{
	const auto user =
	    std::filesystem::temp_directory_path() / ("jettison-hold-tests-" + std::to_string(getpid()));
	std::error_code error;
	std::filesystem::remove_all(user, error);
	for (const double frameStep : {0.0, 1.0 / 60.0})
	{
		CAPTURE(frameStep);
		App::AppArguments arguments = WindowlessArguments(user);
		arguments.frameStep = frameStep;
		App::Application shell{arguments, "Hold"};
		App::ApplicationProbe::Start(shell);
		auto owned = std::make_unique<App::QuietRenderer>();
		App::QuietRenderer &renderer = *owned;
		renderer.settled = false;
		App::ApplicationProbe::SetRenderer(shell, std::move(owned));

		// Begun an hour ago by the wall clock: past the wait at once without a frame step, and
		// nowhere near it, a frame in, with one.
		App::ApplicationProbe::BeginPrefetchLongAgo(shell);
		App::ApplicationProbe::RenderPhase(shell);
		if (frameStep == 0.0)
		{
			CHECK(App::ApplicationProbe::SceneReady(shell));
			continue;
		}
		CHECK_FALSE(App::ApplicationProbe::SceneReady(shell));
		CHECK(renderer.fade == 1.0f);

		// Held for kPrefetchSeconds of its frames, the load's hold and 299 frames', and shown on the
		// next.
		for (int frame = 2; frame < 300; ++frame)
			App::ApplicationProbe::RenderPhase(shell);
		CHECK_FALSE(App::ApplicationProbe::SceneReady(shell));
		App::ApplicationProbe::RenderPhase(shell);
		CHECK(App::ApplicationProbe::SceneReady(shell));
	}
	std::filesystem::remove_all(user, error);
}


TEST_CASE("Game: a character's control rigs take the level the renderer last drew it at")
{
	const auto user =
	    std::filesystem::temp_directory_path() / ("jettison-levels-tests-" + std::to_string(getpid()));
	std::error_code error;
	std::filesystem::remove_all(user, error);
	{
		App::Application shell{WindowlessArguments(user), "Levels"};
		App::ApplicationProbe::Start(shell);
		auto owned = std::make_unique<App::QuietRenderer>();
		App::QuietRenderer &renderer = *owned;
		App::ApplicationProbe::SetRenderer(shell, std::move(owned));
		entt::registry &scene = App::ApplicationProbe::SceneOf(shell).Registry();
		const entt::entity character = scene.create();
		scene.emplace<Animation::ControlRigComponent>(character);

		renderer.drawnLevel = 3;
		App::ApplicationProbe::RenderPhase(shell);
		CHECK(scene.get<Animation::ControlRigComponent>(character).level == 3);

		// Drawn at no level of its own, it keeps the last.
		renderer.drawnLevel.reset();
		App::ApplicationProbe::RenderPhase(shell);
		CHECK(scene.get<Animation::ControlRigComponent>(character).level == 3);
	}
	std::filesystem::remove_all(user, error);
}


TEST_CASE("Game: an event's entity is read by its field's reflected name")
{
	Reflect::RegisterType<VehicleEvent>("Test.VehicleEvent")
	    .Field<&VehicleEvent::vehicle>("vehicle", Reflect::Attribute::Saved)
	    .Field<&VehicleEvent::count>("count", Reflect::Attribute::Saved);
	const auto entity = static_cast<entt::entity>(7);
	const Sim::SimEvent event{0, entt::meta_any{VehicleEvent{entity, 3}}};
	CHECK(App::EventEntity(event, "vehicle") == entity);
	CHECK(App::EventEntity(event, "ship") == entt::null);
	CHECK(App::EventEntity(event, "count") == entt::null);
	CHECK(App::EventEntity({0, entt::meta_any{}}, "vehicle") == entt::null);
}


TEST_CASE(
    "Game: a world stepped beside the frame steps as one stepped in it, and is shown a frame later")
{
	const auto user =
	    std::filesystem::temp_directory_path() / ("jettison-beside-tests-" + std::to_string(getpid()));
	std::error_code error;
	std::filesystem::remove_all(user, error);
	constexpr int kFrames = 40;
	const auto run = [&user](bool beside)
	{
		BesideGame game{beside};
		App::Application shell{
		    WindowlessArguments(user / (beside ? "beside" : "in")), "Beside", &game,
		    std::make_unique<BallsWorld>()};
		App::ApplicationProbe::Start(shell);
		std::vector<std::uint64_t> hashes;
		std::vector<double> shown;
		for (int frame = 0; frame < kFrames; ++frame)
		{
			App::ApplicationProbe::SimulationFrame(shell, 1.0 / 60.0);
			shown.push_back(App::ApplicationProbe::Stepper(shell).Current().time);
			hashes.push_back(App::ApplicationProbe::FinishedWorld(shell).StateHash());
		}
		const auto *physics = dynamic_cast<Physics::PhysicsWorld *>(
		    App::ApplicationProbe::FinishedWorld(shell).FindService(
		        Physics::PhysicsWorld::kServiceName));
		REQUIRE(physics != nullptr);
		const std::size_t bodies = physics->BodyCount();
		App::ApplicationProbe::Shutdown(shell);
		return std::tuple{hashes, shown, bodies};
	};
	const auto [inHashes, inShown, inBodies] = run(false);
	const auto [besideHashes, besideShown, besideBodies] = run(true);
	CHECK(inBodies == 40);
	CHECK(besideBodies == 40);
	CHECK(besideHashes == inHashes);

	// Each frame shows what the frame before showed stepping in the frame.
	CHECK(besideShown.front() == 0.0);
	CHECK(std::equal(inShown.begin(), inShown.end() - 1, besideShown.begin() + 1));
	std::filesystem::remove_all(user, error);
}


TEST_CASE("Game: the overlays that are off do not wait for the steps beside the frame")
{
	const Test::Scratch scratch{"game-overlay-tests"};
	BesideGame game{true};
	App::Application shell{
	    WindowlessArguments(scratch.Path("user")), "Beside", &game, std::make_unique<BallsWorld>()};
	App::ApplicationProbe::Start(shell);
	App::ApplicationProbe::SimulationFrame(shell, 1.0 / 60.0);
	REQUIRE(App::ApplicationProbe::Stepping(shell));
	App::ApplicationProbe::DrawOverlays(shell);
	CHECK(App::ApplicationProbe::Stepping(shell));
	CHECK(App::ApplicationProbe::FinishedWorld(shell).Clock().Step() == 1);
	CHECK_FALSE(App::ApplicationProbe::Stepping(shell));
	App::ApplicationProbe::Shutdown(shell);
}


// A game that lays something of its own over the picture.
class WellsGame final : public App::Game
{
  public:
	void Register(App::Shell &shell) override
	{
		shell.SetCostMarks({.texels = {2.0f, 4.0f}, .texelsAMetre = {256.0f, 2.0f}});
		shell.AddOverlay(
		    {.name = "wells",
		     .title = "Wells",
		     .shows = "Where the water is.",
		     .key = {},
		     .settings = {},
		     .missing = {},
		     .draw = [this](Render::DebugDraw &, std::span<const App::ViewSetting>) { ++drawn; }});
	}

	int drawn{0};
};


TEST_CASE("Game: its own overlay is among the engine's, and the old commands turn the same ones on")
{
	const Test::Scratch user{"game-views-tests"};
	WellsGame game;
	App::Application shell{WindowlessArguments(user.Directory()), "Views", &game};
	App::ApplicationProbe::Start(shell);
	App::ViewList &views = App::ApplicationProbe::Views(shell);
	std::vector<std::string> names;
	for (const App::ViewOverlay &overlay : views.Overlays())
		names.push_back(overlay.name);
	CHECK(
	    names == std::vector<std::string>{
	                 "lights", "bodies", "navigation", "rooms", "picked", "held-culling", "wells"});
	CHECK(views.marks.texels.right == 2.0f);
	CHECK(views.marks.texelsAMetre.right == 256.0f);
	CHECK_THROWS(App::ApplicationProbe::RunLine(shell, "navigation on"));
	for (const std::string command : {"bodies", "rooms"})
	{
		CAPTURE(command);
		App::ApplicationProbe::RunLine(shell, command + " on");
		CHECK(views.On() == std::vector{command});
		App::ApplicationProbe::RunLine(shell, command + " off");
		CHECK(views.On().empty());
	}
	App::ApplicationProbe::DrawOverlays(shell);
	CHECK(game.drawn == 0);
	CHECK(App::ApplicationProbe::Ask(shell, "view wells") == "on: wells");
	App::ApplicationProbe::DrawOverlays(shell);
	CHECK(game.drawn == 1);
	CHECK_THROWS(App::ApplicationProbe::RunLine(shell, "view nothing"));
	App::ApplicationProbe::Shutdown(shell);
}


TEST_CASE("Game: the sets of views are there at the next start, and the last views only if asked for")
{
	const Test::Scratch user{"game-view-sets-tests"};
	const auto start = [&](const std::vector<std::string> &lines)
	{
		App::Application shell{WindowlessArguments(user.Directory()), "Views"};
		App::ApplicationProbe::Start(shell);
		App::ApplicationProbe::ReadViews(shell);
		const App::ViewList &views = App::ApplicationProbe::Views(shell);
		const std::vector<std::string> on = views.On();
		const std::size_t sets = views.Sets().size();
		for (const std::string &line : lines)
			App::ApplicationProbe::RunLine(shell, line);
		App::ApplicationProbe::Shutdown(shell);
		return std::pair{on, sets};
	};
	using Names = std::vector<std::string>;
	CHECK(start({"view normals", "view bodies", "views keep level"}) == std::pair{Names{}, 0UL});
	CHECK(start({"views use level", "views again on"}) == std::pair{Names{}, 1UL});
	CHECK(start({"view bodies off"}) == std::pair{Names{"normals", "bodies"}, 1UL});
	CHECK(start({"views again off"}) == std::pair{Names{"normals"}, 1UL});
	CHECK(start({}) == std::pair{Names{}, 1UL});
}


TEST_CASE("Game: a --run line timed in seconds waits on the run, whatever world is shown")
{
	const auto user = std::filesystem::temp_directory_path() /
	                  ("jettison-run-time-tests-" + std::to_string(getpid()));
	std::error_code error;
	std::filesystem::remove_all(user, error);
	{
		App::Application shell{
		    WindowlessArguments(user), "RunTime", nullptr, std::make_unique<BallsWorld>()};
		App::ApplicationProbe::Start(shell);
		Host::Session replica{
		    {{{"engine", JETTISON_ASSET_SOURCE_DIR}}, 1.0 / 60.0, 0}, std::make_unique<BallsWorld>()};
		Sim::SimWorld &predicted = replica.World();

		// A predicted world joins at a server's time: far past the lines' seconds.
		constexpr int kJoinedSteps = 300;
		for (int step = 0; step < kJoinedSteps; ++step)
			predicted.Step();
		REQUIRE(predicted.Clock().Now() > 4.0);
		App::ApplicationProbe::Show(shell, &predicted, {[](double) { return 0.0; }, [] {}});

		const std::vector<App::RunCommand> lines{
		    {.line = "ran later", .frame = 0, .simulationSeconds = 2.0},
		    {.line = "ran sooner", .frame = 0, .simulationSeconds = 0.5},
		    {.line = "ran frame", .frame = 1, .simulationSeconds = {}}};
		std::vector<std::string> ran;
		App::ApplicationProbe::NoteRuns(shell, ran);
		App::ApplicationProbe::RunDueAt(shell, 0.4, lines);
		CHECK(ran == std::vector<std::string>{"frame"});
		ran.clear();
		App::ApplicationProbe::RunDueAt(shell, 0.5, lines);
		CHECK(ran == std::vector<std::string>{"sooner", "frame"});
		App::ApplicationProbe::Show(shell, nullptr, {});
		App::ApplicationProbe::Shutdown(shell);
	}
	std::filesystem::remove_all(user, error);
}


TEST_CASE(
    "Game: a world the game shows steps at its pace and through its step alone, and is given back")
{
	const auto user =
	    std::filesystem::temp_directory_path() / ("jettison-shown-tests-" + std::to_string(getpid()));
	std::error_code error;
	std::filesystem::remove_all(user, error);
	{
		BesideGame game{true};
		App::Application shell{
		    WindowlessArguments(user), "Shown", &game, std::make_unique<BallsWorld>()};
		App::ApplicationProbe::Start(shell);
		Sim::SimWorld &own = App::ApplicationProbe::World(shell);
		Host::Session replica{
		    {{{"engine", JETTISON_ASSET_SOURCE_DIR}}, 1.0 / 60.0, 0}, std::make_unique<BallsWorld>()};
		Sim::SimWorld &predicted = replica.World();
		Sim::Predictor predictor{predicted};
		double paced = 2.0;
		int stepped = 0;
		App::ShownSteps steps{
		    [&](double) { return paced * predicted.FixedStep(); },
		    [&]
		    {
			    ++stepped;
			    predictor.Step();
		    }};

		// The step under way beside the frame is taken in before the shell lets go of the world.
		App::ApplicationProbe::SimulationFrame(shell, 1.0 / 60.0);
		App::ApplicationProbe::Show(shell, &predicted, steps);
		CHECK(own.Clock().Step() == 1);
		CHECK(&App::ApplicationProbe::FinishedWorld(shell) == &predicted);
		CHECK(App::ApplicationProbe::Stepper(shell).Current().step == 0);

		// Two steps a frame as the game paces it, whatever the frame's seconds, each through its step,
		// beside the frame and shown a frame later; the session's world waits.
		for (const double seconds : {1.0 / 60.0, 0.25, 0.001})
			App::ApplicationProbe::SimulationFrame(shell, seconds);
		CHECK(App::ApplicationProbe::Stepper(shell).Current().step == 4);
		CHECK(App::ApplicationProbe::FinishedWorld(shell).Clock().Step() == 6);
		CHECK(stepped == 6);
		CHECK(own.Clock().Step() == 1);

		// None while the game's pace makes none, however long the frame; part of a step is shown as
		// the alpha.
		paced = 0.0;
		App::ApplicationProbe::SimulationFrame(shell, 0.25);
		CHECK(App::ApplicationProbe::FinishedWorld(shell).Clock().Step() == 6);
		const std::string now = App::ApplicationProbe::Ask(shell, "app.now");
		CHECK(now.ends_with(R"("step": 6, "paused": true, "documents": []})"));
		paced = 1.5;
		App::ApplicationProbe::SimulationFrame(shell, 1.0 / 60.0);
		paced = 0.0;
		App::ApplicationProbe::SimulationFrame(shell, 1.0 / 60.0);
		CHECK(App::ApplicationProbe::Stepper(shell).Current().step == 7);
		CHECK(App::ApplicationProbe::Stepper(shell).Alpha() == doctest::Approx(0.5));
		CHECK(stepped == 7);
		CHECK(
		    App::ApplicationProbe::Ask(shell, "app.now").find(R"("paused": false)") !=
		    std::string::npos);

		// Given back, the session's world steps on from where it was at the shell's pace, and the
		// predicted world is let go, its steps kept by its predictor to go back to.
		App::ApplicationProbe::Show(shell, nullptr, {});
		CHECK(&App::ApplicationProbe::FinishedWorld(shell) == &own);
		CHECK(App::ApplicationProbe::Stepper(shell).Current().step == 1);
		App::ApplicationProbe::SimulationFrame(shell, 1.0 / 60.0);
		App::ApplicationProbe::SimulationFrame(shell, 1.0 / 60.0);
		CHECK(App::ApplicationProbe::FinishedWorld(shell).Clock().Step() == 3);
		CHECK(predicted.Clock().Step() == 7);
		CHECK(stepped == 7);
		CHECK(predictor.Correct(5, [](Sim::SimWorld &) {}) == 2);
		App::ApplicationProbe::Shutdown(shell);
	}
	std::filesystem::remove_all(user, error);
}


TEST_CASE("Game: a step that fails beside the frame fails every later reach for the world")
{
	const auto user =
	    std::filesystem::temp_directory_path() / ("jettison-failed-step-" + std::to_string(getpid()));
	std::error_code error;
	std::filesystem::remove_all(user, error);
	{
		BesideGame game{true};
		App::Application shell{
		    WindowlessArguments(user), "Beside", &game, std::make_unique<FailingWorld>()};
		App::ApplicationProbe::Start(shell);
		App::ApplicationProbe::SimulationFrame(shell, 1.0 / 60.0);
		App::ApplicationProbe::SimulationFrame(shell, 1.0 / 60.0);
		App::ApplicationProbe::SimulationFrame(shell, 1.0 / 60.0);

		// A save is the first to reach the world: it fails, and so does everything after it.
		CHECK_FALSE(App::ApplicationProbe::Save(shell, "after"));
		CHECK_THROWS_WITH_AS(
		    App::ApplicationProbe::FinishedWorld(shell), "the third step fails", std::runtime_error);
		CHECK_THROWS_AS(App::ApplicationProbe::SimulationFrame(shell, 1.0 / 60.0), std::runtime_error);
		App::ApplicationProbe::Shutdown(shell);
	}
	std::filesystem::remove_all(user, error);
}


TEST_CASE("Game: a step that fails beside the last frame fails the run")
{
	const auto user =
	    std::filesystem::temp_directory_path() / ("jettison-last-step-" + std::to_string(getpid()));
	std::error_code error;
	std::filesystem::remove_all(user, error);
	{
		BesideGame game{true};
		App::Application shell{
		    WindowlessArguments(user), "Beside", &game, std::make_unique<FailingWorld>()};
		App::ApplicationProbe::Start(shell);
		App::ApplicationProbe::SetRenderer(shell, std::make_unique<App::QuietRenderer>());
		for (int frame = 0; frame < 3; ++frame)
			App::ApplicationProbe::SimulationFrame(shell, 1.0 / 60.0);
		CHECK_THROWS_WITH_AS(
		    App::ApplicationProbe::FinishRun(shell), "the third step fails", std::runtime_error);
		App::ApplicationProbe::Shutdown(shell);
	}
	std::filesystem::remove_all(user, error);
}
