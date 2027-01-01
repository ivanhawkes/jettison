#pragma once

#include <entt/entt.hpp>
#include <glm/vec3.hpp>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <jettison/physics/Components.h>
#include <jettison/physics/Layer.h>
#include <jettison/physics/Shape.h>
#include <jettison/sim/Controller.h>
#include <jettison/sim/SimWorld.h>
#include <jettison/sim/Snapshot.h>

namespace Jettison::Sim
{
class DefinitionRegistry;
}

namespace Jettison::Physics
{
class SnapshotPicker;

namespace Detail
{
class Pieces;
struct ShapeEntry;
} // namespace Detail

// The capacities a frame's physics is made with unless a game sets its own (J07): four times the
// most the engine's own scenes used of each, rounded up to a power of two. Those peaks, over the
// suites, the belt benchmark and Manifest's worlds: 2,000 bodies (the belt benchmark), 8,051 body
// pairs and 3,425 contact constraints (the physics suite's heap of 1,000 bodies). A game whose
// frames are small sets less: each frame's world costs memory by its capacities (docs/physics.md,
// "Capacities").
inline constexpr std::uint32_t kDefaultMaxBodies = 8192;
inline constexpr std::uint32_t kDefaultMaxBodyPairs = 32768;
inline constexpr std::uint32_t kDefaultMaxContactConstraints = 16384;

// Jolt's capacities for one frame's bodies (Sim::InFrame), fixed when that frame's physics is made.
struct PhysicsSettings
{
	std::uint32_t maxBodies{kDefaultMaxBodies};
	std::uint32_t maxBodyPairs{kDefaultMaxBodyPairs};
	std::uint32_t maxContactConstraints{kDefaultMaxContactConstraints};

	// Threads Jolt steps on beside the one that steps the world, which takes its jobs too; none, the
	// default, steps on that thread alone. Jolt's step is the same, to the state hash, on any number
	// (docs/physics.md, "Determinism and saves"), but for a step that outgrows the capacities above,
	// which pairs Jolt keeps then depending on which thread reached them first. At most
	// kMaxPhysicsThreads.
	std::uint32_t threads{0};

	// The fastest a body moves in its frame, at most kSpeedOfLight. Jolt's default, 500 m/s, is far
	// below the 7.7 km/s a game's platform may go at, and a kinematic body following one would be
	// held to it.
	float maxLinearVelocity{1.0e5f};
};

// The most threads a physics world steps on beside its own (PhysicsSettings::threads): more than a
// machine has cores only adds waiting.
inline constexpr std::uint32_t kMaxPhysicsThreads = 256;

// The most a world's speed limit may be: light's speed, in metres a second. Nothing in physics goes
// faster; a game crosses greater distances by means of its own that do not step bodies, and at it a
// body takes weeks to pass the 1e15 m Jolt's broad phase holds.
inline constexpr float kSpeedOfLight = 299'792'458.0f;

// Two bodies beginning or ending to touch (PhysicsWorld::Contacts), or a body and a sensor beginning
// or ending to overlap.
enum class ContactPhase : std::uint8_t
{
	Began,
	Ended
};

// What one step changed about two bodies' contact. The pair is in entity order, first below second.
// A beginning says where they met and how hard: the point in the frame, the normal from the
// first towards the second, and the speed they closed at along it as they met, before physics
// pushed them apart, which is what an impact's sound or damage is judged by. An end carries none of
// it. Registered with Reflect, every field Saved, by RegisterTypes.
struct ContactEvent
{
	ContactPhase phase{ContactPhase::Began};
	entt::entity first{entt::null};
	entt::entity second{entt::null};

	// One of them is a sensor, so nothing was pushed.
	bool sensor{false};
	glm::dvec3 point{0.0};
	glm::vec3 normal{0.0f};
	float speed{0.0f};

