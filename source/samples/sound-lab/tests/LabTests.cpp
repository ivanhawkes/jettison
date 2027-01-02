#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <filesystem>
#include <format>
#include <functional>
#include <map>
#include <memory>
#include <numbers>
#include <optional>
#include <random>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include <jettison/animation/Rig.h>
#include <jettison/animation/RigLoader.h>
#include <jettison/app/Game.h>
#include <jettison/app/HeadSettings.h>
#include <jettison/audio/AudioSystem.h>
#include <jettison/audio/Rooms.h>
#include <jettison/audio/SoundSources.h>
#include <jettison/audio/Structures.h>
#include <jettison/audio/SurfaceSounds.h>
#include <jettison/console/Console.h>
#include <jettison/core/Config.h>
#include <jettison/core/File.h>
#include <jettison/cues/CueQueue.h>
#include <jettison/ecs/Scheduler.h>
#include <jettison/host/Session.h>
#include <jettison/input/Actions.h>
#include <jettison/input/Midi.h>
#include <jettison/input/MidiFollower.h>
#include <jettison/jobs/IoWorker.h>
#include <jettison/physics/Character.h>
#include <jettison/resource/ResourceManager.h>
#include <jettison/scene/Components.h>
#include <jettison/scene/Scene.h>
#include <jettison/scene/SceneSystems.h>
#include <jettison/scene/SimProxies.h>
#include <jettison/sim/DefinitionRegistry.h>
#include <jettison/sim/SimWorld.h>
#include <jettison/sim/Snapshot.h>
#include <jettison/test/Scratch.h>
#include <jettison/ui/UiSystem.h>
#include <jettison/vfs/FileSystem.h>

#include <glm/gtc/quaternion.hpp>

#include <RmlUi/Core/Context.h>
#include <RmlUi/Core/ElementDocument.h>

#include "LabGame.h"
#include "LabWorld.h"
#include "Plan.h"
#include "Tuning.h"

// The sound lab without a window or a loudspeaker (docs/sample-game.md, "The sound lab").
using namespace Jettison;
using namespace Jettison::SoundLab;

namespace
{
constexpr double kStep = 1.0 / 60.0;


std::unique_ptr<Host::Session> Started()
{
	return std::make_unique<Host::Session>(
	    Host::Options{{{"base", JETTISON_SOUND_LAB_COOKED, false}}, kStep, 1},
	    std::make_unique<LabWorld>());
}


std::size_t WalkerIn(Sim::SimWorld &world)
{
	return PlaceAt(world.Registry().get<Sim::Transform>(FindWalker(world.Registry())).position);
}


// The files a save writes to, copied from their homes, and what each holds.
struct Files
{
	Files()
	{
		std::filesystem::copy(
		    std::filesystem::path{JETTISON_SOUND_LAB_CONTENT} / "defs", scratch.Path("own"),
		    std::filesystem::copy_options::recursive);
		std::filesystem::copy(JETTISON_SOUND_LAB_SURFACES, scratch.Path("shared"));
	}


	Origins Homes() const
	{
		return {
		    .rooms = scratch.Path("own/rooms"),
		    .surfaces = {scratch.Path("own/surfaces"), scratch.Path("shared")},
		    .structures = scratch.Path("own/structures"),
		    .helmets = scratch.Path("own/helmets")};
	}


	std::map<std::string, std::string> Texts() const
	{
		std::map<std::string, std::string> texts;
		for (const auto &file : std::filesystem::recursive_directory_iterator{scratch.Directory()})
			if (file.is_regular_file())
				texts.emplace(
				    std::filesystem::relative(file.path(), scratch.Directory()).string(),
				    Core::ReadTextFile(file.path()));
		return texts;
	}

	Test::Scratch scratch{"sound-lab-tests"};
};


// The shell as the lab reads it: its world, its scene, and an audio system with no device, heard from
// the scene's camera. What the lab does not read throws.
class LabShell final : public App::Shell
{
  public:
	LabShell()
	{
		assets.AddMount({"assets", JETTISON_ASSET_SOURCE_DIR, false});
		assets.AddMount({"base", JETTISON_SOUND_LAB_COOKED});
		Animation::RegisterRigLoader(resources);
		Audio::RegisterSurfaceSounds();
		Audio::RegisterRooms();
		Audio::RegisterStructures();
		definitions.Load<Audio::SurfaceSound>(
		    Audio::kSurfaceSoundDirectory, Serialise::FormatVersion{Audio::kSurfaceSoundVersion});
		definitions.Load<Audio::RoomDefinition>(
		    Audio::kRoomDirectory, Serialise::FormatVersion{Audio::kRoomVersion});
		definitions.Load<Audio::StructureSound>(
		    Audio::kStructureDirectory, Serialise::FormatVersion{Audio::kStructureVersion});
		definitions.Load<Audio::HelmetSound>(
		    Audio::kHelmetDirectory, Serialise::FormatVersion{Audio::kHelmetVersion});
		audio = std::make_unique<Audio::AudioSystem>(
		    assets, Audio::AudioOptions{
		                .output = Audio::Output::None,
		                .surfaces = Audio::SurfaceSoundsOf(definitions),
		                .helmets = Audio::HelmetSoundsOf(definitions)});
		rooms = std::make_unique<Audio::Rooms>(definitions);
		audio->SetRoomWays([this](const glm::dvec3 &sound, std::uint64_t before)
		                   { return rooms->WayFrom(sound, before); });
		audio->SetSoundWays([this](const glm::dvec3 &sound) { return rooms->WayOf(sound); });
		scene.Load(JETTISON_SOUND_LAB_COOKED "/scene/main.yaml");
	}


	Sim::SimWorld &World() override
	{
		return session->World();
	}


	void Show(Sim::SimWorld * /*world*/, App::ShownSteps /*steps*/) override
	{
		throw std::logic_error{"not read"};
	}


	void Resync() override
	{
		previous = snapshot;
		snapshot = Sim::Capture(World());
	}


	Scene::Scene &Scene() override
	{
		return scene;
	}


	const Sim::Snapshot &Snapshot() const override
	{
		return snapshot;
	}


	const Sim::Snapshot &Previous() const override
	{
		return previous;
	}


	double Alpha() const override
	{
		return 1.0;
	}


	entt::entity ActiveCamera() const override
	{
		return scene.Registry().view<const Scene::CameraComponent>().front();
	}


	void SetFade(const glm::vec3 & /*colour*/, float /*amount*/) override
	{
	}


	bool SceneReady() const override
	{
		return true;
	}


	Vfs::FileSystem &Assets() override
	{
		return assets;
	}


	Resource::ResourceManager &Resources() override
	{
		return resources;
	}


	Input::InputSystem &Input() override
	{
		return input;
	}


	Audio::AudioSystem *Audio() override
	{
		return audio.get();
	}


	Audio::Rooms *Rooms() override
	{
		return rooms.get();
	}


	Cues::CueQueue &Cues() override
	{
		return cues;
	}


	void SetGameContext(std::string_view context) override
	{
		input.PushContext(context);
	}


	Sim::Controller Player() const override
	{
		return App::kLocalPlayer;
	}


	void PlaySequence(std::string_view /*name*/, double /*from*/) override
	{
	}


	void SetPalette(std::string_view /*name*/) override
	{
	}


	std::string_view Palette() const override
	{
		return "mocha";
	}


	Core::Config &UserSettings() override
	{
		return settings;
	}


	void SaveSettings() override
	{
		++saved;
	}

	Core::Config settings;
	int saved{0};

