# Animation and cinematics

Animation moves parts of a [scene](glossary.md#scene) over time: a crate turning on its axis, a glTF
model's swinging arm, a rig of clamps built from scene entities. Cinematics take the camera for a
while: a sequence of shots on rails, with a fade and letterbox bars, then the camera handed back.
Both are [presentation](glossary.md#presentation) alone: nothing here touches the
[simulation](glossary.md#simulation), so an animation shows what happens in a game and never
decides it.

The code is in two modules. `engine/animation` holds clips, their sampling and their playback, and
reads glTF rigs and clip files. `engine/scene` holds the components that play them on a scene's
entities, and the sequencer (`scene/Sequence.h`).

## Concepts

| Term | Meaning |
| --- | --- |
| Track | Keyframes for one path (translation, rotation or scale) of one node, interpolated linearly, by steps or by cubic spline (`Animation::Track`) |
| Clip | Named tracks and, for a clip file's, named events, with a duration (`Animation::Clip`). Every kind of clip is sampled the same way (`Animation::Sample`) |
| Rig | A glTF model's node hierarchy, its mesh nodes with each one's skin bound to it, and its clips (`Animation::Rig`), read from the model file apart from the renderer |
| Clip file | `animations/<name>.clip.yaml`: clips of tracks on named nodes, which a player binds to scene entities (`Animation::ClipFile`) |
| Binding | One of a clip file's node names tied to one scene entity (`Scene::ClipBinding`). A node may be bound to several entities, which then move alike |
| Clip event | A named moment in a clip, heard as playback crosses it (`Animation::ClipEvent`). The game gives the name its meaning. Not a simulation [event](glossary.md#event) |
| Tag | A dotted name an entity holds that says what it is doing or feeling (`face.mood.angry`, `speech`), a query for a parent matching it ([tags](cues.md#tags), `Cues::TagsComponent`) |
| Control file | `animations/<name>.control.yaml`: layers and rules that choose, by an entity's tags, the clips its model's layers play and the shapes set, machines whose states follow one another, and name the limbs and the look sent to targets (`Animation::ControlFile`) |
| Blend space | `animations/<name>.blendspace.yaml`: clips at points of a character's locomotion velocity, which a player plays blended by where the velocity falls, kept in step on their sync markers (`Animation::BlendSpace`) |
| Rotation animation | A steady turn about an axis (`Animation::RotationAnimationComponent`) |
| Sequence | `cinematics/<name>.sequence.yaml`: shots of a camera on rails, a fade, letterbox bars and events on one timeline (`Scene::Sequence`) |
| Shot | A stretch of a sequence: a rail the camera flies along, a point it looks at, a field of view, and a blend from what came before (`Scene::SequenceShot`) |
| Key track | What a shot's rail, aim, pan, tilt, zoom, roll and focus and a sequence's fade each are: values at times, each with the easing the time to it is spent by (`Scene::SequenceTrack`) |
| Rail | The points a shot's camera flies through, on a centripetal Catmull-Rom spline, in a role's frame |
| Role | A name a sequence uses for a scene entity (`pad`, `ship`). The game binds each role to an entity as it plays the sequence; rails ride that entity's [frame](glossary.md#frame-coordinates) |

## How it works

### Three ways to move an entity

The engine has three kinds of animation. Each is a component that the scene's update
(`Scene::SceneUpdateSystem`, the frame system `scene.update`) advances in the presentation phase.
The update then composes the world transforms ([scenes](scene.md#the-frame)).

| Kind | Component | In a scene file | Moves |
| --- | --- | --- | --- |
| A steady turn | `Animation::RotationAnimationComponent` | `transformAnimation: {axis, speed}` | The entity, about its axis in its own frame after its authored, posed or placed turn, at `speed` radians a second |
| A glTF clip | `Animation::AnimationPlayerComponent` | `animation: {clip, speed, loop, playing}` on an entity with a model | The model's own nodes, joints and mesh placement |
| A clip file's clip | `Scene::ClipPlayerComponent` | `clip: {file, name, nodes, speed, loop, playing}` | The scene entities bound to the file's nodes |

This diagram shows how each kind reaches the screen and the speakers in one frame.

```mermaid
flowchart LR
    rot["RotationAnimationComponent"] --> world
    gltf["AnimationPlayerComponent<br/>+ the model's Rig"] --> skel["SkeletonComponent<br/>each mesh node's pose and joint matrices"]
    clipfile["ClipPlayerComponent<br/>+ its ClipFile"] --> pose["NodePoseComponent<br/>on each bound entity"]
    pose --> world["WorldTransformComponent<br/>composed in double"]
    skel --> render["Renderer"]
    world --> render
    clipfile --> events["ClipEventFired"] --> sounds["cues, and who answers them"]
    gltf --> events
```

Every kind keeps its running state out of what is saved
([authored and runtime state](scene.md#authored-and-runtime-state)); a scene file that sets a
player's `time` is refused: `no saved field 'time'`.

The update clamps a frame's time to a tenth of a second, so a long frame (a load, a breakpoint)
plays as 0.1 s rather than jumping.

### Clips and sampling

A clip is the same structure whatever it moves (`animation/Clip.h`). Each track holds its keys'
times and values. A value is four floats: x, y, z, w for a rotation, the first three for a
translation or a scale. A cubic-spline track holds three values a key (in-tangent, value,
out-tangent), as glTF lays them out. `Sample` holds a track's first value before its first key and
its last after its last key. It slerps rotations the shorter way and normalises them. A weight track
(`TrackPath::Weight`) moves one morph target's weight of its node's mesh (`Track::shape`), its value
in x.

### A glTF model's rig

A model's file carries its rig: the node hierarchy, its mesh nodes, each with a skin of its own or
none, and its clips.
`Animation::ReadGltfRig` (`animation/RigLoader.h`) reads it through the resource manager, on the
I/O worker, from the file's one parse (`Geometry::GltfFile`, which reads a
[cooked](rendering.md#the-cooked-model) file too), which the renderer's geometry is
made from too, so the file is read once for both ([models](rendering.md#models-and-textures)).
Posing a rig on the CPU waits on no GPU device and needs no module that has one.

The model file's parse accepts a binary `.glb`, or a `.gltf` with its buffers embedded, since a
resource's decode is given only the file's own bytes. The rig loader refuses a file with no nodes
or no mesh node, a file whose mesh nodes take more than 65,536 joints from their skins together
(each takes its skin's whole list, so one skin named from many nodes multiplies), and a clip whose
sampler gives other than a value for each key (three for a cubic spline), which `Sample` would read
past, or a weights channel other than a weight for each key and target, or on a node whose mesh has no
targets. Its mesh nodes are those the file's scene draws (`Geometry::SceneNodes`: the default scene's,
or scene 0's, or every node of a file with none), as the collision bake reads them, and the renderer's
models are made for the same.

A node named `socket-<name>` is an empty that marks where something attaches (Manifest's [art
standards](../../manifest/docs/art-standards.md#names)). The rig lists them by name, the prefix
taken off (`Rig::sockets`), and `Rig::SocketTransform` gives one's transform in the model's space,
at rest: a clip that moves a socket's parent does not move what it gives yet. Empties named `room-<sound>` and `door-<name>`, with
nothing under them, are boxes for what is heard (`Rig::rooms`, `Rig::doors`; [rooms and doors](rooms-and-doors.md)), at rest as well.

**Shapes** ([blend shapes](characters.md#blend-shapes), J52a). Each mesh node holds its mesh's morph
targets' names (`RigMesh::shapes`, `Geometry::GltfFile::TargetNames`) and their weights at rest
(`RigMesh::weights`): the node's own `weights`, or else its mesh's, or zeros, so two nodes sharing a
mesh keep their own. A glTF weights channel is read as a track for each target of its node's mesh,
glTF's runs of every target's weight at each key taken apart. The game's code sets weights by name
with an `Animation::ShapeWeightsComponent` on the entity, over what its clips, its layers or its rest give, on
every mesh node with a shape of that name; a mesh without the name ignores it, and while the
component is on the entity its rig is posed every frame. It is presentation's and no scene file
holds it. The console's `shape <entity> <name> <weight> | off` sets one on the scene's entity of that
id, or gives it back to the clip.

**Wrinkle regions** ([wrinkle maps](characters.md#wrinkle-maps), J52b). Each mesh node holds its
mesh's regions (`RigMesh::regions`, `Geometry::GltfFile::WrinkleRegions`): each one's drivers by
their shapes' places, with their gains, in shape order, and its own channel, the shape
`wrinkle.<region>`, if the mesh has one. A name under `wrinkle.` given to
`ShapeWeightsComponent` is added to its region's weight rather than set over the channel's.

**Pose drivers** ([correctives driven by the pose](characters.md#correctives-driven-by-the-pose), J78). Each
mesh's drivers (`Rig::poseDrivers`, `Geometry::GltfFile::PoseDrivers`) weigh its shapes by a joint's
rotation. `Rig::MeshPoses` applies them to the pose given, wherever it came from, in place of what the rest
gives those shapes, under the game's own weights.

**Control rigs** ([RigLogic in the engine](characters.md#riglogic-in-the-engine), J81b, J81f). A model
with rigs beside it (a MetaHuman's) has them bound to each entity drawing it
(`Animation::ControlRigComponent`), and `PoseRig` drives them after the layers, at the level the
renderer last drew, their solvers' quaternions from the pose. A name under `ctrl.` given to
`ShapeWeightsComponent` sets that control over the clip's channel of the same name and over the
pose; a control file's rule sets the channel.

Each frame, the update calls `Animation::PoseRig`, on the worker pool, each rig on one thread. It
advances the entity's `AnimationPlayerComponent`, wrapping a looping clip and holding one that does
not loop at its end, and samples its clip to a local pose, faded from the pose the player was in when
its clip changed; lays that over the rest, then each layer of an `AnimationLayersComponent` over it
in order, on its joints ([poses, cross-fades and layers](characters.md#poses-cross-fades-and-layers));
and from the result `Rig::MeshPoses` writes a pose for
each mesh node (`Animation::MeshPose`): the node's transform in the model's space, which places its
mesh within its file, or for a node with a skin the identity and a matrix for each joint, the joint's
transform in the model's space times its inverse bind matrix; and its shapes' weights, the
pose's, its pose drivers' where no clip gives them, and the component's over them, for the
renderer's [deform pass](rendering.md#the-deform-pass); and its regions' weights (`MeshPose::regions`),
each its drivers' weights times their gains, plus its channel's and the component's, clamped to 0
to 1, its channel's own weight then 0. So a clip also moves a mesh with no skin: its node is
posed, as a visor on a figure's neck is. Until the rig
has loaded, the entity has no `SkeletonComponent` and the renderer does not draw the model. A clip
the rig does not have is reported once, and the model is posed at rest.

### Tags and the control file

A model's clips, layers and shape weights may be chosen by the entity's tags through a control file
named by the scene file's `control` ([tag-based control](characters.md#tag-based-control), J52d,
where the rules are). The file is read through the resource manager as a clip file is
(`Animation::RegisterControlFileLoader`), its format in `animation/ControlFile.h`, and
`ReadControlFile` throws `Serialise::FormatError` naming the file and the rule for a layer named
twice or not at all, a rule on a layer the file does not name, a clip or a blend space on no layer,
two of a clip, a blend space and the voice on one rule, a blend space that is not a virtual path, a rule that plays and sets nothing, a tag that is not dotted names, a negative fade or speed, a weight outside 0 to 1,
or a shape of no name or a weight that is not finite.

Each frame, before the rig is posed, `Animation::RunControl` takes the entity's
`Cues::TagsComponent` and its `AnimationControlComponent`, which holds the control's layers and
shapes as they play, and `PoseRig` lays the control's layers over the player and under the game's,
on the worker pool as before. A new revision of the file builds the control again, so an edit is
seen at once. The game holds a tag with `Cues::HoldTag` and lets it go with `ReleaseTag` ([tags](cues.md#tags)); the
console's `tag <entity> <tag> [off]` does either on the scene's entity of that id, and a sequence's
tag track holds one over a span ([sequences](#sequences)).

**Machines** ([the guide](character-moves.md), J155). A rule may play a machine of the file in place of a clip: states, each
playing a clip, a blend space or another machine, and the ways between them, by tags, by values
(`Animation::ValuesComponent`, which the game sets each frame, and the velocity's own), at a clip's end or an event of it, and
after so long. A layer is in one state at a time and takes one way at most a frame. It has one player still, so a change of state cross-fades as a
change of rule does. `ReadControlFile` lays a state's own machine out in its place, so what is played is one list of at most
256 states (`kMostControlStates`), and refuses, naming the machine, the state and the way, whatever could not come about: a way to no
state, a state no way leads to, a way that asks nothing, the end of what loops. The file read again, a layer stays in the
state of the same name with its clip where it was. The scene update logs once for each file what it asks for in vain: a clip its
model lacks, an event the clip lacks, or a value the game has not set a second after it began. `Scene::DescribeControl` says what each layer is
doing and why it left what it did before, for the Animation panel and the console's `animation <entity>`; `value <entity>
<name> <number> | off` sets a value. A machine shows what the game has decided, as all of this does: nothing in the simulation waits on it.

A rule with `voice: true` plays the lip sync of the line the entity says, its `SpeechComponent`, held at
the voice's time ([lip sync](characters.md#lip-sync)). A layer's shape name ending in `*` is every shape
that starts so (`Rig::ShapeMask`).

### Blend spaces

A model's player, a layer of the game's or a control file's rule plays a blend space in place of a clip
([blend spaces](characters.md#blend-spaces), J55, where the format and the blending are, and [sync
markers and clip speed](characters.md#sync-markers-and-clip-speed), where its sync, rate and events
are). The file is read through the resource manager as a control file is
(`Animation::RegisterBlendSpaceLoader`), and `ReadBlendSpace` throws `Serialise::FormatError` naming
the file for what cannot blend. The scene update loads each blend space a model's player, layer or
loaded control file names before it poses the rigs, and `PoseRig` plays it, on the worker pool, at
the velocity of the entity's `Animation::LocomotionComponent`, which the game sets each frame; a
blend space not loaded yet plays the rest. The console's `locomotion <entity> <x> <y> <z> | off`
sets the velocity on the scene's entity of that id, on its model's axes, or takes it away.

### Feet, hands and gaze

A character's feet stand on the ground under them, its hands reach what they are sent to, and its neck,
head and eyes turn to what it looks at (J60). The control file names the chains: `limbs`, each three
joints with the way it bends, its limits and its fade, a foot's with its sole; and `look`, the joints that
share a turn and the eyes that look on from them. Its format is in `animation/ControlFile.h`, and
[an example](#feet-on-steps-and-a-look) below. The game sets the targets on the entity's
`Animation::PoseTargetsComponent`, in the model's space, and `PoseRig` solves them over the layers and
the shapes and under the control rigs (`source/engine/animation/src/PoseTargets.cpp`), on the worker
pool as before. All of it is presentation: the simulation reads none of it.

- **A limb** is turned and bent by the triangle its two bones make, so its end is at the target exactly
  where it can be, and turned as the target asks, or as the pose had it. It bends the way the pose bent
  it, and where that is all but straight, the way of its `bend`. A target past its reach is pointed at,
  and `flex` and `swing` hold it: its bones never stretch. A target set is faded in over `fade`
  and one taken away is faded out from where it was; at none the pose is its own to the bit.
- **A foot**, a limb with a `sole`, stands on the ground the game gives, the grid physics found
  ([characters](physics.md#characters)): at the highest of the cells its sole is over, tilted to their
  normals by no more than `tilt`, raised by what the clip lifts it, so the stride is the clip's. It is
  never in a cell's ground, and stands over it by no more than the rise within one. Its height eases to
  other ground, and the body, the joint the legs hang from, moves with the lower foot, eased
  slower. A step up moves the model at once: `GroundTarget::elevation` takes that out, so a standing
  foot stays where it stood. With no ground given, in the air, the feet fade back to the clip's.
- **A look** turns its joints together towards the target, an even share each, over the pose, so a clip's
  own nod is kept. They turn no further than `turn` from the way the body faces, no faster than
  `speed`, and slow as they arrive. Each eye then looks at the target exactly from where it is, within
  `eyeTurn` of straight out of the head, in place of the pose's eyes.
- **A MetaHuman's eyes** turn by her rig's look controls, `CTRL_expressions.eyeLookUpL` and its like, so
  the lids and the skin round them follow. How far each turns its eye is measured as the rig is bound
  (`BindControlRig`). They are set over the clip's and under the game's own shape weights. An eye no
  control rig turns is turned by its joint.
- **Beside a spoken line** each keeps its own: the line's clip moves the mouth's controls, and the look the
  neck, the head and the eyes' look controls alone ([lip sync](characters.md#lip-sync)).

The console's `look <entity> <x> <y> <z> | off` and `reach <entity> <limb> <x> <y> <z> | off` set a
target on the scene's entity of that id, in its model's space. The solve reads a node's scale as even.

### Clip files

A clip file moves a rig built of the scene's own entities: a clamp's post, arm and jaw, each an
entity with a mesh. The file names nodes, and a player binds each name to entities. So one file
moves every rig built to the same names, and the rig needs no model. Where a berth's clamps close on
a docked vehicle, on its box's sides or on the shape of its collision file, is the docks'
(`Dock::Docks::FindClampGrips`, [docks](docks.md#where-the-clamps-grip)); the game's dressing places
and scales each clamp's rig there, and leaves a clamp with no grip stowed.

A file is read through the resource manager (`Animation::RegisterClipFileLoader`): read and
parsed on the I/O worker. `ReadClipFile` checks the file as it reads it, and
throws `Serialise::FormatError` naming the file for any of these:

- a clip named twice, a track on no node, or a path given twice for one node in a clip;
- times that are not finite, are negative or do not rise, or a value missing for a time (three a
  time for a cubic track);
- a cubic rotation track, since a tangent to a rotation is not a turn about the axes;
- an event with no name, or outside its clip.

A rotation is written in radians about X, then Y, then Z, as the scene's transform turns. It is
slerped between keys the shorter way, so keys must be less than half a turn apart. A clip's
duration is its last key's or last event's time.

A `ClipPlayerComponent` sits on one entity and plays one clip of one file on the entities its
bindings name, which need not include its own. Each frame, the scene's update:

1. loads each file a player names the first time it is named, and holds it while the update lives;
2. checks the player's file, clip and bindings, as any of them or the entities bound may change:
   the clip exists, every node it moves is bound, every binding names a node of the file, and
   every bound entity has a transform. What is wrong is reported when it changes, and the rig is left
   as authored;
3. advances the player's time by the frame's time times its `speed` (a negative speed plays it
   backwards), and collects the events crossed;
4. samples every track and writes each bound entity's `NodePoseComponent`.

`NodePoseComponent` is made again every frame. For each path a clip moves, its value replaces the
authored transform's when the world transform is composed; every other path keeps the authored
value. An entity no clip is bound to any more is back as authored the next frame.

Because a file is checked again each frame, the players that use a clip file pick up a reload of it ([files, packs and mods](files-and-mods.md#resources)).

### Clip events

Playback crosses each event once, in the order met (`Animation::AdvanceClip`):

- **Forwards**, an event fires as the time reaches it. One at the end of a clip that does not loop
  fires as the end is reached, and not again while the clip is held there.
- **Backwards** is the mirror: an event fires as the time comes back to it.
- **Looping**, a clip's end is its start, so an event at either fires as it wraps. A frame that
  passes over a whole lap fires each event once.
- **A time set outside the clip** is first taken to the nearer end, firing nothing. So a player
  whose time is set past its clip's end shows the rig at the end, without the events that would
  have brought it there. A rig first seen already closed looks so.

The update returns the events crossed in a frame as `Scene::ClipEventFired`: the entity whose player
crossed it, and the event's name.

**A glTF clip's events** ([J54](kanban/03-done/characters/p2-ft-j54-clip-events-sync-markers-and-speed.md)) are authored in Blender as its action's custom
property `events` (the Action editor's sidebar, Custom Properties, of the type Python): each event's
name to its time in seconds, or to a list of its times, `{"step": [0.25, 0.75], "hold:body.stride":
0.25}`. A time is the frame over the scene's frame rate, as the exporter writes the clip's keys, frame
0 at 0. Exported with Custom Properties on, they are the clip's extras, which the reader checks
(`Geometry::GltfFile::Marks`) and the cook keeps beside the foot contacts it finds ([sync markers
and clip speed](characters.md#sync-markers-and-clip-speed)); an event past the clip's last key
lengthens it. A model's players fire them by the rules above (`PosePlayer`), so a speed change, a
loop's wrap or a frame longer than a lap fires each once. A cross-fade's new clip fires its events
through the fade, and the pose faded from, held, fires none; each layer fires its own clip's, but a
layer of no weight. `PoseRig` gathers them on the entity's `SkeletonComponent::events`, and the
update hands them on once every rig is posed, the models' before the clip files'.

**Tags from events.** An event named `hold:<tag>` holds the tag on the entity whose model plays it,
and `release:<tag>` lets one hold on it go (`Animation::kHoldTagEvent`), so a clip drives its
control file ([tags and the control file](#tags-and-the-control-file)), which reads them the next
frame. A hold lasts until an event or the game lets it go, whatever plays meanwhile, so a clip changed
between the two leaves its tag held. A tag that is not dotted names is refused as the rig is read,
naming the file and the clip.

The shell sends each as a [cue](cues.md) of its name from the player's entity, but for the two that hold and
release a tag, which are the tag's own cues. An [event sound](audio.md#event-sounds) that names it is
heard from where that entity is, and a game's code may answer it too. A step's cue, `foot.left` or `foot.right`, says
what it lands on and how fast ([cues](cues.md#cues)).

### Sequences

A sequence is a short film over the game. It takes the camera from the game's camera rigs, flies it
through its shots and hands it back. The rigs keep running under it the whole time, so it hands the
camera back to wherever they have it by then, not to where it took it from.

**Roles.** A shot's rail, and the point it looks at, are in the frames of roles. A role is a name
that the game binds to a scene entity as it plays the sequence (`SequencePlayerComponent::roles`).
A role the game does not bind is the scene's entity of that id, if there is one. The role's world
transform, with its scale taken off, is the frame. So a rail round a moving
[platform](glossary.md#platform) rides it as it moves, in double precision, as exact far from the
origin as near it. A shot with no `frame` has its rail in the scene's own coordinates.

**Keys.** A shot's `rail`, `lookAt`, `fov`, `roll`, `focus`, `pan` and `tilt` are each a track of their own, so one may
start after another and end before it. A key has a `time` from the shot's start, a value (`at` for a point, `value` for a
number) and perhaps an `easing`: how the time to it from the key before is spent, the shot's own where it says none.
A track is held before its first key and past its last. The short way stays: a value alone holds, and two go from the
shot's start to its end by the shot's easing.

**Rails.** A rail is a centripetal Catmull-Rom spline through its points (Barry and Goldman's form,
the ends' missing neighbours reflected through them). It neither overshoots nor loops where points
bunch. The camera flies it at an even speed, measured by a table of the spline's length at 32
samples a span (`kRailSamples`). The shot's easing (`Math::Easing`) spends the shot's time along
that length. A rail of one point holds the camera still. A rail of keys has the camera at each point
at its time, and at an even speed along the curve between them but for the key's easing; the same point in two keys
running waits there. The camera's up is its frame's +Y, turned
by the shot's `roll`: degrees anticlockwise about its view, as the camera sees it, from the shot's
first value to its second, eased as the rail is. With no `roll` it is 0.

**Looking.** The camera looks at `lookAt`, a point in the `look` role's frame, or in the shot's own
frame when there is no `look`. Its field of view goes from the shot's first value to its second.
With no `fov` it is the camera's own. The other ways of moving a camera are [below](#camera-moves).

**Depth of field.** A shot with an `aperture`, an f-number, is drawn as a lens of that field of view
draws it, sharp at its `focus` and blurred before and behind, if it is a lens a real camera has
([depth of field](rendering-effects.md#depth-of-field)). The focus is in metres, from the shot's
first value to its second, eased as the rail is; with none it is the distance from the camera to the
point it looks at. In place of metres a focus may name a `role` (and a point `at` in its frame), and then follows its
depth along the view, whichever way it or the camera moves; from one role to another is a pull of focus. A shot with no aperture is sharp throughout. The blur comes in and goes as the
camera does, and between two shots with a lens their focus and f-number are blended.

**Shutter and flares.** A shot's `shutter` is the share of the frame its camera's shutter is open for, from 0, where nothing is blurred by its motion, to 1; a film camera's is 0.5
([motion blur](rendering-effects.md#motion-blur)). Its `flares`, from 0 to 1, is how strongly bright lights flare in its lens ([lens flares](rendering-effects.md#lens-flares)).
Both are 0 unless given, and blended as the camera is.

<a id="camera-moves"></a>**Camera moves.** What a film crew's camera does, and the shot's field for it. The ground sample's sequence
[`moves`](sample-game.md#its-sequences) has a shot of each.

| Move | How |
| --- | --- |
| Dolly, truck, pedestal, crane, arc | `rail` |
| Travelling with a subject | `frame: vehicle` turns with it. `follow: vehicle` goes with its place alone, in the axes of `frame` (the scene's for none), and `lag` has it trail by that many seconds |
| Pan, tilt | `pan` and `tilt`, degrees to the left of the frame's -Z and up from it, in place of a point to look at |
| The aim from one subject to another, whip or slow | Keys of `lookAt`, each a point `at` in its `role`'s frame (`look`'s where it names none), passed on a curve as a rail's are |
| Zoom, roll | `fov`, `roll` |
| Dolly zoom | `dollyZoom`, in place of `fov`: the metres of height the frame takes in at what the shot looks at, whatever the distance, so that stays as large. No wider than 150 degrees, as the camera comes up to it |
| A subject held off the centre | `framing`: where it is, as shares of the frame's width from the left and its height from the top. Level, exact for any shape of window, and rolled or zoomed no matter |
| Pull of focus | `focus`, of metres or of roles |
| Handheld | `handheld`: a `strength` and a `speed`, 1 each if left out, and a `seed`; or the strength alone |
| There and back, or round again | The sequence's `loop`, `back` or `round` ([looping](#looping)) |
| Anything easier drawn than written | `camera`, [a glTF's](#a-camera-from-blender) |

A lag is worked out for a role going straight between two frames, for which it is exact, so it does not depend on
the frame rate: at a steady speed the camera is where the role was `lag` seconds ago. It is measured in the shot's
frame, so on a platform in orbit give the platform as `frame`. Each shot's lag runs from the sequence's start, so a
shot cut to is trailing already.

A hand's sway is a sum of three slow waves for each of its six motions, at a strength of 1 up to 0.6 degrees of pan and
tilt, 0.3 of roll and 15 mm of drift. It comes of the seed and the shot's time alone, so it is the same in every run and
at any frame rate, and each wave is whole turns of the shot, so a shot played round again has no step in it.

**Hair.** A shot with `cinematicHair: true` has [hair at its best](rendering.md#two-qualities-of-hair), through any blend
to or from it, and the shell gives back what was before when it ends.

**Blends.** This diagram shows one sequence's timeline.

```mermaid
flowchart LR
    g1["game camera"] -- "first shot's blend" --> s1["shot 1"]
    s1 -- "blend 0: a cut" --> s2["shot 2"]
    s2 -- "shot 3's blend,<br/>from shot 2 held at its end" --> s3["shot 3"]
    s3 -- "blendOut" --> g2["game camera,<br/>wherever the rigs have it"]
```

The game's camera is blended in over the first shot's `blend`, and back in over the sequence's
`blendOut`. A later shot blends from the one before, held where it ended. A blend of 0 is a cut.
Blends are eased in and out (cubic). A blend moves the camera along a straight line, or round a role
the shot names with `around`, and the point it looks at along a line, with only the up and the roll blended (the roll as an angle about the view, so
two shots looking opposite ways, one upside down, still blend to a valid camera), so a shot's
subject stays in view
([decided](decisions.md#animation-and-cinematics)). For the game's camera, that point is along its
view, as far out as the shot's subject is from the shot's camera. A straight blend goes through
what lies between its ends, so its rail should start on the game camera's side of what it circles.
A blend round a role (`around: ship`) swings the camera on an arc about the role's origin instead:
its direction from the origin turns from one end's to the other's, round the up where they are
opposite, and its distance goes from one end's to the other's, so it is never nearer the role than
the nearer end. The blend out swings by a role of its own (`blendOutAround`).

**Weight, bars and fade.** The weight is how much of the camera is the sequence's, from 0 (the
game's) to 1, rising over the blend in and falling over the blend out; the letterbox bars and the
sequence's own colour grade follow it. A sequence's `grade` (`lut` and a `strength` from 0 to 1,
default 1, refused without a table or out of range) is blended in over the scene's by that weight
([blending two grades](rendering-effects.md#colour-grading)). The fade is an amount keyed by time,
linear between keys and held past them, in the sequence's `fadeColor`.

<a id="looping"></a>**Looping.** A sequence with `loop: back` runs to its end, back the way it came, and there again; one with
`loop: round` starts again from its end. A player's `loop` stands over the file's. Either goes on until the player is
removed (`sequence stop`, Escape), which cuts to the rigs' camera, or until a game sets the player's `loop` to
`Once`: it then goes back to its start if it is on its way there, plays to its end and blends out. A loop has no
`blendOut` till then, and blends in from the game's camera the first time alone. Played back, its first shot has no blend;
played round, that blend is from the last shot's end, as any later shot's is. With no such blend, a loop round is a cut
unless its rail ends where it starts.

**Ground ahead.** Over a [terrain](terrain.md#clusters) a player says what far places its camera will be at in the next 10 s (`SequencePlayerComponent::ahead`), looked at every half second, so that the ground is
ready where it cuts to. Its first shot is not foreseen: a game asks for that ground itself before it plays the sequence.

**Exposure.** A shot's `exposure` is the [exposure value](rendering.md#exposure) it holds over the scene's, by the share of a blend that is
the shot's; between two shots that each have one it is mixed. A scene that adapts goes on adapting to the frame underneath, and shows
what it has come to once the shot is over. A shot with none starts, where it is cut to, settled on its own light; `exposure: eye` has it start where the shot before was and adapt
as an eye does.

**Events.** A sequence's events (`Sequence::events`) are crossed by the rules a clip's are: one is
heard as the time moves on from it, and those at the end as the end is reached, each once. The clock
is the sequence's own, in double precision, so a duration that is not a float's still ends. `SequenceSystem::Update` returns them as `SequenceEventFired`, with
the camera that played them. In a loop each is heard once each time round: on the way there, and not while the sequence
runs backwards. The shell sends each as a [cue](cues.md) of its name, from the entity of the `role` it names, so
an [event sound](audio.md#event-sounds) that answers it is placed there; one of no role is flat.

**Tags.** A sequence's `tags` are tracks, each a tag a role's entity holds while the sequence's time
is from its `start` until its `end` ([tags and the control file](#tags-and-the-control-file)), so a
cinematic can turn a face angry and back. The system holds them again each update from what its
players have then, so a player removed by anything, `sequence stop` included, lets its tags go on the
next. A span is a span whichever way it is played, so in a loop a tag is held each time the time is within it, backwards too.

#### Lights

A sequence's `lights` are tracks of what lamps do while it plays, over what the scene says of them
(`Scene::SequenceLight`). They are presentation's, saved and hashed nowhere. A scene may have a lamp off (`active: false`):
a track lights it all the same.

| Field | Meaning |
| --- | --- |
| `roles` | The lights, one or more. No two tracks may name the same |
| `delay` | Seconds each role is behind the one before it, so a line lights a bank or a corridor |
| `brightness` | Keys: a share of the lamp's own lumens, 0 off, past 1 allowed (default 1) |
| `color` | Keys: a colour in place of the lamp's own |
| `flicker` | [A flicker](rendering.md#lights-that-flicker) over the brightness, its `start` a time of the sequence; each role's is of a seed of its own |
| `hold` | `true`: the lamps stay as the last keys have them, with no flicker, once the sequence ends or is stopped |

The keys are those of any track, linear unless they say otherwise. How a lamp comes on is its easing: a filament warms over about a
tenth of a second, and a tube is on at once (`step`).

```yaml
lights:
  - roles: [lamp-1/bulb, lamp-2/bulb, lamp-3/bulb]   # tungsten, a bank every half second
    delay: 0.5
    brightness: [{time: 0, value: 0}, {time: 2, value: 0}, {time: 2.1, value: 1, easing: outQuad}]
    hold: true
  - roles: [sign]                                    # a tube that snaps on
    brightness: [{time: 0, value: 0}, {time: 4, value: 1, easing: step}]
  - roles: [tube]                                    # one that is dying
    flicker: {kind: tube, start: 5, strikes: 8, seed: 4}
events:
  - {time: 2, name: hall.lamps, role: lamp-1/bulb}   # the clunk, from the lamp
```

**Afterwards** a lamp goes back to the scene. One that is held is the sequence's until another sequence lights it, the scene is loaded
again, or a game removes its `Scene::LightLevelComponent`, which is where each frame's level is.

**In step.** A lamp's light is first seen in the first picture at or past its key, and an event at the same time is heard within a picture
of it. [A light's sound](audio.md#a-lights-sound) and [its sparks](rendering-effects.md#particles) follow the flicker itself, with no keys
of their own. The test content's dark hall has all of it (`scene/hall.yaml`, `sequence hall`), and the suite `hall` holds its
pictures to its sound.

### Playing a sequence

`Scene::SequenceSystem` runs as the frame system `camera.sequence`, after the camera rigs
(`camera.rig`) and before the audio listener (`audio.update`). A sequence plays on a camera entity
with a `SequencePlayerComponent`. The game adds the component; a scene file never holds one. This
diagram shows a player's life.

```mermaid
stateDiagram-v2
    [*] --> Loading: player added
    Loading --> Removed: the file fails
    Loading --> Waiting: the file is in
    Waiting --> Waiting: a role bound to nothing yet
    Waiting --> Removed: a role neither bound nor an entity id
    Waiting --> Playing: every role has a world transform
    Playing --> Removed: a bound entity is gone
    Playing --> Playing: a loop turns
    Playing --> Removed: the sequence ends
    Removed --> [*]
```

While loading or waiting, the player's time stays where it was set, so a game may bind a role to an
entity it has not shown yet. The first frame played shows the sequence at its set time, and the time
runs from the next. Each frame the system samples the sequence over the rigs' pose (or the camera's
authored one). It writes the pose and its field of view into the player, never into the rigs'
`CameraPoseComponent`, and the camera is seen from the player's pose while the player is on it
(`Render::ActiveCameraView`); when the player goes, the camera is the rigs' again, or as authored.
It also writes the fade, the bars, the weight and its grade into the player for the game to show. A problem
is logged once and the player removed, which leaves the camera to its rigs.

The shell shows the fade, the bars, the grade, the depth of field and the exposure of the first player it finds,
through `IRenderer::SetFade`, `IRenderer::SetLetterbox`, `IRenderer::SetSequenceGrade`,
`IRenderer::SetDepthOfField` and `IRenderer::SetExposure`. A game's own fade,
set later in the frame, wins over the sequence's. The output pass draws both after the tonemap and the colour grade
([effects](rendering-effects.md#post-processing)). The shell starts a sequence three ways:

| Entry point | Does |
| --- | --- |
| `Shell::PlaySequence(name, from)` (`app/Game.h`) | Plays `cinematics/<name>.sequence.yaml` on the active camera, from `from` seconds |
| Console `sequence <name> [seconds]` | The same, from the console |
| Console `sequence stop`, or Escape | Removes every player and clears the bars. Escape does so only after the open panels and the game's own `Back` have had it |

## Using it

### A clip file and a rig that plays it

The test content's clamp (`source/test/content/animations/pad-clamp.clip.yaml`, shortened) moves its
nodes and fires an event as the jaws bite:

```yaml
version: 1
clips:
  - name: close
    tracks:
      - node: clamp
        path: scale
        interpolation: step
        times: [0]
        values: [[1, 1, 1]]
      - node: arm
        path: rotation
        times: [0.8, 1.2, 1.6]
        values: [[0, 0, 0], [0, 0, -1.0], [0, 0, -1.75]]
      - node: jaw
        path: translation
        times: [1.6, 2.0]
        values: [[0, 0.7, 0], [0, 0.85, 0]]
    events:
      - {time: 2.0, name: clamp.closed}
```

A scene binds it to two clamps from one player, so each node moves both clamps' parts alike
(`source/engine/scene/tests/SceneTests.cpp`, `kClampScene`, shortened):

```yaml
version: 3
entities:
  - id: pad
    clip:
      file: animations/pad-clamp.clip.yaml
      name: close
      nodes:
        - {node: clamp, entity: clamp-a}
        - {node: clamp, entity: clamp-b}
        - {node: arm, entity: arm-a}
        - {node: arm, entity: arm-b}
  - id: clamp-a
    parent: pad
    transform:
      translation: [5, 0, 0]
  - id: arm-a
    parent: clamp-a
    transform:
      translation: [0, -0.8, 0]
```

The scene's loader refuses a `file` that is not a virtual path, a clip with no `name`, and a binding
to an entity the scene does not have. The same test drives the update, reads the events, and then
switches the clip at run time:

```cpp
std::vector<ClipEventFired> events;
const SceneUpdateSystem update{&resources};
for (int frame = 0; frame < 30; ++frame)
	update.Update(registry, 0.1f, &events);
REQUIRE(events.size() == 1);
CHECK(events[0].name == "clamp.closed");

auto &opening = registry.get<ClipPlayerComponent>(Find(registry, "pad"));
opening.clip = "open";
opening.time = 0.0f;
```

To hear the event, a data file in `defs/sounds/` maps it to a sound
(`source/engine/app/tests/MountsTests.cpp`):

```yaml
version: 1
clip: clamp.closed
sound: effects/closed.wav
volume: 0.5
```

### A model's clip and a steady turn

The test content's main scene (`source/test/content/scene/main.yaml`, shortened) has both:

```yaml
  - id: turning-crate
    mesh:
      model: models/crate.glb
    transformAnimation:
      axis: [0, 1, 0]
      speed: 0.785398163
  - id: cargo-arm
    mesh:
      model: models/arm.glb
    animation:
      clip: Swing
      speed: 1
      loop: true
      playing: true
```

The scene's loader refuses a zero axis, and an `animation` on a mesh of a shape rather than a model.

### A walker's gaits and its seat

The ground sample's walker (`source/samples/ground/assets/animations`) is played by a control file
whose first rule sits it while it holds `body.seated`, and whose second plays a machine that jumps, falls and lands it
([the file](character-moves.md#a-persons-moves)). On the ground that plays a blend space of its idle, walk and run, each
Blender's clip at the speed it was made at:

```yaml
version: 1
axes: [speed]
samples:
  - {clip: Idle, at: [0]}
  - {clip: Walk, at: [1.2]}
  - {clip: Run, at: [3.5]}
```

Each frame the game gives the model its controller's locomotion velocity, turned from the
character's axes (forward -Z) into the model's (forward +Z), its `rise`, and the tags while the walker sits and while
nothing holds it up (`source/samples/ground/src/GroundGame.cpp`, shortened):

```cpp
const auto *state = snapshot.Get<Physics::CharacterState>(m_walker);
const glm::vec3 locomotion = state != nullptr ? state->locomotion : glm::vec3{0.0f};
scene.get_or_emplace<Animation::LocomotionComponent>(m_walkerModel).velocity =
    glm::vec3{-locomotion.x, locomotion.y, -locomotion.z};
const auto &velocity = scene.get<Scene::SimProxyComponent>(m_walkerProxy).velocity;
scene.get_or_emplace<Animation::ValuesComponent>(m_walkerModel).values["rise"] =
    velocity ? static_cast<float>(velocity->y) : 0.0f;
```

### A vehicle's gear and hatch

A vehicle's moving parts are the simulation's ([physics](physics.md#a-vehicles-moving-parts)), and its
model shows each by a clip of the part's name, from the part stowed at its start to it out at its end.
`App::PoseParts` (`app/PoseParts.h`) holds a layer of the model's for each part at the part's place in
its clip, between the two newest snapshots, so the parts move smoothly at any frame rate and turn back
where the simulation does. A game calls it each frame before `scene.update`, as the ground sample does:

```cpp
App::PoseParts(
    scene, m_landerProxy, shell.Resources(), shell.Previous(), shell.Snapshot(), shell.Alpha(),
    m_lander);
```

A vehicle that is not in the snapshots, such as one a server streams, is posed by the parts given instead of them.

The model is made in Blender as an armature with a bone for each thing that turns, each piece a mesh of
its own on its bone, unskinned, and an action for each part on the armature (`make_lander` in
`scripts/make-test-models.py`). Two things to keep:

- Each clip moves its own part's bones alone, or it holds the other parts still over their clips. The
  exporter leaves a bone that does not move out of a clip with
  `export_optimize_animation_keep_anim_armature=False`.
- A part's `seconds` in its definition are its clip's length: the simulation's pace is the definition's,
  and the clip is shown at it. The script writes both, and the ground suite holds them to each other, and
  the feet's shapes to the feet as the clip leaves them.

A part whose clip the model lacks is logged once and shown at rest. The clip is held rather than played,
so its own events do not fire: a game hears the parts' events.

### Feet on steps, and a look

The ground sample's walker stands on its steps by two limbs of its control file, the right foot's like the
left's:

```yaml
limbs:
  - name: foot.left
    joints: [thigh.L, shin.L, foot.L]
    flex: [2, 150]
    swing: 110
    sole: {width: 0.09, heel: 0.075, toe: 0.175}
```

Its game gives the model the grid of the last snapshot, from where that step left the character to where
it is drawn (`source/samples/ground/src/GroundGame.cpp`, shortened):

```cpp
targets.ground = {
    ground->grid, glm::mat4{glm::inverse(model) * Matrix(*stepped)},
    static_cast<float>(drawn->position.y)};
```

The test content's person (`source/test/content/animations/person.control.yaml`) looks with its neck, its
head and its eyes:

```yaml
look:
  joints: [neck, head]
  eyes: [eye.L, eye.R]
```

and a game has it look at something, or nothing, by its component:

```cpp
auto &targets = registry.get_or_emplace<Animation::PoseTargetsComponent>(entity);
targets.look = Animation::LookTarget{pointInTheModelsSpace};
targets.limbs["hand.right"].position = leverInTheModelsSpace;
targets.limbs.erase("hand.left");
```

The `targets`, `ground-steps` and `ground-ramp` [reference
frames](glossary.md#reference-frame-image) show both.

### A sequence

The test content's docking sequence (`source/test/content/cinematics/dock.sequence.yaml`, the first
two shots) circles a vehicle on its pad, then cuts to a view from above:

```yaml
version: 1
letterbox: 0.11
blendOut: 2
shots:
  - duration: 4.5
    blend: 2
    frame: pad
    rail: [[12, 3.5, 9], [13, 2, -5], [3, 1.6, -15], [-8, 2.2, -12]]
    look: ship
    lookAt: [0, 1, 0]
    fov: [40, 34]
  - duration: 3
    frame: pad
    rail: [[0, 38, 9], [0, 26, 6]]
    easing: outQuad
    look: ship
    fov: [40]
```

The format's other fields (`grade`, `fadeColor`, `fade` keys, `events`, `tags`, [`lights`](#lights), `loop`, and a shot's `roll`,
`around`, `aperture`, `focus`, `shutter`, `flares`, `cinematicHair`, `exposure` and [camera moves](#camera-moves)) are shown in the example in `scene/Sequence.h`. `ReadSequence` refuses a sequence with no shots, a shot of no duration or with a
blend longer than itself, a rail with the same point twice in a row, a field of view outside 0 to
180 degrees, a roll outside -180 to 180 degrees, an aperture below 0, a focus of other than one or two
distances above 0 or one with no aperture, a shutter or flares outside 0 to 1, keys that are not all timed or whose times do not rise within the shot, two ways of aiming,
zooming or moving one shot (a `pan` and a `look`, a `dollyZoom` and a `fov`, a `camera` and a `rail`), an exposure neither `eye` nor within -10 to 24, bars of half the frame or more, fade keys out of order or outside 0 to 1, and a tag track on no role, of a tag that is not one, or not a span within it, and a light track of no role, of one another track lights, or of a brightness, colour or delay below 0.

In code, a game binds the roles and adds the player to its camera, as the sequence suite does
(`source/engine/scene/tests/SequenceTests.cpp`):

```cpp
auto &player = registry.emplace<SequencePlayerComponent>(camera);
player.file = "cinematics/dock.sequence.yaml";
player.roles = {{"pad", pad}, {"ship", ship}};

SequenceSystem system{resources};
std::vector<SequenceEventFired> events;
system.Update(registry, 0.1, &events);
```

From the shell, the `dock-sequence` [reference frame](glossary.md#reference-frame-image) plays it
1 s in on the orbit scene, whose entities with the ids `ship` and `pad` fill the roles unbound
(`source/test/frames/views.txt`). The same view by hand:

```bash
scripts/capture.sh build/dock.png --scene source/test/content/scene/orbit.yaml \
    --run "orbit 3.14 0.15 30 ship" --run "sequence dock 1"
```

### A camera from Blender

A move easier drawn than written is animated in Blender and is a shot of its own, `camera: cinematics/drawn.glb`, in the
frame of the shot's `frame` or `follow`. Its place, its turn and its lens are the clip's at the shot's time, held past
its end; `aperture`, `focus`, `shutter`, `flares` and `handheld` go with it, and nothing else that would move it.

- Export a `.glb` with **Cameras** on, and, for a lens that is animated, **Export Animation Pointer** (under
  Animation; off by default): the field of view is no node's, so the exporter writes it as
  `KHR_animation_pointer` or, left off, drops it without a word (Blender 5.3.1's exporter, read 2026-12-27).
- One camera, and one clip at most, in the file: a sequence refuses to play another. Export the camera alone.
- Keep it under `cinematics/`, which the cook copies as it is; a model it cooks loses its pointers, since fastgltf
  writes none.

`make_drawn_camera` in `scripts/make-test-models.py` makes the ground sample's so.

### A game's camera under a sequence

A game whose own system places the camera orders it after `camera.rig` and before
`camera.sequence`, so a cinematic still goes over it, as the ground sample's does
([the frame](app-shell.md#the-frame)).

## Limits and open work

- A blend swings round one role's origin, not round an obstacle's shape:
  [J27](kanban/01-to-do/rendering/p4-ft-j27-rendering-not-yet-placed.md).
- A light is not keyed in Blender: a glTF's own lights and the `KHR_animation_pointer` that would move them are not read.
- A limb is three joints: a spine or a tail does not reach. A foot holds no place of its own, so what a
  blend slides it, it slides. A look turns no more than its joints: the body does not turn to follow.
- Tags are not set by scripts or voices yet; no strafe clips to test a
  diagonal blend's slide with: planned in [characters](characters.md), J52 to J60.

## Decisions

The settled decisions are in [decisions](decisions.md#animation-and-cinematics). How the modules
were built is in [history](history.md).

## Source

| Module | Key headers |
| --- | --- |
| `engine/animation` | `animation/Clip.h` (tracks, clips, sampling), `animation/Playback.h` (advancing a rotation, a player, a clip and its events), `animation/Components.h`, `animation/Rig.h` (with `FindStride`, a clip's foot contacts and speed), `animation/RigLoader.h`, `animation/ClipFile.h` (the clip file's format and loader), `animation/ControlFile.h` (the control file's format and loader), `animation/BlendSpace.h` (the blend space's format, weights and loader) |
| `engine/scene` | `scene/Sequence.h` (the sequence's format, rails, sampling and loader), `scene/SceneSystems.h` (`SceneUpdateSystem`, `SequenceSystem`, `ClipEventFired`, `SequenceEventFired`), `scene/Components.h` (`ClipPlayerComponent`, `NodePoseComponent`, `SequencePlayerComponent`, `CameraPoseComponent`) |
| `engine/app` | `app/PoseParts.h` (a vehicle's moving parts on its model), `source/engine/app/src/Application.cpp` (the frame systems, `PlaySequence`, the `sequence` command, clip and sequence events to sounds) |

Headers are under `source/engine/<module>/include/jettison/`. The tests are
`source/engine/animation/tests/AnimationTests.cpp` (sampling, playback, events, clip files, the rig
loader, tags, control files and blend spaces), `source/engine/scene/tests/SequenceTests.cpp`, and the clip-player cases of
`source/engine/scene/tests/SceneTests.cpp`.
