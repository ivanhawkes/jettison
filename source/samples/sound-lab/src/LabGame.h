#pragma once

#include <entt/entt.hpp>
#include <glm/glm.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <numbers>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <jettison/app/Game.h>
#include <jettison/input/Actions.h>
#include <jettison/input/Midi.h>
#include <jettison/input/MidiExchange.h>
#include <jettison/input/MidiOutput.h>
#include <jettison/scene/Components.h>

#include "LabKeys.h"
#include "LabLive.h"
#include "LabMidi.h"
#include "LabMusic.h"
#include "LabSend.h"
#include "Plan.h"
#include "Tuning.h"

namespace Jettison::Ui
{
class DataModel;
}

namespace Jettison::SoundLab
{
// What the documents show (ui/lab.rml, ui/hud.rml, ui/plinth.rml), registered with Reflect.
struct LiningRow
{
	std::string key{};
	std::string name{};
	std::string surface{};

	bool operator==(const LiningRow &) const = default;
};

// A number on a slider, by its place along that, from 0 to kSliderSteps; whether it can be left to be
// worked out, and whether it is by hand.
struct NumberRow
{
	std::string key{};
	std::string name{};
	std::string text{};
	int position{0};
	bool free{false};
	bool byHand{false};

	// Whether it is not as loaded, and so can be put back.
	bool changed{false};

	bool operator==(const NumberRow &) const = default;
};
inline constexpr int kSliderSteps = 200;

struct PanelScreen
{
	std::string title{};
	bool onB{false};
	std::string match{};
	std::string start{};
	std::vector<LiningRow> linings;

	// The few that matter most; the rest and the doors, while more is asked for.
	std::vector<NumberRow> numbers;
	bool more{false};
	std::vector<NumberRow> others;
	std::vector<NumberRow> doors;

	// Whether claps are heard as a slider is drawn, and what is pointed at does.
	bool claps{false};
	std::string helpName{};
	std::string help{};
	std::vector<std::string> changes;
	std::string said{};

	// What the player reads as they walk: where they are, and what the key would do.
	std::string place{};
	std::string prompt{};

	// What is listened to by MIDI, empty for nothing, and what has come.
	std::string midi{};
	std::vector<MidiRow> notes;
	std::vector<ClockRow> clocks;

	// What comes and goes as bytes, in the notes' place, while it is asked for.
	bool watches{false};
	std::vector<WireRow> wire;

	// All that is held and turned, of what has come and of what is sent, each while there is any.
	std::vector<PlayedRow> played;

	// What is said of the port that is sent to, empty for none.
	std::string send{};
	std::string music{};

	// What is said of the input that is listened to by JACK, a line each, and its meter, from 0 to 1.
	std::vector<std::string> live;
	float meter{0.0f};

	// What is to be done before that is heard, or since it howled; empty for nothing.
	std::string warning{};
	bool panel{false};
	bool helmet{false};
	bool vacuum{false};
	bool headphones{false};

	// Whose head those are by and how it is made to fit, while they are on; where the sound about the
	// player's head is, empty for nowhere, and what it is.
	std::string head{};
	std::vector<NumberRow> ears;
	std::string guide{};
	std::string guideSound{};

	bool operator==(const PanelScreen &) const = default;
};

// Where the sound about the player's head can be, by name, and how far to the left of ahead, in
// radians.
struct GuidePlace
{
	std::string_view name;
	double left;
};
inline constexpr std::array<GuidePlace, 5> kGuidePlaces{
    {{"round", 0.0},
     {"left", std::numbers::pi / 2.0},
     {"ahead", 0.0},
     {"right", -std::numbers::pi / 2.0},
     {"behind", std::numbers::pi}}};

struct RingRow
{
	std::string name{};
	std::string low{};
	std::string middle{};
	std::string high{};
	std::string amount{};

	bool operator==(const RingRow &) const = default;
};

struct SoundRow
{
	std::string name{};
	std::string way{};
	std::string itself{};
	std::string rings{};

	bool operator==(const SoundRow &) const = default;
};

struct PlinthScreen
{
	std::string title{};
	std::string size{};
	std::vector<LiningRow> linings;
	std::vector<RingRow> rings;
	std::vector<LiningRow> doors;
	std::vector<SoundRow> sounds;
	std::string note{};

	bool operator==(const PlinthScreen &) const = default;
};

// Registers those with Reflect, before a world starts. Safe to call again.
void RegisterScreens();

// What a loudspeaker can play: a file round and round, or a cue every so many seconds.
struct Programme
{
	std::string name{};
	std::string sound{};
	std::string cue{};
	double period{0.0};
	float volume{1.0f};
};

// The sound lab in the shell: one who walks in the first person through the rooms of Plan.h, opens
// their doors and starts their loudspeakers, reads the plinths, and tunes the room they are in on a
// panel.
class LabGame final : public App::Game
{
  public:
	explicit LabGame(Origins origins);