	std::unique_ptr<Host::Session> session{Started()};
	Vfs::FileSystem assets;
	Sim::DefinitionRegistry definitions{assets};
	Jobs::IoWorker worker;
	Resource::ResourceManager resources{assets, worker, {.hotReload = false, .pollInterval = {}}};
	Scene::Scene scene{&resources};
	Input::InputSystem input;
	Cues::CueQueue cues;
	Sim::Snapshot snapshot;
	Sim::Snapshot previous;
	std::unique_ptr<Audio::AudioSystem> audio;
	std::unique_ptr<Audio::Rooms> rooms;
	Audio::SoundSources sources;
};


// The lab as it is played, a frame at a time, with its console.
struct Played
{
	explicit Played(const Audio::Head &head = {})
	{
		App::KeepHead(shell.settings, head);
		game.Register(shell);
		game.AddCommands(console, shell);
		const auto named = [&](std::string name, std::vector<std::string> after, auto run)
		{
			frame.Register(
			    {.name = std::move(name),
			     .phase = Ecs::TickPhase::Presentation,
			     .access = Ecs::Access::Of<>(),
			     .after = std::move(after),
			     .run = run});
		};
		named(
		    "scene.update", {},
		    [](entt::registry &scene, double) { Scene::SceneUpdateSystem{}.Update(scene, 0.0f); });
		named("camera.rig", {"scene.update"}, [](entt::registry &, double) {});
		named("camera.sequence", {"camera.rig"}, [](entt::registry &, double) {});
		game.RegisterFrame(frame, shell);
		frame.Validate();
		shell.Resync();
		game.SceneLoaded(shell);
		shell.cues.Listen("foot", [this](const Cues::Cue &cue) { steps.push_back(StepOf(cue)); });
		Frames(2);
	}


	static std::string StepOf(const Cues::Cue &cue)
	{
		const auto *surface = cue.Get<std::string_view>("surface");
		return std::string{surface != nullptr ? *surface : std::string_view{}};
	}


	void Frames(int count)
	{
		for (int done = 0; done < count; ++done)
		{
			shell.input.Poll();
			game.PollInput(shell.input, shell);
			shell.World().Step();
			shell.Resync();
			entt::registry &scene = shell.scene.Registry();
			Scene::SyncSimProxies(scene, shell.previous, shell.snapshot, 1.0, kStep);
			frame.Run(Ecs::TickPhase::Presentation, scene, kStep);
			shell.cues.Deliver();
			const auto &eye = scene.get<Scene::CameraPoseComponent>(shell.ActiveCamera());
			shell.audio->SetListener(eye.position, eye.orientation);
			shell.audio->SetRooms(shell.rooms->At(scene, eye.position));
			shell.audio->SetStructure(shell.rooms->Structure());
			shell.sources.Update(scene, *shell.audio);
			shell.audio->Update();
			mixed.resize(Audio::kMixChannels * Audio::kMixRate / 60);
			shell.audio->Mix(mixed);
		}
	}


	void Say(const std::string &line)
	{
		CAPTURE(line);
		console.Execute(line);
		CHECK(console.LastError() == "");
	}


	// How the room the player is in rings, as the mixer is told it.
	Audio::RoomSound Rings()
	{
		return shell.rooms->At(shell.scene.Registry(), Eye()).front().sound;
	}


	glm::dvec3 Eye()
	{
		return shell.scene.Registry().get<Scene::CameraPoseComponent>(shell.ActiveCamera()).position;
	}

	Files files;
	LabShell shell;
	LabGame game{files.Homes()};
	Console::Console console;
	Ecs::Scheduler frame;
	std::vector<std::string> steps;
	std::vector<float> mixed;
};
} // namespace


TEST_CASE("The plan: each door is between two places, and no way is walled up")
{
	CHECK(PlaceNamed("nowhere") == Places().size());
	for (const DoorPlan &door : Doors())
	{
		CAPTURE(door.name);
		glm::dvec3 through{0.0};
		through[door.alongX ? 0 : 2] = 0.6;
		const glm::dvec3 middle = door.sill + glm::dvec3{0.0, 1.0, 0.0};
		const std::size_t before = PlaceAt(middle - through);
		const std::size_t after = PlaceAt(middle + through);
		CHECK(before != after);
		CHECK(Beyond(door, before) == after);
		CHECK(Beyond(door, after) == before);
		for (const Slab &slab : Slabs())
			CHECK_FALSE(glm::all(glm::lessThan(glm::abs(middle - slab.middle), glm::dvec3{slab.half})));
	}
}


TEST_CASE("The lab: every model and material its scene names is in its content, and loads")
{
	Played lab;
	Resource::ResourceManager resources{
	    lab.shell.assets,
	    lab.shell.worker,
	    {.hotReload = false, .pollInterval = {}, .settleLoads = true}};
	Animation::RegisterRigLoader(resources);
	std::size_t models = 0;
	for (const auto [entity, mesh] :
	     lab.shell.scene.Registry().view<const Scene::MeshComponent>().each())
	{
		CAPTURE(mesh.model);
		CAPTURE(mesh.material);
		CHECK((mesh.material.empty() || lab.shell.assets.Exists(mesh.material)));
		if (mesh.model.empty())
			continue;
		++models;
		const Resource::Held<Animation::Rig> rig{resources, mesh.model};
		resources.Update();
		CHECK(resources.StatusOf(rig.Handle()) == Resource::Status::Ready);
		CHECK(resources.ErrorOf(rig.Handle()) == "");
	}
	CHECK(models > 10);
}


TEST_CASE("The lab: each room is come to by its key and by its door, which when shut lets no one by")
{
	const std::unique_ptr<Host::Session> session = Started();
	Sim::SimWorld &world = session->World();
	const entt::entity walker = FindWalker(world.Registry());
	const auto run = [&](int steps)
	{
		for (int step = 0; step < steps; ++step)
			world.Step();
	};
	for (std::size_t place = 0; place < Places().size(); ++place)
	{
		CAPTURE(Places()[place].title);
		world.Commands().Push(PutWalker{Places()[place].stands});
		run(30);
		CHECK(WalkerIn(world) == place);
		const auto &feet = world.Registry().get<Sim::Transform>(walker).position;
		CHECK(feet.y - Places()[place].stands.y == doctest::Approx(kWalkerMiddle).epsilon(0.05));
	}
	for (std::size_t index = 0; index < Doors().size(); ++index)
	{
		const DoorPlan &door = Doors()[index];
		CAPTURE(door.name);
		glm::dvec3 through{0.0};
		through[door.alongX ? 0 : 2] = 1.0;
		for (const double open : {0.0, 1.0})
		{
			world.Commands().Push(MoveDoor{static_cast<std::uint32_t>(index), open});
			world.Commands().Push(PutWalker{door.sill - through});
			run(90);
			const std::size_t before = WalkerIn(world);
			world.Commands().Push(
			    Physics::SetCharacterControls{{}, walker, {glm::vec3{through} * 1.6f}});
			run(90);
			world.Commands().Push(Physics::SetCharacterControls{{}, walker, {}});
			CHECK(WalkerIn(world) == (open > 0.0 ? Beyond(door, before).value() : before));
		}
	}
}


TEST_CASE("The lab: W walks to the hall, whose floor is stepped on as it is tuned")
{
	Played lab;
	lab.Say("lab go hall");
	lab.Frames(30);
	lab.steps.clear();
	lab.shell.input.SetButton(Input::Keys::Character('w'), true);
	lab.Frames(120);
	CHECK(lab.Eye().z < Places()[PlaceNamed("hall")].stands.z - 2.0);
	REQUIRE(lab.steps.size() >= 3);
	CHECK(lab.steps.back() == "concrete");
	lab.Say("lab line floor wood");
	lab.Frames(60);
	CHECK(lab.steps.back() == "wood");
}


TEST_CASE("The lab: E shuts the door looked at, and what is heard through it is shut out")
{
	Played lab;
	lab.Say("lab to 5 0.2");
	lab.Say("lab look 3.14159 0");
	lab.Frames(30);
	const auto music = [&]
	{
		const std::vector<Audio::HeardSound> heard = lab.shell.audio->Heard();
		const auto found =
		    std::ranges::find(heard, "audio/lab/drift-mono.flac", &Audio::HeardSound::path);
		REQUIRE(found != heard.end());
		return *found;
	};
	CHECK(music().by == Audio::SoundPath::Doors);
	lab.shell.input.SetButton(Input::Keys::Character('e'), true);
	lab.Frames(1);
	lab.shell.input.SetButton(Input::Keys::Character('e'), false);
	lab.Frames(90);
	const auto &leaf =
	    lab.shell.World().Registry().get<Leaf>(FindLeaf(lab.shell.World().Registry(), 1));
	CHECK(leaf.open == 0.0);
	CHECK(music().by == Audio::SoundPath::Wall);
}