	bool operator==(const ContactEvent &) const = default;
};

// What a cast found: the entity, how far along the cast in metres, and where, in the frame,
// with the surface's normal there, facing back along the cast; and the part of a compound shape it
// hit, by its index in the definition's parts (ShapeDefinition::parts), which is 0 for a shape that
// is not one; and which of a height field's surfaces the square it hit is of (HeightField::surfaces), 0
// for any other. SurfaceOf (Shape.h) names what those two are of.
struct CastHit
{
	entt::entity entity{entt::null};
	double distance{0.0};
	glm::dvec3 point{0.0};
	glm::vec3 normal{0.0f};
	std::uint32_t part{0};
	std::uint32_t surface{0};
};

// What a cast may hit, and when it is cast.
struct CastOptions
{
	// The caster's own body, which a ray from inside it would otherwise hit at once.
	entt::entity ignore{entt::null};

	// Sensors are left out unless they are asked for: a ray picking a platform hits its shape, not the
	// docking zone before it.
	bool sensors{false};

	// The simulation time to place each frame at, rather than where the last step left it, with its
	// bodies where they are in it. Presentation shows the world between the last two steps
	// (Sim::Stepper), and a platform's frame may move 500 m a step, so a ray drawn from
	// what is shown is cast at the time shown, or it misses the platform by the distance between them.
	// A local frame whose body has gone is where the last step left it.
	std::optional<double> framesAt{};

	// The layer the cast is cast as (LayerDefinition): it hits only what a moving body of that layer
	// would meet. None hits every layer.
	std::optional<std::string> layer{};

	// The local frame searched (LocalFrame): only its bodies, or with an empty name those of the
	// frame's own. None searches every one.
	std::optional<std::string> localFrame{};

	// The group the cast is cast as (Body::group): the group's bodies are left out, as a body of it
	// would pass through them. None leaves none out.
	std::optional<std::uint32_t> group{};
};

// The command that picks what is under the mouse (docs/physics.md): a ray, drawn by
// presentation from what it shows, cast against physics as the step applying it begins and answered
// with a Picked event, so presentation never reads the simulation's state. The request is the
// caller's, handed back in the answer with its sender, so each player's presentation takes its own
// answers. Registered with Reflect, every field Saved, by RegisterTypes.
struct Pick
{
	Sim::Controller sender;
	std::uint64_t request{0};

	// The frame cast in (Sim::InFrame).
	std::uint64_t frame{0};
	glm::dvec3 origin{0.0};
	glm::dvec3 direction{0.0, 0.0, -1.0};
	double maxDistance{0.0};

	// The simulation time the ray was drawn at (CastOptions::framesAt).
	double time{0.0};
	entt::entity ignore{entt::null};
};

// The answer to a Pick, raised as a Sim::EventQueue event: what the ray hit first, or a null entity
// for nothing, as there is for a ray of no direction or no length. Registered with Reflect, every
// field Saved, by RegisterTypes.
struct Picked
{
	Sim::Controller sender;
	std::uint64_t request{0};
	entt::entity entity{entt::null};
	double distance{0.0};
	glm::dvec3 point{0.0};
	glm::vec3 normal{0.0f};
};

// What a frame holds besides its bodies (PhysicsWorld::DefineFrame): the bodies of the game's that
// rails and local frames name (OnRails, LocalFrame), each where the game's rules put it at a time, and
// the frame's gravity. A definition, not state: neither saved nor hashed, so it gives the same answer
// for the same time in every run. Called on the simulation's thread, during a step and from the
// queries that take a frame.
class FrameModel
{
  public:
	virtual ~FrameModel() = default;

	// Whether the frame has a body of that name.
	virtual bool HasBody(std::string_view body) const = 0;

	// Where the body is at a time, in the frame, and how it is turned. Only asked of a body the frame
	// has (HasBody).
	virtual Sim::Transform BodyAt(std::string_view body, double simSeconds) const = 0;

