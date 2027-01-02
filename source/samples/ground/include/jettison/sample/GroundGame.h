#pragma once

#include <entt/entt.hpp>
#include <glm/vec3.hpp>

#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <jettison/ai/Navigation.h>
#include <jettison/app/Game.h>
#include <jettison/geometry/Terrain.h>
#include <jettison/host/Session.h>
#include <jettison/physics/Character.h>
#include <jettison/physics/Flight.h>
#include <jettison/physics/PieceWatch.h>
#include <jettison/physics/Wheels.h>
#include <jettison/sample/Drill.h>
#include <jettison/sample/PadLamp.h>
#include <jettison/sample/RoverInput.h>
#include <jettison/scene/CameraRigs.h>
#include <jettison/ui/Amount.h>

namespace Jettison::Physics
{
class VehicleParts;
}
namespace Jettison::Sim
{
struct Snapshot;
}
namespace Jettison::Ui
{
class DataModel;
class Published;
} // namespace Jettison::Ui

namespace Jettison::Sample
{
// The ground sample's world (docs/sample-game.md), as the shell starts it through a session: the
// shell's components and physics, the helm, the hills' and the vehicles' shapes and gravity, their
// wheels, the lander's parts, and the ground with the rover on it, the local player at its helm.
class GroundWorld final : public Host::Game
{
  public:
	GroundWorld();

	~GroundWorld() override;

	void RegisterTypes() override;

	void LoadContent(
	    const Vfs::FileSystem &files, std::span<const Host::Package> packages,
	    Sim::DefinitionRegistry &definitions) override;

	void RegisterWorld(Sim::SimWorld &world, const Sim::DefinitionRegistry &definitions) override;

	void CreateInitialState(Sim::SimWorld &world) override;

  private:
	// The world's, from RegisterWorld on.
	const Physics::VehicleParts *m_pParts{nullptr};
	const Sim::DefinitionRegistry *m_pDefinitions{nullptr};

	// The content's, from LoadContent on.
	const Vfs::FileSystem *m_pFiles{nullptr};
	Geometry::TerrainIndex m_hills;
	Ai::NavigationMeshes m_meshes;
	Ai::PiecedMeshes m_pieced;
};

// A display setting (App::DisplaySetting) as the settings screen shows it, in the player's language:
// its choices, the one in use marked and one this run cannot have refused, and a note of why, or of
// what the run has until a restart. Registered with Reflect, for the data model to read.
struct ChoiceRow
{
	std::string value;
	std::string text;
	bool chosen{false};
	bool refused{false};
};
struct SettingRow
{
	std::string key;
	std::string name;
	std::string note;
	std::vector<ChoiceRow> choices;
};

// A vehicle thrown about, by a landing, a hit or rough ground, is sent as this cue (docs/cues.md): the
// vehicle, the simulation's entity, as the value vehicle, and how hard, in metres a second squared, as
// pull.
inline constexpr std::string_view kJoltCue = "vehicle.jolt";

// A vehicle to drive as it is drawn: its kind's name, the group its hull is placed as, which is its
// proxy too, its wheels, and what the game reads of its kind.
struct DrawnVehicle
{
	std::string kind;
	entt::entity vehicle{entt::null};
	entt::entity proxy{entt::null};
	std::vector<entt::entity> wheels;
	std::string sound;
	double topSpeed{0.0};
	Physics::SteeringDefinition steering;

	// Its controls last sent.
	Physics::FlightControls sent;

	// How fast it went as it was last looked at for a jolt, and when, in the time shown; and the last
	// jolt sent, and the time until which only a harder one is.
	std::optional<glm::dvec3> velocity{};
	double velocityAt{0.0};
	double jolt{0.0};
	double joltUntil{0.0};
};

// The ground sample's presentation (docs/sample-game.md): a game of no space composed into the shell,
// which links no space module, over its world (GroundWorld). The rover, or the truck, driven by the
// player's keys on its wheels, and a camera of the game's behind it; the walker on its stroll, drawn by
// a control file from its speed and whether it sits. Its scene is scene/main.yaml in its content.
class GroundGame final : public App::Game
{
  public:
	GroundGame();

	// The rover's keys and pad (RoverInput), and the lander's landing answered (PadLamp).
	void Register(App::Shell &shell) override;

	// lander, which flies it up to hover or down to its pad, and part, which drives one of its parts:
	// what works them, as a game's keys and rules would. gate, which opens it and lets it shut,
	// trailer, which hitches one behind the rover or takes it away, wood, which has the wood stand
	// or not, and ramblers, which sends twenty round the hills or takes them away. board, which gets
	// into a vehicle by name, players, which has two drive, a vehicle and a device each, and drive,
	// which holds the controls of the one driven in the keys' place, for a frame captured of it
	// driving.
	void AddCommands(Console::Console &console, App::Shell &shell) override;