TEST_CASE("The lab: what the panel sets reaches the mixer, and A is as it was as one goes back to it")
{
	Played lab;
	lab.Say("lab go washroom");
	lab.Frames(30);
	const Audio::RoomSound before = lab.Rings();
	lab.Say("lab swap");
	lab.Say("lab line walls carpet");
	lab.Say("lab line floor carpet");
	lab.Say("lab set amount 0.2");
	lab.Frames(2);
	CHECK(lab.Rings().seconds < 0.5f * before.seconds);
	CHECK(lab.Rings().amount == 0.2f);
	lab.Say("lab set seconds 3.3");
	lab.Frames(2);
	CHECK(lab.Rings().seconds == 3.3f);
	lab.Say("lab free seconds");
	lab.Frames(2);
	CHECK(lab.Rings().seconds < 0.5f * before.seconds);
	CHECK(lab.game.Tuned().OnB());
	lab.Say("lab swap");
	lab.Frames(2);
	CHECK(lab.Rings() == before);
}


TEST_CASE("The lab: A and B are as loud as each other where one stands, and alike the volume is as set")
{
	Played lab;
	lab.Say("lab go hall");
	lab.Frames(60);
	const auto loudness = [&]
	{
		double energy = 0.0;
		for (const Audio::HeardSound &sound : lab.shell.audio->Heard())
			energy += std::pow(10.0, double{sound.decibels} / 10.0) +
			          std::pow(10.0, double{sound.ringDecibels} / 10.0);
		return 10.0 * std::log10(energy);
	};
	const double a = loudness();
	lab.Say("lab swap");
	lab.Frames(30);
	CHECK(lab.shell.audio->BusVolume(Audio::Bus::Master) == 1.0f);
	lab.Say("lab set amount 1.5");
	lab.Frames(30);
	CHECK(loudness() > a + 2.0);
	lab.Say("lab swap");
	lab.Frames(30);
	const double back = loudness();
	lab.Say("lab swap");
	lab.Frames(30);
	CHECK(loudness() == doctest::Approx(back).epsilon(0.05));
	CHECK(lab.shell.audio->BusVolume(Audio::Bus::Master) != 1.0f);
}


TEST_CASE("The lab: a save loads as it was saved, and its walls are then of what is tuned now")
{
	Played lab;
	Sim::SimWorld &world = lab.shell.World();
	lab.Say("lab line walls metal");
	lab.Frames(5);
	const std::vector<std::byte> metal = world.Save();
	const std::uint64_t hash = world.StateHash();
	world.Load(metal);
	lab.game.Loaded(lab.shell);
	CHECK(world.StateHash() == hash);

	const LineRoom glass{"corridor", "glass", "tiles", "glass"};
	lab.Say("lab line walls glass");
	lab.Frames(5);
	CHECK(IsLined(world.Registry(), glass));
	world.Load(metal);
	lab.game.Loaded(lab.shell);
	CHECK_FALSE(IsLined(world.Registry(), glass));
	lab.Frames(2);
	CHECK(IsLined(world.Registry(), glass));
}


TEST_CASE("Saving: nothing is written until it is asked, and then what was set and nothing else")
{
	Played lab;
	const std::map<std::string, std::string> before = lab.files.Texts();
	lab.Say("lab go lounge");
	lab.Frames(30);
	lab.Say("lab line floor tiles");
	lab.Say("lab set seconds 0.84321");
	lab.Say("lab set wall-decibels 31");
	lab.Say("lab set door-muffle 0.5");
	lab.Frames(5);
	CHECK(lab.files.Texts() == before);
	CHECK(lab.game.Tuned().Changes().size() == 4);
	lab.Say("lab save");
	CHECK(lab.game.Tuned().Changes().empty());

	std::map<std::string, std::string> expected = before;
	const auto change = [&](const std::string &file, std::string_view old, std::string_view now)
	{
		std::string &text = expected.at(file);
		REQUIRE(text.find(old) != std::string::npos);
		text.replace(text.find(old), old.size(), now);
	};
	change("own/rooms/lounge.yaml", "floor: carpet", "floor: tiles");
	expected.at("own/rooms/lounge.yaml") += "seconds: 0.843\n";
	change("shared/wood.yaml", "wallDecibels: 25", "wallDecibels: 31");
	change("own/surfaces/door.yaml", "wallMuffle: 0.8", "wallMuffle: 0.5");
	CHECK(lab.files.Texts() == expected);

	// Thrown away, it is as last saved; and what is written is read back as it was set.
	lab.Say("lab set seconds 5");
	lab.Say("lab away");
	lab.Frames(2);
	CHECK(lab.Rings().seconds == 0.843f);
}


TEST_CASE("The lab: in a vacuum the cabin hears the engine by its frame alone, and one outside nothing")
{
	Played lab;
	const auto engine = [&]() -> std::optional<Audio::HeardSound>
	{
		for (const Audio::HeardSound &sound : lab.shell.audio->Heard())
			if (glm::distance(sound.position, glm::dvec3{75.6, kSpeakerHeight, 8.0}) < 0.1)
				return sound;
		return std::nullopt;
	};
	lab.Say("lab go cabin");
	lab.Frames(30);
	REQUIRE(engine());
	lab.Say("lab vacuum on");
	lab.Frames(30);
	REQUIRE(engine());
	CHECK(engine()->by == Audio::SoundPath::Structure);
	const float carried = engine()->decibels;
	lab.Say("lab set frame-amount 1");
	lab.Frames(10);
	CHECK(engine()->decibels - carried == doctest::Approx(6.0f).epsilon(0.05));

	// The helmet's shell is in the way of that too.
	lab.Say("lab helmet on");
	lab.Say("lab set helmet-decibels 20");
	lab.Frames(10);
	CHECK(engine()->decibels - carried == doctest::Approx(-14.0f).epsilon(0.05));

	lab.Say("lab go yard");
	lab.Frames(60);
	CHECK(lab.shell.audio->Heard().empty());
	CHECK(std::ranges::all_of(lab.mixed, [](float sample) { return sample == 0.0f; }));
	lab.Say("lab talk");
	lab.Frames(20);
	CHECK(std::ranges::any_of(lab.mixed, [](float sample) { return sample != 0.0f; }));
	lab.Say("lab talk");
	lab.Say("lab vacuum off");
	lab.Frames(30);
	CHECK(engine());
}


TEST_CASE("The lab: P puts the headphones on and takes them off, and the panel says so")
{
	Played lab;
	lab.Say("lab go hall");
	lab.Say("lab panel on");
	lab.Frames(5);
	const auto shown = [&] { return lab.game.BuildPanel(lab.shell).headphones; };
	const auto press = [&]
	{
		lab.shell.input.SetButton(Input::Keys::Character('p'), true);
		lab.Frames(1);
		lab.shell.input.SetButton(Input::Keys::Character('p'), false);
		lab.Frames(1);
	};
	CHECK_FALSE(shown());
	press();
	CHECK(lab.shell.audio->Headphones());
	CHECK(shown());
	press();
	CHECK_FALSE(lab.shell.audio->Headphones());
	CHECK_FALSE(shown());
	lab.Say("lab headphones on");
	CHECK(shown());
}


TEST_CASE("The lab: a head is chosen and fitted as it plays, by A and B, and is kept as the player's")
{
	Played lab;
	lab.Say("lab go hall");
	lab.Say("lab panel on");
	const auto shown = [&] { return lab.game.BuildPanel(lab.shell); };
	CHECK(shown().ears.empty());
	lab.Say("lab headphones on");
	CHECK(shown().head == "dummy");
	REQUIRE(shown().ears.size() == 2);
	CHECK(shown().ears[0].text == "100 %");
	lab.Frames(2);
	CHECK(lab.shell.saved == 0);

	lab.Say("lab head small");
	lab.Say("lab set head-size 92");
	lab.Say("lab set head-shadow 500");
	const Audio::Head &head = lab.shell.audio->HeardByHead();
	CHECK(head == Audio::Head{"small", {0.92f, 1.5f}});
	lab.Frames(2);
	CHECK(lab.shell.saved == 1);
	CHECK(App::SavedHead(lab.shell.settings) == head);
	CHECK(lab.game.Tuned().Changes().empty());

	lab.Say("lab swap");
	CHECK(head == Audio::Head{});
	lab.Say("lab swap");
	CHECK(head.name == "small");
	lab.Say("lab back head-size");
	CHECK(head.fit.size == 1.0f);

	// One who comes back has it as they left it.
	Played again{{"large", {1.1f, 0.8f}}};
	again.Say("lab headphones on");
	again.Say("lab panel on");
	const PanelScreen there = again.game.BuildPanel(again.shell);
	CHECK(there.head == "large");
	CHECK(there.ears[0].text == "110 %");
	CHECK(there.ears[1].text == "80 %");
	again.Frames(2);
	CHECK(again.shell.saved == 0);
}