	// The acceleration gravity gives at a time, in metres a second squared, at each position in the
	// frame: what a step adds to each dynamic body, at where the body is as the step begins. Asked
	// once a step; none, an empty function, for a frame without gravity, as it is unless overridden.
	virtual std::function<glm::dvec3(const glm::dvec3 &)> GravityAt(double simSeconds) const;
};

// The shape of a piece (PhysicsWorld::DefinePiece), by its name: such as its collision file
// (ReadCollisionFile). A definition, as a shape is: the same in every run, however late. Called from
// any thread, and from several at once. Throws for one that cannot be read.
using PieceReader = std::function<ShapeDefinition(const std::string &name)>;

// Something else read with a piece, by its name, such as where one may walk on it: called as a
// PieceReader is, once the shape is read. Null for a piece with none.
using PieceCompanion = std::function<std::shared_ptr<const void>(const std::string &name)>;

// How long before a keeper moving as it is comes near a piece that is read beside the step, in seconds:
// the slowest read of a cluster from a disk at rest, and room.
inline constexpr double kReadAheadSeconds = 2.0;

// What has been read of a world's pieces. Not state: it depends on the disk.
struct PieceReads
{
	// The pieces whose shapes are in memory.
	std::size_t loaded{0};

	// Those a step has waited for since the world was made, but for what the first to hold any did:
	// each is logged, and there are none in a run that is never held up.
	std::uint64_t late{0};
};

// Jolt in double precision, stepped inside the simulation's fixed step (docs/architecture.md,
// "Simulation and presentation"). Its state is the simulation's: the world owns it as a service
// (Sim::WorldService), a save holds its bodies and their contacts, and a world loaded from a save
// steps on exactly as the one saved did. Jolt's types stay inside this module; the engine sees
// bodies as entities with a Body, a Sim::Transform and a Sim::InFrame (Components.h).
//
// Each frame with bodies (Sim::InFrame), and each local frame in it (LocalFrame), is a Jolt world of
// its own, made when the first body enters it and gone when the last leaves: two frames' bodies at
// the same coordinates are nowhere near each other, and in a local frame Jolt's coordinates are
// metres from the frame's body and its velocities relative to the body's motion, which keeps Jolt's
// floats and its sweeps on the small numbers that separate a vehicle from a platform. A body that
// changes frame or local frame is made again in the other's.
//
// What moves a frame's named bodies, and what pulls in it, is the game's (FrameModel, DefineFrame),
// its start-up as shapes are: what puts an entity on rails (OnRails) and carries a local frame, and
// the frame's gravity, which moves only dynamic bodies. A frame with no model has no rails, no local
// frames and no gravity. Rails a frame's model moves stay on them under its gravity, so a vehicle
// beside a platform the model carries falls with it rather than away from it.
//
// One fixed step, as the simulation system "physics" (kSystemName), after the flight model
// ("flight", Flight.h), which a game's systems order themselves against with `after`:
//   0. The models of the frames defined while the world runs are made as the registry has them
//      (MakeFrames), before anything is placed in them.
//   1. Entities on rails are put where their bodies are at the time the step ends.
//   2. Bodies are made for entities that gained what makes one, and removed for those that lost it
//      or whose Body changed, which are made again. Every entity on rails and every body to be made
//      is checked first, and a step that cannot place or make one throws std::invalid_argument
//      naming the entity before it changes anything (SimWorld::Step says what a throwing step
//      leaves). A kinematic body on rails is made where its body was as the step began, so the
//      step moves it with its orbit's velocity from the first.
//   3. What the game wrote is applied: a static or dynamic body whose Transform was written is
//      placed there, a dynamic body whose Velocity was written takes it, and every kinematic body
//      is moved towards its Transform over the step; in a world with nothing dynamic or walking it is
//      put there instead, at rest and asleep, its Velocity what the move implies, so its state is its
//      place alone (docs/simulation.md, "Quiet steps and fast-forward"). Then each dynamic body in a
//      defined frame gains what its frame's gravity gives it over the step, from where the bodies are
//      as the step begins, but for one asleep on another body (Asleep), and each character is walked
//      over the step (Character.h), its body put where it walks to and its Transform, Velocity and
//      CharacterState written.
//   4. Each frame's worlds step, in identifier order, each step shared out over the threads the
//      settings give Jolt (PhysicsSettings::threads), to the same result on any number.
//   5. Each moving body's Velocity, and each dynamic body's Transform, are written from it.
//   6. The contacts the step began and ended are what Contacts() returns until the next.
// Bodies are visited in entity order throughout, so the same state and commands give the same
// calls into Jolt, and with Jolt built CROSS_PLATFORM_DETERMINISTIC, the same results in every
// build.
//
// Contacts are the simulation's to read (docs/physics.md): a game system ordered
// after "physics" reads the step's, and one before it reads the last step's, which a save holds,
// so a world loaded from it hands the same contacts to the same systems. Two bodies touch while
// Jolt has a contact between them, which begins a couple of centimetres before they meet, as
// Jolt's speculative contacts do; a body touches a sensor while it overlaps it. A body asleep on
// another, or on a static body, still touches it, though Jolt drops a sleeping body's contacts.
// A body removed, or made again (a change of Body, frame or local frame), ends every contact it had in
// the step that removes it, and one made again begins its own afresh.
class PhysicsWorld final : public Sim::WorldService
{
  public:
	static constexpr std::string_view kSystemName = "physics";
	static constexpr std::string_view kServiceName = "physics";

