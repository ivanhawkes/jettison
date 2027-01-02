#include "LabGame.h"

#include <glm/gtc/constants.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <format>
#include <limits>
#include <numbers>
#include <stdexcept>
#include <utility>

#include <jettison/app/Footing.h>
#include <jettison/app/HeadSettings.h>
#include <jettison/app/SmokeSequence.h>
#include <jettison/audio/AudioSystem.h>
#include <jettison/audio/Rooms.h>
#include <jettison/audio/SoundSources.h>
#include <jettison/audio/Structures.h>
#include <jettison/audio/SurfaceSounds.h>
#include <jettison/console/Console.h>
#include <jettison/core/Log.h>
#include <jettison/core/Text.h>
#include <jettison/cues/CueQueue.h>
#include <jettison/ecs/Scheduler.h>
#include <jettison/physics/Character.h>
#include <jettison/scene/CameraRigs.h>
#include <jettison/scene/Scene.h>
#include <jettison/sim/DefinitionRegistry.h>
#include <jettison/sim/SaveGame.h>
#include <jettison/sim/SimWorld.h>
#include <jettison/sim/Snapshot.h>
#include <jettison/vfs/FileSystem.h>

#include "LabWorld.h"

namespace Jettison::SoundLab
{
namespace
{
constexpr Core::Category kLab{"lab"};
constexpr std::string_view kContext = "lab";
constexpr std::string_view kSaveDetail = "sound-lab";

// In metres a second, and radians a pixel of the mouse's.
constexpr float kWalkSpeed = 1.6f;
constexpr float kRunSpeed = 4.0f;
constexpr double kLookRate = 0.0022;
constexpr double kMostPitch = 1.5;

// How far a step carries one who walks and one who runs, in metres; and how slow is standing, in metres
// a second.
constexpr double kStride = 0.75;
constexpr double kRunStride = 1.2;
constexpr double kStanding = 0.3;

// What a key reaches: how far off, in metres, and how far from the middle of the view, as a cosine.
constexpr double kReach = 3.0;
constexpr double kInView = 0.85;

// A door's box for what is heard through it goes a hand's breadth out of each side of the wall.
constexpr double kDoorDeep = 2.0 * kShell + 0.2;
constexpr float kMouthEdge = 3.0f;

// Metres between the probes that light a room, and in a large one.
constexpr float kProbes = 1.0f;
constexpr float kFarProbes = 1.6f;
constexpr double kLarge = 200.0;

// A loudspeaker's as heard: close to within so many metres, and gone past so many.
constexpr Audio::Falloff kSpeakerFalloff{.minDistance = 1.5f, .maxDistance = 200.0f};

// Where whoever runs the lab puts sounds of their own (scripts/sound-lab.sh), each then a programme.
constexpr std::string_view kClips = "audio/clips";
constexpr std::string_view kVoiceClip = "voice";

// How far a key turns the live input's gain, in decibels.
constexpr float kGainStep = 3.0f;

// How far a key turns how late a MIDI port is sent to.
constexpr std::chrono::milliseconds kDelayStep{5};

// Into how many a key parts the music's own tempo, to turn it by one.
constexpr double kSpeedSteps = 20.0;
constexpr std::string_view kOwnVoice = "audio/voice/hail.wav";

// How far off the sound about the player's head is, in metres, which any of the rooms has space for in
// its middle, and how long it takes to go round, slow enough to say at any moment where it is.
constexpr double kGuideMetres = 1.5;
constexpr double kGuideSeconds = 12.0;

// Seconds after a slider last moved that the player's settings are written, and not at each step of it.
constexpr double kKeepSeconds = 0.5;

// The frames after a swap in which its loudness is matched, the first of which still hear what was: the
// wall between is asked about by turns.
constexpr int kMatchFrames = 10;
constexpr int kMatchFrom = 8;
constexpr float kLeastTurned = 0.125f;
constexpr float kMostTurned = 4.0f;

constexpr double kSmokeWalk = 1.0;

// Seconds between the claps heard as a slider is drawn, and for as long after its last move, so that
// the number it is left at has one.
constexpr double kClapsEvery = 2.0;

constexpr glm::vec3 kCabinet{0.07f, 0.07f, 0.08f};
constexpr glm::vec3 kCone{0.18f, 0.18f, 0.19f};
constexpr glm::vec3 kMetal{0.55f, 0.55f, 0.56f};
constexpr glm::vec3 kPost{0.2f, 0.21f, 0.23f};

// The plinth's screen: half its sides in metres, and how high its middle is.
constexpr glm::vec3 kScreen{0.5f, 0.35f, 0.004f};
constexpr double kScreenHeight = 1.42;
constexpr std::string_view kScreenMaterial = "materials/lab/screen.material.yaml";


entt::entity Draw(
    entt::registry &scene, entt::entity parent, Scene::Shape shape, const glm::vec3 &colour,
    const Scene::TransformComponent &transform, std::string material = {})
{
	const entt::entity part = scene.create();
	scene.emplace<Scene::BuiltComponent>(part);
	scene.emplace<Scene::TransformComponent>(part, transform);
	if (parent != entt::null)
		scene.emplace<Scene::ParentComponent>(part, parent);
	Scene::MeshComponent mesh;
	mesh.shape = shape;
	mesh.color = colour;
	mesh.material = std::move(material);
	scene.emplace<Scene::MeshComponent>(part, std::move(mesh));
	return part;
}


entt::entity Put(entt::registry &scene, const Scene::TransformComponent &transform)
{
	const entt::entity entity = scene.create();
	scene.emplace<Scene::BuiltComponent>(entity);
	scene.emplace<Scene::TransformComponent>(entity, transform);
	return entity;
}


std::string MaterialOf(std::string_view surface)
{
	return std::format("materials/lab/{}.material.yaml", surface);
}


const std::string &SurfaceOf(const Audio::RoomDefinition &room, Side side)
{
	const std::string &own = side == Side::Floor     ? room.floor
	                         : side == Side::Ceiling ? room.ceiling
	                                                 : room.walls;
	return own.empty() ? room.walls : own;
}


glm::vec3 Turned(double facing)
{
	return {0.0f, static_cast<float>(facing), 0.0f};
}


// A port's name, whose words the console parts.
std::string Joined(std::span<const std::string> words)
{
	std::string name;
	for (const std::string &word : words)
		name += name.empty() ? word : " " + word;
	return name;
}


// The energy of all that is heard, with what it rings.
double EnergyHeard(const Audio::AudioSystem &audio)
{
	const auto energy = [](float decibels) { return std::pow(10.0, double{decibels} / 10.0); };
	double all = 0.0;
	for (const Audio::HeardSound &sound : audio.Heard())
		all += energy(sound.decibels) + energy(sound.ringDecibels);
	return all;
}
} // namespace


LabGame::LabGame(Origins origins) : m_origins{std::move(origins)}
{
	Audio::RegisterSurfaceSounds();
	Audio::RegisterRooms();
	Audio::RegisterStructures();
	RegisterRoomStarts();
	RegisterScreens();
	m_midi.Watch(m_wire);
	m_send.Watch(m_wire);
}


std::string_view LabGame::UserDirectoryName() const
{
	return "jettison-sound-lab";
}


void LabGame::Register(App::Shell &shell)
{
	using Input::ActionType;
	using Input::Keys::Character;
	Input::InputSystem &input = shell.Input();
	input.DefineContext(std::string{kContext});
	const auto button = [&](std::string name, Input::InputCode key)
	{
		const Input::ActionId action = input.DefineAction(std::move(name), ActionType::Button);
		input.Bind(kContext, action, {key});
		return action;
	};
	m_actions.move = input.DefineAction("lab_move", ActionType::Vector);
	input.Bind(kContext, m_actions.move, {.input = Character('d'), .negative = Character('a')});
	input.Bind(
	    kContext, m_actions.move,
	    {.input = Character('w'), .negative = Character('s'), .component = 1});
	m_actions.look = input.DefineAction("lab_look", ActionType::Vector);
	input.Bind(kContext, m_actions.look, {.input = {Input::Device::MouseAxis, 0}});
	input.Bind(kContext, m_actions.look, {.input = {Input::Device::MouseAxis, 1}, .component = 1});
	m_actions.drag = button("lab_drag", {Input::Device::MouseButton, 1});
	m_actions.run = button("lab_run", Input::Keys::LeftShift);
	m_actions.use = button("lab_use", Character('e'));
	m_actions.next = button("lab_next", Character('f'));
	m_actions.clap = button("lab_clap", Character('r'));
	m_actions.panel = button("lab_panel", Input::Keys::Tab);
	m_actions.swap = button("lab_swap", Character('x'));
	m_actions.talk = button("lab_talk", Character('t'));
	m_actions.helmet = button("lab_helmet", Character('h'));
	m_actions.vacuum = button("lab_vacuum", Character('v'));
	m_actions.headphones = button("lab_headphones", Character('p'));
	m_actions.guide = button("lab_guide", Character('g'));
	m_actions.guideNext = button("lab_guide_next", Character('j'));
	m_actions.listen = button("lab_listen", Character('m'));
	m_actions.input = button("lab_input", Character('i'));
	m_actions.hear = button("lab_hear", Character('o'));
	m_actions.cable = button("lab_cable", Character('k'));
	m_actions.louder = button("lab_louder", Character('='));
	m_actions.quieter = button("lab_quieter", Character('-'));
	m_actions.port = button("lab_port", Character('n'));
	m_actions.pattern = button("lab_pattern", Character('b'));
	m_actions.clock = button("lab_clock", Character('c'));
	m_actions.earlier = button("lab_earlier", Character(','));
	m_actions.later = button("lab_later", Character('.'));
	m_actions.drums = button("lab_drums", Character('l'));
	m_actions.slower = button("lab_slower", Character('['));
	m_actions.faster = button("lab_faster", Character(']'));
	m_actions.ticks = button("lab_ticks", Character('u'));
	for (std::size_t place = 0; place < Places().size(); ++place)
		m_actions.places.push_back(
		    button(std::format("lab_place_{}", place + 1), Character(static_cast<char>('1' + place))));
}


void LabGame::AddCommands(Console::Console &console, App::Shell &shell)
{
	console.RegisterCommand(
	    "lab",
	    "What the lab's keys and panel do: lab go <room>|to <x> <z>|look <yaw> <pitch>|door <n> <0 to "
	    "1>|"
	    "speaker <n> <programme>|speaker <n> off|panel <on|off>|line <walls|floor|ceiling> <surface>|"
	    "set <number> <value>|free <number>|back <number>|start <n>|more "
	    "<on|off>|swap|away|save|say|talk|helmet <on|off>|vacuum <on|off>|headphones <on|off>|"
	    "head <name>|guide <round|left|ahead|right|behind|off|next>",
	    [this, &shell](Console::Console &on, std::span<const std::string> arguments)
	    { Command(arguments, on, shell); });
	console.RegisterCommand(
	    "midi",
	    "Shows what is played on the instruments plugged in: midi <off|on|along>, along with music; "
	    "midi watch <on|off>, every byte that comes and that is sent; and midi feed <byte> ..., in "
	    "hexadecimal, as if one had sent that message",
	    [this](Console::Console &, std::span<const std::string> arguments)
	    {
		    if (arguments.size() > 1 && arguments[0] == "feed")
		    {
			    return m_midi.Port().Feed(
			        {.at = std::chrono::steady_clock::now(),
			         .port = 0,
			         .bytes = BytesIn(arguments.subspan(1))});
		    }
		    if (arguments.size() == 2 && arguments[0] == "watch" && Core::ParseSwitch(arguments[1]))
		    {
			    m_wire.Show(*Core::ParseSwitch(arguments[1]));
			    if (m_wire.Shows() && m_midi.IsListening() == Listening::Off)
				    m_midi.Listen(Listening::On);
			    return;
		    }
		    const std::string_view what = arguments.size() == 1 ? arguments[0] : std::string_view{};
		    if (what != "off" && what != "on" && what != "along")
			    throw std::invalid_argument{
			        "takes off, on, along, watch and on or off, or feed and bytes"};
		    m_midi.Listen(
		        what == "off"  ? Listening::Off
		        : what == "on" ? Listening::On
		                       : Listening::Along);
	    });
	console.RegisterCommand(
	    "send",
	    "Plays an instrument by MIDI: send next|open <port>|test|off|pattern <on|off>|clock "
	    "<on|off>|delay "
	    "<milliseconds>|message <byte> ...; open takes a port's whole name, test sends to none and "
	    "shows it, "
	    "delay turns it by so much, later or earlier, and message sends one in hexadecimal to the port "
	    "chosen, F0 7E 7F 06 01 F7, which may change what the instrument has stored",
	    [this](Console::Console &, std::span<const std::string> arguments)
	    {
		    const auto is = [&](std::string_view verb, std::size_t count)
		    { return arguments.size() == count + 1 && arguments[0] == verb; };
		    if (is("next", 0))
			    m_send.Open(m_send.NextPort());
		    else if (arguments.size() > 1 && arguments[0] == "open")
			    m_send.Open(Joined(arguments.subspan(1)));
		    else if (is("off", 0))
			    m_send.Open({});
		    else if (is("test", 0))
			    m_send.OpenTo();
		    else if (arguments.size() > 1 && arguments[0] == "message")
			    m_send.SendMessage(BytesIn(arguments.subspan(1)));
		    else if (is("pattern", 1) && Core::ParseSwitch(arguments[1]))
			    m_send.SetPattern(*Core::ParseSwitch(arguments[1]));
		    else if (is("clock", 1) && Core::ParseSwitch(arguments[1]))
			    m_send.SetClock(*Core::ParseSwitch(arguments[1]));
		    else if (is("delay", 1) && Core::ParseNumber<int>(arguments[1]))
			    m_send.TurnDelay(std::chrono::milliseconds{*Core::ParseNumber<int>(arguments[1])});
		    else
			    throw std::invalid_argument{
			        "takes next, off, test, open and a port, message and bytes, pattern or "
			        "clock and on or off, or delay and milliseconds"};
	    });
	console.RegisterCommand(
	    "drums",
	    "Plays drums and a held chord by the lab's clock, or by one that is followed: drums "
	    "<on|off>|speed <0.8 to 1.25>, as a share of their own tempo|ticks <on|off>, a metronome's",
	    [this](Console::Console &, std::span<const std::string> arguments)
	    {
		    if (arguments.size() == 1 && Core::ParseSwitch(arguments[0]))
			    m_music.SetDrums(*Core::ParseSwitch(arguments[0]));
		    else if (
		        arguments.size() == 2 && arguments[0] == "speed" &&
		        Core::ParseNumber<double>(arguments[1]))
			    m_music.SetSpeed(*Core::ParseNumber<double>(arguments[1]));
		    else if (
		        arguments.size() == 2 && arguments[0] == "ticks" && Core::ParseSwitch(arguments[1]))
			    m_music.SetTicks(*Core::ParseSwitch(arguments[1]));
		    else
			    throw std::invalid_argument{
			        "takes on, off, speed and a number, or ticks and on or off"};
	    });
	console.RegisterCommand(
	    "live",
	    "Listens to an instrument by JACK: live next|open <port>|off|cable|hear <on|off>|gain "
	    "<decibels>; open takes a port's whole name, hear is for headphones, and cable measures the "
	    "delay by one from the output to the input",
	    [this, &shell](Console::Console &, std::span<const std::string> arguments)
	    {
		    Audio::AudioSystem *audio = shell.Audio();
		    if (audio == nullptr)
			    return;
		    const auto is = [&](std::string_view verb, std::size_t count)
		    { return arguments.size() == count + 1 && arguments[0] == verb; };
		    if (is("next", 0))
			    m_live.Next(*audio);
		    else if (arguments.size() > 1 && arguments[0] == "open")
			    m_live.Open(*audio, Joined(arguments.subspan(1)));
		    else if (is("off", 0))
			    m_live.Open(*audio, {});
		    else if (is("cable", 0))
			    m_live.Measure(*audio);
		    else if (is("hear", 1) && Core::ParseSwitch(arguments[1]))
			    m_live.Hear(*audio, *Core::ParseSwitch(arguments[1]));
		    else if (is("gain", 1) && Core::ParseNumber<float>(arguments[1]))
			    m_live.SetGain(*Core::ParseNumber<float>(arguments[1]));
		    else
			    throw std::invalid_argument{"takes next, off, cable, open and a port, hear and on or "
			                                "off, or gain and decibels"};
	    });
}


void LabGame::Command(
    std::span<const std::string> arguments, Console::Console &console, App::Shell &shell)
{
	const auto is = [&](std::string_view verb, std::size_t count)
	{ return arguments.size() == count + 1 && arguments[0] == verb; };
	const auto number = [&](std::size_t at)
	{
		const std::optional<double> value = Core::ParseNumber<double>(arguments[at]);
		if (!value)
			throw std::invalid_argument{std::format("'{}' is not a number", arguments[at])};
		return *value;
	};
	const auto index = [&](std::size_t at, std::size_t count)
	{
		const auto value = Core::ParseNumber<std::size_t>(arguments[at]);
		if (!value || *value == 0 || *value > count)
			throw std::invalid_argument{std::format("takes 1 to {}", count)};
		return *value - 1;
	};
	if (is("go", 1))
	{
		const std::size_t place = PlaceNamed(arguments[1] == "yard" ? "" : arguments[1]);
		if (place == Places().size())
			throw std::invalid_argument{std::format("there is no '{}'", arguments[1])};
		GoTo(shell, place);
	}
	else if (is("to", 2))
	{
		glm::dvec3 feet{number(1), kWalkerMiddle, number(2)};
		feet.y = Places()[PlaceAt(feet)].least.y;
		shell.World().Commands().Push(PutWalker{feet});
	}
	else if (is("look", 2))
	{
		m_yaw = number(1);
		m_pitch = number(2);
	}
	else if (is("door", 2))
		shell.World().Commands().Push(
		    MoveDoor{static_cast<std::uint32_t>(index(1, Doors().size())), number(2)});
	else if (is("speaker", 2))
	{
		Standing &speaker = m_speakers.at(index(1, m_speakers.size()));
		speaker.on = arguments[2] != "off";
		if (speaker.on)
			speaker.programme = index(2, m_programmes.size());
	}
	else if (is("panel", 1) && Core::ParseSwitch(arguments[1]))
		m_panel = *Core::ParseSwitch(arguments[1]);
	else if (is("helmet", 1) && Core::ParseSwitch(arguments[1]))
		Wear(shell, *Core::ParseSwitch(arguments[1]));
	else if (is("vacuum", 1) && Core::ParseSwitch(arguments[1]))
		Empty(shell, *Core::ParseSwitch(arguments[1]));
	else if (is("headphones", 1) && Core::ParseSwitch(arguments[1]) && shell.Audio() != nullptr)
		shell.Audio()->SetHeadphones(*Core::ParseSwitch(arguments[1]));
	else if (is("head", 1) && std::ranges::find(Audio::kHeads, arguments[1]) != Audio::kHeads.end())
	{
		m_tuning->Now().head = arguments[1];
		Apply(shell);
	}
	else if (is("guide", 1) && arguments[1] == "next")
		m_guide.programme = (m_guide.programme + 1) % m_programmes.size();
	else if (is("guide", 1))
	{
		const auto place = std::ranges::find(kGuidePlaces, arguments[1], &GuidePlace::name);
		if (place == kGuidePlaces.end() && arguments[1] != "off")
			throw std::invalid_argument{std::format("there is no '{}' about you", arguments[1])};
		PutGuide(
		    place != kGuidePlaces.end()
		        ? std::optional{static_cast<std::size_t>(place - kGuidePlaces.begin())}
		        : std::nullopt);
	}
	else if (is("talk", 0))
		Talk(shell);
	else if (is("line", 2))
		SetLining(shell, arguments[1], arguments[2]);
	else if (is("set", 2))
		SetNumber(shell, arguments[1], static_cast<float>(number(2)));
	else if (is("free", 1))
		ByHand(shell, arguments[1]);
	else if (is("back", 1))
		PutBack(shell, arguments[1]);
	else if (is("start", 1))
	{
		// The first is the room as it was loaded.
		const auto start = Core::ParseNumber<std::size_t>(arguments[1]);
		if (!start || *start > m_starts.size())
			throw std::invalid_argument{std::format("takes 0 to {}", m_starts.size())};
		StartFrom(shell, *start);
	}
	else if (is("more", 1) && Core::ParseSwitch(arguments[1]))
		m_more = *Core::ParseSwitch(arguments[1]);
	else if (is("swap", 0))
		Swap(shell);
	else if (is("away", 0))
	{
		m_tuning->ThrowAway();
		Apply(shell);
	}
	else if (is("save", 0))
		Save();
	else if (is("say", 0))
	{
		const PlinthScreen here = BuildPlinth(shell, m_place);
		console.Print(std::format("{}: {}", here.title, here.size));
		for (const RingRow &ring : here.rings)
			console.Print(std::format("{}: {} {} {}", ring.name, ring.low, ring.middle, ring.high));
		for (const SoundRow &sound : here.sounds)
			console.Print(
			    std::format("{}, {}: {}, rings {}", sound.name, sound.way, sound.itself, sound.rings));
	}
	else
		throw std::invalid_argument{"help lab says what it takes"};
}


void LabGame::RegisterFrame(Ecs::Scheduler &frame, App::Shell &shell)
{
	frame.Register(
	    {.name = "lab.camera",
	     .phase = Ecs::TickPhase::Presentation,
	     .access = Ecs::Access::Of<>().Writing<Scene::CameraPoseComponent>(),
	     .after = {"camera.rig"},
	     .run = [this, &shell](entt::registry &scene, double /*seconds*/)
	     { PlaceCamera(scene, shell); },
	     .before = {"camera.sequence"}});
	frame.Register(
	    {.name = "lab.things",
	     .phase = Ecs::TickPhase::Presentation,
	     .access = Ecs::Access::Of<>()
	                   .Writing<Scene::DoorsComponent, Audio::SoundComponent, Scene::MeshComponent>(),
	     .after = {},
	     .run =
	         [this, &shell](entt::registry &scene, double seconds)
	     {
		     Walk(scene, shell, seconds);
		     OpenDoors(scene, shell);
		     PlaySpeakers(scene, shell, seconds);
		     MoveGuide(scene, shell, seconds);
		     ClapAlong(shell, seconds);
		     KeepHead(shell);
		     m_sinceShown += seconds;
	     },
	     .before = {"scene.update"}});
}


void LabGame::LoadDefinitions(Sim::DefinitionRegistry &definitions) const
{
	definitions.Load<Audio::SurfaceSound>(
	    Audio::kSurfaceSoundDirectory, Serialise::FormatVersion{Audio::kSurfaceSoundVersion});
	definitions.Load<Audio::RoomDefinition>(
	    Audio::kRoomDirectory, Serialise::FormatVersion{Audio::kRoomVersion});
	definitions.Load<Audio::StructureSound>(
	    Audio::kStructureDirectory, Serialise::FormatVersion{Audio::kStructureVersion});
	definitions.Load<Audio::HelmetSound>(
	    Audio::kHelmetDirectory, Serialise::FormatVersion{Audio::kHelmetVersion});
	definitions.Load<RoomStarts>(kRoomStartDirectory, Serialise::FormatVersion{kRoomStartVersion});
}


void LabGame::SceneLoaded(App::Shell &shell)
{
	if (!m_tuning)
	{
		Sim::DefinitionRegistry definitions{shell.Assets()};
		LoadDefinitions(definitions);
		const auto *starts = definitions.Find<RoomStarts>(kCommonRooms);
		if (starts == nullptr)
			throw std::runtime_error(std::format("{} has no '{}'", kRoomStartDirectory, kCommonRooms));
		m_starts = starts->rooms;
		Setting loaded = LoadedSetting(definitions);
		loaded.Take(App::SavedHead(shell.UserSettings()));
		m_tuning.emplace(std::move(loaded), m_origins);

		// Those a room can be seen to be of: a door's, or another's in a mod, is a surface with no
		// material.
		for (const auto &[name, surface] : m_tuning->Now().surfaces)
			if (shell.Assets().Exists(MaterialOf(name)))
				m_surfaces.push_back(name);

		m_programmes = {
		    {.name = "a voice", .cue = "lab.hail", .period = 2.5},
		    {.name = "an engine", .sound = "audio/effects/rover-idle.wav"},
		    {.name = "music", .sound = "audio/lab/drift-mono.flac"},
		    {.name = "a clap", .cue = "clap", .period = 2.0}};
		bool voiced = false;
		for (const std::string &clip : shell.Assets().Enumerate(kClips))
		{
			const std::string name = std::filesystem::path{clip}.stem().string();
			if (!voiced && name.starts_with(kVoiceClip))
				m_programmes[0] = {.name = name, .sound = clip};
			else
				m_programmes.push_back({.name = name, .sound = clip});
			voiced = voiced || name.starts_with(kVoiceClip);
		}
		for (const Speaker &speaker : Speakers())
			m_speakers.push_back({.programme = speaker.programme, .on = speaker.on});
		m_yaw = Places().front().facing;
	}

	entt::registry &scene = shell.Scene().Registry();
	const Setting &setting = m_tuning->Now();

	// A scene is loaded with its air.
	m_outside = scene.view<const Scene::AirComponent>().front();
	m_air = scene.get<const Scene::AirComponent>(m_outside);
	m_vacuum = false;
	const entt::entity frame = Put(scene, {});
	scene.emplace<Scene::StructureComponent>(frame, std::string{kFrame});
	m_slabs.clear();
	for (const Slab &slab : Slabs())
		m_slabs.push_back(Draw(
		    scene, entt::null, Scene::Shape::Box, glm::vec3{1.0f}, {slab.middle, {}, slab.half},
		    MaterialOf(
		        slab.surface.empty()
		            ? SurfaceOf(setting.rooms.find(Places()[slab.place].room)->second, slab.side)
		            : slab.surface)));
	m_plinths.clear();
	for (const Place &place : Places())
	{
		if (!place.room.empty())
		{
			const glm::dvec3 half = (place.greatest - place.least) / 2.0;
			const entt::entity room =
			    Put(scene, {(place.least + place.greatest) / 2.0, {}, glm::vec3{half}});
			auto &rings = scene.emplace<Scene::RoomComponent>(room);
			rings.sound = place.room;
			if (place.room == kCabin)
				scene.emplace<Scene::ParentComponent>(room, frame);
			if (!place.mouth.empty())
			{
				rings.edge = kMouthEdge;
				rings.mouths = {std::string{place.mouth}};
			}

			// Its light takes in its doorways, which are in the wall, as its sound does not.
			const entt::entity light =
			    Put(scene, {(place.least + place.greatest) / 2.0, {}, glm::vec3{half + kShell}});
			scene.emplace<Scene::ProbeVolumeComponent>(light).spacing =
			    8.0 * half.x * half.y * half.z > kLarge ? kFarProbes : kProbes;
		}
		const entt::entity plinth = Put(scene, {place.plinth, Turned(place.plinthFacing)});
		Draw(scene, plinth, Scene::Shape::Box, kPost, {{0.0, 0.02, 0.0}, {}, {0.3f, 0.02f, 0.2f}});
		Draw(scene, plinth, Scene::Shape::Box, kPost, {{0.0, 0.54, 0.03}, {}, {0.09f, 0.54f, 0.05f}});
		Draw(
		    scene, plinth, Scene::Shape::Box, kPost,
		    {{0.0, kScreenHeight, 0.03}, {}, kScreen + glm::vec3{0.02f, 0.02f, 0.02f}});

		// A box's picture has its foot at the top, so it is stood on its head.
		m_plinths.push_back(Draw(
		    scene, plinth, Scene::Shape::Box, glm::vec3{1.0f},
		    {{0.0, kScreenHeight, 0.0}, {}, kScreen * glm::vec3{1.0f, -1.0f, 1.0f}},
		    std::string{kScreenMaterial}));
	}
	for (std::size_t index = 0; index < Speakers().size(); ++index)
	{
		const Speaker &speaker = Speakers()[index];
		const entt::entity stands = Put(scene, {speaker.foot, Turned(speaker.facing)});
		if (speaker.bolted)
			scene.emplace<Scene::ParentComponent>(stands, frame);
		const glm::dvec3 middle{0.0, kSpeakerHeight, 0.0};
		Draw(
		    scene, stands, Scene::Shape::Cylinder, kMetal,
		    {{0.0, 0.015, 0.0}, {}, {0.22f, 0.015f, 0.22f}});
		Draw(
		    scene, stands, Scene::Shape::Cylinder, kMetal,
		    {{0.0, 0.53, 0.0}, {}, {0.02f, 0.53f, 0.02f}});
		Draw(scene, stands, Scene::Shape::Box, kCabinet, {middle, {}, {0.17f, 0.29f, 0.15f}});
		const glm::vec3 forward{glm::half_pi<float>(), 0.0f, 0.0f};
		Draw(
		    scene, stands, Scene::Shape::Cylinder, kCone,
		    {middle + glm::dvec3{0.0, -0.08, -0.15}, forward, {0.12f, 0.01f, 0.12f}});
		Draw(
		    scene, stands, Scene::Shape::Cylinder, kCone,
		    {middle + glm::dvec3{0.0, 0.16, -0.15}, forward, {0.045f, 0.01f, 0.045f}});
		m_speakers[index].light = Draw(
		    scene, stands, Scene::Shape::Box, glm::vec3{0.2f, 1.0f, 0.35f},
		    {middle + glm::dvec3{0.13, 0.25, -0.152}, {}, {0.012f, 0.012f, 0.004f}},
		    "materials/effects/fitting.material.yaml");
		m_speakers[index].sound = Put(scene, {middle});
		scene.emplace<Scene::ParentComponent>(m_speakers[index].sound, stands);
	}

	const auto proxy = [&scene]
	{
		const entt::entity made = Put(scene, {});
		scene.emplace<Scene::SimProxyComponent>(made);
		return made;
	};
	m_doorways.clear();
	m_leafProxies.clear();
	for (const DoorPlan &door : Doors())
	{
		glm::vec3 half{door.width / 2.0, door.height / 2.0, kDoorDeep / 2.0};
		if (door.alongX)
			std::swap(half.x, half.z);
		m_doorways.push_back(
		    Put(scene, {door.sill + glm::dvec3{0.0, door.height / 2.0, 0.0}, {}, half}));
		scene.emplace<Scene::DoorComponent>(m_doorways.back(), static_cast<float>(door.open));
		scene.emplace<Scene::DoorsComponent>(m_doorways.back());
		if (Beyond(door, PlaceNamed(kCabin)))
			scene.emplace<Scene::ParentComponent>(m_doorways.back(), frame);
		m_leafProxies.push_back(proxy());
		const glm::vec3 leaf = LeafOf(door);
		Draw(
		    scene, m_leafProxies.back(), Scene::Shape::Box, glm::vec3{1.0f}, {{}, {}, leaf},
		    MaterialOf("wood"));

		// A bar to pull it by, on both its faces, on the side it shuts to.
		const glm::dvec3 at = SlideOf(door) * (0.1 - door.width / 2.0);
		const glm::vec3 bar =
		    door.alongX ? glm::vec3{0.05f, 0.18f, 0.012f} : glm::vec3{0.012f, 0.18f, 0.05f};
		Draw(scene, m_leafProxies.back(), Scene::Shape::Box, kMetal, {at, {}, bar});
	}
	m_walkerProxy = proxy();
	m_feet = Put(scene, {{0.0, -kWalkerMiddle, 0.0}});
	scene.emplace<Scene::ParentComponent>(m_feet, m_walkerProxy);
	m_mouth = Put(scene, {{0.0, kWalkerEyes - kWalkerMiddle, 0.0}});
	scene.emplace<Scene::ParentComponent>(m_mouth, m_walkerProxy);
	m_guide.sound = Put(scene, {});
	Bind(shell);
	shell.SetGameContext(kContext);
}


void LabGame::Bind(App::Shell &shell)
{
	const entt::registry &world = shell.World().Registry();
	entt::registry &scene = shell.Scene().Registry();
	m_walker = FindWalker(world);
	scene.get<Scene::SimProxyComponent>(m_walkerProxy).simEntity = m_walker;
	m_leaves.clear();
	for (std::size_t door = 0; door < Doors().size(); ++door)
	{
		m_leaves.push_back(FindLeaf(world, door));
		scene.get<Scene::SimProxyComponent>(m_leafProxies[door]).simEntity = m_leaves.back();
	}
	m_was.reset();
}


void LabGame::Loaded(App::Shell &shell)
{
	Bind(shell);
	const auto *controls = shell.World().Registry().try_get<Physics::CharacterControls>(m_walker);
	m_sent = controls != nullptr ? controls->velocity : glm::vec3{0.0f};

	// The walls the save was made with may be of what was being tried then.
	for (const auto &[name, room] : m_tuning->Now().rooms)
	{
		const LineRoom lining{name, room.walls, room.floor, room.ceiling};
		if (!IsLined(shell.World().Registry(), lining))
			shell.World().Commands().Push(lining);
	}
}


void LabGame::WriteSave(Sim::SaveGame &save, App::Shell & /*shell*/)
{
	save.info.details.push_back({std::string{kSaveDetail}, std::string{Places()[m_place].title}});
}


void LabGame::ReadSave(const Sim::SaveGame &save, App::Shell & /*shell*/)
{
	if (save.info.Detail(kSaveDetail).empty())
		throw std::runtime_error("the save is not the sound lab's");
}


std::optional<App::PickSpace> LabGame::PickIn(const App::Shell & /*shell*/) const
{
	return App::PickSpace{.frame = LabFrame(), .ignore = m_walker};
}


std::optional<std::string> LabGame::Describe(entt::entity entity) const
{
	const auto leaf = std::ranges::find(m_leaves, entity);
	if (leaf != m_leaves.end())
		return std::string{Doors()[static_cast<std::size_t>(leaf - m_leaves.begin())].name};
	return entity == m_walker ? std::optional<std::string>{"the walker"} : std::nullopt;
}


void LabGame::GoTo(App::Shell &shell, std::size_t place)
{
	shell.World().Commands().Push(PutWalker{Places().at(place).stands});
	m_yaw = Places()[place].facing;
	m_pitch = 0.0;
	m_was.reset();
}


void LabGame::PollInput(const Input::InputSystem &input, App::Shell &shell)
{
	MatchLoudness(shell);
	m_midi.Update(m_music.By(m_midi.Followed()));
	if (input.WasPressedThisFrame(m_actions.listen))
		m_midi.Listen(
		    m_midi.IsListening() == Listening::Off  ? Listening::On
		    : m_midi.IsListening() == Listening::On ? Listening::Along
		                                            : Listening::Off);
	PollSend(input, shell.Audio());
	if (Audio::AudioSystem *audio = shell.Audio())
		PollLive(input, *audio);
	if (input.WasPressedThisFrame(m_actions.panel))
		m_panel = !m_panel;
	shell.HoldMouse(!m_panel || input.IsPressed(m_actions.drag));
	if (!m_panel || input.IsPressed(m_actions.drag))
	{
		const glm::dvec2 look{input.Vector(m_actions.look)};
		m_yaw = std::remainder(m_yaw - look.x * kLookRate, glm::two_pi<double>());
		m_pitch = std::clamp(m_pitch - look.y * kLookRate, -kMostPitch, kMostPitch);
	}

	// One who walks is never turned: it is asked to go the way they look, in the frame's own axes.
	const glm::vec2 way = input.Vector(m_actions.move);
	glm::vec3 going{way.x, 0.0f, -way.y};
	if (m_smokeWalk)
		going = *m_smokeWalk;
	if (glm::length(going) > 1.0f)
		going = glm::normalize(going);
	going *= input.IsPressed(m_actions.run) ? kRunSpeed : kWalkSpeed;
	going = glm::vec3{glm::angleAxis(m_yaw, glm::dvec3{0.0, 1.0, 0.0}) * glm::dvec3{going}};
	if (going != m_sent)
	{
		m_sent = going;
		shell.World().Commands().Push(Physics::SetCharacterControls{{}, m_walker, {going}});
	}

	for (std::size_t place = 0; place < m_actions.places.size(); ++place)
		if (input.WasPressedThisFrame(m_actions.places[place]))
			GoTo(shell, place);
	if (input.WasPressedThisFrame(m_actions.use))
		Use(shell);
	const std::optional<Aim> aim = Aimed();
	if (input.WasPressedThisFrame(m_actions.next) && aim && !aim->door)
	{
		Standing &speaker = m_speakers[aim->index];
		speaker.programme = (speaker.programme + 1) % m_programmes.size();
		speaker.on = true;
	}
	if (input.WasPressedThisFrame(m_actions.clap))
		Clap(shell);
	if (input.WasPressedThisFrame(m_actions.swap))
		Swap(shell);
	if (input.WasPressedThisFrame(m_actions.talk))
		Talk(shell);
	if (input.WasPressedThisFrame(m_actions.helmet))
		Wear(shell, !m_helmet);
	if (input.WasPressedThisFrame(m_actions.vacuum))
		Empty(shell, !m_vacuum);
	if (input.WasPressedThisFrame(m_actions.headphones))
		SwitchHeadphones(shell);
	if (input.WasPressedThisFrame(m_actions.guide))
	{
		const std::size_t next = m_guideAt ? *m_guideAt + 1 : 0;
		PutGuide(next < kGuidePlaces.size() ? std::optional{next} : std::nullopt);
	}
	if (input.WasPressedThisFrame(m_actions.guideNext))
		m_guide.programme = (m_guide.programme + 1) % m_programmes.size();
}


void LabGame::PollLive(const Input::InputSystem &input, Audio::AudioSystem &audio)
{
	m_live.Update(audio);
	if (input.WasPressedThisFrame(m_actions.input))
		m_live.Next(audio);
	if (input.WasPressedThisFrame(m_actions.hear))
		m_live.Hear(audio, !m_live.Heard());
	if (input.WasPressedThisFrame(m_actions.cable))
		m_live.Measure(audio);
	if (input.WasPressedThisFrame(m_actions.louder))
		m_live.SetGain(m_live.Gain() + kGainStep);
	if (input.WasPressedThisFrame(m_actions.quieter))
		m_live.SetGain(m_live.Gain() - kGainStep);
}


void LabGame::PollSend(const Input::InputSystem &input, Audio::AudioSystem *pAudio)
{
	if (input.WasPressedThisFrame(m_actions.port))
		m_send.Open(m_send.NextPort());
	if (input.WasPressedThisFrame(m_actions.pattern))
		m_send.SetPattern(!m_send.Pattern());
	if (input.WasPressedThisFrame(m_actions.clock))
		m_send.SetClock(!m_send.Clocks());
	if (input.WasPressedThisFrame(m_actions.earlier))
		m_send.TurnDelay(-kDelayStep);
	if (input.WasPressedThisFrame(m_actions.later))
		m_send.TurnDelay(kDelayStep);

	if (input.WasPressedThisFrame(m_actions.drums))
		m_music.SetDrums(!m_music.Drums());
	if (input.WasPressedThisFrame(m_actions.slower))
		TurnSpeed(-1);
	if (input.WasPressedThisFrame(m_actions.faster))
		TurnSpeed(1);
	if (input.WasPressedThisFrame(m_actions.ticks))
		m_music.SetTicks(!m_music.Ticks());

	const Time::MusicClock *pFollowed = m_midi.Followed();
	m_music.Update(pAudio, pFollowed, m_send.Sends() || m_midi.IsListening() == Listening::Along);
	m_send.Update(m_music.By(pFollowed), pFollowed != nullptr);
	m_midi.SetLed(m_send.Clocks() ? std::string_view{m_send.Port()} : std::string_view{});
}


void LabGame::TurnSpeed(int steps)
{
	// By whole steps, so that its own tempo is come back to and not only nearly.
	m_music.SetSpeed((std::round(m_music.Speed() * kSpeedSteps) + steps) / kSpeedSteps);
}


bool LabGame::Back(App::Shell & /*shell*/)
{
	return std::exchange(m_panel, false);
}


void LabGame::Clap(App::Shell &shell) const
{
	const glm::dvec3 ahead =
	    Scene::OrientationFromAngles(m_pitch, 0.0, m_yaw) * glm::dvec3{0.0, -0.3, -0.4};
	shell.Cues().Send({.name = "clap", .place = m_eye + ahead});
}


void LabGame::ClapAlong(App::Shell &shell, double seconds)
{
	m_sinceMoved += seconds;
	m_sinceClap += seconds;
	if (!m_claps || m_sinceMoved >= kClapsEvery || m_sinceClap < kClapsEvery)
		return;
	m_sinceClap = 0.0;
	Clap(shell);
}


void LabGame::Talk(App::Shell &shell) const
{
	entt::registry &scene = shell.Scene().Registry();
	if (scene.remove<Audio::SoundComponent>(m_mouth) > 0)
		return;
	const std::string &clip = m_programmes.front().sound;
	scene.emplace<Audio::SoundComponent>(
	    m_mouth, Audio::SoundComponent{
	                 .sound = clip.empty() ? std::string{kOwnVoice} : clip,
	                 .falloff = kSpeakerFalloff,
	                 .loop = false,
	                 .inHelmet = true});
}


void LabGame::Wear(App::Shell &shell, bool helmet)
{
	m_helmet = helmet;
	if (Audio::AudioSystem *audio = shell.Audio())
		audio->SetHelmet(helmet ? kHelmet : std::string_view{});
}


void LabGame::SwitchHeadphones(App::Shell &shell)
{
	if (Audio::AudioSystem *audio = shell.Audio())
		audio->SetHeadphones(!audio->Headphones());
}


void LabGame::Empty(App::Shell &shell, bool vacuum)
{
	m_vacuum = vacuum;
	entt::registry &scene = shell.Scene().Registry();
	if (vacuum)
		scene.remove<Scene::AirComponent>(m_outside);
	else
		scene.emplace_or_replace<Scene::AirComponent>(m_outside, m_air);
}


std::optional<LabGame::Aim> LabGame::Aimed() const
{
	const glm::dvec3 ahead =
	    Scene::OrientationFromAngles(m_pitch, 0.0, m_yaw) * glm::dvec3{0.0, 0.0, -1.0};
	double best = kInView;
	std::optional<Aim> aim;
	const auto consider = [&](const glm::dvec3 &at, const Aim &what)
	{
		// By how it lies about the player alone, so that one need not look down at a handle.
		const glm::dvec3 to{at.x - m_eye.x, 0.0, at.z - m_eye.z};
		const double metres = glm::length(to);
		if (metres > kReach || metres == 0.0)
			return;
		const double facing = glm::dot(to / metres, glm::normalize(glm::dvec3{ahead.x, 0.0, ahead.z}));
		if (facing > best)
		{
			best = facing;
			aim = what;
		}
	};
	for (std::size_t door = 0; door < Doors().size(); ++door)
		if (Beyond(Doors()[door], m_place))
			consider(Doors()[door].sill, {true, door});
	for (std::size_t speaker = 0; speaker < Speakers().size(); ++speaker)
		if (PlaceAt(Speakers()[speaker].foot) == m_place)
			consider(Speakers()[speaker].foot, {false, speaker});
	return aim;
}


void LabGame::Use(App::Shell &shell)
{
	const std::optional<Aim> aim = Aimed();
	if (!aim)
		return;
	if (!aim->door)
	{
		m_speakers[aim->index].on = !m_speakers[aim->index].on;
		return;
	}
	const auto *leaf = shell.Snapshot().Get<Leaf>(m_leaves[aim->index]);
	if (leaf != nullptr)
		shell.World().Commands().Push(
		    MoveDoor{static_cast<std::uint32_t>(aim->index), leaf->toOpen > 0.5 ? 0.0 : 1.0});
}


void LabGame::PlaceCamera(entt::registry &scene, App::Shell &shell)
{
	const std::optional<Sim::Transform> at =
	    Sim::Interpolate(shell.Previous(), shell.Snapshot(), m_walker, shell.Alpha());
	if (!at)
		return;
	m_eye = at->position + glm::dvec3{0.0, kWalkerEyes - kWalkerMiddle, 0.0};
	m_place = PlaceAt(m_eye);
	if (const entt::entity camera = shell.ActiveCamera(); camera != entt::null)
		scene.emplace_or_replace<Scene::CameraPoseComponent>(
		    camera, m_eye, Scene::OrientationFromAngles(m_pitch, 0.0, m_yaw), 0.0f, m_walkerProxy);
}


void LabGame::Walk(entt::registry & /*scene*/, App::Shell &shell, double seconds)
{
	const auto *state = shell.Snapshot().Get<Physics::CharacterState>(m_walker);
	const glm::dvec3 was = m_was.value_or(m_eye);
	m_was = m_eye;
	const double gone = glm::length(glm::dvec2{m_eye.x - was.x, m_eye.z - was.z});
	const double speed = seconds > 0.0 ? gone / seconds : 0.0;
	if (state == nullptr || state->ground != Physics::GroundState::OnGround || speed < kStanding)
		return;

	// Between the two by how fast, so that one who starts to run does not stamp.
	const double share = std::clamp((speed - kWalkSpeed) / double{kRunSpeed - kWalkSpeed}, 0.0, 1.0);
	m_gone += gone;
	if (m_gone < std::lerp(kStride, kRunStride, share))
		return;
	m_gone = 0.0;
	m_left = !m_left;
	Cues::Cue step{.name = m_left ? "foot.left" : "foot.right", .entity = m_feet};
	step.Add(App::kSpeedValue, speed);
	const std::string_view room = Room();
	for (const Slab &slab : Slabs())
		if (slab.place == m_place && slab.side == Side::Floor)
			step.Add(
			    App::kSurfaceValue,
			    room.empty()
			        ? slab.surface
			        : std::string_view{SurfaceOf(m_tuning->Now().rooms.find(room)->second, slab.side)});
	shell.Cues().Send(step);
}


void LabGame::OpenDoors(entt::registry &scene, const App::Shell &shell) const
{
	for (std::size_t door = 0; door < m_doorways.size(); ++door)
		if (const auto *leaf = shell.Snapshot().Get<Leaf>(m_leaves[door]))
			scene.get<Scene::DoorsComponent>(m_doorways[door]).open[""] =
			    static_cast<float>(leaf->open);
}


void LabGame::PlaySpeakers(entt::registry &scene, App::Shell &shell, double seconds)
{
	// As many times over the lamp's glow, in nits.
	constexpr float kLit = 300.0f;
	for (std::size_t index = 0; index < m_speakers.size(); ++index)
	{
		Standing &speaker = m_speakers[index];
		scene.get<Scene::MeshComponent>(speaker.light).emissiveScale.a = speaker.on ? kLit : 0.0f;
		Play(scene, shell, speaker, m_programmes[speaker.programme], Speakers()[index].bolted, seconds);
	}
}


void LabGame::Play(
    entt::registry &scene, App::Shell &shell, Standing &speaker, const Programme &programme,
    bool bolted, double seconds)
{
	auto *playing = scene.try_get<Audio::SoundComponent>(speaker.sound);
	if (!speaker.on || programme.sound.empty())
	{
		if (playing != nullptr)
			scene.remove<Audio::SoundComponent>(speaker.sound);
	}
	else if (playing == nullptr || playing->sound != programme.sound)
		scene.emplace_or_replace<Audio::SoundComponent>(
		    speaker.sound, Audio::SoundComponent{
		                       .sound = programme.sound,
		                       .volume = programme.volume,
		                       .falloff = kSpeakerFalloff,
		                       .structure = bolted ? 1.0f : 0.0f});
	speaker.since += seconds;
	if (speaker.on && !programme.cue.empty() && speaker.since >= programme.period)
	{
		speaker.since = 0.0;
		shell.Cues().Send({.name = programme.cue, .entity = speaker.sound});
	}
}


void LabGame::PutGuide(std::optional<std::size_t> place)
{
	m_guideAt = place;
	m_guide.on = place.has_value();
	if (place)
		m_guideTurn = m_yaw + kGuidePlaces[*place].left;
}


void LabGame::MoveGuide(entt::registry &scene, App::Shell &shell, double seconds)
{
	if (m_guideAt && kGuidePlaces[*m_guideAt].name == "round")
		m_guideTurn -= 2.0 * std::numbers::pi / kGuideSeconds * seconds;
	scene.get<Scene::TransformComponent>(m_guide.sound).translation =
	    m_eye +
	    glm::angleAxis(m_guideTurn, glm::dvec3{0.0, 1.0, 0.0}) * glm::dvec3{0.0, 0.0, -kGuideMetres};

	// The voice as a cue says it stays where it began, and this one is to go round.
	Programme programme = m_programmes[m_guide.programme];
	if (m_guide.programme == 0 && programme.sound.empty())
		programme = {.name = programme.name, .sound = std::string{kOwnVoice}};
	Play(scene, shell, m_guide, programme, false, seconds);
}


void LabGame::StepHead(App::Shell &shell, int by)
{
	std::string &head = m_tuning->Now().head;
	const auto count = static_cast<int>(Audio::kHeads.size());
	const auto at = static_cast<int>(std::ranges::find(Audio::kHeads, head) - Audio::kHeads.begin());
	head = Audio::kHeads[static_cast<std::size_t>((at + by + count) % count)];
	Apply(shell);
}


void LabGame::KeepHead(App::Shell &shell)
{
	if (m_keepsHead || m_sinceMoved < kKeepSeconds)
		return;
	m_keepsHead = true;
	App::KeepHead(shell.UserSettings(), m_tuning->Now().HeardHead());
	shell.SaveSettings();
}


std::string_view LabGame::Room() const
{
	return Places()[m_place].room;
}


void LabGame::Apply(App::Shell &shell)
{
	Audio::Rooms *rooms = shell.Rooms();
	Audio::AudioSystem *audio = shell.Audio();
	const Setting &setting = m_tuning->Now();
	entt::registry &scene = shell.Scene().Registry();
	for (const auto &[name, room] : setting.rooms)
	{
		if (rooms != nullptr)
		{
			const Audio::RoomDefinition *was = rooms->Definition(name);
			if (was != nullptr && *was == room)
				continue;
			rooms->Define(name, room);
		}
		shell.World().Commands().Push(LineRoom{name, room.walls, room.floor, room.ceiling});
		for (std::size_t slab = 0; slab < m_slabs.size(); ++slab)
			if (Slabs()[slab].surface.empty() && Places()[Slabs()[slab].place].room == name)
				scene.get<Scene::MeshComponent>(m_slabs[slab]).material =
				    MaterialOf(SurfaceOf(room, Slabs()[slab].side));
	}
	if (rooms != nullptr)
		rooms->DefineStructure(kFrame, setting.HeardFrame());
	if (audio != nullptr)
	{
		audio->DefineHelmet(kHelmet, setting.HeardHelmet());
		for (const auto &[name, surface] : setting.surfaces)
			audio->SetSurface(name, surface);
		audio->SetReflected(static_cast<std::size_t>(setting.reflected));
		audio->SetHead(setting.HeardHead());
	}
	m_keepsHead = setting.HeardHead() == App::SavedHead(shell.UserSettings());
	m_workedOut.clear();
	m_said.clear();
}


void LabGame::Swap(App::Shell &shell)
{
	if (const Audio::AudioSystem *audio = shell.Audio())
	{
		m_matchTo = EnergyHeard(*audio);
		m_matching = kMatchFrames;
	}
	m_tuning->Swap();
	Apply(shell);
}


void LabGame::MatchLoudness(App::Shell &shell)
{
	Audio::AudioSystem *audio = shell.Audio();
	if (m_matching == 0 || audio == nullptr || --m_matching >= kMatchFrom)
		return;
	const double now = EnergyHeard(*audio);

	// Whoever has set the volume since has it as they set it.
	const float set = audio->BusVolume(Audio::Bus::Master);
	const float players = set == m_master ? set / m_turned : set;
	if (set != m_master)
		m_turned = 1.0f;
	if (m_tuning->Alike())
		m_turned = 1.0f;
	else if (now > 0.0 && m_matchTo > 0.0)
		m_turned = std::clamp(
		    m_turned * static_cast<float>(std::sqrt(m_matchTo / now)), kLeastTurned, kMostTurned);
	audio->SetBusVolume(Audio::Bus::Master, players * m_turned);
	m_master = audio->BusVolume(Audio::Bus::Master);
}


void LabGame::DriveSmoke(App::SmokeActions &actions, App::Shell &shell)
{
	actions.pilot = [this, &shell](bool second)
	{
		if (second)
		{
			m_smokeWalk.reset();
			GoTo(shell, PlaceNamed("hall"));
		}
		else
			m_smokeWalk = glm::vec3{0.0f, 0.0f, -1.0f};
		return true;
	};
	actions.piloting = [this]
	{
		const bool walks = m_smokeWalk.has_value();
		if (walks ? m_eye.x - Places().front().stands.x < kSmokeWalk : m_place != PlaceNamed("hall"))
			return true;
		Core::Log(Core::Severity::Info, kLab, "The walker {}", walks ? "walked" : "came to the hall");
		return false;
	};
}
} // namespace Jettison::SoundLab