TEST_CASE("The lab: a sound about the player goes round or stands to a side of where they faced")
{
	Played lab;
	lab.Say("lab go hall");
	lab.Say("lab look 0.5 0");
	lab.Frames(30);
	const auto heard = [&]() -> std::optional<glm::dvec3>
	{
		for (const Audio::HeardSound &sound : lab.shell.audio->Heard())
		{
			const glm::dvec3 to = sound.position - lab.Eye();
			if (std::abs(glm::length(to) - 1.5) < 0.05)
				return glm::angleAxis(-0.5, glm::dvec3{0.0, 1.0, 0.0}) * (to / 1.5);
		}
		return std::nullopt;
	};
	CHECK_FALSE(heard());
	for (const auto &[place, x, z] :
	     {std::tuple{"left", -1.0, 0.0}, std::tuple{"ahead", 0.0, -1.0}, std::tuple{"right", 1.0, 0.0},
	      std::tuple{"behind", 0.0, 1.0}})
	{
		CAPTURE(place);
		lab.Say(std::format("lab guide {}", place));
		lab.Frames(10);
		REQUIRE(heard());
		CHECK(glm::distance(*heard(), glm::dvec3{x, 0.0, z}) < 0.05);

		// It stays where it is as they turn.
		lab.Say("lab look 1.5 0");
		lab.Frames(5);
		REQUIRE(heard());
		CHECK(glm::distance(*heard(), glm::dvec3{x, 0.0, z}) < 0.05);
		lab.Say("lab look 0.5 0");
	}
	lab.Say("lab guide round");
	lab.Frames(180);
	REQUIRE(heard());
	CHECK(glm::distance(*heard(), glm::dvec3{1.0, 0.0, 0.0}) < 0.05);
	lab.Frames(180);
	CHECK(glm::distance(*heard(), glm::dvec3{0.0, 0.0, 1.0}) < 0.05);
	lab.Say("lab guide off");
	lab.Frames(10);
	CHECK_FALSE(heard());
}


TEST_CASE("Starts: the panel's common rooms and its controls are the guide's")
{
	Played lab;
	const std::string guide = Core::ReadTextFile(JETTISON_SOUND_LAB_GUIDE);
	const std::vector<RoomStart> &starts = lab.game.Starts();
	CHECK(starts.size() == 20);
	for (const RoomStart &start : starts)
	{
		CAPTURE(start.name);
		const std::string sides =
		    start.walls == start.floor && start.walls == start.ceiling
		        ? start.walls
		        : std::format("{}, {}, {}", start.walls, start.floor, start.ceiling);
		const std::string begins = std::format(
		    "\n| {} | {} × {} × {} | {} | ", start.name, Written(start.metres.x),
		    Written(start.metres.y), Written(start.metres.z), sides);
		const std::string ends = std::format(
		    " s | {} s | {:.1f} | {} | {} |", Written(start.seconds), start.low, Written(start.bright),
		    Written(start.amount));
		const std::size_t at = guide.find(begins);
		REQUIRE(at != std::string::npos);
		CHECK(guide.substr(at + 1, guide.find('\n', at + 1) - at - 1).ends_with(ends));
		for (const std::string &surface : {start.walls, start.floor, start.ceiling})
			CHECK(lab.game.Tuned().Now().surfaces.contains(surface));
	}

	lab.Say("lab go cabin");
	lab.Say("lab helmet on");
	lab.Say("lab headphones on");
	lab.Say("lab panel on");
	lab.Say("lab more on");
	lab.Frames(30);
	const PanelScreen panel = lab.game.BuildPanel(lab.shell);
	CHECK(panel.numbers.size() == 4);
	CHECK(panel.others.size() == 15);
	CHECK(panel.ears.size() == 2);
	for (const std::vector<NumberRow> &rows : {panel.numbers, panel.others, panel.ears})
		for (const NumberRow &row : rows)
		{
			CAPTURE(row.name);
			CHECK(guide.find(std::format("| **{}** |", row.name)) != std::string::npos);
		}
}


TEST_CASE("Starts: one is heard at once, on the setting in use, and is all that a save then writes")
{
	Played lab;
	const std::map<std::string, std::string> before = lab.files.Texts();
	lab.Say("lab go lounge");
	lab.Say("lab panel on");
	lab.Frames(30);
	const auto shown = [&] { return lab.game.BuildPanel(lab.shell); };
	const Audio::RoomSound was = lab.Rings();
	CHECK(shown().start == "as it was");
	lab.Say("lab swap");
	lab.Say("lab start 10");
	lab.Frames(2);
	CHECK(shown().start == "Stairwell");
	CHECK(shown().help.starts_with("Stairwell, 6 by 3 by 12 m."));
	CHECK(lab.Rings().seconds == 2.5f);
	CHECK(lab.Rings().low == 1.3f);
	CHECK(lab.Rings().bright == 0.6f);
	CHECK(lab.Rings().amount == 0.5f);
	CHECK(lab.Rings().across == was.across);
	CHECK(shown().linings.back().surface == "concrete");

	// The other is as it was, and one number is put back by itself.
	lab.Say("lab swap");
	lab.Frames(2);
	CHECK(lab.Rings() == was);
	lab.Say("lab swap");
	lab.Say("lab back seconds");
	lab.Frames(2);
	CHECK(
	    lab.game.Tuned().Now().rooms.at("lounge").seconds ==
	    lab.game.Tuned().Loaded().rooms.at("lounge").seconds);
	CHECK(lab.Rings().low == 1.3f);
	CHECK(shown().start == "your own");
	CHECK_FALSE(shown().numbers.front().changed);
	CHECK(shown().numbers.back().changed);

	lab.Say("lab start 10");
	CHECK(lab.files.Texts() == before);
	lab.Say("lab save");
	std::map<std::string, std::string> after = lab.files.Texts();
	const std::string &lounge = after.at("own/rooms/lounge.yaml");
	for (const std::string_view line :
	     {"walls: concrete\n", "seconds: 2.5\n", "low: 1.3\n", "bright: 0.6\n", "amount: 0.5\n"})
		CHECK(lounge.find(line) != std::string::npos);
	CHECK(lounge.find("floor:") == std::string::npos);
	CHECK(lounge.find("across:") == std::string::npos);
	after.at("own/rooms/lounge.yaml") = before.at("own/rooms/lounge.yaml");
	CHECK(after == before);
	CHECK(shown().start == "as it was");
	lab.Say("lab start 1");
	lab.Say("lab start 0");
	CHECK(lab.game.Tuned().Changes().empty());
}