	// Makes a physics world and gives it to the simulation world, which owns it from then on:
	// registers Body, Velocity, OnRails, LocalFrame, Handling and FlightControls as components, the
	// SetFlightControls and Pick commands, the service, and the "flight" and "physics" systems, and
	// shows Thrust (Flight.h) in the snapshots. The game registers Sim::Transform and Sim::InFrame
	// itself, as it always does. Throws std::logic_error as SimWorld's registrations do, for one
	// already made.
	static PhysicsWorld &Attach(Sim::SimWorld &world, const PhysicsSettings &settings = {});

	~PhysicsWorld() override;

	// Lets the world have characters (BodyKind::Character, Character.h): registers Character,
	// CharacterControls and CharacterState as components, shows CharacterState and CharacterGround in
	// the snapshots, and registers the SetCharacterControls command, on the world this physics is
	// attached to. A world that does not save no character state, so it saves and hashes as it did
	// before characters existed, and a character in it cannot be made. Throws std::logic_error the
	// second time, and as SimWorld's registrations do.
	void AttachCharacters(Sim::SimWorld &world);

	// Lets the world have joints (Joint.h): registers Joint and JointDrive as components, and the
	// DriveJoint command, on the world this physics is attached to, and saves what Jolt keeps of each
	// from step to step. A world that does not saves and hashes as it did before joints existed, and no
	// Joint in it is read. Throws std::logic_error the second time, once a body is made, and as
	// SimWorld's registrations do.
	void AttachJoints(Sim::SimWorld &world);

	// Lets the world have pieces (DefinePiece), of shapes the reader gives: registers Piece as a
	// component, on the world this physics is attached to. A world that does not saves and hashes as it
	// did before there were any. Throws std::invalid_argument for no reader, and std::logic_error the
	// second time and as SimWorld's registrations do.
	void AttachPieces(Sim::SimWorld &world, PieceReader read);

	// Has something of the caller's read with each piece, and kept with it: by which number to ask for
	// it. Before any piece is read. Throws std::invalid_argument for no companion, and std::logic_error
	// before AttachPieces.
	std::size_t ReadWithPieces(PieceCompanion companion);

	// What was read with the piece, which is read as a step reads one if it is not here. Null for a
	// name that is no piece's.
	std::shared_ptr<const void> ReadWith(std::string_view piece, std::size_t companion) const;

	// Reads a piece again whose file has changed, between steps, as a development build does
	// (PieceWatch).
	// Its bodies are made anew by the next step, and what moves over it is put as much higher or lower
	// as the ground under it is. The world is then one that cannot be replayed
	// (Sim::SimWorld::Replayable). False, and nothing done, where the piece is not here. Throws
	// std::runtime_error naming one that cannot be read, which stays as it was.
	bool RereadPiece(Sim::SimWorld &world, std::string_view name);

	// A piece of a world too large to hold whole (docs/streaming-a-world.md): a shape static bodies can
	// name as any other, by its box in their axes, and read by that name only as a body is made of it.
	// Its entity has a Body from the start, and a Piece, by which physics makes the body only while it
	// is held; its shape is let go with its body. A step that makes one waits for the reader, and one
	// that cannot be read throws std::runtime_error naming it, before physics changes anything. So does
	// whatever asks after more than its box: a cast against it, or its definition, which is without its
	// points, triangles and heights. Throws std::invalid_argument for a name already defined and a box
	// that is not one, and std::logic_error before AttachPieces. Definitions are the game's start-up,
	// as shapes are.
	void DefinePiece(std::string name, const glm::vec3 &least, const glm::vec3 &greatest);

