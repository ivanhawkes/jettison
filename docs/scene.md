# Scenes

A scene is what the player sees: the cameras, lights, meshes, sky and effects of one view of a game,
held apart from the simulation that decides what happens. This document covers the scene
(`engine/scene`): its file, its components, its layers, the proxies that show simulation entities in
it, the systems that update it each frame, and its camera rigs. It also covers the spatial index
(`engine/spatial`), which answers "what is near this point" for the simulation.

The two sit on opposite sides of the engine's split: the scene is
[presentation](glossary.md#presentation)'s world, the spatial index the
[simulation](glossary.md#simulation)'s.

## Concepts

| Term | Meaning |
| --- | --- |
| [Scene](glossary.md#scene) | `Scene::Scene`: an EnTT registry of presentation components, loaded from and saved to a scene file. It names no GPU device. |
| Scene entity id | `SceneEntityId`: the name a scene file gives an entity (`id: deck`). Parents, orbit targets and clip bindings refer to entities by it. `FindById` looks one up. |
| Authored state | What the scene file says: a transform, a mesh, a light. Saved back exactly. |
| Runtime state | What the engine or a game works out each frame: a clip's pose, a camera rig's pose, a game's placement of a body. Never saved. |
| Built entity | An entity a game makes rather than the file authors, tagged `BuiltComponent`. The writer leaves it out. |
| [Layer](glossary.md#layer) | `Scene::Layer`: environment, traffic or effects. Each layer can be hidden. |
| [Proxy](glossary.md#proxy) | A scene entity that shows a simulation [entity](glossary.md#entity) (`SimProxyComponent`), placed from the simulation's [snapshots](glossary.md#snapshot). |
| [Group](glossary.md#group) | A thing made once and placed many times: a file in the scene's own format. An entity that names one is a placement, and what it is given are the group's parts. |
| Camera rig | A piece of code that places a camera: orbit, chase, cockpit or map (`scene/CameraRigs.h`). |
| Spatial index | `Spatial::Octree`: an octree over points, answering sphere queries. |
| Frame indices | `Spatial::FrameIndices`: one spatial index for each [frame](glossary.md#frame-coordinates), kept from the simulation's components every [step](glossary.md#step). |

## How it works

### The scene and its file

A scene is a registry of the components in `scene/Components.h`, plus those of `engine/animation`
that its update drives. The renderer reads it; the scene knows nothing of the renderer. What an
entity draws is named, never held: a model by its virtual path (`models/crate.glb`), or a procedural
shape (`sphere`, `box`, `icosphere`, `cubesphere`, `ring`, `cylinder`), which the renderer loads
or makes. Every path in a file is a virtual path, so a mod can shadow any model, material or clip a
scene names ([files, packs and mods](files-and-mods.md)).

The file is YAML, read and written through the reflection archives (`serialise/Archive.h`;
[persistence](persistence.md)). It is at format version 3 (`Scene::kFormatVersion`). A file of any
other version is refused, and so is a field the scene does not know, with its path and line:

```text
Scene.entities[0].camera.far: 'Scene.Camera' has no saved field 'far' (line 5)
```

There are no migrations: until player testing, formats change in place and the files that use them
are rewritten ([decided](decisions.md#persistence)).

A file is a list of entities. Each entity is a record with an `id` and any of these fields:

| Field | Becomes | Described in |
| --- | --- | --- |
| `parent` | `ParentComponent`: the transform is relative to this entity | here |
| `layer` | `LayerComponent` | [Layers](#layers) |
| `transform` | `TransformComponent`: translation (double), rotation (Euler radians), scale | [coordinates](coordinates.md) |
| `camera` | `CameraComponent`, and `OrbitCameraComponent` if it has an `orbit` | [Camera rigs](#camera-rigs) |
| `light` | `LightComponent`: a point or spot light with a range, optionally animated, of a [shape](rendering.md#light-shapes), with a maker's profile or a pattern; its colour its own, or a [flame's](rendering-effects.md#the-colour-of-fire); and how much of it lights the [haze](rendering.md#light-shafts) | [rendering](rendering.md) |
| `room` | `RoomComponent`: the box of the entity's transform, in which what is heard rings, and its sides that stand open | [audio](audio.md#rooms) |
| `probes` | `ProbeVolumeComponent`: the box of the entity's transform, which is lit by the light that bounces in it, and the metres between its probes | [rendering](rendering.md#rooms-lit-by-probes) |
| `decal` | `DecalComponent`: a marking laid over what is in the box of the entity's transform, its material, its order over others and how often its picture repeats | [rendering](rendering.md#decals) |
| `door` | `DoorComponent`: the box of the entity's transform, through which a room is heard from outside it, and how far open it is | [audio](audio.md#doors) |
| `air` | `AirComponent`: how warm, damp and dense the scene's air is, by which far sounds are dulled; none is a vacuum, which [no sound crosses](audio.md#a-vacuum-outside) in a scene that has a structure | [audio](audio.md#outdoors) |
| `structure` | `StructureComponent`: what carries the sounds fixed to it to its rooms, by the name of how it sounds | [audio](audio.md#structures) |
| `soundRanks` | `SoundRanksComponent`: the level's set of sound ranks, by name, in force where the game asks for no other | [audio](audio.md#which-set-is-in-force) |
| `sun`, `sky` | `SunComponent`, `SkyComponent`: the scene's one directional light and its environment | [rendering](rendering.md) |
| `haze` | `HazeComponent`: the scene's haze, by its light, its density at the entity's place and the metres it thins over; the share of the sun's and the lamps' light it sends on (`albedo`), and whether it fills only the box of the entity's transform (`boxed`) | [rendering](rendering.md#haze) |
| `fog` | `FogComponent`: fog placed by hand, a box or a ball by the entity's transform, by its density, its light, its soft edges, its billows and their drift, optionally animated | [rendering](rendering.md#fog-placed-by-hand) |
| `mesh` | `MeshComponent` (a model or a shape, a material, and a scale on its glow, `emissiveScale`), and `RigComponent` for a model | [rendering](rendering.md) |
| `body`, `atmosphere`, `rings` | `BodyComponent`, `AtmosphereComponent`, `RingsComponent` | [rendering](rendering.md) |
| `particles`, `forceField`, `outline`, `mask`, `grade` | `ParticleEmitterComponent`, `ForceFieldComponent`, `OutlineComponent`, `MaskComponent`, `ColourGradeComponent` | [effects](rendering-effects.md) |
| `group`, `changes` | `GroupComponent`: the group placed here, and what this placement changes in it | [Groups](#groups) |
| `transformAnimation`, `animation`, `clip`, `control` | a rotation, a model's clip player, a clip file's player (`ClipPlayerComponent`), a model's control file (`AnimationControlComponent`) | [animation](animation.md) |

Every entity gets a `TransformComponent`, the identity if the file gives none.

The loader and the writer share one check of what a file may say (`Validate`, in
`scene/src/Scene.cpp`), so the writer cannot produce a file the loader refuses. A number's own limits are its
field's ([reflection](persistence.md#reflection)), and [`--describe`](app-shell.md#a-description-of-what-is-read) tells them.
`Scene::Check` tells every fault of a file rather than the first, for [`--check`](app-shell.md#a-check-of-what-is-written). The
check refuses, among others:

- an empty or repeated id, one with a `/`, which is a [group's part](#groups)'s alone, or a `parent`, orbit `target`, clip binding, particle `frame` or `leavesIn` that
  names no entity, or parents that close into a loop, named;
- more than one active camera, sun, sky, haze, air, set of sound ranks or colour grade, or an empty name for a set; a colour grade with a negative blend;
- a mesh with both a model and a shape, or neither; a `color` on a model; an `innerRadius` on
  anything but a ring; a negative `emissiveScale`;
- a path that is not a virtual path (`../models/arm.glb`);
- an atmosphere or rings without a mesh of a shape, or a body without a name;
- a light with no positive range, cone angles on a point light, or both a `color` and a `flame`; a flame that is in no mount or gives no light;
- a light with a side its [shape](rendering.md#light-shapes) has not, a tube or a panel that is a spot, a profile on any but a point or a ball, or a pattern on any but a spot;
- fog with no size, or a ball of it with an `edge`;
- a room with no size, no sound named, an edge that is no number of metres, or a mouth that is no side of it; a door with no size, or not open by 0 to 1;
- probes with no size, a spacing that is no number of metres above 0, or a margin that is none from 0;
- air that is not from -100 to 100 degrees, with a humidity that is not from 0 to 1, or a pressure that is not above 0 and to 1000 kilopascals.

Loading replaces the scene. `Scene::Load` and `Scene::LoadText` read and check the whole file
first, then clear the scene and make its entities, and a file that fails leaves it empty, with the
error naming the file. The game's scene is read through the mounts (`Scene::Load(files, path)`), so
a mod's `.patch.yaml` beside it
changes it and a whole file replaces it ([layering](files-and-mods.md#layering-definitions)).

A scene built with a `Resource::ResourceManager` loads each model's rig through it (the model's
node hierarchy, which places the mesh within its file). One built without refuses a file with a
model, so tests that need no assets load scenes of shapes alone. `Scene::Clear` and
`Scene::Destroy` release the rigs they loaded.

`Scene::Generation` counts the times the contents were replaced. The renderer compares it to know
when to rebake the environment and release what the new contents no longer draw.

### Authored and runtime state

A saved scene is the file that was loaded
([coding standards](coding-standards.md#components-and-state)), so runtime state lives in its own
components or fields, which the writer never reads:

| Runtime state | Held in |
| --- | --- |
| A rotation's angle, a clip player's time | `RotationAnimationComponent`, `ClipPlayerComponent::time` |
| A clip's pose of an entity | `NodePoseComponent` |
| A game's placement of a body | `PlacementComponent` |
| A camera rig's pose | `CameraPoseComponent` |
| A model's rig | `RigComponent`: a scene file's models are given it as they load, and a game that builds a model's entity gives it one, or the model is not drawn and the scene's update warns of it, once a model |
| Things that stand still, with no entity for each | `StillThingsComponent`, which a game makes, with their models' rigs ([rendering](rendering.md#still-things)) |
| The composed world transform | `WorldTransformComponent` |
| A layer's hidden flag | `HiddenComponent` |
| What a game built | any entity tagged `BuiltComponent` |
| A group's part | `GroupPartComponent`, which names its placement |

The writer saves only entities with a `SceneEntityId` that are neither built nor a group's part, sorted by id.
The scene suite's round-trip tests run the update for ten seconds and check that the saved text has
not changed.

### Groups

A lamp is a stand, a shade, a light and its glow. A group is that lamp made once, in a file of its own under `groups/`,
and placed as often as wanted ([an example](#a-group-placed)). The file is a scene file: the same version, fields, checks
and reader, with one entity that has no parent, the group's root.

**A placement** is an entity with a `group`. As the scene loads, each entity of the group is made under it, the root its
child, so where the placement goes and what layer it is in they do too. A placement may have a mesh or a light of its own.

**Names.** A part's id is its placement's, a `/`, and its own in the group: `lamp-2/bulb`. So two placements never clash.
An authored id may not have a `/`.

- **From outside** a part is named as any entity is, by its whole id: another entity's `parent`, an orbit's `target`, a
  clip's node, the particles' `frame`, a [sequence's](animation.md) role, a [speaker's](ui.md) string, a console command.
- **Inside** a group a name is of that group: its bulb's `parent: stand` is `lamp-2/stand` in one placement and
  `lamp-3/stand` in the next. A group that names something it does not have is refused, so nothing in it reaches out.

**Changes** are a list of patches of the group's file, by the rules a mod's `.patch.yaml` keeps
([layering](files-and-mods.md#layering-definitions)), without a `version`. The order is the group's file, the mods'
patches of it, then the placement's own. So a patch of the group reaches every placement, and what a placement says for itself stands over it. A
mod adds to a placement's list with `!append`.

**A group may place others**, whose parts' ids go on: `desk-1/lamp/bulb`. A placement changes a part two groups down
through the `changes` of the one between.

| Refused, naming the group, the placement and the reason | |
| --- | --- |
| What a scene has one of | A sun, a sky, a haze, air, a set of sound ranks, a colour grade, an exposure or an active camera |
| Any number of roots but one | |
| A group in itself | The chain is named |
| More than 8 groups deep, 65,536 parts in a scene or an addition, 16 MiB a group's file and patches, or 256 letters a part's id | A group is a mod's to write |

**Saving** writes the placement and its changes, never a part. So what a game does to an authored part as it runs is not
in the file, as what it builds is not.

**As the scene runs**, two calls bring a group and take it away. The rest of the scene goes on: its generation, and with
it the renderer's particles and fades, its sounds and the sequences that play.

- `Scene::AddGroup(id, path, transform, parent)` places one. It is the game's, tagged `BuiltComponent` with its parts,
  so no file has it. One that cannot be placed throws, and adds nothing.
- `Scene::DestroyTree(entity)` destroys any entity and all that is under it, what a game hung there included, and
  releases its rigs. Its sounds stop at the audio's next update. `Scene::DestroyUnder(parents)` does so for all that
  is under several, in one walk of the scene.

**A group too large for one frame** comes by `Scene::BeginGroup`, as those of a [terrain's clusters](terrain.md#clusters) do (J192). A thread of the
scene's own reads, patches, parses and checks it, one group at a time in the order asked. `Scene::ContinueGroup` then makes its entities, as many a
call as the caller has steps for, two a part: first every entity with its place, since any may name any other, then the rest of each, both in the
file's order. So they are those `AddGroup` would make, in the same order.

Where a frame waits for it instead, by `AddGroup` or a scene's file, a group's file of 64 KiB or more is cut between its entities and read on every core (`SharesOf`, J199), nearly all of the time being the YAML's. One a mod patches, or that is not laid out as a list of entities, is
read by one thread, and so again is one with an error, which then names its line.

- **Until it is whole** the group is the scene's alone: a game neither changes nor destroys a part of it, and a change of its file waits. Whoever asked
  for it keeps it from being seen.
- **All that is placed of a file is of one reading of it.** Where the rest of the scene has read the file anew since, the group is read again from that.
- **Let go before it is whole** (`Scene::DropGroup`), what was made of it goes, and a reading not begun is not made. A scene that closes waits for the
  one being read.

**Parts that stand still** have no entity in a group brought by `BeginGroup`, or by `AddGroup` asked to part it (J192). They are rows of the
[still things](rendering.md#still-things) of what they are under, so that a level's crates and rocks cost a frame next to nothing. The reader parts the group, before any of it is made.

- **Which:** a part that is a model where it stands and no more, with nothing under it and named by nothing in its group. One with a layer, a material, a glow, a light, an animation or anything else of its own is an entity,
  and so is one whose scale mirrors it. Once its model is in, so are the things of one that has a room or a door, a skin, or more mesh nodes than a still thing may.
- **Named, it is an entity** from then on: `Scene::FindById`, by which a game, a sequence's role and the console find a part, makes it the one it would have been, placed, posed and drawn whole in that frame. Its row is marked as out
  (`Scene::kTakenOut`). Its antialiasing begins anew, and no other thing's does. It goes back when its group is read again.
- **Not named, it is not in the registry:** a game that walks every `MeshComponent` does not meet it.
- **Who has every part an entity:** a placement in a scene's file, and an `AddGroup` that does not ask. So nothing that is saved is ever a row.
- **A change of its file** makes every part of the placements it changes an entity, until they are read again.

**Hot reload.** Where resources reload, a group's file changed, or a mod's patch of it added, changed or removed, changes
every placement in place (`Scene::ReloadChangedGroups`, the frame system `scene.reload`). A part whose record is as it
was is not touched. A changed one is made again on the entity it was, so what names it and what a game put on it hold,
while its animation starts again. A part no longer in the file goes, with what is under it. If the scene could not load
as it would then be, nothing changes and the log says why. A scene's own file is read again only by the shell's reload.

**A group is only seen.** A server reads no scene, so what a group needs in the simulation, its collision for one, the
game's definition of the same thing gives ([why](streaming-a-world.md#what-a-piece-is)): it is that body which is run into, cast at and
picked, whether the part has an entity or none. A scene file has no field for a
sound, only for the [room](audio.md#rooms) it is heard in: a game puts its `Audio::SoundComponent` on the part it is heard from, found by its id.
### Layers

A scene's content is split into three layers, so a developer can hide one to see the others and a
game can show its parts separately:

| Layer | Holds |
| --- | --- |
| `environment` | What the scene file places: ground, buildings, bodies, platforms. |
| `traffic` | What the simulation places: vehicles, loads, debris. |
| `effects` | Beacons, markers and other transient visuals. |

An entity's layer is its own `layer`, or else its parent's, up to the environment at a root, so a
platform's parts are in the platform's layer unless one says otherwise.

`Scene::SetLayerVisible` shows or hides a layer. The visibility is held in the registry's context
(`LayerVisibility`), so it outlasts a load. The scene update tags every entity of a hidden layer
`HiddenComponent`, and the renderer neither draws a hidden mesh nor lights the scene with a hidden
light. The sun and the sky are drawn whatever their layer. The shell's Scene panel has a checkbox
for each layer ([app shell](app-shell.md)).

### Proxies of the simulation

A proxy holds the simulation entity's identifier (`SimProxyComponent::simEntity`) and finds it in
the snapshots, since presentation never holds a reference into the simulation's world. Every frame,
in the sync phase, the shell places each proxy from the two newest snapshots, interpolated as [the
stepper](simulation.md#snapshots-and-the-stepper) describes (`Scene::SyncSimProxies`): it writes the
proxy's own runtime fields (`SimProxyComponent::shown`, `position`, `orientation`), which take the
place of its transform's translation and rotation and keep its scale, under a game's
`PlacementComponent` and a clip's pose as the transform's would be, so the authored transform is left
alone and the turn is composed with no Euler angles made and read back. The position stays a double, in the entity's frame.
A snapshot finds an entity by its index, through a table `Sim::Capture` makes, rather than by a
search. A proxy whose entity
is not in the snapshots stays where it was; the events that say why are presentation's to act on.

The sync also works out each proxy's `velocity` once a step, for what is heard from it
([audio](audio.md#doppler)): what the step moved the entity by in its frame, over the step's time, the same for a
dynamic body, one on rails and one in a moving local frame. It has none until two snapshots show it in one frame. A step that changes it by more than 5 m/s,
30 g at 60 steps a second, is taken for a jump, such as a teleport or a correction, and the velocity
before it is kept for that step alone; a change that lasts is seen a step late.
`Scene::CarriedBy` answers for any entity: the simulation entity it shows or is part of, and how fast that goes.

A [prediction](simulation.md#prediction) corrected to its server's state moves its entity outside a
step. `Scene::CorrectSimProxy(proxy, before, after)` keeps the proxy drawn where it was, in its
runtime `correction` and `correctionTurn`, and the sync fades them over the frame's real seconds, a
twentieth left after 100 ms: a correction is drawn as a quick pull rather than a jump. One that moves
the entity more than 25 m, which a pull would only smear across the screen, is drawn there at once.

The engine does not make proxies. Only the game knows what a vehicle looks like, so the game builds
each proxy, tags it `BuiltComponent`, and gives it a `SimProxyComponent`. Ground is no proxy, since it never
moves: `Scene::AddTerrain` makes a built entity for a [terrain](terrain.md#what-is-built) and one under it for each cluster, whose tiles
and group come and go under that ([clusters](terrain.md#clusters)).

### The frame

The scene is updated in the shell's frame loop: `sim.sync` places the proxies, then `scene.update`,
the camera rigs (`camera.rig`), a cinematic (`camera.sequence`), [clothes](characters.md#clothes)
(`scene.clothes`) and audio run in the presentation phase before the render reads the scene. The whole order, and how a game slots its systems in by
name (`Game::RegisterFrame`), is in [the app shell](app-shell.md#the-frame).

`scene.update` is `Scene::SceneUpdateSystem::Update`. In order, it:

1. advances rotation animations and clip players;
2. poses each model from its rig, once the rig has loaded, and samples each clip file's clip onto
   the entities bound to it (`NodePoseComponent`);
3. composes every world transform in double precision, throwing on a parent cycle;
4. tags the entities of hidden layers.

It returns the clip events crossed in the frame (`ClipEventFired`) for the game to hear, a model's
clips' among them, whose tag events it applies ([clip events](animation.md#clip-events)). A model
whose rig has not loaded is not drawn, and a clip its rig lacks leaves it at rest
([animation](animation.md#a-gltf-models-rig)).

### Camera rigs

A rig turns what the player does into a camera pose (`CameraPose`: a double position and an
orientation). Every rig smooths what the player moves (angles, zoom, a chase's lag) but follows its
target exactly: a camera trailing a target at orbital speed by one frame's smoothing would sit far
off centre and swim, so the target's position is added in double precision every frame, unfiltered.
The smoothing (`SmoothingFactor`) is exponential, so it lands in the same place at any frame rate.

| Rig | For | Placed by |
| --- | --- | --- |
| `OrbitCamera` | Looking at a target from any side: yaw, pitch, and a distance that zooms by ratios | A scene file's `camera.orbit` (`OrbitCameraComponent`), `UpdateOrbitCameras` |
| `ChaseCamera` | Behind a vehicle; its rotation follows the target's with a lag | `PilotCameraComponent`, or a game's own system |
| `CockpitCamera` | In the seat, rigid with the target, with a free look held in a cone about a rest pitch (`restPitch`, negative looks down) that it starts at and centres to | `PilotCameraComponent` |
| `MountedCamera` | A fixed view of a vehicle from outside: an eye and a focus in its frame, its rotation followed with the chase's lag, and an optional pan about the focus, over an arc or all the way round, at a rate that can change | `PilotCameraComponent` |
| `MapCamera` | Looking down on a plane from a logarithmic zoom, panned and focused | A game's own system |
| `CameraTransition` | Easing from one rig's pose to another's, whose destination may move | Both camera components |

A rig writes the camera's `CameraPoseComponent`; a camera with none is where its `CameraComponent`
puts it. The pose's `carrier` is the entity the camera goes with, which the engine's rigs set to their target and a
game's own rig may set, for the listener ([audio](audio.md#doppler)). `UpdatePilotCameras` runs after `UpdateOrbitCameras`, so a pilot camera's pose wins. A
pilot camera is runtime only: a game adds it, since what it follows is a proxy the game made.
Switching between its views is a transition, never a swing, since every rig follows the
target all the time; with no transition set it is a cut. A cinematic places the camera last, over what the rigs left, in its
player, which the camera is seen from while it plays ([animation](animation.md)). A camera has a near plane and no far one
([depth](coordinates.md#depth-reversed-z-with-an-infinite-far-plane)). Its `flares`, from 0 to 1 and 0 unless given, is how strongly bright lights
flare in its lens ([lens flares](rendering-effects.md#lens-flares)).

### The spatial index

The simulation needs to ask what is near: the vehicles within a sensor's range, the obstacles in a
vehicle's way. Jolt's broadphase answers for physics alone. The spatial index is the simulation's
own answer, and deterministic: what a query returns depends on the positions alone, never on the
order things were indexed in.

The spatial index is an octree over points (`Spatial::Octree`). A node's cube splits into eight when it
holds more than a leaf's capacity (64), and its children merge back when their subtree holds half
that. A crowded place is in small leaves and empty space in large ones. The root cube is a power of
two metres on a side, so every node's centre and size are exact in double. A point outside the root
cube is held apart from the tree, where every query looks, and does not count towards a split or a
merge.

| Query | Returns |
| --- | --- |
| `QuerySphere(centre, radius)` | Everything within the radius, on it included, in identifier order |

Every structure decides membership through the same functions (`Spatial::InSphere`,
`Spatial::InBox`, `Spatial::DistanceSquared` in `spatial/Queries.h`), so the octree agrees to the
last bit with the brute-force walk its tests compare it with. Entities are points: a query for
things with extent widens its radius by the largest extent it cares about, then tests each extent
itself.

`Spatial::FrameIndices` keeps one index for each frame. It indexes every simulation entity with a
`Sim::Transform` and a `Sim::InFrame`, at its transform's position, in that frame's index. An entity
between frames (`Sim::kNoFrame`) is in none. `FrameIndices::Attach` registers the simulation
[system](glossary.md#system) `spatial`, which brings every index up to the registry as the step's
systems begin.

```mermaid
flowchart LR
    reg["Simulation registry<br/>Transform + InFrame"]
    sys["system 'spatial'<br/>FrameIndices::Update"]
    a["Octree<br/>frame A"]
    b["Octree<br/>frame B"]
    readers["Readers ordered after 'spatial'<br/>(steering, a game's sensors)"]
    reg --> sys
    sys --> a
    sys --> b
    a --> readers
    b --> readers
```

A reader orders itself after `spatial` (`FrameIndices::kSystemName`), as steering does
([AI](ai.md)); a system that must run before the step moves anything, such as behaviour trees,
orders itself before it.

The index is not state. It is made from the components each step, so a save does not hold it, and a
world loaded from a save has it from its next step. Why an octree, and not a grid or a loose octree,
is in [decided](decisions.md#scenes).

## Using it

### A scene file

The ground sample's scene (`source/samples/ground/assets/scene/main.yaml`) is a camera, a lamp and
the ground. The rover is not in it: the game builds its proxy as the scene loads.

```yaml
version: 3
entities:
  - id: camera
    camera:
      position: [0, 4, 10]
      rotation: [-0.3, 0, 0]
      fov: 60
      near: 0.1
      active: true
  - id: lamp
    transform:
      translation: [0, 30, 10]
    light:
      type: point
      color: [1, 0.95, 0.85]
      lumens: 50265000
      range: 200
      active: true
  - id: ground
    transform:
      translation: [0, -0.5, 0]
      scale: [200, 0.5, 200]
    mesh:
      shape: box
      color: [0.35, 0.45, 0.3]
```

A child and a layer, from the test content (`source/test/content/scene/vesper.yaml`): a deck marking
in the effects layer, placed relative to its parent.

```yaml
  - id: built-10
    parent: built-3
    layer: effects
    transform:
      translation: [2.9700000286102295, 0.04500000178813934, -32.099998474121094]
      rotation: [0, 0, 0]
      scale: [0.648, 0.02, 2.5704005]
    mesh:
      shape: box
      color: [0.92, 0.92, 0.9]
```

An orbit camera, from `source/test/content/scene/orbit.yaml` (its transform left out here), framing
the entity `highport`:

```yaml
  - id: camera
    camera:
      position: [2, 2, 2]
      rotation: [-0.6154797, 0, 0.7853982]
      fov: 50
      near: 0.5
      active: true
      orbit:
        target: highport
        distance: 1500
        yaw: 0.8
        pitch: -0.1
        minDistance: 840
```

### A group placed

A lamp in `groups/lamp.yaml`:

```yaml
version: 3
entities:
  - id: stand
    mesh:
      model: models/lamp.glb
  - id: bulb
    parent: stand
    transform:
      translation: [0, 1.4, 0]
    light:
      type: point
      range: 5
      active: true
```

A scene with two, the second reaching less far and with something hung on it:

```yaml
  - id: lamp-1
    group: groups/lamp.yaml
  - id: lamp-2
    transform:
      translation: [3, 0, 0]
    group: groups/lamp.yaml
    changes:
      - entities: !merge=id
          - id: bulb
            light: {range: 3}
  - id: moths
    parent: lamp-2/bulb
    particles: {rate: 4}
```

A mod that reddens every one, in its `groups/lamp.patch.yaml`:

```yaml
version: 3
entities: !merge=id
  - id: bulb
    light: {color: [1, 0.3, 0.2]}
```

A game that shows one while something is near:

```cpp
const entt::entity stall = shell.Scene().AddGroup("stall", "groups/stall.yaml", place);
// ... and once it is far off:
shell.Scene().DestroyTree(stall);
```

### Loading, updating and saving in code

From `source/engine/scene/tests/SceneTests.cpp`: a scene of shapes alone needs no resource manager,
and its update never reaches the file.

```cpp
Scene scene;
scene.LoadText(kSceneWithoutModels);
const std::string first = scene.SaveText();

const SceneUpdateSystem update;
for (int frame = 0; frame < 100; ++frame)
	update.Update(scene.Registry(), 0.1f);
CHECK(scene.SaveText() == first);
```

### A game's proxy

The ground sample builds its vehicles' proxies when a scene loads (`GroundGame::BindVehicles`, in
`source/samples/ground/src/GroundGame.cpp`). Each is a [group](#groups) placed, so the vehicle's look is a file, and
built, so the writer leaves it out:

```cpp
const entt::entity proxy = shell.Scene().AddGroup("truck", "groups/truck.yaml");
scene.emplace<Scene::SimProxyComponent>(proxy, truck);

// And a wheel, one for each its definition has:
const entt::entity wheel = scene.create();
scene.emplace<Scene::BuiltComponent>(wheel);
scene.emplace<Scene::TransformComponent>(wheel, axle, kWheelTurn, size);
scene.emplace<Scene::ParentComponent>(wheel, proxy);
Scene::MeshComponent mesh;
mesh.shape = Scene::Shape::Cylinder;
mesh.color = kTyreColour;
scene.emplace<Scene::MeshComponent>(wheel, std::move(mesh));
```

The shell's `SyncSimProxies` then places the proxy every frame, and its children, the hull and the wheels, go with it.
The proxy is not scaled, or its scale would skew a wheel turned.

### A game's camera

The ground sample drives its own `ChaseCamera` in a presentation system ordered after `camera.rig`
and before `camera.sequence` (`GroundGame::RegisterFrame`; the registration is shown in [the app
shell](app-shell.md#the-frame)). Its `PlaceCamera` sets the rig's target to the driven vehicle's interpolated
transform, calls `m_camera.Update(deltaTime)`, and writes the pose into the active camera's
`CameraPoseComponent`.

### Hiding a layer

```cpp
scene.SetLayerVisible(Scene::Layer::Traffic, false);
```

From the next `scene.update`, the traffic layer's meshes and lights are tagged `HiddenComponent` and
not drawn.

### Querying the spatial index

A world attaches the frame indices before the systems that read them ([steering a
vehicle](ai.md#steering-a-vehicle)). A reader finds its frame's index and queries it, as steering
does (`source/engine/ai/src/Steering.cpp`):

```cpp
if (const Spatial::Octree *index = m_indices.Find(frame))
	index->QuerySphere(agent.position, reach, near);
```

The results' order is fixed, as `source/engine/spatial/tests/SpatialTests.cpp` shows: identifier
order.

```cpp
Spatial::Octree index;
index.Insert(Entity(7), {100.0, 0.0, 0.0});
index.Insert(Entity(3), {-100.0, 0.0, 0.0});
index.Insert(Entity(5), {0.0, 100.0, 0.0});
CHECK(index.QuerySphere({0.0, 0.0, 0.0}, 100.0) ==
      std::vector<entt::entity>{Entity(3), Entity(5), Entity(7)});
```

## Limits and open work

- Layers are for visibility only; nothing loads a scene layer by layer.
- No test covers layer visibility (`SetLayerVisible`, `HiddenComponent`).
- The spatial index holds points; an entity's extent is the querying system's to test.

## Decisions

The settled decisions on the spatial index (the octree, the index made each step) are in
[decided](decisions.md#scenes); formats changing in place is under
[Persistence](decisions.md#persistence). How the scene and its index came to be is in
[history](history.md).

## Source

| Module | Key headers |
| --- | --- |
| `engine/scene` | `scene/Scene.h` (the scene and its file), `scene/Components.h` (every component), `scene/SceneSystems.h` (the update, the camera systems, the sequence system), `scene/SimProxies.h`, `scene/Terrain.h`, `scene/CameraRigs.h`, `scene/Shape.h`, `scene/Sequence.h` ([animation](animation.md)) |
| `engine/spatial` | `spatial/Octree.h` (structure and settings), `spatial/Queries.h` (membership and order), `spatial/FrameIndices.h` |

Headers are under `source/engine/<module>/include/jettison/`. The tests are
`source/engine/scene/tests` and `source/engine/spatial/tests`; `SpatialBenchmark.cpp` measures the
octree.

`scene` depends on `animation`, `core`, `ecs`, `geometry` (the wave a light moves by is registered there,
as a material's is, and a terrain's index), `math`, `reflect`, `resource`, `serialise`, `sim` and
`vfs`. `spatial` depends on `core`, `math`, `profile` and `sim`, and is `DETERMINISTIC`
([coding standards](coding-standards.md#simulation-code)). Neither depends on `render`.