TEST_CASE(
    "Panel: a slider is drawn with claps, says what it does, and goes back by a click on its name")
{
	Played lab;
	Vfs::FileSystem documents;
	documents.AddMount({"assets", JETTISON_ASSET_SOURCE_DIR, false});
	documents.AddMount({"lab", JETTISON_SOUND_LAB_CONTENT, false});
	Ui::UiSystem ui{documents, 2560, 1440};
	ui.LoadFont("fonts/Roboto-Medium.ttf");
	lab.game.OpenUi(ui, lab.shell);
	lab.Say("lab go lounge");
	lab.Say("lab panel on");
	double seconds = 0.0;
	const auto frames = [&](int count)
	{
		for (int frame = 0; frame < count; ++frame)
		{
			lab.Frames(1);
			lab.game.UpdateUi(lab.shell);
			ui.Update(seconds += kStep);
		}
	};
	frames(30);
	Rml::Context &context = ui.Context();
	const auto find = [&](const std::string &id)
	{
		Rml::Element *pFound = nullptr;
		for (int document = 0; document < context.GetNumDocuments() && pFound == nullptr; ++document)
			pFound = context.GetDocument(document)->GetElementById(id);
		REQUIRE(pFound != nullptr);
		return pFound;
	};
	const auto point = [&](Rml::Element *pAt, float share)
	{
		const Rml::Vector2f at = pAt->GetAbsoluteOffset(Rml::BoxArea::Border);
		const Rml::Vector2f size = pAt->GetBox().GetSize(Rml::BoxArea::Border);
		context.ProcessMouseMove(
		    static_cast<int>(at.x + size.x * share), static_cast<int>(at.y + size.y / 2.0f), 0);
		frames(2);
	};
	const auto click = [&](Rml::Element *pAt)
	{
		point(pAt, 0.5f);
		context.ProcessMouseButtonDown(0, 0);
		context.ProcessMouseButtonUp(0, 0);
		frames(2);
	};
	const auto shown = [&] { return lab.game.BuildPanel(lab.shell); };
	const auto number = [&] { return lab.game.Tuned().Now().rooms.at("lounge").seconds; };
	int claps = 0;
	lab.shell.cues.Listen("clap", [&](const Cues::Cue &) { ++claps; });

	const float foot = find("help")->GetAbsoluteOffset(Rml::BoxArea::Border).y;
	CHECK(shown().helpName == "In short");
	const std::optional<float> was = number();
	point(find("seconds"), 0.2f);
	CHECK(shown().helpName == "Rings for");
	CHECK(claps == 0);
	context.ProcessMouseButtonDown(0, 0);
	frames(2);
	for (int step = 0; step < 20; ++step)
	{
		point(find("seconds"), 0.2f + 0.03f * static_cast<float>(step));
		frames(10);
	}
	context.ProcessMouseButtonUp(0, 0);
	CHECK(number().value() > 2.0f);
	CHECK(claps == 2);
	frames(300);
	CHECK(claps == 3);

	click(find("seconds")->GetParentNode()->GetFirstChild());
	CHECK(number() == was);
	click(find("start-on"));
	CHECK(shown().start == "Cockpit");
	CHECK(shown().helpName == "Start from");
	click(find("more"));
	CHECK(shown().others.size() == 6);
	find("wall-muffle");
	CHECK(find("help")->GetAbsoluteOffset(Rml::BoxArea::Border).y == foot);
	click(find("claps"));
	const int before = claps;
	click(find("start-on"));
	frames(200);
	CHECK(claps == before);
	click(find("clap"));
	CHECK(claps == before + 1);
}


TEST_CASE("Saving: the frame's and the helmet's numbers go to their own files, their pitches moved")
{
	Played lab;
	const std::map<std::string, std::string> before = lab.files.Texts();
	lab.Say("lab go cabin");
	lab.Frames(30);
	lab.Say("lab set frame-below 1200");
	lab.Say("lab set frame-height 2");
	lab.Say("lab set helmet-muffle 0.5");
	lab.Say("lab save");
	CHECK(lab.game.Tuned().Changes().empty());
	std::map<std::string, std::string> after = lab.files.Texts();
	const std::string &frame = after.at("own/structures/cabin.yaml");
	CHECK(frame.find("below: 1200\n") != std::string::npos);
	CHECK(frame.find("modes:\n  - {hertz: 94, seconds: 0.7, decibels: 3}\n") != std::string::npos);
	CHECK(frame.find("hertz: 47,") == std::string::npos);
	CHECK(
	    std::ranges::count(frame, '\n') ==
	    std::ranges::count(before.at("own/structures/cabin.yaml"), '\n'));
	CHECK(after.at("own/helmets/closed.yaml").find("shellMuffle: 0.5\n") != std::string::npos);
	for (const std::string file : {"own/structures/cabin.yaml", "own/helmets/closed.yaml"})
		after.at(file) = before.at(file);
	CHECK(after == before);

	// Twice as high again, from what was written.
	lab.Say("lab set frame-height 2");
	CHECK(lab.game.Tuned().Now().HeardFrame().modes.front().hertz == 188.0f);
}


TEST_CASE("Saving: a key is changed, added or taken out, and all else in the file stays")
{
	const std::string text = "# A hall.\nwalls: stone # bare\nseconds: 2\n";
	CHECK(WithKey(text, "walls", "wood") == "# A hall.\nwalls: wood # bare\nseconds: 2\n");
	CHECK(WithKey(text, "seconds", {}) == "# A hall.\nwalls: stone # bare\n");
	CHECK(WithKey(text, "low", "1.2") == text + "low: 1.2\n");
	CHECK(WithKey("seconds: 2", "low", "1.2") == "seconds: 2\nlow: 1.2\n");
	CHECK(WithKey(text, "bright", {}) == text);
	const std::string list = "modes:\n  - {hertz: 47}\n  - {hertz: 78}\n# Its end.\namount: 1\n";
	CHECK(
	    WithKey(list, "modes", "\n  - {hertz: 50}") ==
	    "modes:\n  - {hertz: 50}\n# Its end.\namount: 1\n");
	CHECK(WithKey(list, "modes", {}) == "# Its end.\namount: 1\n");
	CHECK(Written(1070.0f) == "1070");
}


TEST_CASE("The lab: notes that are fed are shown with their times and their place in the music")
{
	Played lab;
	const auto shown = [&] { return lab.game.BuildPanel(lab.shell); };
	CHECK(shown().midi.empty());
	Input::MidiInput &port = lab.game.Midi().Port();
	const std::chrono::steady_clock::time_point struck{std::chrono::milliseconds{12000}};
	port.Feed({.at = struck, .port = 0, .bytes = {0x90, 60, 87}});
	port.Feed({.at = struck, .port = 0, .bytes = {0xFE}});
	port.Feed({.at = struck + std::chrono::milliseconds{100}, .port = 0, .bytes = {0xB0, 64, 127}});
	port.Feed({.at = struck + std::chrono::milliseconds{250}, .port = 0, .bytes = {0x80, 60, 0}});
	port.Feed({.at = struck + std::chrono::milliseconds{500}, .port = 0, .bytes = {0x90, 70, 1}});
	lab.Frames(1);
	const std::vector<MidiRow> rows = shown().notes;
	REQUIRE(rows.size() == 4);
	CHECK(rows[3].what == "C4 struck, 87");
	CHECK(rows[3].time == "0.0000");
	CHECK(rows[3].since.empty());
	CHECK(rows[2].what == "Sustain pedal, 127");
	CHECK(rows[2].time == "0.1000");
	CHECK(rows[1].what == "C4 let go");
	CHECK(rows[0].what == "A#4 struck, 1");
	CHECK(rows[0].since == "500.0");
	CHECK(rows[0].music.empty());
	CHECK_FALSE(shown().midi.empty());
	for (int note = 0; note < 100; ++note)
		port.Feed({.at = struck, .port = 0, .bytes = {0x90, 60, 87}});
	lab.Frames(1);
	CHECK(shown().notes.size() == 14);
}


TEST_CASE(
    "The lab: what comes and goes is watched byte by byte, and a line typed goes to a port chosen")
{
	LabWire wire;
	LabSend send;
	send.Watch(wire);
	const std::vector<std::string> words{"F0", "7e7F", "06", "01", "f7"};
	const std::vector<std::uint8_t> ask{0xF0, 0x7E, 0x7F, 0x06, 0x01, 0xF7};
	CHECK(BytesIn(words) == ask);
	for (const char *wrong : {"F", "0x41", "G0", "F0 4"})
		CHECK_THROWS_AS(BytesIn(std::vector<std::string>{wrong}), std::invalid_argument);

	// To no port, nothing.
	CHECK_THROWS_WITH_AS(
	    send.SendMessage(ask), doctest::Contains("no port is chosen"), std::invalid_argument);
	std::vector<Input::MidiMessage> sent;
	send.OpenTo([&](const Input::MidiMessage &message) { sent.push_back(message); });
	CHECK_THROWS_AS(send.SendMessage({0xF0, 0x41}), std::invalid_argument);
	wire.Show(true);
	send.SendMessage(ask);
	const auto now = std::chrono::steady_clock::now();
	for (int frame = 0; frame < 20; ++frame)
		send.Update(nullptr, false, now + frame * std::chrono::milliseconds{10});
	REQUIRE(sent.size() == 1);
	CHECK(sent[0].bytes == ask);
	wire.Hear({.at = now, .port = 0, .bytes = {0xF8}}, "Synth", false);
	wire.Hear({.at = now, .port = 0, .bytes = std::vector<std::uint8_t>(5000, 1)}, "Synth", false);
	const std::vector<WireRow> rows = wire.Rows();
	REQUIRE(rows.size() == 2);
	CHECK(rows[0].size == "5000");
	CHECK(rows[0].bytes.ends_with("01 01 ..."));
	CHECK(rows[1].sent);
	CHECK(rows[1].bytes == "F0 7E 7F 06 01 F7");
}