	// Has the pieces held by keepers (Keepers.h), rather than by the game: registers Keeper and Stopped
	// as components, and the system "keepers", on the world this physics is attached to, after
	// AttachPieces. A world that does not saves and hashes as it did. Pieces a keeper will be near in
	// readAhead seconds at its speed are read on a thread of their own, and those just let go stay in
	// memory as far; with none, every piece is read by the step that holds it. The state is the same
	// whatever it is. Throws std::invalid_argument for one that is not a time, and std::logic_error the
	// second time, before AttachPieces, and as SimWorld's registrations do.
	void AttachKeepers(Sim::SimWorld &world, double readAhead = kReadAheadSeconds);

	// Reads what the keepers will hold at the next step, and waits for it, so that a world just made is
	// entered with no step that does: as it loads, before it is shown. Changes no state, and does
	// nothing in a world with no keeper. Throws std::runtime_error naming a piece that cannot be read.
	void ReadKept(Sim::SimWorld &world);

	// Has the pieces within that distance of a place read beside the steps, for a keeper that is to be
	// put there at once, and says whether they are in, so no step will wait: asked each frame, between
	// steps, by whoever holds a fade until then. They stay in memory until a keeper holds them, or
	// another place is expected. Changes no state, and nobody need ask: the step waits then. One that
	// cannot be read is not waited for here, and is the step's to refuse. Throws std::invalid_argument
	// for no place or distance, and std::logic_error before AttachPieces.
	bool ExpectKeeper(
	    const Sim::SimWorld &world, std::uint64_t frame, const glm::dvec3 &position, double near);

	PieceReads Reads() const;

	// A shape bodies can name. Built here, so a shape Jolt refuses throws std::invalid_argument
	// naming it, as does a name already defined. Definitions are the game's start-up, the same
	// every run: a save names shapes, and a world it is loaded into has to define them.
	void DefineShape(std::string name, const ShapeDefinition &shape);

	// Every ShapeDefinition the registry has loaded, under its definition name.
	void DefineShapes(const Sim::DefinitionRegistry &definitions);

	bool HasShape(std::string_view name) const;

	// The definition a shape was defined by, or null for a name not defined: a definition
	// and not the step's state.
	const ShapeDefinition *FindShapeDefinition(std::string_view name) const;

	// The radius of the smallest sphere about the body's origin holding the shape: a box's half
	// diagonal, a mesh's farthest vertex; for a shape offset in its body, or a compound's parts, the
	// radius about its own centre plus the offset's length, which holds it if not always closely.
	// What steering keeps clear of a body. A piece's is its box's. Throws
	// std::invalid_argument for a shape that is not defined.
	double ShapeRadius(std::string_view name) const;

	// The defined shape's box in its body's axes, its least corner and then its greatest: how high a
	// character's middle is over its feet, or what of a floor a door shuts. Throws as ShapeRadius does.
	std::pair<glm::vec3, glm::vec3> ShapeBounds(std::string_view name) const;

	// The largest ShapeRadius of any shape defined: how far beyond a point a body's shape can reach,
	// which a query for what is near widens itself by. None while no shape is defined.
	double LargestShapeRadius() const;

	// The game's collision layers, by name, all at once, since each names those it meets: before any
	// body is made, as every world's collisions are set up from them. A body's layer and a cast's
	// have to be one of them. Throws std::invalid_argument for a layer of no name or one meeting a
	// layer not among them, and std::logic_error once layers are defined or a body is made. Definitions
	// are the game's start-up, the same every run: a save names layers, as it names shapes.
	void DefineLayers(const LayerDefinitions &layers);

	// Every LayerDefinition the registry has loaded, under its definition name.
	void DefineLayers(const Sim::DefinitionRegistry &definitions);

	// The layers as they were defined, none before: definitions and not the step's state, what a
	// picker over the snapshots and steering decide what meets what by (LayersMeet).
	const LayerDefinitions &Layers() const;