	void Register(App::Shell &shell) override;
	std::string_view UserDirectoryName() const override;
	void AddCommands(Console::Console &console, App::Shell &shell) override;
	void RegisterFrame(Ecs::Scheduler &frame, App::Shell &shell) override;
	void LoadDefinitions(Sim::DefinitionRegistry &definitions) const override;
	void SceneLoaded(App::Shell &shell) override;
	void Loaded(App::Shell &shell) override;
	void WriteSave(Sim::SaveGame &save, App::Shell &shell) override;
	void ReadSave(const Sim::SaveGame &save, App::Shell &shell) override;
	void OpenUi(Ui::UiSystem &ui, App::Shell &shell) override;
	void UpdateUi(App::Shell &shell) override;
	void PollInput(const Input::InputSystem &input, App::Shell &shell) override;
	bool Back(App::Shell &shell) override;
	std::optional<App::PickSpace> PickIn(const App::Shell &shell) const override;
	std::optional<std::string> Describe(entt::entity entity) const override;
	void DriveSmoke(App::SmokeActions &actions, App::Shell &shell) override;

	const Tuning &Tuned() const
	{
		return *m_tuning;
	}

	const std::vector<RoomStart> &Starts() const
	{
		return m_starts;
	}

	// What the panel shows, whether there is an interface to show it or not.
	PanelScreen BuildPanel(App::Shell &shell);

	LabMidi &Midi()
	{
		return m_midi;
	}


	LabMusic &Music()
	{
		return m_music;
	}


	LabSend &Send()
	{
		return m_send;
	}


	LabLive &Live()
	{
		return m_live;
	}

  private:
	// A loudspeaker as it stands in the scene, what it plays and whether it does, and for one that
	// plays a cue how long since it did.
	struct Standing
	{
		entt::entity sound{entt::null};
		entt::entity light{entt::null};
		std::size_t programme{0};
		bool on{false};
		double since{0.0};
	};

	// What the player looks at that a key does something to: a door or a loudspeaker, by its place.
	struct Aim
	{
		bool door{false};
		std::size_t index{0};
	};

	void Command(std::span<const std::string> arguments, Console::Console &console, App::Shell &shell);
	void Bind(App::Shell &shell);
	void GoTo(App::Shell &shell, std::size_t place);
	void PlaceCamera(entt::registry &scene, App::Shell &shell);
	void Walk(entt::registry &scene, App::Shell &shell, double seconds);
	void OpenDoors(entt::registry &scene, const App::Shell &shell) const;
	void PlaySpeakers(entt::registry &scene, App::Shell &shell, double seconds);
	static void Play(
	    entt::registry &scene, App::Shell &shell, Standing &speaker, const Programme &programme,
	    bool bolted, double seconds);

	// Puts a sound about the player's head to judge headphones by, by its place among kGuidePlaces: it
	// goes round them or stands to a side of where they now face, comes along as they walk and stays
	// there as they turn. None takes it away.
	void PutGuide(std::optional<std::size_t> place);
	void MoveGuide(entt::registry &scene, App::Shell &shell, double seconds);
	void StepHead(App::Shell &shell, int by);

	// Has the player's settings keep the head in use, once a slider for it has come to rest.
	void KeepHead(App::Shell &shell);
	void Use(App::Shell &shell);
	std::optional<Aim> Aimed() const;
	void Clap(App::Shell &shell) const;

	// Says the voice there is from the player's own mouth, or stops it.
	void Talk(App::Shell &shell) const;
	void Wear(App::Shell &shell, bool helmet);
	void PollLive(const Input::InputSystem &input, Audio::AudioSystem &audio);
	void PollSend(const Input::InputSystem &input, Audio::AudioSystem *pAudio);
	void TurnSpeed(int steps);

	static void SwitchHeadphones(App::Shell &shell);

	// Lets the air out of the yard, or back.
	void Empty(App::Shell &shell, bool vacuum);

	// Has what is heard, stood on and seen be the setting in use, where it is not.
	void Apply(App::Shell &shell);
	void Swap(App::Shell &shell);

	// Brings the setting come to, some frames after it was, to be as loud here as the one gone from.
	void MatchLoudness(App::Shell &shell);

	void SetLining(App::Shell &shell, std::string_view key, std::string_view surface);
	void StepLining(App::Shell &shell, std::string_view key, int by);
	void SetNumber(App::Shell &shell, std::string_view key, float value);
	void SlideNumber(App::Shell &shell, std::string_view key, int position);
	void ByHand(App::Shell &shell, std::string_view key);

	// One number as it was loaded.
	void PutBack(App::Shell &shell, std::string_view key);

	// The room the player is in made like one to start from, by its place among them after the room as
	// it was loaded, which is the first. StartHere is the one it is like, or none.
	void StartFrom(App::Shell &shell, std::size_t start);
	void StepStart(App::Shell &shell, int by);
	std::optional<std::size_t> StartHere() const;
	Audio::RoomDefinition StartAt(std::size_t start) const;

	// Claps now and again while a slider is drawn along, and once after.
	void ClapAlong(App::Shell &shell, double seconds);
	void Save();