TEST_CASE(
    "The lab: a MIDI clock that is fed is shown with its tempo, whether it is locked, and the beat")
{
	Played lab;
	const auto shown = [&] { return lab.game.BuildPanel(lab.shell).clocks; };
	Input::MidiInput &port = lab.game.Midi().Port();

	// Ticks to come, so that however long the frames take none is late.
	const std::chrono::steady_clock::time_point first =
	    std::chrono::steady_clock::now() + std::chrono::minutes{10};
	int ticks = 0;
	const auto tick = [&](int count)
	{
		for (const int until = ticks + count; ticks < until; ++ticks)
			port.Feed(
			    {.at = first + ticks * std::chrono::milliseconds{20}, .port = 0, .bytes = {0xF8}});
		lab.Frames(1);
	};
	CHECK(shown().empty());
	tick(2);
	REQUIRE(shown().size() == 1);
	CHECK(shown()[0].said == "fed: 125.0 a minute, not locked, waiting for its start");
	tick(48);
	CHECK(shown()[0].said == "fed: 125.0 a minute, locked, waiting for its start");
	CHECK_FALSE(shown()[0].onBeat);

	// Standing where it was told to, it has a place at any time.
	port.Feed({.at = {}, .port = 0, .bytes = {0xF2, 20, 0}});
	port.Feed({.at = {}, .port = 0, .bytes = {0xFB}});
	lab.Frames(1);
	CHECK(shown()[0].said == "fed: 125.0 a minute, locked, beat 6");
	CHECK(shown()[0].onBeat);
}


TEST_CASE("The lab: a pattern and a clock go to a port once each is asked for, in time with the music")
{
	Vfs::FileSystem files;
	files.AddMount({"base", JETTISON_SOUND_LAB_COOKED});
	Audio::AudioSystem audio{files, {.output = Audio::Output::None}};
	LabMusic music;
	std::vector<Input::MidiMessage> sent;
	LabSend send;
	CHECK(send.Said().empty());
	send.TurnDelay(std::chrono::milliseconds{-20});
	send.OpenTo([&](const Input::MidiMessage &message) { sent.push_back(message); });
	CHECK(send.Said() == "Sending to no port, to be seen here: pattern off, clock off, 20 ms early");

	// With no device the music's time is what has been mixed.
	std::vector<float> mixed(Audio::kMixChannels * Audio::kMixRate / 100);
	int blocks = 0;
	const auto play = [&](int count, const Time::MusicClock *pFollowed)
	{
		for (const int until = blocks + count; blocks < until; ++blocks)
		{
			const std::chrono::steady_clock::time_point now{blocks * std::chrono::milliseconds{10}};
			music.Update(&audio, pFollowed, true, now);
			send.Update(music.By(pFollowed), pFollowed != nullptr, now);
			audio.Update();
			audio.Mix(mixed);
		}
	};
	const auto count = [&](std::uint8_t status)
	{
		return std::ranges::count_if(
		    sent, [status](const Input::MidiMessage &message) { return message.bytes[0] == status; });
	};
	play(200, nullptr);
	CHECK(sent.empty());
	CHECK(audio.IsPlaying(music.Source()));
	send.SetPattern(true);
	send.SetClock(true);
	CHECK(send.Said() == "Sending to no port, to be seen here: pattern on, clock on, 20 ms early");
	play(400, nullptr);
	CHECK(count(0x90) == 8);
	CHECK(count(0xFB) == 1);
	for (const Input::MidiMessage &message : sent)
		if (message.bytes[0] == 0x90)
		{
			const std::optional<double> place =
			    music.By(nullptr)->PlaceAt(message.at + std::chrono::milliseconds{20});
			REQUIRE(place);
			CHECK(std::abs(*place - std::round(*place)) < 0.001);
		}

	// By another's clock instead, a third slower, and what is heard with it.
	Time::MusicClock other;
	other.Set(std::chrono::steady_clock::time_point{std::chrono::milliseconds{6100}}, 0.0, 80.0);
	sent.clear();
	play(300, &other);
	CHECK(std::abs(audio.Counters().musicLate) < 0.0001);
	CHECK(send.Said().ends_with("By the clock that is followed"));
	CHECK(count(0x90) == 4);
	CHECK(count(0xFA) == 1);

	// Another port, or the same again, is sent nothing until it is asked for.
	send.OpenTo([&](const Input::MidiMessage &message) { sent.push_back(message); });
	CHECK(send.Said() == "Sending to no port, to be seen here: pattern off, clock off, 20 ms early");
	send.Open({});
	CHECK(send.Said().empty());
}


TEST_CASE("The lab: its clock that comes back is not followed, and none is sent where one is")
{
	Played lab;
	LabMidi &midi = lab.game.Midi();

	// All of a time before the clock is turned off, however long the test takes.
	const std::chrono::steady_clock::time_point came = std::chrono::steady_clock::now();
	const auto tick = [&]
	{
		midi.Port().Feed({.at = came, .port = 0, .bytes = {0xFA}});
		midi.Update(nullptr);
	};
	midi.SetLed("fed");
	tick();
	CHECK(midi.Followed() == nullptr);

	// Nor what comes just after it was turned off, but all else is seen.
	midi.SetLed({});
	tick();
	CHECK(midi.Followed() == nullptr);
	CHECK(midi.Keys().Shown("", false, {}).last == "Start");
	midi.SetLed("another");
	tick();
	CHECK(midi.Followed() != nullptr);

	LabSend &send = lab.game.Send();
	send.OpenTo();
	Input::MidiInput input;
	{
		const Input::MidiFollower follower{input, send.Port()};
		send.SetClock(true);
		CHECK_FALSE(send.Clocks());
		CHECK(send.Said().find("since its own is followed") != std::string::npos);
		send.SetPattern(true);
		CHECK(send.Pattern());
	}
	send.SetClock(true);
	CHECK(send.Clocks());
	CHECK(send.Said().ends_with("late"));
}


TEST_CASE("The lab: drums and a chord go by its clock, turned by the keys, or by one that is followed")
{
	Played lab;
	const auto shown = [&] { return lab.game.BuildPanel(lab.shell).music; };
	const auto press = [&](char key, int times)
	{
		for (int time = 0; time < times; ++time)
			for (const bool down : {true, false})
			{
				lab.shell.input.SetButton(Input::Keys::Character(key), down);
				lab.Frames(1);
			}
	};
	LabMusic &music = lab.game.Music();
	CHECK(shown().empty());
	press('l', 1);
	CHECK(lab.shell.audio->IsPlaying(music.Source()));
	CHECK(shown().starts_with("Drums and a chord at 1.00 of its tempo, 120 a minute. "));
	press('[', 9);
	CHECK(music.Speed() == 0.8);
	press(']', 1);
	CHECK(shown().starts_with("Drums and a chord at 0.85 of its tempo, 102 a minute. "));
	CHECK(
	    music.By(nullptr)->TempoAt(std::chrono::steady_clock::now() + std::chrono::seconds{1}) ==
	    102.0);
	const std::size_t playing = lab.shell.audio->Playing();
	press('u', 1);
	CHECK(shown().find(" a minute, with a tick on the beat. ") != std::string::npos);
	CHECK(lab.shell.audio->Playing() > playing);
	lab.Say("drums ticks off");
	lab.Frames(1);
	CHECK(lab.shell.audio->Playing() == playing);
	press(']', 3);
	CHECK(music.Speed() == 1.0);
	press(']', 9);
	CHECK(music.Speed() == 1.25);

	// Another's clock, once it has begun, and when it has stopped too.
	Input::MidiInput &port = lab.game.Midi().Port();
	const auto now = [] { return std::chrono::steady_clock::now(); };
	for (int tick = 0; tick < 3; ++tick)
		port.Feed({.at = now(), .port = 0, .bytes = {0xF8}});
	lab.Frames(1);
	CHECK(lab.game.Midi().Followed() == nullptr);
	for (const std::uint8_t byte : std::array<std::uint8_t, 3>{0xFA, 0xF8, 0xFC})
	{
		port.Feed({.at = now(), .port = 0, .bytes = {byte}});
		lab.Frames(1);
		if (byte != 0xFA)
			CHECK(shown().starts_with("Drums and a chord by the clock that is followed. "));
	}
	press('l', 1);
	CHECK_FALSE(lab.shell.audio->IsPlaying(music.Source()));
	lab.Say("drums speed 1");
	CHECK(shown().empty());
	lab.Say("drums on");
	CHECK(music.Drums());
}


