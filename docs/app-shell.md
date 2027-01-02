# The app shell and tools

The app shell is the engine as a running program. It opens a window, mounts the engine's assets and
a game's content, runs the frame loop, and tears everything down in order. Every graphical program
in the repository runs the same shell, differing only in the game composed into it and the content
it mounts. This document covers the shell, the seams a game plugs into, its command line, keys and
console, the render test, and the small tools beside it.

## Concepts

### The shell

The [shell](glossary.md#shell) is `App::Application` (`source/engine/app/src/Application.h`, private
to the module). A program reaches it through one call, `App::RunRenderApplication`
(`app/RenderApplication.h`), which parses the command line, builds the shell, runs it, and prints
whatever exception the run threw; it returns the program's exit status.

The shell owns the [simulation](glossary.md#simulation) world and the
[presentation](glossary.md#presentation) side. It runs the world as a local server: the game's
`Host::Game` started through a `Host::Session` ([the host session](simulation.md#the-host-session)),
as the game's server and tests start it, stepped 60 times a second with seed 0. The world is the
game's alone, so the shell's is the server's to the byte; with no game's world given, the shell's
own is [physics](physics.md) and the components it draws. The scene shows that world through [proxies](glossary.md#proxy) placed from
[snapshots](glossary.md#snapshot), and never holds a reference into it ([proxies of the
simulation](scene.md#proxies-of-the-simulation)). The renderer is held as `Render::IRenderer` alone,
so the shell includes no Vulkan header ([rendering](rendering.md)).

With no game composed into it, the shell is physics, the scene, the renderer, the UI, sound, saves
and the dev tools, and nothing of any genre; the app suite holds it to that
(`source/engine/app/tests/GameTests.cpp`).

### The game a program composes

A [game](glossary.md#game) composes itself into the shell twice over, each part once: its world as a
`Host::Game` (types, content, world and initial state, the same class its server starts), and its
presentation as an `App::Game` (`app/Game.h`). `RunRenderApplication` takes both.

The shell starts the `Host::Game` in its resources stage, in a session that runs the mods'
scripts, as a server's does ([host scripts in a game](scripts.md#host-scripts-in-a-game)). It adds
to the game only what the shell reads beside the world: where the world has physics, `Physics::Body`, `OnRails` and `LocalFrame` in the snapshots, for the pick and the
reasons, unless the world shows them already. A world the shell is to draw registers
`Sim::Transform` and `Sim::InFrame`, and attaches physics for what it picks; the ground sample's
`GroundWorld` does, and Manifest's world does. A start that fails is a `Host::StartupError`
naming its phase and source, which the run prints.

`App::Game` is a class of virtual hooks, each called at one point of the shell's life and doing
nothing by default, so a game overrides only those it needs. It reads and drives the shell through
`App::Shell`, an interface the shell implements.

| Hook | When the shell calls it | What a game does there |
| --- | --- | --- |
| `Register` | As the shell is made, before the world is | Defines its input actions |
| `AddCommands` | As the shell is made | Adds console commands |
| `RegisterFrame` | As the shell is made, after the shell's frame systems | Adds frame systems, ordered against the shell's by name |
| `UserDirectoryName` | As the run starts | Names the [player's directories](#the-users-directories) for this game; `jettison` by default |
| `DefaultScene` | Each scene load with no `--scene` | Names the scene to load; `scene/main.yaml` by default |
| `LoadDefinitions` | For [`--describe`](#a-description-of-what-is-read) and [`--check`](#a-check-of-what-is-written), and as the game itself calls it | Loads the definitions only its presentation reads |
| `SceneLoaded`, `SceneUnloading` | After each scene loads, and before one is replaced | Builds onto the scene; releases what it built |
| `StepsBesideFrame` | Once, as the world starts | Returns true for the world to step on a thread of its own beside the frame, the frame then costing the longer of the two rather than their sum and showing the world a frame later; refused while a script is loaded ([the stepper](simulation.md#snapshots-and-the-stepper)) |
| `Publish` | Before `OpenUi`, and for `--describe` | Binds the values any mod may show ([a HUD mod with no code](ui.md#a-hud-mod-with-no-code)) |
| `OpenUi` | Once the game UI exists | Adds its data models and documents ([UI](ui.md)) |
| `Areas` | Once, as the world is made | Names the parts of the game the player allows a mod or not ([how far a mod may go](files-and-mods.md#how-far-a-mod-may-go)) |
| `PollInput`, `Back` | Each frame's input phase; on Escape | Reads its actions and sends commands; closes what it has open |
| `UpdateUi` | Each frame's presentation phase | Refreshes its screens |
| `Hears` | Each event of the steps | Says whether it is a [cue](cues.md), so whether its sound is heard |
| `Feels` | Each cue a [shake](ui.md#rumble) answers | Says whose gamepad shakes; its one player's by default |
| `Describe` | When the log names an entity | Gives the name; none leaves it to the shell |
| `PickIn` | On a click | Says which physics frame a click picks in; none means the shell does not pick |
| `WriteSave`, `ReadSave`, `Loaded` | Saving; before a load replaces the world; after it has | Adds its sections and details; refuses a save not its own; applies what it read |
| `DriveSmoke` | As the render test's sequence is made | Replaces the stages it drives itself |

`App::Shell` gives the game what presentation needs: the world (and `Resync` after changing it
outside a step, and `Show` to draw and pick in a world of the game's own in its place, such as
a networked client's prediction of its server's, until it gives the session's back; the game steps
it, `App::ShownSteps` giving the simulation seconds a frame's real seconds make and the step, which
the shell's stepper runs in place of its wall clock and `SimWorld::Step`), the scene, the
newest two snapshots with `Alpha` (the fraction between them shown this frame), the active camera, a screen fade, [hair at its best](rendering.md#two-qualities-of-hair) for a close-up and whether the scene's models are in, the assets and
resources, input and the game's input context, the local player's
[controller](glossary.md#controller) (`App::kLocalPlayer`, which a world's initial state seats where
the player plays) and cinematics. A game is given the console and the game UI at their hooks
(`AddCommands`, `OpenUi`). What it returns is not kept past the call, but the shell outlives everything a hook registers
with it, so a frame system or a console command may keep a reference to it.

A program with no window starts the same `Host::Game` through `Host::Session` itself, with no
`App::Game` ([the host session](simulation.md#the-host-session)).

### The programs

| Program | Source | Game | Content mounted as `base` |
| --- | --- | --- | --- |
| `render_test` | `source/test/main.cpp` | None | The test content, `source/test/content`, as the build cooks it |
| `ground` | `source/samples/ground` | `Sample::GroundGame` | `source/samples/ground/assets` |
| `sound-lab` | `source/samples/sound-lab` | `SoundLab::LabGame` | `source/samples/sound-lab/assets` |
| `jettison_pack` | `source/tools/pack` | Not a shell program | Packs a directory into a [pack](glossary.md#pack) |
| `jettison_cook` | `source/tools/cook` | Not a shell program | `jettison_cook <source> <output>` cooks a source tree into a game's asset tree once, failing on any source it refuses; with `--watch` it cooks again as the tree changes until stopped ([the cook](dense-geometry-and-ray-tracing.md#the-cook)) |
| `consumer` | `source/test/consumer` | A `Host::Game`, with no shell | Its own `content` |

render_test is the experimentation harness and the renderer's smoke test, over static scenes. The
ground sample and the consumer project are the engine's own [consumers](glossary.md#consumer)
([samples](sample-game.md), [guide](guide.md#composing-a-game-on-the-engine)). `jettison_pack`
and `jettison_cook` are built even with presentation off, so a CPU-only build can pack content and
cook, collision files included.

## How it works

### Start-up

The shell is built in two parts. Its constructor defines the shell's input actions and console
commands, registers the simulation's types, and calls the game's `Register`, `AddCommands` and
`RegisterFrame`; the world comes later, in the resources stage. It then validates the frame's order, so a game's system that
names a missing system, or closes a cycle, fails before any window opens. `Init` then runs the
stages the diagram shows, with the game's hooks within them. A stage that throws ends the run with
its message (`RenderApplication.cpp`), which says what failed but not in which stage.

```mermaid
flowchart TD
    U["User: the user's directories, the crash handler, settings.yaml and its bindings"]
    R["Resources: the mounts and mods.yaml, the I/O worker, the resource manager,<br/>the world's session (Host::Game's phases, the mods' scripts among them)"]
    S["Scene: --scene, or Game::DefaultScene through the mounts; Game::SceneLoaded"]
    M["Rumble: the shakes and the cues they answer"]
    G["Renderer: the device, the swapchain and the frame"]
    W["Window: its title, input, and its size"]
    I["UI: fonts, the language from the settings, the saves screen, then Game::OpenUi"]
    A["Audio: the mixer, the bus volumes, the event sounds, and the music if the content has it"]
    U --> R --> S --> M --> G --> W --> I --> A
```

The scene loads before the renderer because it needs no device. A scene the content does not have is
not an error: the shell logs it and starts on an empty scene. `--save-scene <file>` writes the scene
straight back out once it has loaded, whole or not at all, so a failed write leaves the file it would
have replaced (`Scene::Save`).

The user stage installs the crash handler before anything else of the engine starts
([start-up](runtime.md#start-up)), and makes the data and configuration directories when they do not exist, durably and mode 0700
from the moment each is made, any missing directory above them included
(`Core::CreateDirectoriesDurably`, [durable writes](persistence.md#durable-writes)). The resources stage builds the mount stack
([the shell's mounts](files-and-mods.md#the-shells-mounts)); the session mounts the same sources by
the same names but the user's writable directory (`App::SessionMounts`), so definitions are read
from the content and the mods alone. The event sounds' definitions are presentation's, read through the whole tree
as the audio stage starts.

### The frame

`RunFrameLoop` runs `Tick` until the window closes. A tick runs the frame scheduler's six phases in
order on the scene's registry: input, commands, simulation, sync, presentation and render. Under a
[frame limit](#display-settings) it first sleeps until the frame is due; then it waits until the GPU is done with the last frame of its slot
and there is an image to draw to ([rendering](rendering.md#the-wait-before-the-input)); and only then does it read a clock, run the lines that are due, or read the
player's input. A recording does neither wait here. Each of the shell's systems names the one before it, so a game's system slotted between two leaves the rest
in order. The diagram shows the shell's systems by phase, and the table what each does.

```mermaid
flowchart LR
    subgraph Input
        i1["shell.input"]
    end
    subgraph Commands
        c1["shell.pick"]
    end
    subgraph Simulation
        s1["sim.step"]
    end
    subgraph Sync
        y1["sim.sync"] --> y2["sim.events"]
    end
    subgraph Presentation
        p0["scene.reload"] --> p1["scene.update"] --> p2["camera.rig"] --> p3["camera.sequence"] --> pw["scene.clothes"] --> pt["terrain.stream"] --> pc["cues.deliver"] --> pr["pads.shake"] --> p4["audio.update"]
        p4 --> p5["shell.overlays"] --> p7["resource.update"]
        p7 --> p8["scripts.reload"] --> p9["render.reload"] --> p10["shell.ui"] --> p11["shell.marks"]
        p11 --> p12["ui.update"]
    end
    subgraph Render
        r1["render"] --> r2["shell.levels"] --> r3["shell.smoke"] --> r4["shell.benchmark"]
    end
    Input --> Commands --> Simulation --> Sync --> Presentation --> Render
```

| System | What it does |
| --- | --- |
| `shell.input` | Clears the debug lines, polls the window, reads the shell's keys, then `Game::PollInput` |
| `shell.pick` | Picks a click, and what the cursor is over for its outline, against the snapshots, reaching 50 km ([picking](physics.md#picking)) |
| `sim.step` | Advances the stepper by the frame's time: zero or more [fixed steps](glossary.md#fixed-step) |
| `sim.sync` | Places the proxies between the last two snapshots (`Scene::SyncSimProxies`) |
| `sim.events` | Gives each event to the scripts, to the [cues](cues.md) if `Game::Hears` it, and to the pick (logged as `Picked … at … m` or `Picked nothing`) |
| `scene.reload` | Changes the placements of a group whose file changed, where resources hot-reload ([groups](scene.md#groups)) |
| `scene.update` | World transforms, animation and rigs ([scenes](scene.md), [animation](animation.md)) |
| `camera.rig`, `camera.sequence` | The orbit and pilot cameras, then a cinematic over them |
| `scene.clothes` | The [clothes](characters.md#clothes) of those the update posed, by how large they are in the view |
| `terrain.stream` | The ground near the camera brought in, and what it has left let go ([clusters](terrain.md#clusters)) |
| `cues.deliver` | The listener at the camera and the [rooms](audio.md#rooms) it is in, the clips' and sequences' events sent as cues, and every cue sent so far answered ([when](cues.md#when-cues-are-delivered)) |
| `pads.shake` | The gamepads' motors given what is [under way](ui.md#rumble), nothing without the focus or while the world stands still |
| `audio.update` | Loops, sources, driven sounds and the mixer ([audio](audio.md)); a game sets a driven sound's drive before it |
| `shell.overlays` | What the dev tools lay over the picture, of what is on, the engine's and the game's ([the debug views](rendering.md#the-debug-views)) |
| `resource.update` | Finishes loads and hot reloads, some [a frame](rendering.md#placing-textures), so a reloaded file draws this frame |
| `scripts.reload` | Loads again a script whose module changed, where resources hot-reload ([scripts](scripts.md#loading-again)) |
| `render.reload` | Builds again the pipelines of a program whose SPIR-V changed, where resources hot-reload ([programs reloaded](rendering.md#programs-reloaded)) |
| `shell.ui`, `shell.marks`, `ui.update` | The dev tools and the pick's marker (where it hit, the surface's normal, and an overlay naming it and its distance); the outline on what is picked; the game UI: a document whose files changed read again, where resources hot-reload, then `Game::UpdateUi` ([reloading](ui.md#reloading-and-the-debugger)) |
| `render` | Draws the scene, the debug lines and the UI overlay |
| `shell.levels` | Sets each character's control rigs' level to the finest of its authored levels the frame drew, for the next frame's posing ([the level drawn](characters.md#riglogic-in-the-engine)) |
| `shell.smoke`, `shell.benchmark` | Advance the render test's sequence and the benchmark, when asked for |

A game's system names its place. The ground sample's camera runs after `camera.rig` and before
`camera.sequence`, so a cinematic still wins over it:

```cpp
Ecs::SystemDescription camera{
    "ground.camera",
    Ecs::TickPhase::Presentation,
    Ecs::Access::Of<>().Writing<Scene::CameraPoseComponent>(),
    {"camera.rig"},
    [this, &shell](entt::registry &scene, double deltaTime)
    { PlaceCamera(scene, shell, deltaTime); }};
camera.before = {"camera.sequence"};
frame.Register(std::move(camera));
```

The scheduler's ordering rules are in [simulation](simulation.md#the-scheduler).

### Shutdown

A run that ends on its own finishes first (`FinishRun`), where a failure is still the run's: the steps
under way beside the last frame are taken in, and the renderer finishes its last frames and writes their
screenshots. What either throws ends the run in failure, as a frame's would.

`Shutdown` releases everything in the reverse order of `Init`: the input callbacks, the sound, the
UI and the renderer (its `Finish` writes the last screenshots, and its destructor waits for the last
frame before it frees anything), then the scene, the resource manager and the I/O worker. It is
idempotent and `noexcept`, and runs from the frame loop's end and from the destructor, so a run that
throws out of a frame is torn down too. The GPU objects free themselves as their owners go.

### The command line

`App::ParseAppArguments` (`app/AppArguments.h`) reads the command line once into
`App::AppArguments`, a description of the run. A flag it does not understand prints the usage line
and ends the program with failure.

| Flag | Effect |
| --- | --- |
| `--assets <directory or pack>` | The engine's assets; by default the staged tree beside the program, or `assets.pack` there |
| `--content <directory or pack>` | The game's content; by default the program's own staged content, or its pack |
| `--scene <file>` | A scene file on disk in place of the game's default |
| `--save-scene <file>` | Writes the loaded scene back out |
| `--describe` | Tells the text the program reads, and ends ([below](#a-description-of-what-is-read)) |
| `--listen` | Takes console lines from this user's other programs as it runs ([below](#a-way-in-to-a-running-game)); development builds only |
| `--check` | Tells all that is wrong with the text the program reads, and ends ([below](#a-check-of-what-is-written)) |
| `--user-dir <directory>` | Settings in `<dir>/config`, saves and mods in `<dir>/data`, crash reports under `<dir>/state`, the driver's pipelines in `<dir>/cache` |
| `--no-sound` | Plays to miniaudio's null backend: everything sounds as it would, unheard; with `--frame-step`, each frame mixes its own time ([output](audio.md#output-and-threads)) |
| `--jack` | Plays by the machine's [JACK](audio.md#by-jack), as `audio.output: jack` in the settings has it for every run; with none, as without the flag, and a warning. `--no-sound` goes before it |
| `--gpu <name>` | Draws with the GPU whose name contains it ("5060", "llvmpipe"); fails, listing the GPUs, if none |
| `--no-meshlets`, `--no-ray-tracing`, `--no-opacity-micromaps`, `--no-mega-geometry` | Turns that optional render path off for the run, over the settings `render.meshlets`, `render.rayTracing`, `render.opacityMicromaps` and `render.megaGeometry` (false turns one off for every run) |
| `--ray-shadows`, `--no-ray-shadows` | The [sun's shadows by rays](rendering.md#sun-shadows-by-rays) or by the cascades, and the [local lights'](rendering.md#local-shadows-by-rays) by rays or none, over the setting `render.rayShadows` and the renderer's choice for the device |
| `--soft-shadows`, `--no-soft-shadows` | [Soft shadows](rendering.md#soft-shadows) by the sun and by [lamps with a size](rendering.md#soft-shadows-by-a-lamp), and [ball lights](rendering.md#light-shapes) at their best, or hard ones and everyday balls, over the setting `render.softShadows` |
| `--ray-occlusion`, `--no-ray-occlusion` | [Ambient occlusion by rays](rendering-effects.md#ambient-occlusion-by-rays) or by the screen's depth, where it is on, over the setting `render.rayOcclusion` and the renderer's choice for the device |
| `--antialiasing <word>` | Retired with MSAA: ignored, with a warning in the log |
| `--ray-reflections`, `--no-ray-reflections` | [Reflections by rays](rendering.md#reflections-by-rays) or of the environment alone, over the setting `render.rayReflections` and the renderer's choice for the device |
| `--glossy-reflections <off \| on \| high>` | [Glossy reflections](rendering.md#glossy-reflections), or rough surfaces that mirror the environment alone, over the setting `render.glossyReflections` |
| `--fine-occlusion`, `--no-fine-occlusion` | Ambient occlusion found [for every pixel](rendering-effects.md#two-levels-of-ambient-occlusion), or for one in four, over the setting `render.fineOcclusion` |
| `--cinematic-hair`, `--no-cinematic-hair` | [Hair at its best](rendering.md#two-qualities-of-hair) or everyday, over the setting `render.cinematicHair` |
| `--fine-water`, `--no-fine-water` | [Water's](rendering.md#water) rays traced at each pixel, or for one in four, over the setting `render.fineWater` |
| `--smooth-ui`, `--no-smooth-ui` | The game UI's [curves and slopes blended](ui.md#the-game-ui) with what is behind them, or in steps, over the setting `render.smoothUi` and the renderer's choice for the device |
| `--fine-smoke`, `--no-fine-smoke` | The light on [particles with pictures](rendering-effects.md#particles-with-pictures) worked out at each pixel, or once for each, over the setting `render.fineSmoke` |
| `--motion-blur`, `--no-motion-blur` | What moves over the screen [blurred along its way](rendering-effects.md#motion-blur) in play, over the setting `render.motionBlur` |
| `--probe-updates <off \| on \| high>` | How the light that bounces in a room [follows](rendering.md#probes-follow) its lamps and doors, over the setting `render.probeUpdates` |
| `--one-step-probes` | The probes filled by the one program that lost the device, to [try a new driver](faults-of-others.md#the-probes-in-two-steps) with: for a run, with no setting |
| `--plants <off \| on \| high>` | How much of the ground's [plants](rendering.md#plants) is drawn, and at `high` [pot plants](rendering.md#pot-plants) lit at their best, over the setting `render.plants` |
| `--light-shafts <off \| on \| high>` | [Light shafts](rendering.md#light-shafts) in a scene's haze, over the setting `render.lightShafts` |
| `--ui-stencil <s8 \| d24 \| d32>` | Forces the UI stencil's format (`S8_UINT`, `D24_UNORM_S8_UINT`, `D32_SFLOAT_S8_UINT`), so a run draws a fallback the device would not choose; fails if the device lacks it |
| `--meshlet-pool <slots>` | The meshlet page pool's slots, in place of its share of the geometry budget ([the page pool](rendering.md#the-meshlet-page-pool)): a small pool shows the streaming give way |
| `--geometry-budget <MiB>` | The most geometry holds on the device, in MiB, fractions too, over the setting `render.geometryBudget` ([the geometry budget](rendering.md#the-geometry-budget)): a small one shows the indexed levels give way |
| `--texture-budget <MiB>` | The most the material textures hold on the device, in MiB, fractions too, over the setting `render.textureBudget` ([the texture budget](rendering.md#the-texture-budget)): a small one shows the streamed textures' finer levels give way |
| `--offscreen` | Draws with no display or window, and plays nothing aloud, as with `--no-sound`; console lines come only through `--run` and `--listen`. While content loads, each frame pauses 2 ms (`kOffscreenLoadingPause`), since back-to-back frames on the card driving the monitor kept its compositor out until the driver killed the context ([J106](kanban/03-done/rendering/p2-is-j106-hairs-orm-map-loses-the-5060-ti.md)); a benchmark's timed frames are not paused |
| `--parallel-systems` | Runs the world's systems side by side where their declared access lets them ([the scheduler](simulation.md#the-scheduler)), for a profile of a step |
| `--window <width>x<height>` | The window's size; a window, over the setting `render.fullscreen`, until the player fills the monitor |
| `--ambient-occlusion`, `--no-ambient-occlusion` | Ambient occlusion on or off, in place of the renderer's choice for the device |
| `--bloom <strength>` | Bloom's strength, 0.04 by default; 0 for none |
| `--screenshot <file.png>` | Writes one frame and ends the run (below) |
| `--after-frames <n>` | The screenshot is taken after this many frames in a row with nothing loading, meshlet pages being streamed included (30) |
| `--frame-step <seconds or ratio>` | Moves both clocks this far each frame, and not at all while anything loads; a ratio, as `1/60`, is exact |
| `--record <from> <to>` | Records a stretch of the run, in its own seconds, offscreen and unheard, with `--frame-step` and either or both of the next two ([recording](recording.md#what-the-engine-does)) |
| `--record-pictures <file>`, `--record-sound <file.wav>` | Where a recording's raw pictures go, a file or a pipe, and its sound |
| `--record-careful` | Waits for the graphics card after every sample, for a stretch in which one was found wanting late ([recording](recording.md#what-the-engine-does)) |
| `--record-samples <n>`, `--record-shutter <share>` | Draws this many frames for each picture, which is their mean, over this share of its step, 0.5 ([recording](recording.md#many-drawn-for-each-written)) |
| `--run [@<frame> or @<seconds>s] <line>` | Runs a console line before the first frame, at a frame, or at a run time, the seconds the frames before have moved the run on (the frame step each, or the frame's real seconds): not any world's clock, so a world the game shows, which joins at a server's time, does not fire later lines early. In a recording a line is in [its own picture](recording.md#what-the-engine-does) |
| `--view <name>[,<name>]...` | Shows these [debug views and overlays](rendering.md#the-debug-views) from the first frame, as `--run "view <name>"` for each |
| `--benchmark <frames>` | Times this many frames after a warm-up, prints each pass's GPU time, and closes |
| `--smoke-test` | Runs the headless render test's sequence ([below](#the-render-test)), whose frames, and those of `--run`, are counted only while nothing loads |

`--frame-step` with `--screenshot` makes a frame the same in every run: what it shows depends only
on how many frames have been drawn since the scene had everything it asked for, and hot reload is
off. The [reference frames](build-and-gates.md#reference-frames) are taken so.

A screenshot, from the flag or the console, is the swapchain image as the output pass left it, UI
included. A transfer pass copies it, and it is written as a PNG through stb once that frame's fence
has been waited on, or as the renderer finishes before it goes, so a run can end on the next frame.

A `--run` line the console refuses fails the run, since a frame captured from the wrong place is
worse than none: a `save` or `load` that does not happen is refused so (the keys and the saves
screen only log it, for the player to try again). A screenshot that was refused, or whose PNG could
not be written, fails the run too, at its end, once the renderer has written its last frames
(`IRenderer::ScreenshotsFailed`), and so does one no frame was drawn for: the run's own when
something closes the run first, or a console line's followed by `quit`. Files asked for before one
frame are all written of it. Lines due on one frame run in the order given.

### A description of what is read

`ground --describe` prints, for an agent or an editor that writes a game's files, all that they need to know: how a file is
written, how to try one, the mounts, each kind of file and definition with where it is found and the names there are,
the models, the simulation's components, what the game publishes for mods' documents, what the mods loaded offer each other, the console's lines, and every type with its fields, their types, [limits](persistence.md#reflection)
and defaults. The game's own are among the engine's. It is made from the registrations as it is asked for
(`app/src/Description.cpp`), so it is never out of date and there is no document of it.

The run goes as far as the world's initial state and stops: no window, device or sound. The log goes to stderr, so
stdout is the description alone. A definition that only a game's presentation reads is in it if `Game::LoadDefinitions` loads it.

### A check of what is written

`ground --check` reads what a run would, with no window, device or sound, and prints every fault, one a line, with its file
and its line where it has one:

- every definition the world or presentation reads, and, if they all read, the world the game makes of them;
- every scene of the content, or the one `--scene` gives, with the groups it places and the files it names;
- the text of every material, shader's program, sequence, control file, blend space and clip file, found by its name's ending.

It exits with failure if there is a fault, and writes nothing but an empty data directory where the user has none. A part of an
entity with a field that does not read, as a `mesh` whose `shape` is misspelt, is held to the rules about it once that is mended. A rule between fields is told with the line of the entity's `id`, a field's own
with the field's. What it does not see is what only a run looks up: a clip or a node by name in a model, a sound's file, a
name of one definition in another that the game does not check as its world starts, and a material's parameters against its
program. The checks a game or a module makes of a definition in code are told as the world starts, the first alone and with no line. A [shake](ui.md#rumble) a start would refuse is told of by its name.

### A way in to a running game

A development build run with `--listen` takes console lines from other programs while it runs: a script, an editor or an agent. They
connect to a Unix socket, `console.sock` in the run's state directory ([the user's directories](#the-users-directories)), whose
path the log gives. A connection sends one line and is given `ok` or `error`, then what the line printed and what was logged as it
ran; then it is closed. `scripts/console.py` does it:

```bash
scripts/console.py ~/.local/state/jettison/console.sock "at 480 330"   # the rover, 8.6 m away
```

A line runs at the start of a frame, whatever the frame, so a run that is to be the same every time takes its lines by `--run`.
One the console refuses is told to its sender and does not fail the run. `at <x> <y> [width]` names the entity whose body is at a point of
the window, by the same cast as a click, or at a pixel of a `screenshot` brought down to that width. What is drawn and has no body is not
seen, and the body behind it is told. One that the game has no name for is told by its number and its shape's name: `Entity 0xc (post)`.

A console line can write files, so who may send one is held by:

- **the build:** the code is compiled only without `NDEBUG`, and a shipped build refuses the flag;
- **the flag:** nothing is opened without it;
- **the machine:** a Unix socket has no address on a network;
- **the file:** the socket's mode is 0600, set before it has a name, in a directory of mode 0700;
- **the kernel's word:** the user of each connection is asked of the kernel (`SO_PEERCRED`), and another's, root's too, is closed with
  nothing read.

Any program of the same user's may use it, as it may already read and write that user's files.

### A model at a game

Claude or another model can work a game that listens, from any client of the [Model Context Protocol](https://modelcontextprotocol.io),
such as Claude Code. The client starts a script of the game's, an MCP server, which sends console lines to the socket. What is any
game's of it is `scripts/model_server.py`: both ways a client may speak, the checking and quoting of arguments, the asking, and the
picture. The game's script finds that at its pin, as it does `kanban.py`, and gives the rest:

```python
def go(game, place):
    game.ask("face", place)                # what a line printed; a refusal ends the tool, and the model reads the reason
    return game.tell("tell", "now")        # the JSON on one line that a command printed, and not the log beside it

TOOLS = {
    "go": {
        "description": "Goes to a place, by its number in tell now.",
        "properties": {"place": {"type": "integer"}},
        "required": ["place"],
        "annotations": {"readOnlyHint": False},
        "run": go,
    },
    "show_screen": model_server.SHOW_SCREEN,
    "command": model_server.command_tool("The rest of what the player can do.", {"wave": "waves to the others"}),
}
model_server.main("small", INSTRUCTIONS, TOOLS, "the player is to start small with --listen")
```

- **The name** is the game's directory under the state directory, where its socket is; the script's one argument is another socket.
- **What a command tells** is a reflected struct by `Serialise::ToJson` ([persistence](persistence.md#describing-a-type)): `console.Print(Serialise::ToJson(now))`.
- **The picture** is at most `PICTURE_WIDTH` pixels wide, 1280, by `screenshot <file> [width]`: a window's own may be more than a client takes,
  and small text is still read in this one.
- **Few tools, and not one a command.** `command_tool` sends those of a list by name, and nothing else. Nothing that quits, writes a
  file by a path or deletes is to be on it.
- **The list holds the model and nobody else,** as any program of the user's can reach the socket.
- **Any game's panels are had by four commands** that are there already, below, so a game's own tools are for what is its own.

### What every game can tell

`app.now`, `ui.elements`, `ui.press` and `console.log` are the shell's (`app/src/TellCommands.cpp`), so a model knows where any game is
and works its panels with no picture. Each prints one object of JSON on one line, for `Game.tell`:

```
app.now                              {"scene": "scene/main.yaml", "step": 59, "paused": false, "documents": ["ui/settings.rml"]}
ui.elements ui/settings.rml          {"document": "ui/settings.rml", "elements": [{"name": "latte", "kind": "button", "text": "Latte", "enabled": true}, ...
ui.press ui/settings.rml latte       {"name": "latte", "kind": "button", "text": "Latte", "enabled": true}
console.log 56                       {"next": 61, "dropped": 0, "lines": [{"number": 58, "severity": "warning", "category": "ui", "text": "...
```

- **An element is told** if it has words, or is there to be pressed or set: its tag or an input's type, all the text in it, a control's
  `value`, whether it is `enabled` if a press does something to it, and `chosen` where it is marked so. What is hidden is left out, and
  what is scrolled out of sight is not. A password's value is never told.
- **Its name is its id.** One with no id, as in most repeated rows, is named by the way to it from the nearest it is in that has one:
  `rows/div[3]/button[1]` is the first button of the third row of `rows`. A number in the list told would be shorter, and would move
  whenever anything before it in the document came or went; this moves only with its own rows. It is a place, as a game's own
  `buy-2` is, and not what is in it, so a model asks again once the rows change, and `ui.press` tells the text of what it pressed.
- **A press is a click,** and is refused, with the reason, for what is hidden or disabled, or does nothing when it is pressed. A
  select opens at one, and its options are told from the next frame on. A field is not typed into nor a slider moved. What a panel
  in front covers is pressed all the same.
- **A press does whatever the button does,** quitting, spending and deleting too, so a game that gives a model `ui.press` gives it
  every panel that can be shown.
- **A document on a [screen in the world](rendering.md#a-screen-in-the-world)** is told as the frame's are, and not pressed, as no
  mouse reaches it.
- **The log is told from a line on,** by the number that the answer before gave as `next`. `dropped` is how many of the console's lines
  since then it keeps no more, of its last 2,000: the log's and what commands printed, which has numbers too and is not told.

### The engine's own server

`scripts/mcp_server.py [sample or socket]` is that script for the engine's own programs, and for any game that listens: for an agent at
work on the engine, and an example for a game's own. `ground`, which it is with no argument, `render_test` and `sound-lab` are found by
name; those of one state directory share a name, and the second of them to run has the socket its log gives. Claude Code is given it by
one line, from a shell that has `python3`:

```bash
claude mcp add --transport stdio jettison -- "$PWD/scripts/mcp_server.py" ground
```

| Tool | What it does |
| --- | --- |
| `tell` | The three that tell, above: now, a document's elements, or the log from a line on |
| `press` | `ui.press`. It alone can change a setting, save, load, delete or quit, by a button that does, and its description says so |
| `show_screen` | The picture |
| `look` | `orbit`, which a scene with no orbit camera refuses, as the samples' own scenes do: `render_test`'s have one |
| `at` | What is at a point of that picture, and how far off |
| `command` | One of a list that only shows something or changes the view, for the run: `document`, `view`, `layer`, `bodies`, `navigation`, `exposure`, `sequence`, `animation`, `hash` |

A picture taken as a scene starts may lack what is still loading, which the log warns of. The suite holds every line it may send to the
commands that `app` registers.

### Keys

The shell's actions, their keys and how a game or its player changes them are in
[the shell's actions](ui.md#the-shells-actions).

### The console

The [console](ui.md#the-console) captures the log from the shell's construction, so start-up's
messages are in it. A game adds its own commands in `Game::AddCommands`, by plain names. A name taken
twice stops the game as it starts, so a new command of the engine's has its module's name before a
dot, as `ui.press` has. The shell's own:

| Command | What it does |
| --- | --- |
| `quit` | Ends the run |
| `app.now` | Tells the scene, the world's step, whether it is paused and the UI documents shown ([what every game can tell](#what-every-game-can-tell)) |
| `ui.elements <document>` | Tells what there is to read and to use in a document that is shown |
| `ui.press <document> <element>` | Clicks an element, by the name `ui.elements` gives it |
| `console.log [number]` | Tells the log from a line on, or all that is kept of it |
| `save [name]`, `load [name]` | Saves or loads by name, `quicksave` by default ([persistence](persistence.md#saving-in-the-shell)) |
| `saves [on or off]` | Lists the saves, or shows or hides their screen |
| `hash` | Logs the world's [state hash](glossary.md#state-hash) and its step: two runs of one command stream compare, as one-thread and `--parallel-systems` runs do |
| `mods [...]` | Lists the player's mods, turns them on and off, or shows their screen ([on and off](files-and-mods.md#on-and-off)) |
| `document <path> [on or off]` | Shows a UI document by its path in the asset tree, loaded the first time and kept for the run, or hides it ([the game UI](ui.md#the-game-ui)) |
| `display <entity> <place> <document> <width> <height> [brightness]` | Shows a UI document on the scene entity of that id, at the place its material names a screen by, on a screen of that size in pixels, in place of the last it put there, until the scene is loaded again ([a screen in the world](rendering.md#a-screen-in-the-world)) |
| `bind [<context> [<action> [bindings...]]]`, `unbind <context> <action>` | Lists the bindings, of a context or of all; says an action's, or rebinds it; puts it back. A change writes the settings |
| `volume [bus] [0 to 4]` | Sets a bus's volume and saves it, or that of the rooms' [rings](audio.md#rooms) with `rooms` for the bus, or lists them |
| `setting [key] [value]` | Sets one of the [display settings](#display-settings) and keeps it, as `setting render.vsync off`, or says one, or all, with what this run can have and why not the rest. One the run does not offer is refused, and nothing is kept |
| `music [on or off]` | Fades the music in or out ([audio](audio.md#in-the-shell)) |
| `language [tag]` | Reads the screens in another language and keeps it in the settings, or lists the languages |
| `screenshot <file.png> [width]` | Writes the next frame, UI and all, without ending the run, brought down to that many pixels wide if it is wider |
| `view [name] [on or off]` | Paints the surfaces by a debug view or lays an overlay over the picture, or lists them all, with which are on and why this run cannot have one ([the views](rendering.md#the-debug-views)) |
| `view next`, `view off`, `view key <on or off>` | The next one, as F3; none of them; whether what the colours mean is written on the picture |
| `view set <overlay> <setting> <number>` | Sets a number of an overlay's own, as `view set bodies distance 50` |
| `view mark <view> <right> <times>` | Sets what is right in a [view of cost](rendering.md#the-views-of-cost), and how many times as much is all red, as `view mark texels-metre 256 2` |
| `costs [worst, textures, triangles, draws or rays] [how many]` | Lists [what of the scene costs most](rendering.md#the-worst-first), its totals against their marks first |
| `costs light <line or off>` | Lights up a line of the last list |
| `costs mark <textures, triangles, draws or rays> <amount>` | Sets what a scene may come to, in MiB for textures and rays |
| `costs unwanted [how many]` | Lists the textures larger than anything in the run has wanted, and what smaller ones would save |
| `views [keep, use or forget <set>]`, `views again <on or off>` | Keeps what is on as a set by a name, shows a set or forgets it, or has the last ones there at the next start; alone, lists the sets |
| `lod_threshold [pixels]` | Sets the pixels a level of detail's error may cover where it is drawn, or says it ([rendering](rendering.md#collecting-and-culling)) |
| `occlusion_culling [on or off]` | Leaves out the meshlets hidden behind what the view draws, as by default, or draws them, or says which; the frame is the same ([occlusion culling](rendering.md#occlusion-culling)) |
| `gpu_stills [on or off]` | Has the GPU choose the [still things](rendering.md#still-things-chosen-by-the-gpu) the view draws, as by default, or the CPU, or says which; the frame is the same but for a few pixels |
| `fill_probes` | Works out the light of the scene's [probe volumes](rendering.md#rooms-lit-by-probes) again, from the start |
| `cinematic_hair [on or off]` | Draws [hair at its best](rendering.md#two-qualities-of-hair), or everyday, or says which |
| `exposure [value\|auto]` | Holds an [exposure value](rendering.md#exposure) over the scene's and any shot's, lets them have it again, or says what it is; the Renderer panel shows it |
| `render.ripples [strength] [spacing]` | Multiplies how steep all water's [ripples](rendering.md#water) are and how far apart, over what its materials say, for the run, or says by what; the Renderer panel has a slider for each |
| `render.swell [height] [spacing]` | The same of the [swell](rendering.md#water) of water whose material has one |
| `fade_in [seconds]` | Sets how long a model first drawn after its scene is shown takes to fade in, 0 for none, or says it ([fading in what loads late](rendering.md#fading-in-what-loads-late)) |
| `orbit <yaw> <pitch> <distance> [target]` | Places the orbit camera at once, in radians and metres, about a target or a scene entity's id |
| `shape <entity> <name> <weight>`, `shape <entity> <name> off` | Sets a shape's weight by its name on the scene entity of that id, over its clip's, or gives it back ([a glTF model's rig](animation.md#a-gltf-models-rig)); a control rig's control as `ctrl.<control>` ([RigLogic in the engine](characters.md#riglogic-in-the-engine)) |
| `tag <entity> <tag>`, `tag <entity> <tag> off` | Holds an animation tag on the scene entity of that id, which its control file reads, or lets one hold go ([tags and the control file](animation.md#tags-and-the-control-file)) |
| `say <entity> <sound>` | Says a line from the scene entity of that id, once, on the voice bus, its face moved by its model's clip of the sound file's name ([lip sync](characters.md#lip-sync)) |
| `cue <name> [entity]` | Sends a [cue](cues.md) from the scene entity of that id, or from where the listener is, for whatever answers it: `cue clap` in the ground sample, to hear a room by |
| `rooms [on, off or reflections <0 to 8>]` | Says how much of each [room](audio.md#rooms) is heard where the camera is, or draws the rooms' and the doors' boxes, or stops; or sets how many sounds' [first reflections](audio.md#first-reflections) are heard, and saves it |
| `headphones [on, off, head <name>, size <percent> or shadow <percent>]` | Has sounds heard by the ears for whoever wears [headphones](audio.md#headphones), says by whose head and [how it fits](audio.md#a-head-that-fits), and saves it |
| `helmet [<name> or off]` | Says which [helmet](audio.md#a-helmet) the listener hears through, or puts one on by its definition's name, or takes it off; it is not saved |
| `value <entity> <name> <number>`, `value <entity> <name> off` | Sets a value the control file of the scene entity of that id asks for, or takes it away ([a character's moves](character-moves.md)) |
| `animation <entity>` | Logs what the control file of the scene entity of that id has it doing and why it left what it did before, as the Animation panel shows for each ([seeing it work](character-moves.md#seeing-it-work)) |
| `decal <material> <half> <x> <y> <z> <normal x> <y> <z> [entity]` | Lays a [decal](rendering.md#decals) as a hit would, at a point of a surface facing along the normal, half as many metres broad, on the scene entity of that id or on nothing |
| `locomotion <entity> <x> <y> <z>`, `locomotion <entity> off` | Sets the velocity, on its model's axes, the blend spaces of the scene entity of that id play by, or takes it away ([blend spaces](animation.md#blend-spaces)) |
| `look <entity> <x> <y> <z>`, `look <entity> off` | Turns the look of the scene entity of that id to a point in its model's space, or lets it go ([feet, hands and gaze](animation.md#feet-hands-and-gaze)) |
| `reach <entity> <limb> <x> <y> <z>`, `reach <entity> <limb> off` | Sends a limb its control file names to a point in its model's space, or lets it go ([feet, hands and gaze](animation.md#feet-hands-and-gaze)) |
| `sequence <name> [seconds]`, `sequence stop` | Plays a cinematic from `cinematics/` on the active camera, or stops it |
| `grade <name> [strength] [blend]`, `grade off` | Grades the frame by a `.cube` table in `grades/`, cross-faded from the grade before over the blend, in seconds (none by default) |
| `layer <environment, traffic or effects> [on or off]` | Draws a layer of the scene or stops, as the Scene panel's Layers do, or says whether it is drawn |
| `bodies [on or off]` | Draws the physics bodies as Jolt has their shapes, as `view bodies` does ([physics](physics.md#seeing-the-bodies)) |
| `navigation [on or off]` | Draws where walkers may go, light where their ground ends and dark between its polygons, with links in yellow and the walkers' ways in white ([AI](ai.md#navigation-meshes)) |
| `scripts` | Lists the loaded scripts, their calls, traps and fuel ([scripts](scripts.md)) |
| `script_bindings <directory>` | Writes the C and Rust bindings for this build's types, and for what the mods loaded offer each other |
| `mod_midi` | The MIDI ports the game lets mods have, and what each of their scripts has open and waits to send ([a mod for an instrument](midi-mods.md)) |
| `log [severity]`, `log <category> <severity or off>` | Says the log levels, or sets the general one or a category's, `off` giving it back to the general one; for the run, not kept ([logging](runtime.md#logging)) |
| `slow_frame [milliseconds]` | Sets how long a frame takes before it says in the log what took it, or says it; for the run, 50 by default. The lines are at debug in `frames` ([slow frames](runtime.md#slow-frames)) |
| `crash fault, assert or exception` | Ends the run as a defect would, to see the crash report |

The dev tools' theme is bound as console variables under `dev.`, such as `dev.palette`, which the
game UI's screens follow too ([the game UI's palette](ui.md#the-game-uis-palette)). A run's own:
the palette kept is the player's, which a game's settings screen sets (`Shell::SetPalette`).

### The user's directories

The shell's files go to the [user directories](runtime.md#user-directories) under the game's own
name (`Game::UserDirectoryName`), or under `--user-dir`. The engine's own programs name none and
share `jettison`, so controls changed in the ground sample or `render_test` never reach a game.
`settings.yaml` holds the bindings, the joysticks' names, the buses' and the rooms' volumes, where the HUD's [panels](ui.md#panels-on-the-hud) stand, the language, the
palette, the [log levels](runtime.md#logging) (`log.level`) and the
[display settings](#display-settings), and whatever the game keeps beside them: `Shell::UserSettings` reads and sets it, under a
name of the game's own, and `Shell::SaveSettings` writes it ([settings apart from saves](persistence.md#settings-apart-from-saves)). `mod-settings.bin` beside it holds
what [mods keep for the player](scripts.md#what-a-mod-keeps-for-the-player). Saves are
written and read as [saving in the shell](persistence.md#saving-in-the-shell) describes.

### Display settings

What a player sets of the picture (`app/DisplaySettings.h`), which a game's screen lists and sets through
the shell and `settings.yaml` keeps. The shell owns every rule of them (`src/DisplayControl.h`), so a
screen draws what it is given: `Shell::DisplaySettings` returns each setting with its value, its
choices, why this run cannot have one, and whether a change takes a restart, and
`Shell::SetDisplaySetting` sets one.

| Key | Values | Default | Changes |
| --- | --- | --- | --- |
| `render.fullscreen` | `true`, `false` | `false` | At once |
| `render.vsync` | `on`, `mailbox`, `off` | `mailbox` where the display has it, else `on` | At once |
| `render.frameLimit` | 30 to 1000 frames a second, 0 for none | 0 | At once |
| `render.rayTracing`, `render.rayShadows`, `render.rayOcclusion`, `render.rayReflections` | `true`, `false` | The renderer's choice for the device | At once for a path the run started with; from the next start for one it did not |
| `render.softShadows` | `true`, `false` ([soft shadows](rendering.md#soft-shadows), and [ball lights](rendering.md#light-shapes) at their best), with ray-traced shadows | `false` | At once where the run started with it; from the next start where not |
| `render.glossyReflections` | `off`, `on`, `high` ([glossy reflections](rendering.md#glossy-reflections)), with ray-traced reflections | `off` | At once where the run started with it; from the next start where not |
| `render.fineOcclusion` | `true`, `false` ([ambient occlusion's two levels](rendering-effects.md#two-levels-of-ambient-occlusion)) | `false` | At once |
| `render.cinematicHair` | `true`, `false` ([two qualities of hair](rendering.md#two-qualities-of-hair)) | `false` | At once |
| `render.fineWater` | `true`, `false` ([water](rendering.md#water)) | `false` | At once |
| `render.fineSmoke` | `true`, `false` ([particles with pictures](rendering-effects.md#particles-with-pictures)) | `false` | At once |
| `render.clothes` | `true`, `false`: whether [clothes](characters.md#clothes) near the camera hang and swing | `true` | At once |
| `render.motionBlur` | `true`, `false` ([motion blur](rendering-effects.md#motion-blur)) | `false` | At once |
| `render.probeUpdates` | `off`, `on`, `high` ([how a room's bounced light follows](rendering.md#probes-follow)), where there are ray queries | `on` | At once |
| `render.plants` | `off`, `on`, `high` ([plants](rendering.md#plants), and how [pot plants](rendering.md#pot-plants) are lit) | `on` | At once |
| `render.lightShafts` | `off`, `on`, `high` ([light shafts](rendering.md#light-shafts)) | `off` | At once |
| `render.reduceFlashing` | `true`, `false` ([flashing held down](rendering.md#flashing-held-down)), for a player whom flashing harms | `false` | At once |
| `render.meshlets` | `true`, `false` | `true` where the device can | From the next start |
| `render.smoothUi` | `true`, `false` ([edges](ui.md#the-game-ui)) | `true`, but on a CPU | From the next start |
| `render.geometryBudget` | MiB, 64 to the device's memory | 1024 | From the next start |
| `render.textureBudget` | MiB, 64 to the device's memory | 2048 | At once |
| `ui.subtitles` | `true`, `false`: speech in words ([subtitles](ui.md#subtitles)) | `true` | At once |
| `ui.captions` | `true`, `false`: sounds named | `false` | At once |
| `ui.subtitleSize` | Percent of the document's own, 50 to 200 | 100 | At once |
| `ui.subtitleBacking` | Percent, 0 for none behind them | 75 | At once |
| `pad.rumble` | Percent, 0 for no shaking ([rumble](ui.md#rumble)) | 100 | At once |

The subtitles' four are listed only where the content has a `ui/subtitles.rml` to show them, and rumble only where it has shakes
(`defs/shakes`).

How each reaches the picture is in [presenting](rendering.md#presenting). Of what is given:

- **`value` is the player's, `current` the run's.** Where they differ `why` says so: a restart is due,
  the command line holds it, or the run cannot have it. A value kept on another machine is so shown as
  chosen and lacking, never changed into another. So is a part of ray tracing kept on, on a CPU device: there only
  `--ray-shadows` and its like draw it, and `kWhyCpu` is the reason of all three, for a screen to know such a device by.
- **Words are keys** of the engine's tables, `strings/<language>/display.yaml`: a setting's name, a
  choice's text, which takes its value as `{0}`, and each reason (`kWhyDevice` and the rest), which a
  game may word again as any [string](ui.md#string-tables). `detail` is the log's English, naming what the
  device lacks.
- **Order matters to a preset.** A value refused by the settings as they stand throws
  `std::invalid_argument` and changes nothing: ray tracing goes on before what is drawn by it, and
  shadows before reflections. A screen reads the list again after each change, since one changes what
  another can be.

```cpp
for (const App::DisplaySetting &setting : shell.DisplaySettings())
	for (const App::DisplayChoice &choice : setting.choices)
		row.Button(strings.Format(choice.text, choice.value), choice.value == setting.value, choice.why.empty());

shell.SetDisplaySetting(App::kVsyncKey, "off");
```

The order they are taken in: the command line's, for the run; the player's; the default. A value in the
file that is none of a setting's is logged and its default stands. A run whose frames are not the
player's to change reads none of the player's: `--smoke-test`, `--benchmark`, `--screenshot`,
`--frame-step` and `--offscreen`, so no [reference frame](build-and-gates.md#reference-frames) can move by
them. A [recording](recording.md) reads the subtitles' four, and no other. `render.megaGeometry` is a setting of the file alone, since nothing draws by that path yet, and so is
`render.opacityMicromaps`, since the picture is the same either way.

**The frame limit** (`src/FramePacer.h`) puts each frame a period after the one before was due and sleeps
once until then, with no spin, so a frame begins as late as the system's timer wakes it, and that lateness
does not add up. A frame already late begins at once, and none after it hurries. The wait comes before the
frame reads its clocks, so the [fixed steps](glossary.md#fixed-step) make up for it as for any frame's
time and the simulation runs at its own rate. With vsync too, the slower sets the pace. The sleep comes before the wait for the GPU and for an image, so that no image is held through it.

### The render test

`--smoke-test` runs `App::SmokeSequence` (`app/SmokeSequence.h`): eleven stages that walk the paths
that have broken this engine before. Each runs four frames, or as many as a piloting or pick stage
needs, inside a 120-second watchdog. A frame drawn while a resource is loading counts neither for a
stage nor for a `--run` line given a frame, so what a run does is the same however fast the machine
loads; a load that hangs is the watchdog's to end. Meshlet pages being streamed are not waited for, as
in a small geometry budget they may never end. The sequence is a state machine driven once a frame, acting
through the callbacks of `App::SmokeActions`, which the shell binds to its window and scene, so it
names no GLFW, Vulkan or scene type.

| # | Stage | What it is there to catch |
| --- | --- | --- |
| 1, 2 | Grow, then shrink the window | Swapchain recreation |
| 3, 4 | Minimise, restore | A surface that reports no extent, and its return (the window manager call is skipped on Wayland) |
| 5 | Reload the scene | Models and resources freed while a frame in flight may read them; the environment bake and the frame sets rewritten after it |
| 6, 7 | Pilot from behind, then from the seat | What the game flies: its proxy, collisions, flight commands and the camera rig's transition |
| 8 | Pick | A ray from the camera through the window's middle, against the snapshots as drawn |
| 9 | Save and load | The world written to the user mount, flushed, and loaded back to the same state hash while the scene draws it |
| 10 | The game's screen | A document bound to the snapshot; its control sends a command, and the next step's answer is shown |
| 11 | Settle | Clean shutdown |

The saves screen is shown from the first frame, so the UI overlay is drawn through every resize and
the reload, and the save stage lists its save on it. Each stage acts, waits for its frames, then
advances. The validation layers and the
sanitisers judge what the frames did, so the sequence only has to reach the end. It must reach it
honestly: `Passed` is false if a stage ran with its action refused, if a pick was sent and not
answered within its frames, or if the watchdog closed the run before the last stage settled; the
watchdog reads the steady clock, since a fixed frame step's clock stands still while content loads.
`Summary` names the counters in the failure report.

The shell alone has nothing to pilot, pick or drive, so those stages pass with nothing done; a game
fills them in with `Game::DriveSmoke`. The ground sample drives its rover ahead and then turning,
each stage waiting until the rover shows it moved (`SmokeActions::piloting`,
[its tests](sample-game.md#its-tests)):

```cpp
actions.pilot = [this](bool turning)
{
	Physics::FlightControls controls;
	controls.linear.z = -1.0f;
	controls.angular.y = turning ? 1.0f : 0.0f;
	m_smokeControls = controls;
	return m_driven != entt::null;
};
```

A smoke run also opens at 640 × 480, shows the dev tools, the console and the debug lines, plays
sound to the null backend, and uses a scratch user directory it removes at the end unless
`--user-dir` names one. It fails if the sequence did not pass, if the game UI or the audio logged
any warning, or if the renderer's cluster check disagreed with the CPU or never saw a light.
`scripts/smoke-test.sh` runs it over the test scenes and then the ground sample, on the current
display, under Xvfb when there is none, or offscreen
([headless render test](build-and-gates.md#headless-render-test)).

## Using it

### A program's main

A program is a `main` that calls `RunRenderApplication` with its window title, the engine's assets,
its world (`Host::Game`), its game (`App::Game`) and its content. The two directories are where the build staged them, relative to the
executable: `JETTISON_ASSET_SUBDIRECTORY` and `JETTISON_CONTENT_SUBDIRECTORY`, defined by
`jettison_use_shared_assets` and `jettison_use_content`. With only the first three arguments and the
assets it is the shell alone, on an empty scene.

The [guide](guide.md#a-game-in-the-shell-the-ground-sample) walks through the ground sample, from
its build to its hooks.

### Seeing a frame from the command line

Place the camera and write one frame, the same every run:

```bash
build/clang-debug/source/test/render_test --scene source/test/content/scene/orbit.yaml \
    --frame-step 0.0166666666666667 --run "orbit 0.8 -0.1 2.0e7 ostra" --screenshot ostra.png
```

This is the reference view `ostra` (`source/test/frames/views.txt`): Ostra whole from 20,000 km.
A line can also wait for a frame or a simulation time. This writes a frame of the ground sample two
simulated seconds in, without ending the run, and ends it a second later:

```bash
build/clang-debug/source/samples/ground/ground --frame-step 0.0166666666666667 \
    --run "@2s screenshot rover.png" --run "@3s quit"
```

`scripts/capture.sh <out.png> [render_test arguments...]` wraps the first form on lavapipe under
Xvfb, and `--references` runs every reference view; `--ground` runs the ground sample in its place,
for a frame of a game's world, such as its bodies with `--run "bodies on"`.

### Running the render test

```bash
./scripts/smoke-test.sh               # builds clang-debug; under Xvfb
./scripts/smoke-test.sh --packed      # from assets.pack and content.pack, as a shipped build
./scripts/smoke-test.sh --offscreen   # no display at all; on the GPU outside the sandbox
```

## Limits and open work

- The shell gives scripts no sender of its own: a game names one through `Host::Game::ScriptSender`
  ([scripts](scripts.md#who-a-scripts-commands-are-from)).
- There is no prebuilt SDK, so a game builds the engine from source: [J18](kanban/01-to-do/runtime-and-platform/p3-ft-j18-a-prebuilt-sdk.md).
- No reference view holds the ground sample's frames: [J28](kanban/03-done/samples/p2-ft-j28-the-ground-samples-frames-held.md).
- The mods' scripts are the shell's, loaded beside the session's world, so a program that starts a
  session with no shell runs none of them.

## Decisions

The settled choices are in [decisions](decisions.md#the-app-shell-and-tools); how the shell came to
be is in [history](history.md).

## Source

| Module or tool | Key files |
| --- | --- |
| `app` (`source/engine/app`) | `app/RenderApplication.h` (the entry point), `app/Game.h` (`Game`, `Shell`, `kLocalPlayer`, `PickSpace`, `OrbitTarget`), `app/AppArguments.h`, `app/Mounts.h`, `app/SmokeSequence.h`; `app/DisplaySettings.h`; private `src/Application.h`, `src/DisplayControl.h`, `src/FramePacer.h`, `src/PadMotors.h`, `src/Settings.h`, `src/Saves.h`, `src/TellCommands.h` |
| The packer | `source/tools/pack/main.cpp`, `vfs/Pack.h` ([files, packs and mods](files-and-mods.md#packs)) |
| The render test | `source/test/main.cpp`, `source/test/CMakeLists.txt`, `scripts/smoke-test.sh`, `scripts/capture.sh` |
| Build functions | `source/CMakeLists.txt`: `jettison_use_shared_assets`, `jettison_add_assets`, `jettison_use_content`, `jettison_add_pack`, `jettison_add_script` |
| Tests | `source/engine/app/tests` (the `app` suite) |