	// The camera behind the rover, and behind the second player's, after the shell's rigs, the walker's
	// animation, before the scene's update (AnimateWalker), as the lander's parts are (App::PoseParts),
	// and the vehicle's engine, before the shell's sound (DriveEngine).
	void RegisterFrame(Ecs::Scheduler &frame, App::Shell &shell) override;

	// The vehicles', the walker's, the lander's and the cones' proxies made in the scene, with the
	// proving ground (BindProxy), and the drive context taken.
	void SceneLoaded(App::Shell &shell) override;

	// The vehicles, the walker and the lander found again, and their controls as the save has them
	// taken as the ones last sent, so the keys' and the stroll's next changes are sent whatever was
	// held as the game saved.
	void Loaded(App::Shell &shell) override;

	// The game's detail in its saves, and a save without it, another game's, refused.
	void WriteSave(Sim::SaveGame &save, App::Shell &shell) override;

	void ReadSave(const Sim::SaveGame &save, App::Shell &shell) override;

	// What a mod may show: how fast the vehicle driven goes, and its top speed.
	void Publish(Ui::Published &values) override;

	// The settings screen's data model, "settings" (ui/settings.rml, shown by the console's document):
	// the player's palette and display settings, which a button sets as a game's own settings screen
	// does (App::Shell::SetPalette, SetDisplaySetting).
	void OpenUi(Ui::UiSystem &ui, App::Shell &shell) override;

	// The speeds published, and the display settings worded again where the language has changed.
	void UpdateUi(App::Shell &shell) override;

	// The keys and the pad, as the driven vehicle's controls when they change, their steer eased by the
	// time shown (Physics::EaseSteer), or the next vehicle got into; with two players, each one's
	// device as their own vehicle's; and the walker's stroll (StrollAt) at the snapshot's time, as its
	// controls when they change, and the lander's by its height (LanderControls): the game's own rules,
	// sent by no one in particular.
	void PollInput(const Input::InputSystem &input, App::Shell &shell) override;

	// The walker's model given its locomotion, the snapshot's turned into the model's axes, which its
	// control file's blend space plays by, and body.seated held while the stroll sits it, which its
	// control file sits it by (scene's animations/walker.control.yaml); and while it is on the ground,
	// its feet given the ground physics found about it (Animation::PoseTargetsComponent). The frame
	// system ground.walker.
	void AnimateWalker(entt::registry &scene, const App::Shell &shell);

	// The engine sound (defs/driven-sounds) of each vehicle a player drives driven by how fast it goes,
	// a share of its top speed, and the others' silent: the sample's own rule. The frame system
	// ground.engine.
	void DriveEngine(entt::registry &scene) const;

	// The vehicles' wheels and the trailer's as the snapshots show them (Physics::WheelsShown): where
	// their springs have them, turned as they are steered, and rolled at the rate each is for the time
	// shown since the last frame. The frame system ground.wheels.
	void TurnWheels(entt::registry &scene, App::Shell &shell);

	// The events about a vehicle a player drives: physics', which name it as their vehicle.
	bool Hears(const Sim::SimEvent &event) const override;

	// What happens to a vehicle is felt by whoever drives it, and the rest by the first player.
	std::optional<Input::PlayerDevice> Feels(const Cues::Cue &cue) const override;

	std::optional<std::string> Describe(entt::entity entity) const override;

	std::optional<App::PickSpace> PickIn(const App::Shell &shell) const override;

	// The render test's piloting stages drive the vehicle ahead, then turning, each until it shows it:
	// past 1 m/s, then 10 degrees from where it faced, which the game logs and the smoke test reads.
	void DriveSmoke(App::SmokeActions &actions, App::Shell &shell) override;

  private:
	void BindProxy(App::Shell &shell);

	// The vehicles drawn as the world has them: bound to those it has, or drawn again where those are
	// of other kinds than the ones drawn. And the driven one found.
	void BindVehicles(App::Shell &shell);

	// The engines of the vehicles players drive heard, and no other's.
	void StartEngine(entt::registry &scene);

	// Whether it is the driven one, or with two players the second's.
	bool HasPlayer(entt::entity vehicle) const;

	// The camera of the window's right half there while there are two players.
	void KeepHalf(entt::registry &scene);

	// The vehicle driven as it is drawn, or null for none.
	const DrawnVehicle *Driven() const;

	// The vehicle after the driven one, round to the first, or null for none.
	entt::entity NextVehicle() const;

	// What drives the vehicle: all the devices the driven one, or with two players the first to join
	// that and the second the next. Nothing for one nobody drives.
	std::optional<Input::PlayerDevice> DriverOf(entt::entity vehicle) const;

