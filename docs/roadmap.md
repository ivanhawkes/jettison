# Roadmap

The engine's open work: what is being delivered now, then the numbered backlog. Finished work moves
to the [history](history.md); settled choices are in [decisions](decisions.md).

## How the order is set

Work is ordered by what is expensive to change later, then by what later work stands on, never by
what looks good in a screenshot. A choice that fixes what a [save](glossary.md#save) holds, or what
crosses into and out of the [step](glossary.md#step), comes first: each save a player keeps, and
each player who sends [commands](glossary.md#command), makes it dearer to change.

[Manifest](game-integration.md), the engine's first production game, sets what is needed next; its
task queue is [its delivery order](../../manifest/docs/delivery-order.md). A capability a Manifest
task needs and the engine lacks is provisioned here as a delivery, in Manifest's order, by the
workflow in [game integration](game-integration.md#provisioning-a-capability). Game rules, prices
and content stay in Manifest. Work is done when the [gate](glossary.md#gate-ci) covers it and the
history records the commit that did it.

Three tracks are planned apart from the backlog and scheduled on their own:
[dense geometry and ray tracing](#a-separate-track-dense-geometry-and-ray-tracing), J36 to J50 and J68,
[characters](#a-separate-track-characters), J51 to J60 and J76 to J81, and [the art standards'
support](#a-separate-track-the-art-standards-support), whose items are done.

The backlog's order is the order of its list, not of its IDs. An ID is given once, when an item is
added, and kept: an item added later takes the next number (J30 onwards) wherever its tier places
it, and an item done or dropped leaves its number unused.

## Current deliveries

Manifest's Stage 5 closed on the engine's commit `dfb44d0` (2026-11-25). Manifest now builds against
`8a45bd2`, the docs review's head; the four gaps its Stage 5 cross-review found were provisioned
by `cefda11` and the commit before it ([history](history.md)). The user plays its first loop in its
graphical client ([its L15](../../manifest/docs/delivery-order.md#l15)), not in the terminal UI,
which is mainly for administration (decided 2026-11-27); the engine work L15 stands on, the shell
started through a session, J30, is done. Encryption, J01, a script's sender,
J02, and dock control a game decides, J35, are done ([history](history.md)), and of the backlog
behaviour trees, J03, scripts, J04, packs and mods, J05, picking against the snapshots, J06,
overlap queries and all-hit casts of J07, steering, J08, the way in to a berth, J09, and the shell's
log file, J10. Manifest's adoption of encryption, its server's key in
a file and the public half in its test builds' client configuration, is Manifest's.

Deliveries placed by the user on 2026-11-27, each in its own lane: the server's pack, client-side
mods and the content check, J63, the device's capabilities, J36, and bindless textures, J68, from
the dense-geometry track, are done ([history](history.md)). J63 serves Manifest's graphical client
on a server ([its graphical client](../../manifest/docs/roadmap.md#the-graphical-client)).

Placed by the user on 2026-11-28: the geometry module, the cook and levels of detail for model
files, [J37](history.md#j37), the dense-geometry track's stage that the rest of that track, the
characters track and the art standards' support stand on, is done, and so is the cook's watch mode,
[J38](history.md#j38), placed the same day.

Placed by the user on 2026-11-29, in this order: the meshlet hierarchy and its page file,
[J39](history.md#j39), first, done the same day, then texture coordinate sets by role,
[J64](history.md#j64), after it in the same lane, done the same day, since J39's pages and J64's
streams both shape the cooked mesh; J69's loose ends, [done](history.md#j69), beside them, then the
character controller, [J56](history.md#j56), done; the deform pass, [J51](history.md#j51), on the
streams J64 fixed, done; then the material library, [J65](history.md#j65), done, and the standard's
names in the cook, [J66](history.md#j66), done, then a model's library materials drawn as it has
them, [J70](history.md#j70), after it in the same lane, done.
J37, also named, was already done. The test content in the standard's layout,
[J67](history.md#j67), placed later the same day, is done. Placed later still, each low in clash
with the work under review: music crossfades and playlists, [J21's row](history.md#j21-music), a
sequence's events heard and a shot's roll, [J22's rows](history.md#j22-events-and-roll), an emitter
started warm, [J24's row](history.md#j24-warm), and ranged reads in the VFS,
[J43's first delivery](history.md#j43-ranged-reads), all done and pushed (`a0ab2d3`).

Placed by the user on 2026-11-30, at high priority, ahead of the backlog, so Manifest can test a
model drawn by meshlets soon: GPU culling and mesh-shader drawing, [J40](history.md#j40), first, done, then
streaming, [J43](history.md#j43), done: its ranged reads, page pool ([J43a](history.md#j43a)), pages
read on demand ([J43b](history.md#j43b)), geometry budget ([J43c](history.md#j43c)), overflow order
([J43d](history.md#j43d)) and the default measured ([J43e](history.md#j43e)), and its
cross-review (one round, 18 findings, answered in `bf027e1`; what it left open is [J73](history.md#j73), done).
Manifest's [L58](../../manifest/docs/history/tasks.md#l58) pinned them (`57d2359`) and draws its own
cooked model by meshlets, done and pushed on 2026-11-30. J40 was
built in lane C in five steps, the last the benchmark and the meshlet size timed, merged to
`feature-base` (`81c81e2`), gated and pushed on 2026-11-30, at the user's word before its
cross-review, which the round below did. The CPU's share of the frame it measured is [J72](history.md#j72), done.

**Cross-review, 2026-11-30.** One Codex round over everything merged since `1e999c8`, in five
scopes run together (`build/reviews/review-all/`): audio, scenes and the VFS; deform; materials and
the cook; meshlets; physics. Of 33 findings, 29 distinct, 27 were fixed, one disputed with evidence (a page
file of another mount, whose equal cook key is the same inputs) and one, the deform pass's CPU
reference, answered in the documents and then built as a device test (`c783cc9`, `9ad8672`,
`c58665a`, gated; the other device test, a failed upload freeing what it made, is built with it); the
replies are beside the findings. Physics had no
Codex round: the reviewer's safety filter flagged it three times, the one finding it saw (a speed
limit past light's) is fixed. Each review prompt now says what the work is
([cross-review](build-and-gates.md#cross-review)), and a review is one round.

Placed by the user on 2026-12-01: J43's two loose ends, [J73](history.md#j73), a model unloaded
within a scene once nothing has drawn it for `ModelCache::kModelIdleFrames` (300) frames and memory
needs its room, and a page
file's first read by range, its head and pinned pages alone, each in its own lane, done.

Placed by the user on 2026-12-02, each in its own lane: what loads late fades in, [J71](#j71), its
first step done ([J71a](history.md#j71a)), its indexed levels' ([J71b](history.md#j71b)) and its
textures' ([J71c](history.md#j71c)), and authored levels of detail, [J77](#j77), done in two steps
([J77a](history.md#j77a), [J77b](history.md#j77b)).

**Next.** Placed by the user on 2026-12-01, as one group: the CPU's share of the frame, [J72](history.md#j72),
done on 2026-12-02: 2,000 entities with a mesh and a body, half asleep, in 1.17 to 1.20 ms of CPU a
frame, the world stepped beside the frame and Jolt on several threads; and why the
workers run slower than it, [J75](history.md#j75), done: a worker keeps its block of each loop and its
core, and the CPU's frame went from 1.84 ms to 1.56 ms; the principled BSDF Blender authors,
[J74](history.md#j74), done the same day in seven steps, from normal mapping, which the faces'
wrinkle maps and skin stand on ([J74a](history.md#j74a)), to Blender-made material balls drawn within
the tolerance of Cycles' render ([J74g](history.md#j74g)); J74's cross-review ran at its close and
its findings are answered, but J75's did not run: Codex's safety filter refused its brief, which
asks it to measure the frame and look for speed, so it waits for a reworded brief or a pi review
with the local AI up; and the
characters track's blend shapes, [J52](#j52), four steps around animation authored in Blender and
replayed under tag-based control, J52a, J52b and J52d done ([J52a](history.md#j52a),
[J52b](history.md#j52b), [J52d](history.md#j52d)). J75 and
J74a were taken
up first, each in its own lane. Manifest's queue starts at
[L01](../../manifest/docs/delivery-order.md#l01).

## Waiting on you

What needs the user's answer or action and is not a backlog item. Each line goes when it is settled.

- **A MetaHuman's controls keyed in Blender.** An add-on that evaluates its rig there (Poly Hammer's
  DNA add-on is built on OpenRigLogic), or MetaHuman Animator in Unreal, edited in Blender ([characters from
  MetaHuman](characters.md#characters-from-metahuman)); wanted before J52c.
- **A MetaHuman's textures**, for J76: its head's, body's, eyes' and lashes' maps as Unreal exports
  them, beside its DNA outside the repository ([a MetaHuman from its
  DNA](characters.md#a-metahuman-from-its-dna)).

## The backlog

Each item has a fixed ID, so other documents can link it. Items are grouped in five tiers, in the
order above, the most pressing first within a tier. Each says what remains, why it
matters, what already exists, and which document describes the feature.

## Tier 1: what saves and the step's interface hold

No item is open in this tier: the last, a script's sender (J02), is done ([history](history.md)).

## Tier 2: what a game's next work stands on

What a game reaches for as its AI, content and tools grow. None changes a save already written, but
each is cheaper before a game builds a workaround.

<a id="j07"></a>
### J07. Physics

**What remains.**

| Feature | Why |
| --- | --- |
| Capacities tuned against real traffic | The defaults are guesses. |

**What exists.** Shapes are Box, Sphere, Capsule, Cylinder, ConvexHull, Mesh and Compound, each
placed in its body by an offset and a turn; a mesh, or a compound with one, is for static and
kinematic bodies only (`source/engine/physics/include/jettison/physics/Shape.h`).
`PhysicsWorld::CastRay` and `CastShape` return the first hit, `CastRayAll` and `CastShapeAll` every
body, and `Overlap` and `OverlapSphere` every body a shape overlaps; a cast's hit names the part of
a compound it met (`CastHit::part`). A game's collision layers are `Physics::LayerDefinition`s,
loaded as definitions and defined with `PhysicsWorld::DefineLayers`; a body is put in one, and in a
group whose bodies never meet, by its `Body` (`layer`, `group`), and a cast or overlap is cast as a
layer (`CastOptions::layer`), a snapshot pick too (`PickOptions::layer`); steering keeps clear only
of what its vehicle's layer and group would meet. A world's step runs on `JPH::JobSystemSingleThreaded`,
or on a `JPH::JobSystemThreadPool` of `PhysicsSettings::threads` ([J72](history.md#j72)). The capacities are `maxBodies`
8192, `maxBodyPairs` 32768 and `maxContactConstraints` 16384 (`PhysicsWorld.h`).

**Feature doc:** [physics](physics.md).

## Tier 3: robustness and tools

Cheap to add when wanted, or waiting on a profile, and costing nothing meanwhile.

<a id="j11"></a>
### J11. Crash handling

**What remains.**

- A report sent somewhere, which waits on players outside development.
- A minidump, should a report's frames and log tail not be enough.

**What exists.** `Platform::InstallCrashHandler` writes a report with its backtrace and each
module's build ID, named by a symboliser when one is found, on a stack of its own on the thread that
installs it and on each holding a `Platform::ThreadCrashStack` (the I/O worker, the scripts'
watchdog, the worker pool, Jolt's pool) (`source/engine/platform/src/Crash.cpp`); `scripts/symbolise-crash.sh` finds a stripped
release's debug files by build ID.

**Feature doc:** [runtime](runtime.md).

<a id="j15"></a>
### J15. Localisation

**What remains.**

- Right-to-left and shaped scripts. RmlUi can lay them out with HarfBuzz; the fonts shipped cannot
  draw them.
- The player's language chosen at the first start from Steam's, once the shell has Steam; the
  environment's locale is read today.

**What exists.** `Ui::StringTable` with `Format`, `Plural`, `Number`, `Decimal`, `Date` and
`Time`, plural categories per language, and attribute text translated as element text is
(`source/engine/ui/include/jettison/ui/StringTable.h`).

**Feature doc:** [UI, input and localisation](ui.md).

<a id="j16"></a>
### J16. A test of an acquire out of date twice

**What remains.** A test of the renderer's recreate loop when the swapchain is out of date, and of
its failure after `kMaxRecreates` (8) tries (`source/engine/render/src/vulkan/Renderer.cpp`).

**Why.** That branch is not covered: it needs fault injection under the Vulkan layer, which the
engine lacks. Taken up when the branch is needed, if ever.

**Feature doc:** [rendering](rendering.md).

<a id="j82"></a>
### J82. Ranges for a hand-written material's parameters

**What remains.** A program's parameters declare their ranges, and `Render::ReadMaterial` refuses a
material file's parameter, or an animated parameter's `from` and `to`, outside its range or not
finite, naming the file (`source/engine/render/src/Material.cpp`).

**Why.** Left by [J74](history.md#j74)'s cross-review: the cook refuses a glTF material's factors out
of range (`Geometry::GltfFile`), but a material written by hand reaches the shader with any value, a
negative roughness or a metallic of 3 drawn as it comes.

**What exists.** `ReadMaterial` refuses repeats, a material with no program, an animated parameter's
period at or below zero and a texture slot with no file; a program's parameter has a name and a
default only.

**Feature doc:** [rendering](rendering.md).

<a id="j83"></a>
### J83. A test of the opaque copy made at the first refractive frame

**What remains.** A test that a scene with no refractive draw holds no opaque copy, and that the
first frame with one makes it (`Renderer::EnsureOpaqueCopy`,
`source/engine/render/src/vulkan/Renderer.cpp`).

**Why.** Left by [J74](history.md#j74)'s cross-review: the copy is made late to save its 21.1 MiB at
1080p, and the `transmission` and `backlit` reference views draw it, but nothing fails if it is made
at the start again.

**Feature doc:** [rendering](rendering.md).

<a id="j18"></a>
### J18. A prebuilt SDK

**What remains.** `JETTISON_INSTALL=ON` made a supported path, so a game can
`find_package(Jettison)` rather than build the engine from source.

**Why.** Only when a game needs a prebuilt engine; Manifest builds it from source, pinned to a
commit.

**What exists.** The option and why CMake refuses to export it:
[installing](build-and-gates.md#installing-not-yet-supported).

**Feature doc:** [build and gates](build-and-gates.md#consuming-the-engine).

<a id="j19"></a>
### J19. A pack signed as a whole

**What remains.** A signature over a whole pack, checked as it mounts.

**Why.** A player installs mods made by others, and nothing shows that a pack is the one its author
released.

**What exists.** Per-file checks that catch damage, not tampering
([packs](files-and-mods.md#packs)).

**Feature doc:** [files, packs and mods](files-and-mods.md).

<a id="j31"></a>
### J31. A parallel scheduler

**What remains.** Systems in one phase whose declared reads and writes do not conflict run on
several threads, and those that conflict keep the order the scheduler fixes, so a step ends in the
same state, to the hash, on any number of threads. It is done when a profiled phase runs in
parallel and its [state hash](glossary.md#state-hash) matches the one-thread run's.

**Why.** Every system runs on the main thread, one after another. It is deferred until a profile
shows a phase the main thread cannot run in its frame ([scope](scope.md#runtime-core-and-platform)).

**What exists.** `Ecs::Scheduler` runs a phase's systems in order on the calling thread
(`source/engine/ecs/include/jettison/ecs/Scheduler.h`). Each system declares its access, and
`Ambiguities(phase)` lists the pairs whose access conflicts and which no constraint orders: what a
parallel scheduler would have to keep apart ([the scheduler](simulation.md#the-scheduler)). The
engine's threads are in [architecture](architecture.md#threading).

**Feature doc:** [simulation](simulation.md).

<a id="j61"></a>
### J61. Flown in under a low cover from any side

**What remains.** A vehicle flown in to a covered berth with the least headroom its class allows
lands from any start touching nothing but its berth. The user finds the cause and its fix by flying
the approaches in the GUI; it is done when they have.

**Why.** The J02 to J09 cross-review (2026-11-27) flew the `dock` suite's long, low vehicle under a
low roof (`source/engine/dock/tests/ApproachTests.cpp`) from other starts, in the platform's axes.
From 400 m up over the +X, +Z corner, the test's start, it lands touching nothing. From 400 m up
over the two −Z corners, and 150 m out along +X, it touches the deck beside its berth. From over
the middle it meets the cover's underside, and from 20 m up 300 m out along −Z it holds until its
reservation lapses. Highport's 48 landings touch nothing, so no Manifest task meets it yet.

**What exists.** The course among the decks and piers, and the shape sweep that slows a vehicle
short of what it meets and holds it between a deck and a roof
(`source/engine/ai/src/Steering.cpp`, [steering](ai.md#steering)).

**Feature doc:** [docks](docks.md#a-covered-berth).

## Tier 4: presentation, when a scene asks

Each is placed by the first scene or screen that needs it, and changes no data or save on the way.

<a id="j20"></a>
### J20. Animation

**What remains.**

- Rigs of a vehicle's own (landing gear, a hatch), which the docks' vehicle proxies lack.

A glTF clip's events and cross-fades between clips moved to the characters track and are done
([J54](history.md#j54), [J53](history.md#j53)).

**What exists.** Rigs and their clips from glTF
(`source/engine/animation/include/jettison/animation/Rig.h`), and where a berth's clamps grip a
vehicle, on its box or its collision shape (`Dock::Docks::FindClampGrips`, [docks](docks.md#where-the-clamps-grip)).

**Feature doc:** [animation and cinematics](animation.md).

<a id="j21"></a>
### J21. Audio

**What remains.**

- Doppler, once something reports velocities to presentation.
- A vehicle's own sounds, and occlusion by what is in the way.
- A sound file streamed from its mount rather than read whole, through the VFS's ranged reads
  (`FileSystem::ReadRange`). A compressed file in a pack is cut from the whole file for a range,
  which zstd's streaming decoder would avoid.

**What exists.** Music read whole and decoded as it plays, crossfading from one piece to the next and
from a playlist's pieces in turn, and a voice bus with nothing on it ([audio](audio.md), `source/engine/audio/include/jettison/audio/AudioSystem.h`).

**Feature doc:** [audio](audio.md).

<a id="j22"></a>
### J22. Cinematics and grading

**What remains.**

- A shot's depth of field.
- A camera blend that steers round an object rather than along a line; a rail is drawn to avoid it.
- A grade blended between two tables, for a sequence's own look or a scene's change of one.

**What exists.** Sequences of shots, fades, letterbox bars and named events
(`source/engine/scene/include/jettison/scene/Sequence.h`); a colour grade as a 3D lookup table
(`render/ColourGrade.h`).

**Feature doc:** [animation and cinematics](animation.md); grading in [transparency, particles and
post-processing](rendering-effects.md).

<a id="j23"></a>
### J23. The UI's drawing

**What remains.**

- RmlUi's clip masks: an element with `overflow` clipped by a rounded border, or clipped while
  transformed. They want a stencil in the output pass, which draws the UI into the swapchain without
  the depth target's stencil.
- RmlUi's layers, filters and shaders (`filter`, `backdrop-filter`, `mask-image`, gradients drawn as
  shaders), which want render targets of their own, as the post chain's are.

Until then RmlUi's defaults draw nothing for them, and no screen uses them.

**Feature doc:** [UI, input and localisation](ui.md).

<a id="j24"></a>
### J24. Transparent draws and particles

**What remains.**

- Particles sorted within an emitter, on the GPU, for a smoky emitter seen through itself.
- Soft particles where they meet a surface, which want the depth the opaque pass is still writing,
  so a render-graph node of their own after it. The transparent draws are recorded inside `opaque`
  but in a frame that refracts, where they are such a node already
  ([refraction](rendering-effects.md#refraction), J74d's).
- A transparent surface's tinted shadow, which the sun's depth-only cascades cannot hold.

**Feature doc:** [transparency, particles and post-processing](rendering-effects.md).

<a id="j25"></a>
### J25. The post chain

**What remains.**

- A transparent part of an outlined shape (a canopy) in the outline. It is not in the depth prepass,
  so the outline runs round the opaque parts alone.
- A pick read from the object IDs under the mouse; the physics ray answers it.
- The game UI and the dev tools under a mask. The output pass draws them without the stencil.
- Ambient occlusion at half the frame's size, or kept from frame to frame, should a measured frame
  want it cheaper.

**Feature doc:** [transparency, particles and post-processing](rendering-effects.md).

<a id="j26"></a>
### J26. The dev tools' theme leftovers

**What remains.**

- The palette as a player setting on a game's own settings screen.

**What exists.** The dev tools are themed on Catppuccin's four varieties, switched live by the
`dev.palette` and `dev.ui_scale` settings
(`source/engine/ui/imgui/include/jettison/devtools/Theme.h`). The game UI's base stylesheet is in the
same palette by role, Mocha in its plain rules and the other three in `@media (theme: ...)` blocks
that `UiSystem::SetTheme` switches as `dev.palette` changes (`assets/ui/base.rcss`; [the game UI's
palette](ui.md)). `em` draws in Roboto Italic.

**Feature doc:** [UI, input and localisation](ui.md).

<a id="j27"></a>
### J27. Rendering not yet placed

**What remains.**

| Item | Note |
| --- | --- |
| Shadow tuning | The sun's shadow distance and split blend tuned by measurement. |
| Spot and point light shadows | Only the sun casts shadows. Ray-traced ones come with [J45](#j45) on devices with ray queries; this row is the fallback's. |
| Planets' own shadows | Past the shadow distance (an object in eclipse), by an analytic test against the bodies. |
| A program's descriptor read again | A program's SPIR-V is read again as it changes ([programs reloaded](rendering.md#programs-reloaded)); its `.program.yaml`, which names its stages and the parameters its materials set, is not. |
| Cube maps and texture arrays in files | |
| Air over a mesh | The haze is the planet's own surface's and the sky's, not that of a mesh within the air, nor of a transparent draw. Two bodies' air and rings are not sorted where they overlap on the screen. |
| The environment capture's planets | The capture draws a body as a sphere of its mesh's colour, without its maps or clouds. |
| A gas giant's bands | The test content's Corva is one colour under its air. |
| Pinched edges in the meshlet hierarchy | The cooked small asteroid's hierarchy ([J39](history.md#j39)) pinches one or two edges into four triangles at 3 of its 25 cuts, judged by its stored errors alone, with no view. No edge is left with one triangle (no crack), the triangle counts fall at every step, no group's sphere leaves its parent's and no error falls below a finer group's, so it comes from the simplifier, not the cut, and no frame shows it yet. Open: whether other models do it, whether it is the sloppy simplifier's fallback, an attribute seam or a locked border, and whether a cook option removes it. Until then the render suite holds a cut to even edge counts with at most two pinched ([culling meshlets](rendering.md#culling-meshlets)). |
| A swapchain whose format changes when it is recreated | `Renderer::RecreateSwapchain` throws; surviving it rebuilds the output and overlay pipelines and re-initialises ImGui's Vulkan backend, whose fragment stage follows the format. lavapipe cannot change format, so it is tested on a GPU. |

**Feature doc:** [rendering](rendering.md).

<a id="j71"></a>
### J71. What loads late fades in

**What remains.** A goal, added by the user on 2026-11-29: what arrives after the scene is shown
fades in over a few frames rather than appearing at once, so pop-in distracts less. Placed by the
user the same day right after [J43](history.md#j43), and taken up on 2026-12-02 with J77. Its first
step, [J71a](history.md#j71a), is done: a draw first drawn after its scene is shown fades in by a
dither, by meshlets and indexed, over a time, off in the reference frames
([fading in what loads late](rendering.md#fading-in-what-loads-late)); and so are
[J71b](history.md#j71b)'s for indexed levels, a level that changes cross-fading from the last, and
[J71c](history.md#j71c)'s for textures: a model is not drawn till its library materials' textures
are in, so it fades in whole. Left:

- **J71b's rest, meshlet pages.** A streamed page's finer groups ([J43](history.md#j43)),
  cross-faded from the coarser cut by complementary dithers rather than swapped in one frame: today
  the meshlets' cut takes a page the frame it is placed, for every instance. Its indexed half is done
  ([J71b](history.md#j71b)): a level that changes cross-fades from the last.
- **J71c's rest, mips.** A finer mip level that arrives, once [J79](#j79) streams them, cross-faded
  so a material sharpens rather than snaps. J71c's first half is done
  ([J71c](history.md#j71c)): a model is drawn once its library materials' textures are in.

**Why.** A model or texture that appears in one frame draws the eye to it, away from what the
player is doing; a short fade reads as the world settling. The prefetch's full fade hides the
scene's first load ([models and textures](rendering.md#models-and-textures)), but not what loads
after it.

**What exists.** The shell holds a scene behind a full fade until its models load, and a draw first
drawn after that fades in ([J71a](history.md#j71a)). [J70](history.md#j70) loads a model's library
materials with it, so a fade has a whole model to show.

**Feature doc:** [rendering](rendering.md#models-and-textures).

## Tier 5: the engine's own samples

Loose ends of the [samples](sample-game.md), for when a sample is next extended; none is an engine
requirement.

<a id="j29"></a>
### J29. The ground sample's loose ends

**What remains.**

- The rover is a box sliding on the ground's friction, which needed 8 rad/s² to turn and drifts
  sideways, not a vehicle that grips (`source/samples/ground/src/Ground.cpp`).

Nothing stands on it.

**Feature doc:** [samples](sample-game.md#the-ground-sample).

## A separate track: dense geometry and ray tracing

Meshlets drawn by mesh shaders, an asset cook, streaming, and ray-traced shadows, ambient occlusion
and reflections, with RTX Mega Geometry on NVIDIA: the plan agreed on 2026-11-25, for Manifest's
station kits, instance fields and asteroids. It is scheduled apart from the backlog's tiers until
the user places it; J36 and J68, placed on 2026-11-27, and J37 and J38, placed on 2026-11-28, are built, and so is J39, placed on 2026-11-29; J40 and J43 are placed, at high priority, on
2026-11-30 ([current deliveries](#current-deliveries)). Its design, decisions, budgets, risks and each
stage's exit criterion are in [dense geometry and ray tracing](dense-geometry-and-ray-tracing.md#stages);
the rows below say what each stage is, what it waits on, and which backlog items it touches.

| Stage | What it is | Needs | Touches |
| --- | --- | --- | --- |
| <a id="j41"></a>J41. Occlusion culling | Two passes against a depth pyramid; scope says In. | J40 | — |
| <a id="j42"></a>J42. Ray-tracing foundation | Bottom-level structures per model from one cooked level, the TLAS each frame in render space, the build pass, refits from [J51](history.md#j51)'s deform pass, hits' materials read through [J68](history.md#j68)'s texture table. | J37, J51, J68 | — |
| <a id="j44"></a>J44. Ray-traced sun shadows | One ray towards the sun in the lit programs' ray-query variant; the cascades the fallback. | J42 | — |
| <a id="j45"></a>J45. Ray-traced local shadows | `castsShadows` opts a point or spot light in; a bounded number per pixel, nearest first. | J44 | The ray-traced half of [J27](#j27)'s spot and point shadows |
| <a id="j46"></a>J46. Ray-traced ambient occlusion | Rays in the existing ambient-occlusion pass, with its inputs and blur. | J42 | — |
| <a id="j47"></a>J47. Sharp ray-traced reflections | One ray a pixel below a roughness cut-off, hits shaded by the sun, the environment and emission; the environment cube otherwise. | J44 | — |
| <a id="j48"></a>J48. Mega Geometry | `VK_NV_cluster_acceleration_structure` where present: a traversal pass writing the raster's and the rays' cuts, CLAS per loaded meshlet and per-instance structures from the rays' cut, which streams like the raster's; checked on Lythir by `scripts/mega-geometry-check.sh`, outside the gate. | J42, J43 | — |
| <a id="j49"></a>J49. Temporal foundation and glossy reflections | Motion vectors, a frame history and FidelityFX v1.1.4's denoisers (MIT); glossy reflections and soft shadows on them; temporal AA replacing MSAA. | J47 | — |
| <a id="j50"></a>J50. Visibility buffer and software raster | A 64-bit visibility buffer where the device has 64-bit atomics, its material resolve, and a compute raster for pixel-sized triangles. | J41, J49 | — |

Tracks A (J37 to J43, geometry) and B (J42, J44 to J47, ray tracing) can alternate once J37 is done.
**Feature doc:** [dense geometry and ray tracing](dense-geometry-and-ray-tracing.md).

## A separate track: characters

Faces that talk and emote, people who walk, and the skin, eyes and hair to shade them: the plan
agreed on 2026-11-25, for Manifest's portraits, interiors and pilots. J51 and J56 were placed on
2026-11-29 ([current deliveries](#current-deliveries)), and both are done ([J51](history.md#j51),
[J56](history.md#j56)), and J52 was placed on 2026-12-01 with [J74](history.md#j74), its first step done the same day ([J52a](history.md#j52a)), as were J53 and J52d ([J53](history.md#j53), [J52d](history.md#j52d)), and J54 and J55 after them ([J54](history.md#j54), [J55](history.md#j55)); the rest is scheduled apart from the
backlog's tiers until the user places it, after [J37](history.md#j37) and before or beside [J42](#j42). Its design, decisions, risks and each stage's exit criterion are in
[characters](characters.md#stages).

J76 to J81, added by the user on 2026-12-01, aim for a MetaHuman-compatible path: a person made with
Epic's MetaHuman, animated in Blender, drawn as authored ([characters from
MetaHuman](characters.md#characters-from-metahuman)). J76 comes first: its numbers size the rest. J81, added the same day, evaluates a MetaHuman's rig in the engine with Epic's OpenRigLogic.

| Stage | What it is | Needs | Touches |
| --- | --- | --- | --- |
| <a id="j52"></a>J52. Blend shapes, in four steps planned on 2026-12-01 | Animation is authored in Blender and replayed. **J52a**, done 2026-12-01 ([history](history.md#j52a)): glTF morph targets read, sparse included, cooked to every level with tangent deltas, and morphed in the deform pass before the skin; weight tracks; weights set by name, from code and the console; morph-only draws culled by bounds widened by their weights; exit criterion met. **J52b**, done 2026-12-01 ([history](history.md#j52b)): wrinkle maps, regions read from the mesh's extras and weighted from the shapes, their own keyed channels and a set value by instance, drawn by `mesh`'s wrinkles variant; exit criterion met. **J52c:** lip sync authored in Blender, replayed in step with the voice (J57 folded in). **J52d**, done 2026-12-01 ([history](history.md#j52d)): tag-based control, `AnimationTagsComponent`'s counted tags with parent queries, set from code, the console and a sequence's tag track; a control file's layers, with joint and shape masks, and rules choosing clips, weights and shape and wrinkle weights, cross-faded, hot-reloaded; exit criterion met but for what is left. **Left of J52d:** tags set by scripts (no script API reaches presentation's components) and by a voice (with J52c), clip events setting them since [J54](#j54); the ground sample's walker sits by its tag since [J55](#j55). | J51; J52c and J52d J53 | J52d's tags are set by [J22](#j22)'s sequences |
| <a id="j53"></a>J53. Poses, cross-fades and layers | Done 2026-12-01 ([history](history.md#j53)): clips sampled to local poses with a cover per value and blended to the bit in any order; a changed clip fades from the pose its player is in, a fade part-way included; layers by joint mask; joint matrices, shape and wrinkle weights made once from the final pose; exit criterion met. | J51 | Took [J20](#j20)'s cross-fade row |
| <a id="j54"></a>J54. Clip events from the cook, sync markers and clip speed | Done 2026-12-01 ([history](history.md#j54)): a glTF clip's events authored in Blender as its action's custom property `events`, read from its extras, kept by the cook and fired as a model's players and layers play, through fades, loops, speed changes and long frames, heard as clip-file events are; a `hold:<tag>` or `release:<tag>` event holds or lets go a tag on its entity, so a clip drives its control file; the cook finds each clip's foot contacts (`foot.left`, `foot.right`) and ground velocity from the feet its settings name (`foot.L`, `foot.R` by default). Exit criterion as met: a Blender-made fixture clip (`models/walker.glb`) with authored events cooks to a clip whose events fire at their times through a loop's wrap, a fade and a speed change, each exactly once, in the animation suite; an event holds and releases a tag that a control file acts on, in the scene suite; the cook finds the fixture walk's foot contacts within a frame (1/24 s) of the known values, found 8 ms early, and its speed within 5%, found at 1.2 m/s straight ahead, in the cook suite; every reference view unchanged. | J37, J53 | Took [J20](#j20)'s glTF-clip-events row; [J55](#j55) takes event delivery from blends |
| <a id="j55"></a>J55. Blend spaces | Done 2026-12-01 ([history](history.md#j55)): 1D and 2D blend spaces in files (`animations/<name>.blendspace.yaml`), axes of the locomotion velocity, hot-reloaded; two axes by Delaunay triangles and barycentric weights, a point past the hull taken to it; clips kept in step on the cook's foot contacts, the phase counted in their segments, at the rate that matches the blend's travel to the velocity asked; events from the heaviest clip alone, in the phase; played by a model's player, a layer or a control file's rule (`blend`), at the entity's `LocomotionComponent`, set from code and the console's `locomotion`; the ground sample's walker strolling, its content cooked. Exit criterion as met: a 1D blend space of the Blender walk and run keeps every foot contact of each in the same frame at 60 frames a second, 11 contacts each across a sweep from 1.2 to 3.5 m/s, in the animation suite; a 2D space's weights are 1 at each sample, a half each half-way along an edge, a third each at a centroid, the nearest hull point's past it, and across a 3 by 3 grid of shared circles sum to one, number three at most and give back the point to 1e-4; at 1.2, 1.8, 2.35, 3.0 and 3.5 m/s a planted foot slides at most 1e-5 m/s (2% of the speed allowed); the walk's events fire once each a lap through the wrap, the run's never at no weight, and a lead passed mid-step gives the next contact once; the ground sample's walker is led by its idle, walk and run at 0.5, 3 and 6 s and sits at 8 s by `body.seated`, in the sample's suite; the 41 reference views unchanged to the pixel. **Left:** a diagonal blend's slide and a view of the walker strafing, which wait on strafe clips; reference views of the walker, and its idle on a turning platform, which the sample has neither of. | J54 | Took J52d's walker sitting by `body.seated` |
| <a id="j57"></a>J57. Lip sync at cook time | Folded into J52c on 2026-12-01: lip sync is authored in Blender and replayed; the cook runs no lip-sync tool. | — | — |
| <a id="j58"></a>J58. Skin and eyes, in two steps split on 2026-12-01 | Done 2026-12-01. **J58a** ([history](history.md#j58a)): pre-integrated skin, `mesh`'s `skin` variant, its lookup table made once and its curvature from screen-space derivatives ([skin](rendering.md#skin)); reference views of the generated face in key light and backlight, `BrdfTests` against `brdf-reference.py`, every other reference view unchanged, its cost on the 5060 Ti recorded; exit criterion met. **J58b** ([history](history.md#j58b)): the eye material built to MetaHuman's eyeball, `mesh`'s `eye` variant, the iris read through the cornea by parallax, the limbal ring, the sclera's skin and the wet specular ([eyes](rendering.md#eyes)); glTF's `BLEND` drawn blended by `mesh`'s `alphaBlend` variant, for the eye occlusion and the tear line; reference views of the generated eye square on and at an angle, `BrdfTests` against `brdf-reference.py`, every other reference view unchanged, its cost on the 5060 Ti recorded; exit criterion met. The MetaHuman check waits on [J76](#j76). | J37, J74a | [J74e](history.md#j74e) maps Blender's subsurface to it; J58b took [J24](#j24)'s `BLEND` row |
| <a id="j59"></a>J59. Hair cards and alpha-tested materials | The first alpha-tested materials, in the raster passes and as non-opaque geometry for ray queries. Also glTF's `doubleSided` read into the library material, back faces culled by material for opaque and blended draws alike and a back face's normal flipped (left by [J74](history.md#j74)'s cross-review: blended draws are two-sided today, whatever the glTF says). | J51 | [J44](#j44)'s shadow rays; [J49](#j49)'s dither |
| <a id="j60"></a>J60. Two-bone IK and look-at, later | Feet on steps, hands on controls, heads and eyes that follow a target. | J53, [J56](history.md#j56) | — |
| <a id="j76"></a>J76. A MetaHuman through the pipeline | One MetaHuman from Unreal, cooked and drawn by a check outside the gate; its joints, influences, shapes, sizes and deform cost measured. **2026-12-02:** its DNA cooked directly (Epic's DNA library in `source/external`, `<name>.metahuman.yaml`, `scripts/metahuman-check.sh`), cooked morph targets sparse, Betty drawn skinned and morphed and her numbers recorded ([a MetaHuman from its DNA](characters.md#a-metahuman-from-its-dna)), her deform cost on the 5060 Ti among them: 0.04 ms a head skinned, 0.72 ms with any shape weighed, as the pass reads every delta. Left: her textures and a clip; the generated levels picked too coarse for her face are replaced by her own ([J77](#j77)). | J52a | Sizes J77 to J80 |
| <a id="j77"></a>J77. Authored levels of detail | A model's own levels, each with its own vertices, joints and shapes, in place of simplified ones. Done 2026-12-02 in two steps, exit criterion met: **J77a** ([history](history.md#j77a)), the cook and the reader: nodes named `_lod<N>` are a group, each cooked as one level with its error measured, a MetaHuman's DNA cooked at every level, a generated figure of three ([authored levels](rendering.md#the-cooked-model)); **J77b** ([history](history.md#j77b)), the renderer drawing, deforming and shadowing the one member of a group its distance picks, the `figure-levels` view. **Left:** the rig posing only the member drawn, a clip's weight track moving every level, the geometry budget shedding a group's finer levels, and the deform pass giving way to a coarser member ([J77](characters.md#j77-authored-levels-of-detail)). | J76 | The cook's levels ([J37](history.md#j37)) |
| <a id="j78"></a>J78. Correctives driven by the pose | Shape weights from joint rotations by radial basis functions, so poses the engine makes keep their correctives; for characters that are not MetaHumans, whose correctives J81 evaluates. | J53, J76 | — |
| <a id="j79"></a>J79. Texture streaming | A texture's finer mips read on demand within a budget; serves every scene. | [J43](history.md#j43) | [J71](#j71)'s texture fade |
| <a id="j80"></a>J80. Screen-space subsurface, if skin asks | A separable subsurface pass for faces close up, built only if J58's skin falls short beside MetaHuman's. | J58 | — |
| <a id="j81"></a>J81. RigLogic and DNA in the engine | Epic's OpenRigLogic (MIT): a MetaHuman's head and body DNA cooked beside its glTF, its controls in clips, evaluated a frame per character into joints, shapes and wrinkle weights. | J76, [J52b](history.md#j52b) | Feeds [J52](#j52)'s shapes and wrinkles; takes J78's MetaHuman share |

**Feature doc:** [characters](characters.md).

## A separate track: the art standards' support

What Jettison builds so Manifest's assets can follow its [art
standards](../../manifest/docs/art-standards.md), which Manifest defines and the engine's test
content follows too (decided 2026-11-27). Each stands on the cook, [J37](history.md#j37). No item
is open in this track: J64 to J67 and J70 were placed by the user on 2026-11-29 and are done
([J64](history.md#j64), [J65](history.md#j65), [J66](history.md#j66), [J67](history.md#j67),
[J70](history.md#j70)).