TEST_CASE(
    "The lab: its metronome ticks on each crotchet of the clock, to the sample, as that is turned")
{
	using namespace std::chrono_literals;
	Vfs::FileSystem files;
	files.AddMount({"base", JETTISON_SOUND_LAB_COOKED});
	constexpr int kBlocks = 600;
	const auto mix = [&](bool ticks)
	{
		Audio::AudioSystem audio{files, {.output = Audio::Output::None}};
		LabMusic music;
		music.SetTicks(ticks);
		std::vector<float> heard;
		std::vector<float> out(Audio::kMixChannels * Audio::kMixRate / 100);
		for (int block = 0; block < kBlocks; ++block)
		{
			const LabMusic::Clock::time_point now{block * 10ms};
			if (block == 220)
				music.SetSpeed(1.25, now);
			music.Update(&audio, nullptr, true, now);
			audio.Update();
			audio.Mix(out);
			for (std::size_t at = 0; at < out.size(); at += Audio::kMixChannels)
				heard.push_back(out[at]);
		}
		CHECK(audio.Problems() == 0);
		return heard;
	};
	const std::vector<float> without = mix(false);
	const std::vector<float> with = mix(true);

	// It begins at 0.2 s, and at 2.2, on the fifth crotchet, is turned to 150 a minute.
	constexpr std::size_t kTick = 2400;
	std::vector<std::size_t> ticks;
	for (std::size_t at = 0; at < with.size(); ++at)
		if (with[at] != without[at] && (ticks.empty() || at > ticks.back() + kTick + 100))
			ticks.push_back(at);
	std::vector<std::size_t> due;
	for (int crotchet = 0; crotchet < 4; ++crotchet)
		due.push_back(9600 + static_cast<std::size_t>(crotchet) * 24000 + 3);
	for (std::size_t at = 105600; at < with.size(); at += 19200)
		due.push_back(at + 3);
	CHECK(ticks == due);
}


TEST_CASE("The lab: nothing is sent to as it starts, and the keys turn on what a port is sent")
{
	Played lab;
	const auto shown = [&] { return lab.game.BuildPanel(lab.shell).send; };
	const auto press = [&](char key)
	{
		lab.shell.input.SetButton(Input::Keys::Character(key), true);
		lab.Frames(1);
		lab.shell.input.SetButton(Input::Keys::Character(key), false);
		lab.Frames(1);
	};
	press('b');
	press('c');
	CHECK(shown().empty());
	lab.game.Send().OpenTo([](const Input::MidiMessage &) {});
	CHECK(shown() == "Sending to no port, to be seen here: pattern off, clock off, 0 ms late");
	press('b');
	press('.');
	CHECK(shown() == "Sending to no port, to be seen here: pattern on, clock off, 5 ms late");
	CHECK(lab.shell.audio->IsPlaying(lab.game.Music().Source()));
	press('c');
	press('b');
	press(',');
	press(',');
	CHECK(shown() == "Sending to no port, to be seen here: pattern off, clock on, 5 ms early");
	lab.Say("send off");
	lab.Frames(1);
	CHECK(shown().empty());
	CHECK_FALSE(lab.shell.audio->IsPlaying(lab.game.Music().Source()));
}


TEST_CASE("The lab: what is held and turned by MIDI is seen, what came apart from what is sent")
{
	Played lab;
	const auto shown = [&] { return lab.game.BuildPanel(lab.shell).played; };
	CHECK(shown().empty());
	for (const char *message :
	     {"90 3c 7f", "91 3d 01", "90 15 40", "b0 40 7f", "e0 00 60", "b0 01 7f", "f2 10 00", "c4 20",
	      "f8"})
		lab.Say(std::string{"midi feed "} + message);

	// Not whole, and so passed over.
	lab.Say("midi feed 90");
	lab.Frames(1);
	REQUIRE(shown().size() == 1);
	const PlayedRow came = shown().front();
	CHECK(came.title == "Received");
	CHECK_FALSE(came.sent);
	CHECK(came.last == "Programme 33, channel 5");
	REQUIRE(came.keys.size() == 88);
	CHECK(std::ranges::count(came.keys, true, &KeyRow::black) == 36);

	// The 24th white key is middle C, the first of all A0, and the black after C4 the 17th of those.
	const std::string white = came.keys[1].colour;
	const std::string black = came.keys[52].colour;
	CHECK(came.keys[0].colour != white);
	CHECK(came.keys[23].left == 23.0f);
	CHECK(came.keys[23].colour != white);
	CHECK(came.keys[23].colour != came.keys[0].colour);
	CHECK(came.keys[52 + 16].colour != black);
	CHECK(
	    std::ranges::count_if(
	        came.keys, [&](const KeyRow &key) { return key.colour != (key.black ? black : white); }) ==
	    3);
	REQUIRE(came.channels.size() == 16);
	CHECK(came.channels[0].colour != came.channels[2].colour);
	CHECK(came.channels[4].colour != came.channels[2].colour);
	CHECK(came.pedals[0].colour != came.pedals[1].colour);
	CHECK(came.bend == doctest::Approx(0.75).epsilon(0.01));
	CHECK(came.modulation == 1.0f);
	lab.Say("midi feed 80 3c 00");
	lab.Say("midi feed b1 7b 00");
	lab.Frames(1);
	CHECK(shown().front().keys[23].colour == white);
	CHECK(shown().front().keys[52 + 16].colour == black);
	CHECK(shown().front().keys[0].colour != white);

	// What is sent is apart, and gone with its port.
	lab.Say("send test");
	REQUIRE(shown().size() == 2);
	CHECK(shown().back().title == "Sent");
	CHECK(shown().back().sent);
	lab.game.Send().SetClock(true);
	Time::MusicClock music;
	const auto now = std::chrono::steady_clock::now();
	music.Set(now, 0.0, 120.0);
	lab.game.Send().Update(&music, true, now);
	lab.game.Send().Update(&music, true, now + std::chrono::milliseconds{100});
	CHECK(shown().back().last == "Start");
	CHECK(shown().front().last == "Controller 123 at 0, channel 2");
	lab.Say("send off");
	CHECK(shown().size() == 1);
}


TEST_CASE("The lab: an input is shown and listened to, unheard until it is asked for, and by its gain")
{
	Played lab;
	Audio::AudioSystem &audio = *lab.shell.audio;
	const auto shown = [&] { return lab.game.BuildPanel(lab.shell); };
	const auto press = [&](char key)
	{
		lab.shell.input.SetButton(Input::Keys::Character(key), true);
		lab.Frames(1);
		lab.shell.input.SetButton(Input::Keys::Character(key), false);
		lab.Frames(1);
	};
	CHECK(shown().live.empty());
	press('i');
	REQUIRE(shown().live.size() == 1);
	CHECK(shown().live[0].starts_with("There is no input"));
	press('i');
	CHECK(shown().live.empty());

	// As if it were a port of JACK's: with no device it is fed.
	lab.game.Live().Open(audio, "guitar");
	audio.FeedLive(std::vector<float>(48000, 0.1f));
	lab.Frames(10);
	std::vector<std::string> live = shown().live;
	REQUIRE(live.size() == 3);
	CHECK(live[0] == "guitar: -20 dB");
	CHECK(live[1] == "Not heard, with a gain of +0 dB");
	CHECK(live[2].ends_with("0 blocks dropped since it was opened"));
	CHECK(shown().meter == doctest::Approx(2.0 / 3.0));
	CHECK(audio.LiveVolume() == 0.0f);

	// What howls is said the first time, and only then is it heard.
	CHECK(shown().warning.empty());
	press('o');
	CHECK(shown().warning.starts_with("Not heard yet: this can howl"));
	CHECK(audio.LiveVolume() == 0.0f);
	press('o');
	CHECK(shown().warning.empty());
	press('=');
	press('=');
	press('-');
	CHECK(shown().live[1] == "Heard, with a gain of +3 dB");
	CHECK(audio.LiveVolume() == 1.0f);

	// The next, or none, is not heard whatever the last was.
	lab.Say("live open microphone of a card's");
	CHECK(shown().live[0] == "microphone of a card's: -60 dB");
	CHECK(shown().live[1] == "Not heard, with a gain of +3 dB");
	CHECK(audio.LiveVolume() == 0.0f);
	press('o');
	CHECK_FALSE(shown().warning.empty());
	CHECK(audio.LiveVolume() == 0.0f);
	press('i');
	CHECK(shown().live.empty());
	CHECK(shown().warning.empty());
	press('o');
	CHECK(audio.LiveVolume() == 0.0f);

	// One that it was said of is heard at once.
	lab.game.Live().Open(audio, "guitar");
	press('o');
	CHECK(audio.LiveVolume() == 1.0f);
}