	// The model of the frame of that identifier (Sim::InFrame). Throws std::invalid_argument for no
	// model, or a frame already defined.
	void DefineFrame(std::uint64_t frame, std::unique_ptr<const FrameModel> model);

	// What makes the model of a frame defined while the world runs (RunTimeFrame), given the registry
	// and the entity holding it: from the game's components there, which the world saves. A definition,
	// as a model is: the same state makes a model with the same answers in every run, and one made
	// again at a later revision places the bodies the earlier one had where it did, or what rides them
	// is carried at once to where they are now. Throws std::invalid_argument for state it makes no
	// model of.
	using FrameMaker = std::function<std::unique_ptr<const FrameModel>(
	    const entt::registry &registry, entt::entity holder)>;

	// Lets the world define frames while it runs: registers RunTimeFrame as a component, on the world
	// this physics is attached to, and the game's maker. A world that does not saves and hashes as it
	// did before. As each step begins physics (MakeFrames), and as a save is loaded, each
	// RunTimeFrame's model is made in entity order, unless the one in use was made from that entity at
	// that revision, and a frame no entity holds any longer loses its model. Throws
	// std::invalid_argument for no maker, and std::logic_error the second time and as SimWorld's
	// registrations do.
	void AttachRunTimeFrames(Sim::SimWorld &world, FrameMaker maker);

	// Makes the models of the frames defined while the world runs as the registry has them now, as each
	// step does as physics begins it: what a command publishing a frame or its places calls, so the
	// systems before physics in its step, and the queries after it, find them. Throws
	// std::invalid_argument, having changed nothing, for a RunTimeFrame of no frame (Sim::kNoFrame), a
	// frame two entities hold, and a model the maker refuses or makes as nothing; a step throws so too.
	void MakeFrames(const entt::registry &registry);

	// Whether the frame has a model, defined or made (RunTimeFrame). While the world loads a save, this
	// and the queries below that take a frame's model (Gravity, FrameOrigin, RailsPlace, RailsVelocity)
	// answer by the models the save makes, from Prepare until it is taken or refused: a load check
	// (Sim::SimWorld::AddLoadCheck) finds the frames the world will have, asking as a step does.
	bool HasFrame(std::uint64_t frame) const;

	// The acceleration the defined frame's gravity gives a body at a position at a time, in metres a
	// second squared (FrameModel::GravityAt). None in a frame that is not defined or has no gravity.
	glm::dvec3 Gravity(std::uint64_t frame, const glm::dvec3 &position, double simSeconds) const;

	// Where a local frame (LocalFrame) is at a time, in the frame: its body's position, or none for
	// the frame's own (an empty name). A point a vehicle is flown to in its local frame is this far
	// from the frame's. Throws std::invalid_argument for a local frame a body could not be in.
	glm::dvec3 FrameOrigin(std::uint64_t frame, std::string_view local, double simSeconds) const;

	// The simulation seconds every entity on rails and every body is placed for: the end of the last
	// step or skip, so a step's systems after physics see a step on from the clock's Now and those
	// before it see Now. None before the first after this is made or loaded, when they are placed for
	// Now. What measures a Transform against a body's place, as its frame's model gives it, evaluates
	// the body at this time.
	std::optional<double> PlacedAt() const;

	// Where an entity on those rails in the defined frame is at a time, as each step puts it: what a
	// game places an entity at before the first step that moves it, so nothing reads it elsewhere in
	// between. Throws std::invalid_argument for a frame not defined or a body it does not have.
	Sim::Transform RailsPlace(std::uint64_t frame, const OnRails &rails, double simSeconds) const;

	// The velocity of a place on those rails relative to a local frame of the frame (LocalFrame, empty
	// for the frame's own) over the step that begins at a time: from where the rails have it then to
	// where at the step's end, as a kinematic body on them is given its Velocity. So a vehicle can be
	// flown onto a berth on a turning deck, and let go from it, moving as it does: a place away from
	// the middle of a body that turns moves across, though the body's local frame does not turn. Throws
	// std::invalid_argument as RailsPlace and FrameOrigin do.
	Velocity RailsVelocity(
	    std::uint64_t frame, const OnRails &rails, std::string_view local, double simSeconds,
	    double fixedStep) const;