	// The room the player is in, or null for out of doors, and what is tuned of it.
	std::string_view Room() const;
	const std::string &WallsHere() const;

	// One of the setting's numbers that is always by hand, as the panel has it here, or null for one
	// there is not.
	float *FixedNumber(Setting &setting, std::string_view key) const;

	// What the room's numbers would be were none by hand.
	Audio::RoomSound WorkedOut(App::Shell &shell, std::string_view room);
	std::string HelpText() const;
	PlinthScreen BuildPlinth(App::Shell &shell, std::size_t place);
	std::string OpenText(const App::Shell &shell, std::size_t door) const;

	Origins m_origins;
	std::optional<Tuning> m_tuning;
	std::vector<std::string> m_surfaces;
	std::vector<Programme> m_programmes;

	struct Actions
	{
		Input::ActionId move;
		Input::ActionId look;
		Input::ActionId drag;
		Input::ActionId run;
		Input::ActionId use;
		Input::ActionId next;
		Input::ActionId clap;
		Input::ActionId panel;
		Input::ActionId swap;
		Input::ActionId talk;
		Input::ActionId helmet;
		Input::ActionId vacuum;
		Input::ActionId headphones;
		Input::ActionId guide;
		Input::ActionId guideNext;
		Input::ActionId listen;
		Input::ActionId input;
		Input::ActionId hear;
		Input::ActionId cable;
		Input::ActionId louder;
		Input::ActionId quieter;
		Input::ActionId port;
		Input::ActionId pattern;
		Input::ActionId clock;
		Input::ActionId earlier;
		Input::ActionId later;
		Input::ActionId drums;
		Input::ActionId slower;
		Input::ActionId faster;
		Input::ActionId ticks;
		std::vector<Input::ActionId> places;
	};
	Actions m_actions;

	entt::entity m_walker{entt::null};
	entt::entity m_walkerProxy{entt::null};
	entt::entity m_feet{entt::null};
	entt::entity m_mouth{entt::null};

	// What the scene has its air by, and that air, kept while there is a vacuum.
	entt::entity m_outside{entt::null};
	Scene::AirComponent m_air;
	bool m_vacuum{false};
	bool m_helmet{false};
	std::vector<entt::entity> m_leaves;
	std::vector<entt::entity> m_leafProxies;
	std::vector<entt::entity> m_doorways;
	std::vector<entt::entity> m_slabs;
	std::vector<entt::entity> m_plinths;
	std::vector<Standing> m_speakers;

	// The sound about the player's head, where it is of kGuidePlaces, and which way from them, as a
	// yaw.
	Standing m_guide;
	std::optional<std::size_t> m_guideAt;
	double m_guideTurn{0.0};
	bool m_keepsHead{true};

	// Where the player looks from and which way, in radians; the place that is in; the velocity last
	// sent; and what the render test walks by.
	glm::dvec3 m_eye{0.0};
	double m_yaw{0.0};
	double m_pitch{0.0};
	std::size_t m_place{0};
	glm::vec3 m_sent{0.0f};
	std::optional<glm::vec3> m_smokeWalk;

	// How far they have gone since the last step, over the ground, and which foot is next.
	std::optional<glm::dvec3> m_was;
	double m_gone{0.0};
	bool m_left{false};

	// For the mods that control an instrument (docs/midi-mods.md): apart from the lab's own below.
	Input::MidiInput m_modsIn;
	Input::MidiOutput m_modsOut;
	Input::MidiExchange m_modsMidi{m_modsIn, m_modsOut};

	// Before both, which show in it what comes and goes.
	LabWire m_wire;
	LabMidi m_midi;
	LabMusic m_music;
	LabSend m_send;
	LabLive m_live;

	bool m_panel{false};
	bool m_more{false};
	std::string m_said;

	// What was last pointed at or moved; the start last chosen; and, in seconds, how long since a
	// slider moved and since it was clapped for.
	std::string m_help;
	std::vector<RoomStart> m_starts;
	std::size_t m_start{0};
	bool m_claps{true};
	double m_sinceMoved{std::numeric_limits<double>::infinity()};
	double m_sinceClap{std::numeric_limits<double>::infinity()};

	// How loud all was as the settings were swapped, for as many frames more; what the master volume is
	// turned by for the one in use; and what that was set to.
	double m_matchTo{0.0};
	int m_matching{0};
	float m_turned{1.0f};
	float m_master{0.0f};

	// By room, for the plinths and the panel, until something is tuned.
	std::map<std::string, Audio::RoomSound, std::less<>> m_workedOut;

	Ui::UiSystem *m_pUi{nullptr};
	Ui::DataModel *m_pModel{nullptr};
	PanelScreen m_shown;
	struct Plinth
	{
		Scene::ScreenHandle screen;
		Ui::DataModel *pModel{nullptr};
		PlinthScreen shown;
	};
	std::vector<Plinth> m_screens;
	double m_sinceShown{0.0};
};
} // namespace Jettison::SoundLab