TEST_CASE("The lab: the delay by a cable is what it is, to the frame, and none is said for no cable")
{
	Vfs::FileSystem files;
	Audio::AudioSystem audio{files, {.output = Audio::Output::None}};
	LabLive live;
	live.Open(audio, "cable");
	for (const std::size_t delay : {std::size_t{2000}, std::size_t{0}})
	{
		CAPTURE(delay);

		// What goes out comes back so many frames after: none for a cable that is not there.
		std::vector<float> back(delay, 0.0f);
		live.Measure(audio);
		std::size_t wild = 0;
		for (int block = 0; block < 150; ++block)
		{
			std::vector<float> out(std::size_t{2} * 256);
			if (delay > 0)
			{
				audio.FeedLive(std::span{back}.first(256));
				back.erase(back.begin(), back.begin() + 256);
			}
			audio.Mix(out);
			for (std::size_t frame = 0; frame < 256; ++frame)
			{
				back.push_back(out[frame * 2] * 0.3f);
				wild += std::abs(out[frame * 2]) > 0.11f ? 1 : 0;
			}
			live.Update(audio);
		}
		CHECK(wild == 0);
		REQUIRE(live.Said(audio).size() == 4);

		// A frame of it is the mixer's own, master's resampler.
		if (delay > 0)
		{
			CHECK(live.Said(audio)[3].find("(2001 frames)") != std::string::npos);
			CHECK(live.Said(audio)[3].starts_with("What goes out comes back to this input at -10 dB"));
			CHECK(live.Said(audio)[3].ends_with("it howls from a gain of about +10 dB on"));
		}
		else
			CHECK(live.Said(audio)[3].starts_with("The click did not come back"));
		CHECK(audio.LiveVolume() == 0.0f);
	}
}


// How it goes as what is heard comes back in so many frames after, so many times as loud, by a filter
// or none, with a hiss as any microphone has.
struct Loop
{
	double seconds{-1.0};

	// How long of that it had come to the ceiling now and then.
	double loud{0.0};
	float loudest{0.0f};
	std::string warning;
};


Loop Howl(std::size_t delay, float gain, bool pitched, float hiss)
{
	Vfs::FileSystem files;
	Audio::AudioSystem audio{files, {.output = Audio::Output::None}};
	LabLive live;
	live.Open(audio, "microphone");
	live.Hear(audio, true);
	live.Hear(audio, true);
	constexpr std::size_t kBlock = 128;
	std::vector<float> back(delay, 0.0f);
	std::minstd_rand random{7};
	std::uniform_real_distribution<float> any{-hiss, hiss};

	// A room lets one pitch by more than others: 1 kHz here, by a filter of the second order.
	const float turn = std::numbers::pi_v<float> * 2.0f * 1000.0f / 48000.0f;
	constexpr float kSharp = 0.995f;
	float one = 0.0f;
	float two = 0.0f;
	Loop loop;
	double reached = -1.0;
	for (std::size_t block = 0; block < 48000 * 20 / kBlock; ++block)
	{
		std::vector<float> in(back.begin(), back.begin() + kBlock);
		back.erase(back.begin(), back.begin() + kBlock);
		for (float &sample : in)
			sample = std::clamp(sample + any(random), -1.0f, 1.0f);
		audio.FeedLive(in);
		std::vector<float> out(std::size_t{2} * kBlock);
		audio.Mix(out);
		for (std::size_t frame = 0; frame < kBlock; ++frame)
		{
			loop.loudest = std::max(loop.loudest, std::abs(out[frame * 2]));
			if (reached < 0.0 && loop.loudest > HowlGuard::kCeiling * 0.99f)
				reached = static_cast<double>(block * kBlock) / 48000.0;
			float sample = out[frame * 2] * gain;
			if (pitched)
			{
				sample = (1.0f - kSharp) * sample * 2.0f * std::sin(turn) +
				         2.0f * kSharp * std::cos(turn) * one - kSharp * kSharp * two;
				two = one;
				one = sample;
			}
			back.push_back(sample);
		}
		live.Update(audio);
		if (!live.Heard())
		{
			loop.seconds = static_cast<double>((block + 1) * kBlock) / 48000.0;
			loop.loud = reached < 0.0 ? 0.0 : loop.seconds - reached;
			loop.warning = live.Warning();
			CHECK(audio.LiveVolume() == 0.0f);
			break;
		}
	}
	return loop;
}


TEST_CASE("The lab: an input that howls is cut, and is never let out over the ceiling")
{
	for (const bool pitched : {false, true})
		for (const std::size_t delay : {std::size_t{512}, std::size_t{2560}, std::size_t{9600}})
			for (const float gain : {1.2f, 2.0f, 6.0f})
			{
				const Loop loop = Howl(delay, gain, pitched, 0.003f);
				MESSAGE(
				    (pitched ? "one pitch" : "all pitches")
				    << ", " << delay << " frames, by " << gain << ": cut after " << loop.seconds
				    << " s, " << loop.loud << " of them loud, the loudest " << loop.loudest);
				CHECK(loop.seconds > 0.0);
				CHECK(loop.loudest <= HowlGuard::kCeiling * 1.001f);
				CHECK(loop.warning.starts_with("Howling: cut"));
			}

	// And one that dies away by itself is left.
	CHECK(Howl(2560, 0.8f, false, 0.003f).seconds < 0.0);
}


TEST_CASE("The lab: loud playing is not taken for a howl")
{
	constexpr double kRate = 48000.0;
	const auto wave = [](double hertz, double time)
	{ return std::sin(2.0 * std::numbers::pi * hertz * time); };

	// A string or a pipe: some harmonics, each weaker.
	const auto voice = [&](double hertz, double time)
	{
		double sum = 0.0;
		for (int harmonic = 1; harmonic <= 6; ++harmonic)
			sum += wave(hertz * harmonic, time) / harmonic;
		return sum;
	};
	std::minstd_rand random{3};
	std::uniform_real_distribution<double> any{-1.0, 1.0};
	const std::array<std::pair<std::string, std::function<double(double)>>, 6> playings{{
	    {"a chord held", [&](double time)
	     { return 0.19 * (voice(110.0, time) + voice(138.6, time) + voice(164.8, time)); }},
	    {"a chord struck each second",
	     [&](double time)
	     {
		     return 0.19 * std::exp(-3.0 * std::fmod(time, 1.0)) *
		            (voice(110.0, time) + voice(138.6, time) + voice(164.8, time));
	     }},
	    {"one note held as it is first heard", [&](double time) { return 0.25 * wave(440.0, time); }},
	    {"one note with a slow tremolo",
	     [&](double time) { return 0.4 * wave(440.0, time) * (0.8 + 0.2 * wave(2.0, time)); }},
	    {"drums",
	     [&](double time)
	     {
		     const double beat = std::fmod(time, 0.107);
		     return any(random) * std::exp(-40.0 * beat) +
		            wave(60.0, time) * std::exp(-12.0 * std::fmod(time, 0.428));
	     }},
	    {"a roll that swells",
	     [&](double time)
	     {
		     const double swell = std::min(1.0, 0.02 * std::pow(10.0, std::fmod(time, 3.0) * 0.8));
		     return any(random) * swell * std::exp(-20.0 * std::fmod(time, 0.06));
	     }},
	}};
	for (const auto &[what, playing] : playings)
	{
		CAPTURE(what);
		Vfs::FileSystem files;
		Audio::AudioSystem audio{files, {.output = Audio::Output::None}};
		LabLive live;
		live.Open(audio, "guitar");
		live.Hear(audio, true);
		live.Hear(audio, true);
		std::vector<float> in(480);
		std::vector<float> out(std::size_t{2} * 480);
		for (std::size_t frame = 0; frame < 48000 * 12;)
		{
			for (float &sample : in)
				sample = static_cast<float>(
				    std::clamp(playing(static_cast<double>(frame++) / kRate), -1.0, 1.0));
			audio.FeedLive(in);
			audio.Mix(out);
			live.Update(audio);
			REQUIRE(live.Heard());
		}
	}
}