	std::size_t BodyCount() const;

	std::size_t BodyCount(std::uint64_t frame) const;

	// The local frames of a frame that have bodies, its own among them: each is a Jolt world
	// (LocalFrame).
	std::size_t FrameCount(std::uint64_t frame) const;

	// The frames that have bodies, in identifier order.
	std::vector<std::uint64_t> Frames() const;

	// The contacts the last step began and ended, in order of pair, and for one pair an end before
	// a beginning (a body made again).
	const std::vector<ContactEvent> &Contacts() const;

	// Whether the entity's body sleeps: a moving body still for half a second is no longer stepped
	// until something meets or moves it, what it rests against is moved or removed, or the pull it came
	// to rest under changes. A static body, and an entity with none, is not asleep.
	bool Asleep(entt::entity entity) const;

	// What touches the entity's body now, in entity order: none for an entity with no body.
	std::vector<entt::entity> Touching(entt::entity entity) const;

	// The first body a ray from the origin meets within the distance, across every local frame of
	// the frame, as the last step left them. A ray from inside a convex body hits it at once, and one
	// from inside a mesh, which has no inside, passes out through it. Throws std::invalid_argument
	// for a direction of no length or a distance that is not positive and finite.
	std::optional<CastHit> CastRay(
	    std::uint64_t frame, const glm::dvec3 &origin, const glm::dvec3 &direction, double maxDistance,
	    const CastOptions &options = {}) const;

	// What a cast since the last step met is of (Physics::SurfaceOf), by the body as that step left it:
	// the entity may have another shape since, or be gone. Empty for a shape that says nothing of it.
	std::string_view SurfaceOf(const CastHit &hit) const;

	// The first body the shape meets swept from where it starts along the direction, within the
	// distance: whether a vehicle fits through a gap, or how far it can go before it meets the
	// platform. A shape that starts overlapping a body meets it at once. Throws std::invalid_argument
	// as CastRay does, and for a shape that is not defined.
	std::optional<CastHit> CastShape(
	    std::uint64_t frame, std::string_view shape, const Sim::Transform &start,
	    const glm::dvec3 &direction, double maxDistance, const CastOptions &options = {}) const;

	// Every body a ray from the origin meets within the distance, across every local frame of the
	// frame, each once at its nearest hit, nearest first and a tie by entity: the first is what
	// CastRay returns. What AI and triggers ask for "everything along this ray". Throws
	// std::invalid_argument as CastRay does.
	std::vector<CastHit> CastRayAll(
	    std::uint64_t frame, const glm::dvec3 &origin, const glm::dvec3 &direction, double maxDistance,
	    const CastOptions &options = {}) const;

	// Every body the shape meets swept as CastShape sweeps it, each once at its first contact,
	// nearest first and a tie by entity. Throws std::invalid_argument as CastShape does.
	std::vector<CastHit> CastShapeAll(
	    std::uint64_t frame, std::string_view shape, const Sim::Transform &start,
	    const glm::dvec3 &direction, double maxDistance, const CastOptions &options = {}) const;

	// The first point of the defined shape a ray from the origin meets within the distance, in the
	// shape's own axes and metres, as a body of it at the origin unturned has it, with no body of it
	// in a world: where a docked vehicle's clamps meet its side (docs/docks.md, "Where the clamps
	// grip"). The hit's entity is null. A ray from inside a convex part meets it at once, and one
	// from inside a mesh passes out through it. Throws std::invalid_argument as CastRay does, and for
	// a shape that is not defined.
	std::optional<CastHit> CastRayOnShape(
	    std::string_view shape, const glm::dvec3 &origin, const glm::dvec3 &direction,
	    double maxDistance) const;

	// Every body the defined shape, placed there, overlaps, across every local frame of the frame,
	// each once in entity order: what is in a trigger's volume. Throws std::invalid_argument for a
	// shape that is not defined or is a mesh (or a compound with one), which Jolt does not collide as
	// the moving shape, and for a position that is not finite.
	std::vector<entt::entity> Overlap(
	    std::uint64_t frame, std::string_view shape, const Sim::Transform &at,
	    const CastOptions &options = {}) const;

