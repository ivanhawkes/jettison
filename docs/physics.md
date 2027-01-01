# Physics

Physics moves bodies, makes them collide, and answers questions about where they are. It is
[Jolt Physics](https://github.com/jrouwe/JoltPhysics) in double precision, stepped inside the
simulation's [fixed step](glossary.md#fixed-step). Its state is part of the
[simulation](glossary.md#simulation): a [save](glossary.md#save) holds it, the world's hash covers
it, and a world loaded from a save steps on from where the saved one was, within the bounds
[its saves](#determinism-and-saves) keep. A game
sees bodies as [entities](glossary.md#entity) with components. It never sees a Jolt type.

The module also holds the flight model, which turns a pilot's demands into velocity before each
physics step. It suits anything driven by thrust-like accelerations: the ground sample flies a
lander with it. Its rover and its truck are [vehicles on wheels](#vehicles-on-wheels), the module's too.

## Concepts

### Bodies

A body is an entity with three [components](glossary.md#component):

| Component | Holds |
| --- | --- |
| `Physics::Body` | Its kind, its shape by name, mass, friction, restitution, damping, two flags (`continuous` and `sensor`), and optionally its [layer and group](#layers-and-groups) |
| `Sim::Transform` | Its position (double precision) and orientation in its frame |
| `Sim::InFrame` | The [frame](glossary.md#frame-coordinates) it is in. An entity in no frame (`Sim::kNoFrame`, one passing through a [portal](glossary.md#portal)) has no body |

Physics adds a fourth, `Physics::Velocity`, to every moving body that lacks one: metres and radians
a second, relative to the body's [local frame](#frames-and-local-frames).

The kind says what moves the body:

| `BodyKind` | Moved by | Typical use |
| --- | --- | --- |
| `Static` | Nothing. The game moves it only by writing its `Transform` again | Ground, walls |
| `Kinematic` | The game or its rails, through its `Transform`. Physics moves it there over the step, so it pushes what it meets | A lift, a platform on its orbit |
| `Dynamic` | Physics, which writes its `Transform` and `Velocity` after every step | Crates, vehicles |
| `Character` | Physics, walking it as its controls ask, carried by what it stands on ([characters](#characters)) | People |

Physics reads `Body` when it makes the body; changing any field makes it again at the next step,
keeping its velocity. The fields are floats, as Jolt keeps them; only positions are double.

- **Continuous.** A dynamic body marked `continuous` is swept along its motion each step instead
  of placed at its end, so it cannot pass through a thin panel between two steps. It costs a cast a
  step: use it for piloted vehicles, not cargo. Jolt can sweep only a shape with an inside all
  through, so every collision hull of a continuous vehicle needs thickness: one flat part, such as a
  panel, and the body cannot be made.
- **Sensor.** A body marked `sensor` meets and pushes nothing. It reports the dynamic bodies that
  enter and leave it as [contacts](#contacts). It never sleeps, so it still sees a vehicle come to
  rest inside it. It is placed, not swept, so it does not see a body that crosses it entirely
  between two steps. A sensor cannot also be continuous.

### Layers and groups

What may touch what is the game's. A **layer** is a `Physics::LayerDefinition` (`physics/Layer.h`)
naming the layers it meets; a body is in one by its `Body::layer`. Two layers meet if either names
the other, and a layer meets itself only if it names itself. A body in no layer meets every body, as
every body does when a game names no layers, so a game's layers narrow only what its own layered
bodies meet, and what an engine module makes in none (a dock's platform) is met by all of them. A
**group** (`Body::group`) is a number of the game's choosing: bodies of one group never meet one
another, whatever their layers, as a vehicle and the parts it carries should not. A group is any
number but the largest, which Jolt keeps for none.

Bodies of two layers that do not meet, or of one group, pass through each other: no push, no
contact, and a sensor does not report them. Static bodies still never meet each other. Changing a
body's layer or group makes it again at the next step, as any change to its `Body` does.

Layers are definitions: the registry type `Physics.Layer`, one file a layer, its
name the definition's. The game defines them all at once, before any body is made
(`PhysicsWorld::DefineLayers`, from a map in code or from the registry), since each world's
collision tables are made from them; a second definition, or one after a body, throws
`std::logic_error`, and a layer meeting one not defined throws `std::invalid_argument`. A body in a
layer not defined cannot be made, and a save naming one is refused, as one naming an unknown shape
is. A body in no layer and no group saves no field for either, so a world whose game names none
saves and hashes as it did before layers existed. A file of the suite's layer test:

```yaml
version: 1
meets: [ship]
```

A cast or an overlap is cast as a layer with `CastOptions::layer`: it hits only what a moving body
of that layer would meet, and with none, everything ([casts and picking](#casts-and-picking)). A
snapshot pick is cast as one with `PickOptions::layer`, by the same rule, read from the definitions
(`PhysicsWorld::Layers`, or the picker's own); `Physics::LayersMeet` is the rule over the
definitions. Steering leaves out of a vehicle's clearance what it would pass through, a body its
layer does not meet or one of its group ([AI](ai.md#steering)). A layer with `steeredRound: false`
is one steering does not go round at all, for a floor or a tile of ground, which the sphere holding
its shape does not stand for; its bodies collide as any others do.

### Shapes

A shape is a `Physics::ShapeDefinition` (`physics/Shape.h`), in metres, in the body's own
axes. Its kind is one of:

| `ShapeKind` | Fields read |
| --- | --- |
| `Box` | `halfExtents` |
| `Sphere` | `radius` |
| `Capsule`, `Cylinder` | `radius`, `halfHeight` (along Y; a capsule's excludes its caps) |
| `ConvexHull` | `points` |
| `Mesh` | `vertices`, `indices` (counter-clockwise from outside). Static and kinematic bodies only: a mesh has no inside |
| `HeightField` | `heightField`: ground from a square of heights ([below](#height-fields)). Static and kinematic bodies only, as a mesh |
| `Compound` | `parts`: shape definitions of any kind, at least one, each placed in the compound by its own `offset` and `turn`. One with a mesh or a height field among its parts is a mesh |

A shape of any kind sits in its body where its `offset` and `turn` put it, in the body's axes: a
body's origin need not be its shape's centre, as a door's hinge or a wheel's axle is not. With
neither, a shape is built as it always was. A compound is Jolt's `StaticCompoundShape`; its parts
are its own, not shapes defined by name (why is in [decisions](decisions.md#physics)), and a part
may be a compound. `ShapeRadius`, what steering keeps clear of, widens a shape's radius by its
offset's length, which holds it but not always closely.

Shapes are [definitions](glossary.md#definition), not state. The game defines each by name at
start-up, in code (`PhysicsWorld::DefineShape`) or from the
[definition registry](glossary.md#definition-registry) (`DefineShapes`). The registry type is
`Physics.Shape`, so a [mod](glossary.md#mod) can replace a shape. Each is built
into a Jolt shape as it is defined, so a shape Jolt refuses throws there, naming it, as does one
with a size, point or offset that is not finite or reaches past 10^7 m, before Jolt builds it: a
float shape is held to a metre out there, and Jolt's convex builder overflows past it. Bodies and
saves name shapes, so a world a save is loaded into has to define the same ones.

#### Pieces

A world too large to hold whole has its still ground in pieces ([streaming a world](streaming-a-world.md)). A
game that calls `PhysicsWorld::AttachPieces` with a reader may then define a shape by its name and its box alone
(`DefinePiece`), and the reader gives the rest by that name as the first body is made of it. A piece's entity
has its `Body` from the start and a `Physics::Piece` beside it, and physics makes the body only while that says
`held`: state, so the same bodies are made in the same step of every run. The shape is let go with its body.

Which shapes are in memory is never state, and nothing answers by it. A step that makes a body of a piece not
yet read waits for the reader, and one that cannot be read throws naming it before physics changes anything; a
load refuses the save. A piece's `ShapeRadius` and `ShapeBounds` are its box's, read or not. Its
`FindShapeDefinition` has its parts and the names of its surfaces, but no points, triangles or heights, which would be
as much again as Jolt keeps. A `SnapshotPicker` beside the step picks the pieces that are in memory, and
nothing of those let go.

#### Keepers

Which pieces are held is the game's to say, or `PhysicsWorld::AttachKeepers` has it done by **keepers**
(`physics/Keepers.h`): entities with a `Physics::Keeper`, a `near` and a `far` distance in metres. The system `keepers`,
before the flight model, holds a piece once a keeper's body is within `near` of its box, counting what it
travels in a step, and lets it go once none is within `far`. A keeper holds in its own frame alone. With no keeper
nothing is held.

**What would go where no piece is held stops where it is.** A dynamic body or a character that may meet the box of a
piece not held within a step has `Physics::Stopped` put on it, and physics makes its body a static one: what comes
against it is stopped by it, and what lies on it lies there. Everything that touches it or is joined to it stops with
it, so a truck keeps its trailer and its load. A step after every piece they may meet is held they go again
together, at the velocity each had, linear and angular; one that slept sleeps on. But where something else has come to
stand against them meanwhile, they go again from rest, or they would strike it at once. A game may write a stopped
body a `Velocity`, which it then goes again at, and one that puts it elsewhere takes `Stopped` from it. The flight model
and the wheels pass a stopped vehicle by, and a stopped character walks nowhere.

Never stopped are a keeper itself, what is kinematic, and what is on rails or in a [local
frame](#frames-and-local-frames). So **whatever is to move in sight of a player but farther off than `near` is a keeper too**:
traffic on a far road, an AI's vehicle. What one costs is the ground it holds, up to four clusters of 1,024 m where
they meet, 4.6 MB each, unless another keeper holds them already. Its share of the step is small: 64 keepers
over 256 pieces take 0.08 ms, and 1,000 moving bodies among them 0.15 ms more (release, a machine in use).

A stopped body still counts as one: to `maxBodies`, to the step's walk over the bodies, and to a save.

**Files are read ahead of the step, and a step that comes first waits.** A thread of the world's own reads the pieces a
keeper will be near in two seconds at its speed (`kReadAheadSeconds`, or what `AttachKeepers` is given), 50 m at the
least, and builds their shapes; what is let go stays in memory as far past `far`. A step that holds a piece
not yet in memory takes over what the thread has not begun, several side by side over the world's workers, and waits
for the one it has. Late is slow and never different. Each such wait is logged as a warning, with the piece, the
milliseconds and the keeper's speed, and counted in `PhysicsWorld::Reads().late`, which a soak can hold to none; the
pieces first held as a world is entered are not counted.

**A world is entered, or a far place, with no wait shown.** A game calls `PhysicsWorld::ReadKept` as its
world is made, which reads what its keepers will hold and changes no state. A save has read what it holds
by the time `SimWorld::Load` returns. Before a game puts a keeper far off at once, it asks
`PhysicsWorld::ExpectKeeper` with the place each frame, behind a fade, until that says the ground is in. A
game that asks for neither has the step wait, and has the same world.

A piece that cannot be read ahead is tried again as it is needed, and if it still cannot be, the step throws naming it.
The world is then part-way through a step (`SimWorld::PartWay`), from which only a load recovers: the shell ends
the run with the error at its next reach for the world, and `Sim::SaveGame::Of` refuses to make a save of it, so
the last good one stays. A game checks as it starts that every piece's file is there.

**Edited ground,** in a development build: a `Physics::PieceWatch`, asked a few times a second between steps, has a piece
whose file has changed, or the file of what is read with it, read again (`PhysicsWorld::RereadPiece`). The next step makes
its body anew, and what moves in the world is put as much higher or lower as the nearest ground under it now is, so nothing is
buried and a stack stays stacked. What is static keeps its place. A file that cannot be read is logged, and the ground
stays as it was. The run is then one that no recording replays (`SimWorld::Replayable`), and the log says so.

**Another module may have something of its own read with each piece** (`PhysicsWorld::ReadWithPieces`), on the same
thread and kept as long: a [navigation mesh's part](ai.md#navigation-meshes) is.

#### Surfaces

A shape may name its `surface`, the game's own word for what it is of (`metal`, `gravel`), and so may each part of a
compound; a part that names none has its compound's. It is presentation's to read, for what a footstep sounds like
([cues](cues.md#cues)) and what a wall lets through of a sound ([audio](audio.md#through-the-wall)), which has the same names for what a [room](audio.md#what-a-room-is-of) is of: `SnapshotPicker::SurfaceOf` gives a body's by the part and the square a pick hit. Of the step, a
[tyre's grip](#vehicles-on-wheels) alone reads it, and being the
shape's definition it is in no save, snapshot or hash. A baked collision file has none yet, so a body that needs one
is of a shape written as data or code; a mesh has one name for all its triangles.

A height field has a surface a square: `HeightField::surfaces` names them and `squares` has each square's index, a byte, row after row.
A cast gives the index of the square it met (`CastHit::surface`), and `Physics::SurfaceOf` the name, of the
square, or the part, or the shape. A cast meets the bodies as the last step left them, so what is of the step asks
`PhysicsWorld::SurfaceOf` of the hit, by the shape the body had then: the entity may have another since, or be gone. The [cook](terrain.md#the-paint) writes them.

#### Height fields

A `Physics::HeightField` is a square of heights in 16 bits, a `spacing` apart, from its corner of least X
and Z: `samples` a side, row after row along +Z. A height's 0 is `lowest` and its 65535 `highest`
(`HeightOf`, which what draws the ground uses too). Each square is cut from its corner of least X and Z to
the one across. Jolt keeps the heights within a millimetre, relative to each block of four, so ground that is
level is exactly so, and the same in every build.

**Holes** are samples with no ground, by their places in `heights` (`HeightField::holes`): a triangle with a corner on one is not there for a cast, a picker or a body, which falls through. A field
with none is written as it was before there were any.

Fields laid side by side join without a bump. Jolt has the outermost edges of a field push whatever
crosses them, as the corner of a table would, so each is built with a ring of samples round it that have no
ground, and none of its edges pushes, however sharp the ridge: a body on one is pushed by the triangles
either side. A ball still feels the edges between a flat floor's triangles, as on any mesh: one rolling at 8 m/s
hops 16 mm, over a join no more than elsewhere.

### A model's collision shape

A body drawn from a model collides as a shape baked from the model into a file of its own, its
**collision file** (`physics/CollisionFile.h`). Physics is the server's, and a server reads no
model, so the shape cannot be read from the glTF at run time. The file is world content, under
`collision/` (`Host::kWorldDirectories`), so it is in the server's pack and in the digest a client
checks its own against ([files, packs and mods](files-and-mods.md#the-servers-world-content)), and
the client and the server collide with the same bytes. A model's is by convention at its path with
`collision/` for `models/` and `.collision` for its extension (`models/rover.glb`'s at
`collision/rover.collision`); what uses one names its path, as a dock's vehicle does
([docks](docks.md)).

The shape is a `Compound` whose parts are each a `ConvexHull`, a `Mesh` or, for a
[terrain's](terrain.md#the-files) cluster, a `HeightField`, in the model's axes and metres, written by the binary archive as a `Physics.Shape` of version 1 (`kCollisionFileVersion`),
so the same shape is the same bytes. `ReadCollisionFile` reads one through the file system and
refuses one of another kind or version, naming the path, and the game defines it as it defines any
shape (`DefineShape`). A mesh among its parts makes it a mesh, for static and kinematic bodies only.

#### Parts kept as Jolt built them

A mesh or a height field may be kept as the shape Jolt built of it, Jolt's own bytes in place of its triangles or its samples
(`ShapeDefinition::built`, made by `BuiltParts`). The cook writes a [terrain's](terrain.md#the-files) clusters so: one of 1,024 m
a side took 75 to 115 ms of a core to build and takes some 5 to read, and is the same shape to the bit. A model's own file
keeps its triangles, which the cook reads for its roads, and a convex hull is built in a tenth of a millisecond. A part kept so is
some 1.4 times the size, 4.6 MB for a plain cluster against 3.2, and 2.4 against 1.6 in a pack. What still wants its heights
asks for Jolt's, within a millimetre of those cooked (`SampleHeights`).

**Jolt reads its own bytes unchecked,** and a file may be a mod's, so they are checked first (`BuiltShapes.cpp`):

- The part says which Jolt built it: its version, its precision, and whether its results are the same on every platform. Another's is
  refused by name, whatever is in it. The bits of Jolt's version that a debug build and a release build have apart are left out.
- A height field's every place is worked out and none is read, so its measures are checked, and that it has as many bytes as they take.
- A mesh is a tree that leads by offsets, so it is walked: each place is within its bytes and reached once, no deeper than Jolt's
  stack; each leaf has no more triangles than Jolt unpacks, on vertices that are there, no two corners at one; and its leaves are named by as many bits as they take.

A new Jolt does not compile until the checks have been read against its sources, and cooks every cluster again, as any change to the cook does.
A save holds none of this ([determinism and saves](#determinism-and-saves)).

The library function `Bake::CollisionShape` (`source/tools/collision`) bakes one from a glTF or GLB
model; the cook
([J37](kanban/00-epics/geometry-and-ray-tracing/p6-ep-j37-geometry-the-cook-and-levels-of-detail.md)) calls it for every model it cooks. It reads the model through `geometry`'s
reader (`Geometry::GltfFile`, [the cooked model](rendering.md#the-cooked-model)), so a buffer comes
only from within the model's directory and every view and accessor is held to its buffer before it
is read, and primitives that share their vertices read them once, as the reader counts them. It
refuses, naming the model, a node its scene reaches twice, shared or in a cycle:

| The model's mesh nodes | Their parts |
| --- | --- |
| `collision-<name>` | A convex hull of each one's vertices, kept whole within Jolt's limit of 256 points |
| `collision-mesh-<name>` | A mesh of each one's triangles |
| None named either way | A convex hull of each mesh node, simplified to at most 32 points (`Bake::kDrawnConvexHullPoints`); of a group of authored levels of detail ([J77](characters.md#j77-authored-levels-of-detail)), the finest level's alone |

A model with `collision-` nodes collides as them alone, its drawn nodes left out, and its cooked GLB
draws none of them ([the cook](dense-geometry-and-ray-tracing.md#the-cook)). Each part is moved
by its node's transform, in the scene's order, a mirroring transform's triangles turned back to face
out. The simplification is Jolt's convex hull builder (`Physics::ConvexHullPoints`), which keeps the
points of those given that shape the hull most, none moved; a flat node makes a flat hull, which a
[continuous](#bodies) body cannot have. A drawn
part with a hollow or a notch collides as its convex hull: an author who wants it closer splits it
into `collision-` nodes. The baker is compiled with `-ffp-contract=off`, as the simulation is, so a
debug and a release build bake the same bytes.

### Frames and local frames

[Coordinate frames and units](coordinates.md) defines frames and the engine's units; this section
says what physics does with them.

Physics divides each frame into **local frames** (`Physics::LocalFrame`). A body without a
`LocalFrame` is in the frame's own, at rest at its origin. A body with one is in the local frame of
a named body of the frame, such as a lift or a platform, which moves with its body but does not
turn with it. In it, Jolt's positions are metres from the body and its velocities relative to the
body's motion. `Sim::Transform` always stays in the frame's coordinates; `Physics::Velocity` is
relative to the local frame.

Each local frame with bodies is a Jolt world of its own (`JPH_DOUBLE_PRECISION`), made with its
first body and removed with its last. So only bodies in the same local frame of the same frame
meet, and a body that changes frame or local frame is made again in the other world, its velocity
converted to the new local frame. A static body is always in its frame's own local frame; anything
a local frame carries is kinematic or dynamic. [Why local frames](#why-local-frames) gives the
reason they exist. The diagram shows how a frame breaks down into Jolt worlds.

```mermaid
flowchart TD
    PW["PhysicsWorld (a Sim::WorldService)"] --> F1["Frame A (Sim::InFrame)"]
    PW --> F2["Frame B"]
    F1 --> L0["Frame A's own local frame: a Jolt world"]
    F1 --> L1["Local frame of body 'lift': a Jolt world"]
    F2 --> L2["Frame B's own local frame: a Jolt world"]
    M1["FrameModel for A: rails, gravity"] -.-> F1
```

### Frame models: rails and gravity

What moves a frame's named bodies, and what pulls in it, is the game's: it subclasses
`Physics::FrameModel` and gives it to `PhysicsWorld::DefineFrame`.

| Method | Answers |
| --- | --- |
| `HasBody(name)` | Whether the frame has a body of that name |
| `BodyAt(name, time)` | Where that body is at a simulation time, and how it is turned |
| `GravityAt(time)` | A function from a position to gravity's acceleration there, or an empty function for none (the default) |

A model is a definition: it is neither saved nor hashed, and must give the same answer for the same
time in every run. A frame with no model has no rails, no local frames and no gravity.

The model's bodies drive two components:

- **Rails** (`Physics::OnRails`). Each step puts the entity's `Transform` where the named body
  is as the step ends, turned as the body is. An offset and a turn place the entity at a point on
  the body, in the body's axes. A kinematic body on rails pushes what it meets.
- **Local frames** (`Physics::LocalFrame`). The local frame of a named body moves where `BodyAt`
  puts it (`PhysicsWorld::FrameOrigin` gives its origin at a time).

Gravity moves only dynamic bodies and [characters](#characters). Physics asks `GravityAt` once a step
and applies it where each body is as the step begins. A local frame falls with its body, so each step
physics also takes the local frame's change of speed off everything gravity moves in it: a vehicle
beside a platform falls with the platform and feels only the tide, and a passenger standing on a deck
that gains speed as gravity pulls it stays where it stands.

In Manifest, a star system is a frame model: a station's body follows its orbit on rails, and
planets pull as point masses ([Manifest's space document](../../manifest/docs/space.md)). The
physics suite's room (`source/engine/physics/tests/RoomTests.cpp`) is a model with a lift and
its own gravity, and no star system.

### Frames and places defined while the world runs

A model given to `DefineFrame` is a definition of the game's start-up, the same every run: a save
names its frames, and a world it is loaded into defines them. A frame a game makes while the world
runs (a level generated in play, an island raised), or a place it adds to a frame (a jetty built),
is the world's state instead: saved with it, restored before the bodies in it, and replayed.

`PhysicsWorld::AttachRunTimeFrames(world, maker)` lets a world have them. Such a frame is an entity
with a `Physics::RunTimeFrame` (the frame and a revision) and the game's own components describing
it, which the world saves; the game's `FrameMaker` makes its model from them. Physics makes each
model in entity order:

- as its step begins, before anything is placed in the frame (`MakeFrames`, which a command
  publishing a frame or a place calls too, so the systems before physics in its step and the queries
  after the command find it);
- as a save is loaded, afresh from the registry loaded, before the bodies are checked against their
  frames. Until the load is done or refused, physics' queries of a frame (`HasFrame`, `Gravity`,
  `FrameOrigin`, `RailsPlace`, `RailsVelocity`) answer by these, so a
  [load check](persistence.md#the-worlds-save) finds the frames the world will have. A load refused
  leaves the world's own in use.

A model is kept while its entity and revision are those it was made at. To add a place, the game
changes its own components and raises the revision; the model is made again, and places the bodies
the old one had where it did. A frame defined at start-up may be held too: while an entity holds it,
its model is the one made, which is how a place is added to a frame of the game's content, and the
start-up model answers again once the entity is gone. A frame no entity holds loses its model.

**Published within one step.** A model is made from the whole state at one point in the step, and a
save is taken between steps, so a frame and its places, published by one command, are in a save
together or not at all. A step that cannot make a model (two entities holding one frame, a frame of
none, state the maker refuses) throws `std::invalid_argument` before physics changes anything, and
the world recovers by a load, as from any step that throws; a save holding one is refused. A world
recovered from a save and the commands after it, as a game's journal replays them, so publishes the
same frames in the same steps, to the same state hash.

```cpp
physics.AttachRunTimeFrames(
    world, [](const entt::registry &registry, entt::entity holder)
    { return std::make_unique<IslandModel>(registry.get<Island>(holder).jetties); });
world.RegisterComponent<Island>();

// In the command that raises it: the frame, its places and what is moored at them, in one step.
const entt::entity island = registry.create();
registry.emplace<Physics::RunTimeFrame>(island, Sim::FrameId("North"));
registry.emplace<Island>(island, 2u);
```

A world that does not attach them saves and hashes as it did. `RunTimeFrameTests.cpp` raises an
island and builds a jetty on it, and the transit suite publishes a frame with a place and a link to
it, then a place on a frame of its start-up, and recovers both
([links](transit.md#links)).

### The flight model

The flight model is the system `flight` (`physics/Flight.h`), which runs before `physics`. A
vehicle, to the flight model, is any dynamic body with two more components (it needs no
`Dock::Vehicle`):

| Component | Holds |
| --- | --- |
| `Physics::Handling` | Accelerations along and about the vehicle's axes, so handling does not change with mass; with flight assist, the top speed and turn rates it is held to |
| `Physics::FlightControls` | Demands from -1 to 1 along and about each axis, whether assist is on, and the reference entity its velocity is taken against |

The vehicle's axes are its `Transform`'s: +X to starboard, +Y up, forward along -Z. Full ahead
is `linear.z = -1`.

- **With assist,** a linear demand is a velocity relative to the reference, a share of `maxSpeed`,
  and an angular demand a rate of turn. The thrusters accelerate towards them as fast as they can,
  so a vehicle let go stops relative to the platform it flies by.
- **Without assist,** a demand is a share of the thrusters' acceleration. Nothing is held: the
  vehicle coasts and spins on.

The flight model changes the vehicle's `Velocity`; physics then steps it like any body, so a
vehicle flown into a platform meets it. It also writes `Physics::Thrust` for presentation's plumes:
the share of each axis's thrust that changed the velocity, from -1 to 1. It is what was fired, not
what was asked, so a vehicle holding its speed in space fires nothing whatever its throttle.
`Thrust` is not state: nothing in the simulation reads it, and it is shown in
[snapshots](glossary.md#snapshot) but neither saved nor hashed.

`FlightControls` is state, set only by the [command](glossary.md#command)
`Physics::SetFlightControls`. A game sends one when a control moves, not every frame, so a
recording holds few commands. `Sim::MayFly` accepts it only from a sender at the vehicle's
[helm](glossary.md#helm) (`Sim::Helm`) or from no one in particular (the game's own rules).
Otherwise physics raises `Physics::FlightControlsRefused` with the [reason](glossary.md#reason)
`reason.physics.not_at_helm`.

### A vehicle's moving parts

A vehicle may carry parts of its own that move: landing gear that unfolds and folds, a hatch that
opens and shuts (`physics/Parts.h`). Each is driven to a position from 0, stowed, to 1, out, at its own
pace, and turned back part way from where it is. Where each part is belongs to the simulation, since a
game's rules and a save read it; the vehicle's model shows it, by a clip of the part's name
([a vehicle's gear and hatch](animation.md#a-vehicles-gear-and-hatch)).

| Piece | What it is |
| --- | --- |
| `Physics::PartsDefinition` | A kind of vehicle's parts, `defs/parts/<name>.yaml`: the shape its body has with all of them stowed, and each part's name, its seconds from stowed to out, and the shapes it adds to the body while it is out |
| `Physics::Parts` | The component: its definition's name, and each part's position and target. Saved, and shown in snapshots |
| `Physics::StateOf` | A part's state: `Stowed`, `Moving`, `Out`, or `Held` part way where it was driven to |
| `Physics::DrivePart` | The command: a sender, the vehicle, the part and a target. Refused, with a `DrivePartRefused`, from a sender not at the helm (`Sim::MayFly`, `reason.physics.not_at_helm`), for a part it does not have (`no_such_part`) and for a target outside 0 to 1 (`not_a_position`). A game's own rule sends it from no one in particular, or calls `VehicleParts::Drive` in the step |
| `PartStarted`, `PartOut`, `PartStowed`, `PartStopped` | The events. A part raises `PartStarted` as it starts from rest or turns back, and then, as it comes to rest, exactly one of the others: locked out, stowed, or held part way |

The system `parts` (`Physics::VehicleParts`), after `spatial` and before `steering`, which reads the
shapes it changes, where a world has them, and before `physics`, moves each part by the step's share of
its seconds. A game attaches it as it does characters, and a world that does not saves and hashes as it
did. A world whose parts are all at rest passes [quiet steps](#quiet-steps) over.

**What stands on what.** A part with shapes, a foot or a wheel, carries the vehicle's weight while it is
locked out, and only then. From the step it locks to the step it starts back, the body's shape is the
definition's with the part's shapes added: a compound defined once for each set of parts that may be out
(`lander+gear`). Physics makes the body again as for any change to its `Body`, keeping its velocity. So:

- A part on its way neither carries nor meets anything, and gear drawn in under a standing vehicle lets
  it down on its hull at once.
- A dynamic vehicle's foot locks out only where it has room. The gear of a vehicle lying on the ground
  waits a step short of out, `Moving`, until the vehicle is lifted clear, as physics would push the two
  apart whichever way is nearest: without the check, a hull lying on a slab 1 m thick went down into it.
  A kinematic vehicle, docked or on rails, is pushed by nothing, and its gear always locks.
- The feet count in the vehicle's radius (`ShapeRadius`), so in what steering keeps clear of, and in its
  centre of mass and inertia, as the `Body`'s mass is spread over hull and feet by volume.
- A cast that hits the vehicle with a part out names part 0 for its hull, whatever the hull's own parts,
  then each foot.

It costs a shape for each set of carrying parts, at most 64 a kind of vehicle (`kMaxCarryingParts`, six),
the body made again twice a cycle, an overlap as a foot locks (one a step while it waits), and at rest a
look at each vehicle's parts a step. The feet are the definition's boxes or cylinders, not the model's nodes, since a
server reads no model; the script that makes a model writes them, and each part's seconds, beside it.

From the ground sample's definition (`source/samples/ground/assets/defs/parts/lander.yaml`, one leg of
its four shown) and its world:

```yaml
version: 1
shape: lander
parts:
  - name: gear
    seconds: 3
    shapes:
      - {offset: [0.9, -0.925, -1.35], halfExtents: [0.2, 0.475, 0.2]}
  - name: hatch
    seconds: 1.5
```

```cpp
definitions.Load<Physics::PartsDefinition>(
    Physics::kPartsDirectory, Serialise::FormatVersion{Physics::kPartsVersion});
// ...
Physics::VehicleParts &parts = Physics::VehicleParts::Attach(world, physics);
parts.Define(definitions); // once the shape "lander" is defined
// ...
registry.emplace<Physics::Parts>(lander, parts.Stowed("lander"));
world.Commands().Push(Physics::DrivePart{player, lander, "gear", 1.0});

// A rule of the game's:
const Physics::Part *gear = Physics::FindPart(registry.get<Physics::Parts>(lander), "gear");
const bool mayLand = gear != nullptr && Physics::StateOf(*gear) == Physics::PartState::Out;
```

### Vehicles on wheels

A car, a truck or a trailer is data (`physics/Wheels.h`): where its wheels are, how each is sprung, what
drives, steers and brakes it and what its tyres grip. Each step casts a ray down from the chassis at each wheel
(`CastRay`) and changes the body's `Velocity` by what the wheels that meet ground do:

- **They carry it** on a spring and a damper each, pushing along the ground's normal and never pulling.
- **They drive and brake it**, by the load on each. A demand asks for a share of its top speed: short of it the
  drive pushes, and past it, or let go, or asked the other way, it brakes. Let go it stops, and holds still on a slope.
- **They hold it from sliding sideways**, those that steer turned. The faster it goes the less they turn, so a full
  turn never asks for more than its `cornering`.
- **Each pulls no more than its grip**, a share of its load, sideways and along together. So a wheel that brakes with
  all of it holds nothing sideways, which is how a handbrake swings the tail out.

Nothing is kept from step to step, and the chassis touches nothing in Jolt while its wheels hold it up, so a save holds
only the name of what a vehicle goes on, and a load carries on to the same bits. Two things keep it so: it stops dead once it
is all but still, on three wheels or more, and its rotation is written at unit length each step. "Down" is its own and the ground's lean is its normal, so it drives on a
slope, a kerb or a small planet alike.

| Piece | What it is |
| --- | --- |
| `Physics::WheelsDefinition` | A kind of vehicle, `defs/wheels/<name>.yaml`, below |
| `Physics::TyreDefinition` | A tyre, `defs/tyres/<name>.yaml`: its grip along its way and across it, shares of its load, and what each [surface](#surfaces) that is worse leaves of them. One it does not name leaves all |
| `Physics::Wheels` | The component: its kind's name. On a dynamic body with a `Velocity`, and no `Handling`, or the flight model flies it too |
| `Physics::FlightControls` | What drives it, by `SetFlightControls` from its [helm](glossary.md#helm): `linear.z` ahead (less than 0) and astern, `angular.y` to the left, `linear.y` less than 0 the handbrake. A trailer has none |
| `Physics::WheelsShown` | For its model and its sound, in [snapshots](glossary.md#snapshot), neither saved nor hashed: each wheel's axle below its mount, its steer, and how fast it rolls; the speed along its way; and its engine's effort, 0 to 1 |
| `Physics::WheeledVehicles` | The service that steps them: the system `wheels`, between `flight` and `physics`, and `wheels.shown` after. A world that does not attach it saves and hashes as it did |

A kind's fields, in metres, newtons and seconds. One that no vehicle could go on is refused as the world is made, naming the
kind, the wheel and what is wrong:

| Field | What it is |
| --- | --- |
| `chassis` | Half the sides of the box its mass is spread over, for how it turns as it is pushed. The mass is its `Body`'s |
| `carries` | The share of the mass on its wheels: less than 1 for a trailer, whose hitch has the rest |
| `topSpeed`, `drive`, `reverse` | What a full demand asks for; the force ahead by speed, straight between those given; and the force astern |
| `brake`, `handbrake` | Forces |
| `steering.lock` | The tangent of the furthest a wheel turns: the distance between the axles over it is the tightest circle's radius. More is tighter |
| `steering.cornering` | The most a full turn pulls sideways, in m/s² |
| `steering.lockSeconds`, `centreSeconds` | How long the steer takes to full lock and back. For what sends the controls (`Physics::EaseSteer`): the step holds nothing of it |
| `wheels`: `mount`, `radius`, `width` | Where it meets the chassis, from its middle, and its size |
| `stands`, `frequency`, `damping` | How high its mount stands at rest under 9.81 m/s²; how often a second its spring bounces, to 6; and its damper, a share of what stops it bouncing, to 1. Its travel follows |
| `tyre` | A tyre's name |
| `steer` | Its share of the lock, less than 0 the other way, as a rear wheel does |
| `drive`, `brake`, `handbrake` | Its shares of each, against the other wheels': 0, 1 and 0 unless given |

Its axles lie so that it stands level: every wheel bears alike as it does, so the `mount`s' distances ahead of the
middle and behind it add up to nothing.

**The parts singly.** A game with its own idea of an engine or of tyres steps its own vehicles with those it keeps:

| Function | Part |
| --- | --- |
| `MeetGround` | One wheel's ray and spring, and its tyre's grip on what it met: a `WheelContact` or nothing |
| `ShareOut` | An impulse given out among the wheels on the ground, by load and by share |
| `Grip` | Has the contacts push a `ChassisMotion` along by what each is asked and hold it from sliding |
| `ForceAt`, `SteerOf`, `EaseSteer` | The drive's force at a speed, the steer at a speed, and the steer over time |

What is left out: gears, an engine that turns over, and a wheel's own spin, so none locks or spins up;
the ground pushed back, or taken as moving (`shortcut:`); a tyre's roundness, so a ray drops off an edge at once; a bump stop, the chassis
meeting the ground instead; and tracks.

### Characters

A character is a body of kind `Character`: a capsule, or any convex shape, that physics walks over
Jolt's `CharacterVirtual` (`physics/Character.h`). It is neutral of genre: the game decides what
makes it move, and animation reads how it walked. A world has characters only once the game calls
`PhysicsWorld::AttachCharacters`, which registers their three components and their command; a
world that does not saves, and hashes, as it did before characters existed, and a character in it
cannot be made ([why](decisions.md#physics)).

| Component | Holds |
| --- | --- |
| `Physics::Character` | How it walks, read every step: its steepest slope, its highest step, the most it pushes with, and the size of its ground grid. One without walks by Jolt's defaults, 50 degrees, 40 cm and 100 N, and has no grid |
| `Physics::CharacterControls` | The velocity it is asked to walk at, relative to what it stands on, in its own axes (+X right, +Y up, forward along -Z, as a vehicle's). State, set only by the command `Physics::SetCharacterControls`, and for one that [walks](ai.md#walking) by `Ai::Walking` |
| `Physics::CharacterState` | What it stood on as the last step ended: its `GroundState` (on the ground, on ground too steep, touching what does not hold it, in the air), the entity, the ground's normal and velocity, and its **locomotion velocity**. Written every step, saved, and shown in snapshots |
| `Physics::CharacterGround` | The ground about it, for its feet: a grid of cells in its own axes, each with a height and a normal. Written every step for a character with a grid, and shown in snapshots; not state, so neither saved nor hashed |

Its `Body` gives its shape, layer, group and mass, the mass pressing on what it stands on. Its
`Sim::Transform` is where its shape is, as any body's, and its up is its own +Y: the game turns it
by writing its orientation, and puts it elsewhere by writing its position.

Each step, after the other bodies are moved and before Jolt steps them, each character in entity
order:

- finds the ground where it stands;
- on the ground, takes the ground's velocity there (`GetGroundVelocity`) and walks over it at its
  controls' velocity, an upward part being a jump; on ground too steep it slides and may walk along
  it, not up it; in the air it carries on as it left the ground, under its frame's gravity;
- is walked by Jolt's `ExtendedUpdate`: it slides along what it meets, walks up a step no higher
  than its `stepHeight` and is held down to a floor it walks off by as much, and cannot walk up
  ground steeper than its `maxSlope`;
- turns with what it stands on about its up. A [local frame](#frames-and-local-frames) translates
  and does not turn, so a passenger on a turning deck is carried round by the deck's velocity and
  turned by the deck's own turn;
- has its body put where it walked to, so casts, picks, contacts with what moves and the bodies
  drawn meet the shape it walks as.

The ground grid (`Character::gridColumns`, `gridRows`, `gridSpacing`) is found as the character's step
ends: under each cell a box the cell's size is swept down from a step above the character's lowest point
to a step below, so the cell has the highest thing anywhere under it, a strip a ray would miss
included. What already reaches higher there, a wall, is passed over for what is under it, and a sensor
is no ground. A cell over nothing has no normal. It costs a sweep a cell each step whatever it finds, so
only a character whose feet are placed asks for one
([feet, hands and gaze](animation.md#feet-hands-and-gaze)).

The locomotion velocity is how it moved over the ground: its velocity over the step less the
ground's, along the ground, in its own axes. It is what a blend space walks by
([characters](characters.md#blend-spaces)). A character walking into a wall walks nowhere, though
its controls ask it to, and a passenger standing still on a turning deck has none, though the deck
carries it through its frame: slower than a millimetre a second is standing still, which the
rounding of a deck's carriage, about 10^-7 m/s, is far below.

`SetCharacterControls` is refused, with `Physics::CharacterControlsRefused`, from a sender that does
not command the character (`Sim::MayCommand`, `reason.physics.not_controller`), and for a velocity
that is not finite or whose square a float cannot hold (`reason.physics.not_a_velocity`). From the
character suite's fixture (`source/engine/physics/tests/CharacterTests.cpp`, shortened):

```cpp
physics.AttachCharacters(world);
const entt::entity walker = registry.create();
registry.emplace<Sim::Transform>(walker, Sim::Transform{{0.0, 1.0, 0.0}});
registry.emplace<Sim::InFrame>(walker, kRoom);
registry.emplace<Physics::Body>(walker, Physics::Body{BodyKind::Character, "walker", 70.0f});
world.Commands().Push(Physics::SetCharacterControls{{}, walker, {{0.0f, 0.0f, -1.5f}}});
```

A character's state is its body's record, where it was placed and the velocity it walks at, and its
components; Jolt's character holds none, being set again from them every step, the contacts it walks
by found again where it stands. So a world loaded mid-walk walks on to the same bits as the world
saved, which no other moving body does ([determinism and saves](#determinism-and-saves)). In a world
a character walks in, each kinematic body is moved from exactly where it was last put, as a load
makes it, rather than from where Jolt's integration left it, so that holds on a turning deck too. A
world with a character is never [quiet](#quiet-steps). Its velocity, saved or asked for, is held to
the world's speed limit (`PhysicsSettings::maxLinearVelocity`) as it walks, as Jolt holds a body's.

### Joints

A joint holds two bodies together, or a body to the world (`physics/Joint.h`): a door on its hinge, a trailer
on its hitch, a lift in its shaft, a load on a rope. A game attaches joints as it does characters
(`PhysicsWorld::AttachJoints`), and a world that does not saves and hashes as it did.

| Piece | What it is |
| --- | --- |
| `Physics::Joint` | The component, on an entity of its own: its kind, its two ends, and its limits, motor and breaking loads. A change to it makes the joint again at the next step |
| `Physics::JointKind` | `Fixed`, one piece; `Hinge`, turning about the joint's X; `Slider`, sliding along it without turning; `Distance`, two points kept within a least and a most distance |
| `Physics::JointEnd` | A body, and the point and turn in its own axes where it is held. The first end's body may be none: the world, in the local frame the other body is in |
| `Physics::JointLimits` | How far a hinge turns or a slider slides from where its ends' points and turns meet, or how far apart a distance joint's points may be; with a spring, it gives past them |
| `Physics::JointMotor` | What drives a hinge or a slider: the most it pushes, and the spring it goes to a position by |
| `Physics::DriveJoint` | The command that aims the motor, kept as the joint's `JointDrive`: off, at a velocity, or to a position. Refused, with a `DriveJointRefused`, from a sender who may not command the joint's entity (`Sim::MayCommand`, `reason.physics.not_controller`), for a joint with no motor (`no_motor`) and for a target that is not one (`not_an_aim`) |
| `Physics::JointBroken` | The event of a joint broken: the joint, its ends, why, and the load of the step it broke in |

**What breaks one.** A joint may name a force and a torque it breaks at. The load is the impulse Jolt's solver
gave it over the step, divided by the step: a hard blow counts for the one step it takes. It also lives only while
both its ends are bodies in one local frame of one frame. When one is destroyed, or leaves for another frame or
local frame without the other, the joint breaks (`JointBreak::EndGone`, `Parted`); it does not take its
fellow along, so a game that moves a vehicle and its trailer moves both in one step, and then the joint holds. A
broken joint's `Joint` and `JointDrive` are taken off its entity, which is the game's to destroy.

**What it holds up.** Joined bodies do not meet each other, unless the joint says so (`Joint::collide`); each
meets everything else. Two that are inside one another as their joint goes are pushed apart. A body hanging from a
joint may [sleep](#sleep) as one lying on another does. A joint neither of whose ends is dynamic holds nothing
until one is. The heavier body goes first: Jolt solves the turn from it, and a light body between two heavy ones,
or a long chain with a heavy end, is held softly.

### Contacts

Contacts are the simulation's to read, not presentation's. A game rule decides in the step what a
contact means (damage, a sound, a gate crossed), so physics keeps them rather than sending them to
the [event](glossary.md#event) queue, which presentation drains.

- `PhysicsWorld::Contacts()` is what the last step began and ended, in order of pair. Each
  `ContactEvent` names the pair in entity order and whether one is a sensor. A beginning also
  carries the point, the normal from the first body towards the second, and the speed they closed
  at: what a game judges an impact's damage or sound by. A [character](#characters)'s is the
  velocity it walked at over the step, its body being put where it walks to and so still to Jolt,
  and what it met is taken as it was before any character pushed it that step, spin included.
- `PhysicsWorld::Touching(entity)` is what touches a body now, in entity order.

A contact is between two bodies, not their parts: a compound body touching another with two parts
is one contact, and neither names the part ([decisions](decisions.md#physics)).

A system ordered `after` `physics` reads the step's contacts; one before it reads the last
step's. Both are saved, so either reads the same after a load. Two bodies touch while Jolt's contact
cache holds a contact between them after the step, which begins a couple of centimetres before they
meet (Jolt's speculative contacts). A body asleep on another still touches it. A body removed, or
made again, ends every contact it had in the step that removes it.

### Casts and picking

`CastRay` finds the first body along a ray. `CastShape` finds the first body a defined shape
meets, swept along a direction: whether a vehicle fits through a gap, or how far it can go. Both
search every local frame of one frame, and both return a `CastHit` (entity, distance, point,
normal, and the part of a compound it hit, by its index in `parts`, 0 for a shape not one) or
nothing: the first of what `CastRayAll` or `CastShapeAll` returns, so of two hits as near,
the lower entity's, within a local frame or across two, and of two parts of a body as near, the
lower part. A ray's hits within a tenth of a millimetre are as near. Jolt casts in floats, so a ray is
placed in doubles and cast against each body only where it passes it: from 40 km off it meets a ball of
a metre to a tenth of a millimetre, for a pick against the [snapshots](#picking) too. `CastOptions` leaves out the caster's own body (`ignore`), unless
asked for, sensors, and, cast as a `layer` or a `group`, what a body of either would not meet (a
layer not defined throws `std::invalid_argument`); with a `localFrame`, the cast searches that one
alone, an empty name being the frame's own. Casts read the world as the last step left it, and are for the simulation's
systems to call. Steering sweeps a vehicle's shape with `CastShape` ([AI](ai.md)).
`CastRayOnShape` casts a ray against a defined shape alone, in its own axes, with no body of it in
any world, and its hit names no entity: what is asked of a shape's geometry, such as where a docked
vehicle's clamps meet its side ([docks](docks.md#where-the-clamps-grip)).

Four queries return more than one body. `CastRayAll` and `CastShapeAll` return every body the cast
meets within the distance, each once at its nearest hit, nearest first and a tie by entity, so the
first is what `CastRay` or `CastShape` returns; they are for "everything along this ray". `Overlap`
returns every body a defined shape, placed at a `Sim::Transform`, overlaps, and `OverlapSphere` the same
for a sphere of a radius, with no shape defined; both answer in entity order, each body once, across
every local frame, for a trigger's volume or what is near a point. `CastOptions` (`ignore`,
`sensors`, `framesAt`, `layer`, `localFrame`, `group`) applies to all four. A cast meets a compound body once, at its nearest part;
an overlap names bodies, not parts, as a contact does ([decisions](decisions.md#physics)). A
compound is cast and overlapped as any shape is. A mesh shape, or a compound with one, is refused as `CastShape` refuses it, Jolt
colliding convex shapes against others, and a bad direction, distance, radius or place throws
`std::invalid_argument`.

Picking, what is under the mouse, cannot call `CastRay`, because presentation never reads the
simulation's state. And presentation draws [behind the
simulation](simulation.md#snapshots-and-the-stepper), while a fast local frame can move hundreds of
metres a step, so a ray drawn from the picture must be cast against the world as it was drawn.

A pick the simulation answers, one a game's rule acts on, is the command `Physics::Pick`, carrying
the ray through the cursor and the simulation time it was drawn at; the step casts it with each
local frame placed as it was then. As a queued
command it is in a recording, and a replay raises its answer again. The sequence shows one pick,
answered a frame later. The answer carries the pick's sender and request number, so each player's
presentation takes its own.

A pick presentation makes for itself, what the cursor is over or what a click selects, is
`Physics::SnapshotPicker`: a ray against the bodies as the two newest snapshots draw them, each at
the transform between them the frame shows (`Sim::Interpolate` at the alpha drawn), so it is
answered at once, while the world is paused, and every frame, for a hover. It reads no simulation
state: the bodies are the snapshots' (`Body`, which the world shows in them) and their shapes are
the ones the physics world built, never changed once defined and shared with it,
or defined on the picker by a client with no world of its own, and each is cast against with
Jolt's own ray test, so it hits what the step's `CastRay` would. `PickOptions` leaves out the body
the camera is inside, sensors unless asked for, static bodies when `statics` is false, for a
pick of only what moves, and, picked as a `layer`, what a body of that layer would not meet, as a
cast does. The layers are the world's definitions (`PhysicsWorld::Layers`), or, for a client with
no world, given to the picker (`SnapshotPicker::DefineLayers`, checked as the world's are); a pick
as a layer not defined throws `std::invalid_argument`. It tests every body of the frame
(`shortcut:` a broadphase over the snapshot, should a frame hold tens of thousands).

```mermaid
sequenceDiagram
    participant P as Presentation
    participant C as Command queue
    participant S as Next step
    P->>P: click: Render::ScreenRay from the camera drawn, at the time shown
    P->>C: Physics::Pick{sender, request, frame, ray, time}
    C->>S: applied as the step begins
    S->>S: CastRay with framesAt = time
    S-->>P: Physics::Picked{sender, request, entity, point}
```

## How it works

### The physics step

`PhysicsWorld::Attach` registers two simulation [systems](glossary.md#system), `flight` then
`physics`, which game systems order themselves against. The `physics` system runs one fixed step
from `Now` to `Now + step` in six stages, detailed below the diagram, once the models of the frames
defined while the world runs are made ([frames and places defined while the world
runs](#frames-and-places-defined-while-the-world-runs)):

```mermaid
flowchart TD
    A["1. Rails: put entities on rails where their bodies are as the step ends"] --> B
    B["2. Make and remove bodies (checked first; a step that cannot throws before changing anything)"] --> C
    C["3. Apply what the game wrote; move kinematic bodies; add gravity less the frame's change of speed; walk the characters"] --> D
    D["4. Step each Jolt world, in frame order, on Jolt's threads"] --> E
    E["5. Write back Velocity, and dynamic bodies' Transform"] --> F
    F["6. Work out the contacts that began and ended"]
```

1. **Rails.** Each body is evaluated once for everything riding on it. Systems after `physics`
   therefore see every `Transform` one step ahead of the clock's `Now`, at
   `PhysicsWorld::PlacedAt`; code that measures a `Transform` against a body's place should
   evaluate the body then.
2. **Bodies.** An entity that changed frame, local frame or `Body` is made again with the velocity
   it had. One that cannot be made or placed (an unknown shape, a frame with no such body, a full
   world) makes the step throw `std::invalid_argument` naming the entity. A [joint](#joints) that changed,
   or whose end is made again, is taken from Jolt before the bodies are removed and made again after,
   in entity order; one that has lost an end breaks.
3. **What the game wrote.** A static or dynamic body whose `Transform` differs from where physics
   last placed it is put there; a dynamic body whose `Velocity` was written takes it. A kinematic
   body is moved towards its `Transform` over the step, pushing what it meets. In a world with
   nothing dynamic it is instead put there at rest and asleep, its `Velocity` still what the move
   implies ([quiet steps](#quiet-steps) say why). Then each [character](#characters) is walked.
   [Sleep](#sleep) says which bodies gravity leaves be.
4. **Jolt steps** each local frame's world, in order of frame and local frame; continuous bodies
   are swept.
5. **Write-back.** Each moving body's `Velocity`, and each dynamic body's `Transform`, are
   written from Jolt for [presentation](glossary.md#presentation) to interpolate. The joints the step
   loaded past what they bear break.
6. **Contacts.** What began and ended touching is worked out for `Contacts()`.

If a frame outgrows Jolt's pair or contact capacities, Jolt carries on with what fitted, and
physics logs a warning once.

### Sleep

Jolt puts a dynamic body to sleep once it, and all it is piled with, has been still for half a second,
and no longer steps it. What meets it wakes it. Physics wakes it for the rest:

- the body it rests against is removed, made again, or put elsewhere by the game;
- a static body is made, or put by the game, where it is;
- a joint it hangs by is made, driven anew, broken or taken away, or the joint's other end is put elsewhere
  by the game;
- its pull changes by more than a hundredth: gravity where it is, less its local frame's change of
  speed.

A [jointed](#joints) body is let sleep only once it has kept under half a millimetre a second for half a
second: by Jolt's measure, 3 cm in that time, a gate or a pendulum swinging slowly would be stopped at the
end of a swing.

A body sleeps under a pull only while it touches another body, sensors aside, or is joined to one, and only
under 1 m/s² or more. Under less, as beside a platform in orbit, Jolt's test cannot tell a body falling freely from one
at rest, so a pulled body is woken every step. The pull a body fell asleep under is not saved, so the
first step after a load wakes each sleeper that is pulled, and it settles again where it was.

### Why local frames

Without local frames a vehicle could not meet a fast-moving platform. Take a station orbiting a
star at 30 km/s, 500 m a step, about 150 million kilometres out (measured 2026-11-11). In the star's
frame three of Jolt's limits break:

- Jolt finds what to sweep a fast body against along that body's absolute motion. A vehicle and a
  station each moving 500 m a step never find each other, however slowly they close.
- Jolt's broadphase keeps bounds in floats, which are 8 km apart at that distance.
- A float velocity at 30 km/s is 4 mm/s between values.

In the station's local frame, each of these is metres and metres a second. One frame per star
system would not do either: two stations about two planets move 30 km/s apart.

A local frame does not turn, because a turning frame would put rotation's forces on every body in
it. A turning body, such as a ring or a spinning deck, is kinematic and placed each step instead, so
a skip can set its place exactly. The full reasoning is in [decided](decisions.md#physics).

### Determinism and saves

Jolt is built `CROSS_PLATFORM_DETERMINISTIC`: given the same calls in the same order and the same
body identifiers, it gives the same results in every build. Physics makes its calls in entity order
on the simulation's one thread. A world's step is shared out over the threads `PhysicsSettings::threads`
gives Jolt beside that one, none by default, and is the same on any number: Jolt's own documentation
says so of its step given the same calls (`Docs/Architecture.md`, "Deterministic Simulation", read at
the pinned version on 2026-12-02), and also that its listeners are called from those threads in no
fixed order. The contacts it reports are therefore kept under a lock and, of two for one pair in a
step, by a total order rather than by which came first: the faster, then by their fields' bits, so -0
and 0 differ. Before J72b the first reported was kept of two as fast, so a replay recorded before it
that met a pair twice in one step at one speed can differ from it. The physics suite steps a heap of 1,000
bodies on none, 1, 3 and 8 threads to the same state hash and contacts after every step. Two cases
keep that only on one thread: a step that outgrows the world's capacities (`PhysicsSettings`), where
which pairs or contacts Jolt keeps depends on which job reached them first, and a character meeting
more bodies than the 256 it keeps contacts for (below). Both are logged once. The module
is `DETERMINISTIC` ([coding standards](coding-standards.md#simulation-code)).

Body identifiers are the engine's, not Jolt's: Jolt's free list is history a save does not hold.
Physics takes the lowest free index, with a sequence number per index that a save keeps, so a world
loaded from a save makes the same identifiers as the world saved.

`PhysicsWorld` is a `Sim::WorldService`: state the world owns outside its registry, saved after
the components and hashed with them ([Persistence](persistence.md)). A save holds:

- each local frame's origin, and its velocity over the last step;
- each body's record: what it was made from, where it was last placed, its velocity, and whether it
  sleeps;
- the contacts as the engine sees them: what touches, and what the last step began and ended;
- in a world with joints, each one's record: what it was made from, what its motor was last asked for, and
  the impulses its last solving ended at.

Physics' save layout is 6. A save of another layout is refused, since formats change in place until
player testing ([decisions](decisions.md#persistence)).

A save holds none of Jolt's own state. Jolt's author documents its state saving and restoring as for
trusted data only, unvalidated for speed, and its format as changing between Jolt versions and build
defines ([the discussion](https://github.com/jrouwe/JoltPhysics/discussions/2265),
[Jolt's documentation](https://jrouwe.github.io/JoltPhysics/index.html#saving-shapes)). A save may
come from another player, so it never reaches those functions ([decided](decisions.md#physics)).

A load makes each body again from its record: where it was placed, moving as it was, asleep if it
was ([sleep](#sleep) says what wakes it). The world steps on, but not to the same bits as the one saved: Jolt has lost the contacts it
warm-starts each step from, each awake body's time at rest begins again, and a rotation, made of unit
length again as its body is made, may move by its last bit. What touches is kept,
and the contacts Jolt finds again in the first step begin nothing. The same pairs begin and end
touching each step, and a body stays within a tenth of a millimetre of the unbroken run
(`ReplayTests.cpp`: 2 nm after a step, 57 µm by two seconds on); awake bodies pressed into one
another, which lean on the warm start most, can settle millimetres off. Two loads of one save are the same
world and step on to the same bytes, and a world saved straight after a load saves the bytes it was
loaded from. A docked vehicle loses nothing, being kinematic on its platform's rails, and a world of
characters and the static and kinematic bodies they walk on steps on to the same bits as the one
saved ([characters](#characters)).

**Joints carry on to the bit.** Jolt starts solving a joint from the impulses the last step ended at, so what
swings depends on them, and a save holds them, as four to seven numbers a joint. They are the engine's own numbers,
checked to be finite and no more than a joint can carry before they are put in a joint made afresh: Jolt still
reads nothing a save holds. Three more things make a world loaded mid-swing the world saved
(`JointTests.cpp`): the order Jolt solves joints in is their entities', not the order they were made in; a jointed
body is put back each step exactly where its record has it, as a load puts it, rather than a rounding away; and
Jolt is told how long the last step was. What it shares with other bodies stays as it is for them: one that touches
something loses that contact's impulses, and one about to fall asleep starts its half second again.

A character adds nothing to the layout: its body's record is a body's, and its `Character`,
`CharacterControls` and `CharacterState` are components, saved with the registry in a world that
attaches characters. A world without them saves the bytes it did before characters existed.

The records are all a save holds for physics, so physics checks every value in them before any
reaches Jolt, and refuses a save, naming its entity or frame, with the world left as it was:

- a frame's own world anywhere but at its frame's origin and still, and a local frame's world at a
  place that is not finite or moving at a velocity whose square a float cannot hold, which the next
  step adds to its bodies' as the frame's speed changes;
- a body index that is not free, or past the frame's identifiers, and more identifiers than the
  world's capacity;
- a body that names an undefined shape, unless its entity is [named content](persistence.md#a-save-and-a-changed-level)
  or gone, or an undefined layer, Jolt's group for none, a friction, restitution or
  damping that is not a finite amount of none or more, a dynamic mesh or a dynamic body of no finite
  positive mass, or in a world with characters one under a gram (a character's weight is pressed on a
  lighter one past what a float holds), a continuous sensor, a continuous body whose shape has a flat
  part, or a static body in a local frame;
- a place whose bounds are past Jolt's broad phase's range (`JPH::cLargeFloat`, 10^15 m from its
  world's origin), or a turn that is no rotation, on both of which Jolt asserts;
- a velocity that is not finite or whose square a float cannot hold, on which Jolt asserts as it
  clamps it. One within that is clamped to Jolt's limits as the body is made;
- a local frame's world more than a millimetre from where its rails put it at the save's time,
  which `Sim::WorldService::Prepare` is given: the step leaves it there, so one elsewhere was saved
  under other rails or edited, and the next step would carry its bodies the whole way at once
  (`RoomTests.cpp`);
- a pair said to touch that is not two bodies of one world, in order;
- a joint out of order, between what are not two bodies of one world, or holding a dynamic body under a gram;
  one with an end past 10 km from its body's origin or turned by no rotation, limits, a motor or a breaking load
  its kind cannot have, or a target that is not finite; and one whose impulses are not as many as its kind
  has, not finite, or past `kMaxJointLoad`;
- a character in a world that has none (`AttachCharacters`), whose shape is a mesh, whose mass is not
  of none to 100 tonnes (Jolt presses its weight on its ground in float arithmetic, unbounded), that is a sensor or that sleeps; a `Character` whose slope is not
  from level to a right angle, or whose step or push is not finite and of none or more, the step no
  higher than a shape may reach; controls whose velocity is not finite or whose square a float
  cannot hold; and a `CharacterState` on ground that is not finite. Its ground's entity is what the
  last step stood on, and may have gone since, as a record's entity may: physics reads none of it,
  and the next step finds the ground again.

A step checks what the game wrote the same way before it writes it to Jolt: a body's place, turn and
velocity (a place and turn it moved to, or a velocity it set), and a new body's, throwing
`std::invalid_argument` that names the entity ("cannot be a body: it ...") before the step changes
anything, the entities on rails included (`PhysicsTests.cpp`, `RoomTests.cpp`).

`ReplayTests.cpp` cuts physics' part of a save short at every fourth byte, and makes one of four
changes to each of its bytes: each is refused, or loads and steps.

Jolt asserts through the engine's assertions in a Debug tree, and its profiler zones appear on
Tracy's timeline (`source/engine/physics/src/JoltProfile.cpp`).

### Quiet steps

`SimWorld::FastForward` can pass over [quiet steps](glossary.md#quiet-step), steps in which
nothing happens but what a formula of the clock gives ([Simulation](simulation.md)). Physics is
quiet once two steps have ended with nothing dynamic or walking, nothing awake and no body made or removed.
It stays quiet while no body needs to be made, removed or placed, every kinematic body is on rails,
and every body on rails is where its rails put it now. Its skip places every entity on rails and
every local frame's origin over the passed steps.

This is why a kinematic body in a world with nothing dynamic is placed rather than swept (step 3):
its Jolt state is then its place alone, which a skip can set in one go. A sweep's would be the
history of every step, including the rounding of a far-out coordinate, whose grid changes as it
crosses a power of two and would wake a body at rest. Once something dynamic joins, the body is
swept on from where it was put.

Flight is quiet while no vehicle's velocity would change (`Physics::FlightAtRest`), none is flown
against a reference with a velocity, and none is on rails: either can change what a vehicle is held
to from step to step. Its skip leaves `Thrust` as the last step wrote it.

### A piloted vehicle, frame to step

A piloted vehicle crosses the simulation and presentation boundary every frame. The game's input
becomes a `SetFlightControls` when a control moves; the flight model and Jolt advance it in steps;
its [proxy](glossary.md#proxy) interpolates between the last two, and the camera follows the proxy
(`Scene::PilotCameraComponent`, [Scenes](scene.md#camera-rigs)).

## Using it

### Attaching physics and defining shapes and frames

`Attach` makes the physics world, gives it to the simulation world, and registers the physics
components, the `SetFlightControls` and `Pick` commands, and the two systems. The game registers
`Sim::Transform` and `Sim::InFrame` itself. From the room fixture,
`source/engine/physics/tests/RoomTests.cpp`:

```cpp
Sim::RegisterTypes();
world.RegisterComponent<Sim::Transform>();
world.RegisterComponent<Sim::InFrame>();
Physics::PhysicsWorld &physics = Physics::PhysicsWorld::Attach(world);
physics.DefineShape("floor", Box({20.0f, 0.5f, 20.0f}));
physics.DefineShape("crate", Box({1.0f, 1.0f, 1.0f}));
physics.DefineFrame(kRoom, std::make_unique<Room>());
```

`Attach` takes optional `PhysicsSettings`, Jolt's capacities per frame ([capacities](#capacities)):
8,192 bodies by default, and a speed limit of 100 km/s rather than Jolt's 500 m/s; a limit past light's speed
(`kSpeedOfLight`) is refused, as nothing in physics goes faster and a game crosses greater distances
by means that step no bodies. `threads` gives a world's step a pool of Jolt's own threads, none by
default and at most `kMaxPhysicsThreads` ([determinism and saves](#determinism-and-saves)). A dynamic body is made with its velocity clamped to
that limit and to Jolt's default limit on turning, 47 rad/s, as Jolt clamps it as it steps, since
Jolt asserts on one past them; a save's velocity that is not finite, or whose square a float cannot
hold, is refused.

### Capacities

A frame's world is made with three capacities (`PhysicsSettings`): `maxBodies`, `maxBodyPairs` and
`maxContactConstraints`, defaulting to 8,192, 32,768 and 16,384 (`kDefaultMaxBodies` and its
two). A body past `maxBodies` is refused (the step throws); a step that outgrows the other two
drops contacts, which Jolt asserts on in a Debug tree and a Release tree logs once. Jolt keeps the
body pairs and the contacts' manifolds in one pool, sized by the two together, so a world with few
contacts may hold more pairs than `maxBodyPairs`.

The defaults are four times the most any of the engine's own consumers used of each, rounded up to a
power of two (J07, 2026-12-22). The peaks, from a counter patched into Jolt for the runs (not
kept), at the end of each step, for any one frame's world:

| Consumer | Bodies | Body pairs | Contacts | Frame worlds |
| --- | --- | --- | --- | --- |
| `physics` suite, its heap of 1,000 bodies | 1,000 | 8,051 | 3,425 | 6 |
| Belt benchmark, 2,000 rocks, 300 frames | 2,000 | 128 | 32 | 1 |
| `app` suite | 40 | 96 | 65 | 3 |
| `ai` suite | 13 | 0 | 0 | 2 |
| `dock`, `transit` and `sample-ground` suites | 8 | 3 | 2 | 6 |
| Manifest's client, `trading`, `stargates` and `governance`, 216,000 frames (an hour) each, its traders trading | 1 | 0 | 0 | 12, 68 and 2 |
| the same, `stargates`, the player's company founded and flying | 2 | 0 | 0 | 68 |
| Manifest's `space`, `travel` and `fixture` suites | 25 | 4 | 3 | 204 |

The physics suite checks the rule against its heap: a world with a quarter of each default steps it
to the same state as the defaults do. Manifest's worlds are all but empty: its ships travel on rails,
and a frame's one body is its platform's. What a world costs is its capacities: 64 frames of one body
each took 42 MB at the defaults and 6 MB with 256 bodies, 1,024 pairs and 512 contacts (a Debug tree,
2026-12-22), about 0.66 and 0.09 MB a frame, so a game with many small frames sets its own.

### A frame model

The room's model has one body, a lift moving along X at 2 m/s, and Earth-like gravity
(`RoomTests.cpp`, shortened):

```cpp
class Room final : public Physics::FrameModel
{
  public:
	bool HasBody(std::string_view body) const override { return body == "lift"; }

	Sim::Transform BodyAt(std::string_view /*body*/, double simSeconds) const override
	{
		return {{kLiftSpeed * simSeconds, 0.0, 0.0}, glm::dquat{1.0, 0.0, 0.0, 0.0}};
	}

	std::function<glm::dvec3(const glm::dvec3 &)> GravityAt(double /*simSeconds*/) const override
	{
		return [](const glm::dvec3 &) { return kGravity; };
	}
};
```

The ground sample's model (`source/samples/ground/src/Ground.cpp`) has no bodies at all, only
gravity: a frame model is how a game gets gravity even with nothing on rails.

### Bodies and a vehicle

The ground sample makes a static ground, a dynamic rover on wheels and a lander the flight
model flies (`source/samples/ground/src/Ground.cpp` and `Vehicles.cpp`, shortened):

```cpp
registry.emplace<Sim::Transform>(ground, Sim::Transform{{0.0, -kGroundHalfExtents.y, 0.0}});
registry.emplace<Sim::InFrame>(ground, GroundFrame());
registry.emplace<Physics::Body>(ground, Physics::Body{Physics::BodyKind::Static, "ground"});

registry.emplace<Sim::Transform>(rover, Sim::Transform{{0.0, wheel.stands, 0.0}});
registry.emplace<Sim::InFrame>(rover, GroundFrame());
registry.emplace<Physics::Body>(rover, Physics::Body{Physics::BodyKind::Dynamic, "rover", 800.0f});
registry.emplace<Physics::Velocity>(rover);
registry.emplace<Physics::FlightControls>(rover);
registry.emplace<Physics::Wheels>(rover, "rover"); // defs/wheels/rover.yaml
registry.emplace<Sim::Helm>(rover, player);

// The lander's body and place are made as the rover's, and then:
registry.emplace<Physics::Handling>(
    lander, Physics::Handling{.vertical = kLanderThrust, .maxSpeed = kLanderSpeed});
registry.emplace<Physics::FlightControls>(lander, LanderControls(false, kLanderStands, true));
```

The bodies appear in Jolt at the next step. The rover has no `Handling`, so the flight model leaves it to its
[wheels](#vehicles-on-wheels), whose service the world has from its start-up:

```cpp
definitions.Load<Physics::TyreDefinition>(
    Physics::kTyresDirectory, Serialise::FormatVersion{Physics::kTyresVersion});
definitions.Load<Physics::WheelsDefinition>(
    Physics::kWheelsDirectory, Serialise::FormatVersion{Physics::kWheelsVersion});
Physics::WheeledVehicles::Attach(world, physics).Define(definitions);
```

### Rails and a local frame

A kinematic plate rides the lift's rails, and a crate in the lift's local frame rides on the plate
(`RoomTests.cpp`, "a plate on the room's rails carries a crate in its local frame with the
lift"):

```cpp
const entt::entity plate = fixture.Add(BodyKind::Kinematic, "plate", {0.0, 0.0, 0.0});
registry.emplace<Physics::OnRails>(plate, "lift");
registry.emplace<Physics::LocalFrame>(plate, "lift");
const entt::entity crate = fixture.Add(BodyKind::Dynamic, "crate", {0.0, 1.3, 0.0});
registry.emplace<Physics::LocalFrame>(crate, "lift");
```

After two seconds both are 4 m along X, and the frame has two Jolt worlds, its own and the
lift's (`FrameCount(kRoom) == 2`). `RailsPlace` and `FrameOrigin` say where rails and local
frames are at any time without stepping, so a game can place an entity before its first step;
`RailsVelocity` says how a place on rails moves relative to a local frame over a step, as a kinematic
body on them is given its `Velocity`: a berth 220 m out on a deck turning at 0.025 rad/s moves across
it at 5.5 m/s, though the deck's local frame does not turn.

### Shapes from data

A shape file is YAML read by the definition registry; a later mount overrides an earlier one. From
`source/engine/physics/tests/PhysicsTests.cpp` ("shapes are definitions a mod can override"),
the base defines `shapes/ships/courier.yaml` as:

```yaml
version: 1
kind: Capsule
radius: 2
halfHeight: 6
```

and a mod's file of the same path makes it `kind: Sphere` with `radius: 3`. A compound lists its
parts, each with its own offset and turn (a turn is x, y, z, w); from the same suite's shape file
test, two parts, the bar turned to lie along x, all raised 1 m in the body:

```yaml
version: 1
kind: Compound
offset: [0, 1, 0]
parts:
  - kind: Sphere
    radius: 1
    offset: [-3, 0, 0]
  - kind: Box
    halfExtents: [0.2, 3, 0.2]
    turn: [0, 0, 0.70710678, 0.70710678]
```

The game loads and defines them:

```cpp
Sim::DefinitionRegistry definitions{fileSystem};
definitions.Load<ShapeDefinition>("shapes", Serialise::FormatVersion{1});
physics.DefineShapes(definitions);   // defines "ships/courier" (the mod's sphere) and "crate"
```

### Flying

The ground sample reads its keys into `FlightControls` each frame and sends a command only when
they change (shortened from `source/samples/ground/src/GroundGame.cpp`, `GroundGame::PollInput`):

```cpp
Physics::FlightControls controls = m_input->Read(input);
if (controls == driven.sent)
	return;
driven.sent = controls;
shell.World().Commands().Push(Physics::SetFlightControls{shell.Player(), m_driven, controls});
```

### Reading contacts

A rule that reacts to a sensor reads `Contacts()` from a system ordered after `physics`. The
transit module's gated slots do so (`source/engine/transit/include/jettison/transit/Slot.h`,
`Crossed`):

```cpp
for (const Physics::ContactEvent &contact : physics.Contacts())
{
	if (contact.phase != Physics::ContactPhase::Began || !contact.sensor)
		continue;
	// contact.first and contact.second are the pair, in entity order
}
```

The dock suite collects impacts the same way, keeping beginnings that are not sensors
(`source/engine/dock/tests/Fixture.h`).

### Joining bodies

A door hung on a post, which its motor pulls shut, and opened by a command
(`source/samples/ground/src/Jointed.cpp` has the ground sample's gate and trailer):

```cpp
physics.AttachJoints(world);

// A hinge turns about the joint's X: here, up.
const glm::quat upright = glm::angleAxis(glm::half_pi<float>(), glm::vec3{0.0f, 0.0f, 1.0f});
const entt::entity hinge = registry.create();
registry.emplace<Physics::Joint>(
    hinge, Physics::Joint{
               .kind = Physics::JointKind::Hinge,
               .first = {post, {0.1f, 0.0f, 0.0f}, upright},
               .second = {door, {-0.6f, 0.0f, 0.0f}, upright},
               .limits = Physics::JointLimits{-1.8f, 1.8f},
               .motor = Physics::JointMotor{.maxLoad = 150.0f, .spring = {0.3f, 0.4f}}});
registry.emplace<Physics::JointDrive>(hinge, Physics::JointAim::Position, 0.0f);

world.Commands().Push(Physics::DriveJoint{sender, hinge, {Physics::JointAim::Position, 1.5f}});
```

### Picking

The shell picks against the snapshots as the camera it last drew drew them
(`source/engine/app/src/Application.cpp`), in the frame the game picks in (`Game::PickIn`):

```cpp
const Math::DRay ray = Render::ScreenRay(
    Render::ActiveCameraView(m_pScene->Registry()), point, glm::dvec2{width, height});
return m_pPicker->CastRay(
    m_simStepper->Previous(), m_simStepper->Current(), m_simStepper->Alpha(), space->frame, ray.origin,
    ray.direction, kPickDistance, {.ignore = space->ignore, .statics = space->statics});
```

A click is answered as it is made, paused or not. The shell marks a hit where it was, with the
surface's normal, names it in an overlay, and logs what was picked and how far off, or "Picked
nothing". Each frame it picks under the cursor too, where the cursor is over the scene rather than
a window, and outlines what it is over in a fainter, narrower line than a selection's; not in a run
with `--frame-step`, whose frames are the same every run. A pick reaches 50 km (`kPickDistance`). A
game whose `PickSpace` sets `statics` false picks and hovers only what moves.

### Seeing the bodies

The dev tools draw the bodies as Jolt has their shapes: the overlay `bodies`, Physics shapes in the
[Views panel](rendering.md#the-debug-views) (F1), or the console's `bodies on`. Each body of the frame the game picks in (`Game::PickIn`) is drawn by
Jolt's own debug renderer in wireframe, every edge of its shape's triangles, compound parts and
offsets included, over the scene: static bodies grey, kinematic amber, dynamic green and sensors
violet, and characters cyan. A game that picks in no frame draws none.

It is presentation, as a pick against the snapshots is: `SnapshotPicker::DrawBodies` places each
body as `CastRay` does, between the two newest snapshots at the alpha the frame shows, from its
shape's definition built as Jolt builds it, so the lines sit on the proxies and read no simulation
state. The picker's frame is the scene's coordinates, as a pick's ray is cast in them, and the lines
go to `Render::DebugDraw`, which takes the camera off in double precision. Nothing runs until it is
turned on, the picker making Jolt's renderer at its first draw. Jolt picks a round shape's detail by
its distance from the camera. Jolt's `JPH_DEBUG_RENDERER` is on in the Debug and Release
configurations the presets build (`source/external/CMakeLists.txt`); it adds drawing code and no
state, so no step, save or hash changes with it. The physics suite holds a box, a mesh and a
compound of two placed parts to the corners Jolt draws.

```bash
scripts/capture.sh --ground bodies.png --run "bodies on"
```

## Limits and open work

- A drawn mesh node collides as one convex hull: the baker makes no convex decomposition, so a
  concave part needs `collision-` nodes ([a model's collision shape](#a-models-collision-shape)).
- A sensor sees a character walking through it, the contact's speed the character's walk, and does
  not hold it up or stop it. A character makes no contact with static ground or kinematic bodies,
  its body being kinematic: what it stands on is its `CharacterState`'s.
- A character keeps contacts for at most 256 bodies a walk (Jolt's default). Past them it walks by
  those Jolt's broad phase gave first, which a world loaded from a save, its broad phase built anew,
  may give in another order; the first time, physics logs it.
- A character in the air is not steered by its controls, and characters meet each other only as
  bodies, through what each stands on or walks into.
- A height field is one shape whole, defined once, so ground that changes is another world's ([terrain](terrain.md)).
- A joint breaks as one end leaves its local frame, rather than taking the other along. A limit Jolt's
  position solver corrects a joint out of may show no load for that step. A joint to the world is held within
  10 km of its local frame's origin, a float's millimetre: farther out, hold it to a static or kinematic body.
- A vehicle on wheels takes what it drives on for still and pushes nothing back
  ([what else is left out](#vehicles-on-wheels)).
- Point, cone and swing-twist joints are not there yet: the last come with ragdolls
  ([J141](kanban/01-to-do/process/p3-dl-j141-what-scope-leaves-out-revisited.md)).
- A portal's exits are the game's `Transit::Portals::Locate`, a definition: one at a place added
  while the world runs is located from the game's own state, since the check a load makes of the
  exits runs before physics takes the save's models.

## Decisions

The settled choices (Jolt in the simulation, a Jolt world per local frame, gravity from the game's
frame model, frames defined while the world runs as state, contacts from Jolt's cache, picking as a
command, saves without Jolt's state, joints on entities of their own, wheels that keep nothing, layers as definitions, a model's collision
file) are in [decisions](decisions.md#physics). How the
module was built is in [history](history.md).

## Source

The module is `source/engine/physics` (`jettison_physics`), depending on `core`, `math`, `platform`,
`profile`, `reflect`, `serialise`, `sim` and `vfs`. It links Jolt privately, so Jolt's headers and its AVX2
flags stay inside it.

| Header | Holds |
| --- | --- |
| `source/engine/physics/include/jettison/physics/PhysicsWorld.h` | `PhysicsWorld`, `PhysicsSettings`, `FrameModel`, contacts, casts and overlaps, `Pick` and `Picked` |
| `source/engine/physics/include/jettison/physics/SnapshotPicker.h` | `SnapshotPicker`, `PickOptions`: picks against the snapshots, and draws their bodies as Jolt has their shapes (`DrawBodies`, `BodyLine`) |
| `source/engine/physics/include/jettison/physics/Components.h` | `Body`, `BodyKind`, `Velocity`, `OnRails`, `LocalFrame`, `RunTimeFrame`, `RegisterTypes` |
| `source/engine/physics/include/jettison/physics/Character.h` | `Character`, `CharacterControls`, `SetCharacterControls`, `CharacterControlsRefused`, `GroundState`, `CharacterState` |
| `source/engine/physics/include/jettison/physics/Joint.h` | `Joint` and its parts, `JointDrive`, `DriveJoint` and its refusal, `JointBroken` |
| `source/engine/physics/include/jettison/physics/Shape.h` | `ShapeDefinition`, `ShapeKind`, `HeightField`, `BuiltShape`; `SurfaceTriangles` and `SampleHeights`, a shape as Jolt has it |
| `source/engine/physics/include/jettison/physics/CollisionFile.h` | A model's collision file: `WriteCollisionFile`, `ReadCollisionFile`, `CheckCollisionShape`, `BuiltParts`; `ConvexHullPoints`, Jolt's convex hull builder |
| `source/engine/physics/include/jettison/physics/Layer.h` | `LayerDefinition`: a collision layer and what it meets; `LayersMeet`, the rule over them |
| `source/engine/physics/include/jettison/physics/Parts.h` | `PartsDefinition`, `Parts`, `PartState`, `DrivePart` and its refusal, the parts' events, `VehicleParts` |
| `source/engine/physics/include/jettison/physics/Wheels.h` | `WheelsDefinition`, `TyreDefinition` and their parts, `Wheels`, `WheelsShown`, `WheeledVehicles`, and one wheel's functions |
| `source/engine/physics/include/jettison/physics/Flight.h` | `Handling`, `FlightControls`, `SetFlightControls`, `Thrust`, `Reason`, `StepFlight` |

Tests: `source/engine/physics/tests/PhysicsTests.cpp` (bodies, shapes, offsets and compounds,
layers and groups, capacities, the bodies drawn), `CharacterTests.cpp` (characters walked up steps
and a slope and stopped by a steeper one, carried on a turning deck the same every run, saved and
loaded mid-walk, and refused), `CollisionFileTests.cpp` (collision files written
and read, refused, simplified convex hulls, and bodies colliding as a file's shape where its box
would not, and meshes kept as Jolt built them, whole and damaged), `HeightFieldTests.cpp` (rays at each triangle, a crate and a ball over the join of two, holes, a world
saved among them pinned to a state hash, fields refused, and fields kept as Jolt built them, whole and damaged), `RoomTests.cpp` (a frame model's rails, local frames, gravity and quiet steps),
`JointTests.cpp` (each kind of joint, limits, motors, breaking, sleep, a machine of joints saved mid-swing and
rewound to the bit, on any number of threads, pinned to a state hash, and saves refused),
`PartsTests.cpp` (parts driven out, back and half way, two vehicles apart, stood on, saved half way, on
any number of threads, and refused),
`WheelsTests.cpp` (a wheel's ray and spring, its grip, by surface too, and the power shared out, each alone; a cart
driven, braked, slid by its handbrake and on ice, saved mid-turn to the bit, pinned to a state hash; and a
definition refused for each thing wrong with it),
`RunTimeFrameTests.cpp` (a frame defined while the world runs, a place added, saved, loaded and
refused, [J115](kanban/03-done/simulation/p2-ft-j115-frames-and-places-added-while-running.md)) and
`ReplayTests.cpp` (a recorded run pinned to a state hash, saves, and the rebuild across Jolt
versions). Run them with `ctest --test-dir build/clang-debug -R '^physics$'`. The baker's suite is
`bake_collision` (`source/tools/collision/tests/BakeTests.cpp`: a model with `collision-` nodes and
one without, baked the same twice and collided with).