	// With two players and one yet to join, whoever puts their handbrake on does.
	void TakePlayers(const Input::InputSystem &input);

	// Gets into a vehicle: the keys are its from this frame, as the world has it from its next step.
	void GetInto(App::Shell &shell, entt::entity vehicle);

	// A cue for each vehicle thrown about since the last look (kJoltCue).
	void SendJolts(const entt::registry &scene, App::Shell &shell);

	// The trailer drawn as the world comes to have one, and no longer as it does not.
	void KeepTrailer(App::Shell &shell);

	// The wood's trees drawn as the world comes to have it, and no longer as it does not.
	void KeepWood(App::Shell &shell);

	// The ramblers (Ramblers.h) drawn while the world has them, as the walker is, and their models
	// given their locomotion.
	void KeepRamblers(App::Shell &shell);

	// Ground whose files have changed read again, twice a second (Physics::PieceWatch). The frame
	// system
	// ground.edits, in a development build.
	void WatchGround(App::Shell &shell, double deltaTime);

	void PlaceCamera(entt::registry &scene, App::Shell &shell, double deltaTime);

	void ShowDisplay(const App::Shell &shell);

	std::optional<RoverInput> m_input;
	std::vector<DrawnVehicle> m_vehicles;
	entt::entity m_driven{entt::null};

	// With two players, the device of each in the order they joined; none with one.
	std::optional<std::vector<Input::PlayerDevice>> m_players;

	// The simulation time shown as the wheels were last rolled, none since a load.
	std::optional<double> m_rolledAt;

	// The trailer, while the rover has one: all that draws it, and its wheels. And the gate's proxy.
	entt::entity m_trailer{entt::null};
	std::vector<entt::entity> m_trailerDrawn;
	std::vector<entt::entity> m_trailerWheels;
	entt::entity m_gateProxy{entt::null};

	// The wood's trees, null while it does not stand.
	entt::entity m_woodDrawn{entt::null};

	// The mist, null for none: the scene's alone, the world having nothing to do with it.
	entt::entity m_mist{entt::null};

	// The lake, as the mist is: nothing floats in it or is slowed by it.
	entt::entity m_lake{entt::null};

	// A rambler, its proxy, and the proxy's child that draws its model.
	struct DrawnRambler
	{
		entt::entity rambler{entt::null};
		entt::entity proxy{entt::null};
		entt::entity model{entt::null};
	};
	std::vector<DrawnRambler> m_ramblers;

	// The proving ground's cones' proxies (DrawCourse).
	std::vector<entt::entity> m_cones;
	std::vector<entt::entity> m_ground;

	// The hills' files, in a development build, and for how long none has been looked at, in seconds.
	std::optional<Physics::PieceWatch> m_watch;
	double m_unwatched{0.0};

	// The simulation time shown as the steer was last eased, none since a load.
	std::optional<double> m_steeredAt;

	// The walker, its proxy and the proxy's child that draws its model, its controls last sent, and
	// whether the game holds body.seated on the model.
	entt::entity m_walker{entt::null};
	entt::entity m_walkerProxy{entt::null};
	entt::entity m_walkerModel{entt::null};
	Physics::CharacterControls m_walkerSent;
	bool m_seated{false};
	bool m_airborne{false};

	// The lander, its proxy, which draws its model, whether it is to fly, and its controls last sent.
	entt::entity m_lander{entt::null};
	entt::entity m_landerProxy{entt::null};
	bool m_landerFlies{false};
	Physics::FlightControls m_landerSent;
	PadLamp m_padLamp;

	// The cameras behind the vehicle driven and, with two players, the second's, and the scene's entity
	// for that one.
	static constexpr Scene::ChaseCameraSettings kChase{
	    .offset = {0.0, 3.0, 9.0}, .lookAhead = 6.0, .smoothing = 4.0};
	Scene::ChaseCamera m_camera{kChase};
	Scene::ChaseCamera m_secondCamera{kChase};
	entt::entity m_halfCamera{entt::null};

	// The palette's name, as the settings screen shows it.
	std::string m_palette;

	// The display settings, as the screen shows them, in the language they were worded in.
	std::vector<SettingRow> m_display;
	std::string m_displayLanguage;

	// What mods may show, in kilometres an hour.
	Ui::Amount m_shownSpeed;
	Drill m_drill;
	Ui::Published *m_pPublished{nullptr};
	const Ui::UiSystem *m_pUi{nullptr};
	Ui::DataModel *m_pSettings{nullptr};

	// What the render test, or the console's drive, drives with, over the keys: none until its piloting
	// stage.
	std::optional<Physics::FlightControls> m_smokeControls;
};
} // namespace Jettison::Sample