	// The same for a sphere of the radius about the centre, with no shape defined for it. Throws
	// std::invalid_argument for a radius that is not positive and finite, or a centre that is not.
	std::vector<entt::entity> OverlapSphere(
	    std::uint64_t frame, const glm::dvec3 &centre, double radius,
	    const CastOptions &options = {}) const;

	// Every frame's bodies, each with what it was made from, where it was last placed, its velocity
	// and whether it sleeps; and the contacts as the engine sees them, what touches and what the last
	// step began and ended. Not Jolt's own state, which Jolt reads unchecked (docs/physics.md).
	void Save(Serialise::BinaryWriter &writer) const override;

	// Makes each body again from its record, where it was placed, moving as it was, and asleep if it
	// was: the world steps on, but not to the same bits as the one saved, without the contacts Jolt
	// warm-starts each step from, and with each awake body's time at rest begun again
	// (docs/physics.md). What touches is kept, and the contacts Jolt finds again in the first step
	// begin nothing. A record Jolt would assert on is refused, and so is a local frame's world that is
	// not where its rails put it at the save's time, and a character's components (Character.h) it
	// could not walk by. A character walks on from its record as the one saved did.
	std::any Prepare(
	    Serialise::BinaryReader &reader, const entt::registry &loaded,
	    std::span<const entt::meta_any> queued, double simSeconds) const override;

	void Commit(std::any &prepared) noexcept override;

	// Makes the frames and puts the rails, the local frames and the bodies riding in them where the
	// time has them, as a skip does, rather than have the next step sweep them there, which would throw
	// every body in a moving frame by as far as the frame went. Throws as MakeFrames does.
	void StartAt(Sim::SimWorld &world, double simSeconds) override;

  private:
	struct Impl;

	// Casts against the shapes built here rather than building its own (Built).
	friend class SnapshotPicker;

	// A shape as it is here, or null for a name not defined and for a piece that is not loaded, which
	// this does not read. From any thread, once the world has started: a piece may go as the world
	// steps, and what this gives lives for as long as it is held.
	std::shared_ptr<const Detail::ShapeEntry> Built(std::string_view name) const;

	bool IsPiece(std::string_view name) const;

	// Null before AttachPieces.
	Detail::Pieces *AllPieces();

	// What touches what, sensors aside, and what is joined to what, whose first may be null, the world.
	std::vector<std::pair<entt::entity, entt::entity>> Meetings() const;

	explicit PhysicsWorld(const PhysicsSettings &settings);

	// The step from simSeconds to stepEnd, fixedStep long to the last bit of the two.
	void Step(entt::registry &registry, double simSeconds, double stepEnd, double fixedStep);

	// The step physics has to run in next (Sim::Quiet): the one about to begin, unless it has rested
	// for two (nothing dynamic, nothing awake, no body made or removed) and the registry asks for no
	// body to be made, removed or placed, every kinematic one being on rails and every body on rails
	// where its rails put it now (a system after physics may have changed them). Then never: steps
	// pass it by until something dynamic is in a world.
	std::uint64_t QuietFrom(const entt::registry &registry, std::uint64_t step, double now) const;

	// Puts what the steps passed over would have left (Sim::Quiet): each entity on rails where its
	// body is at now, each kinematic body there in Jolt with the velocity its last step's motion
	// implies, and each local frame where its body is, moving as over that step, which began at
	// lastBegan. What its frame has no place for stays, for the next step to refuse.
	void Skip(entt::registry &registry, double lastBegan, double now, double fixedStep);

	std::unique_ptr<Impl> m_pImpl;
};

// The engine's own world, in the order the shell composes it (Sim::Transform, Sim::InFrame, the
// physics world, Sim::ControlledBy): a game whose saves the shell's world reads composes it so, since
// a save holds components in their registration order. Returns the physics world, as Attach does.
PhysicsWorld &ComposePhysicalWorld(Sim::SimWorld &world, const PhysicsSettings &settings = {});
} // namespace Jettison::Physics
