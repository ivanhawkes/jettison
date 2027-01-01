# Architecture

The map of the engine: its layout, how its modules depend on each other, and the rules that are
expensive to change later (the split between simulation and presentation, a frame's order, threads
and lifetimes). Each feature has its own document ([Features](#features)). [Scope](scope.md) says
what is in the engine, and the [roadmap](kanban/README.md) what is still to build.

## Responsibility boundary

Jettison is a game engine for more than one kind of game. Manifest, its first production
consumer, owns its own gameplay and content, space included. The contract between the two is
[game integration](game-integration.md): Jettison provides reusable capabilities, after checking
what Manifest needs; Manifest builds its rules, prices and content on them.

The engine keeps a concept only when the concept has a neutral name and serves more than one
genre. So the engine has coordinate frames, [rails](glossary.md#rails), transit, portals and slots,
berths, steering, utility decisions, sky, atmosphere and large-world precision. Star systems, their
orbits, the galaxy, cruising, jump lanes, gates and routes are Manifest's `space` module, built on
those ([Manifest's space document](../../manifest/docs/space.md)).

The engine has its own [consumers](glossary.md#consumer), so every capability is used by something
that is not Manifest: the ground sample, the test content and the consumer project ([samples and
test consumers](sample-game.md)). The checks that hold the boundary are in [game
integration](game-integration.md#enforcement).

## Repository layout

```
jettison/
├── AGENTS.md, CLAUDE.md        orientation for coding agents; points into these documents
├── .claude/                    Claude Code's project settings and hooks (formats edited sources)
├── .mcp.json                   MCP servers for coding agents: Context7, for library documentation
├── CMakeLists.txt              project, options, warnings target, shader helper, Jettison::Engine
├── CMakePresets.json           clang-debug, clang-release, clang-asan, clang-tsan,
│                               clang-cpu, clang-fuzz
├── cmake/                      jettison_add_module(), jettison_check_dependencies(),
│                               neutral-words.txt, JettisonConfig.cmake.in
├── assets/                     the engine's assets (Git LFS), staged beside executables: shaders,
│                               fonts, the saves screen, the engine modules' strings
├── docs/                       this documentation
├── scripts/                    the gate and tools: ci.sh, tidy.sh, format-check.sh, smoke-test.sh,
│                               capture.sh, cross-review.sh, comment-only.sh, symbolise-crash.sh,
│                               fuzz.sh,
│                               lib/headless.sh (Xvfb and lavapipe), the test assets' generators
└── source/
    ├── external/               every third-party dependency, pinned, through FetchContent
    ├── engine/
    │   ├── core/               assert, log, config, files, string IDs, handles, hashing
    │   ├── math/               GLM additions: bounds and their tests, integers, vectors, colour,
    │   │                       splines, easing, random numbers
    │   ├── platform/           OS layer: paths, crash handling, CPU queries, core topology,
    │   │                       directory watching
    │   ├── profile/            what a slow frame waited for; Tracy, and its plot (compiled out unless
    │   │                       JETTISON_PROFILE is on)
    │   ├── time/               clocks, fixed-step accumulator
    │   ├── jobs/               the I/O worker thread and the worker pool
    │   ├── reflect/            EnTT meta registration helpers
    │   ├── vfs/                virtual file system, mounts, packs
    │   ├── cues/               tags held and cues sent and answered, by name, for presentation
    │   ├── geometry/           glTF models read, cooked or not; a model cooked: levels of detail,
    │   │                       quantised and compressed; tangents; material and program files
    │   ├── serialise/          YAML and binary archives over reflection, migrations
    │   ├── resource/           resource handles, asynchronous loads, reference counts, reloads
    │   ├── ecs/                the scheduler and the tick phases
    │   ├── animation/          glTF rigs, clips and their player
    │   ├── sim/                the simulation world, commands, events, snapshots, saves,
    │   │                       definitions, reasons
    │   ├── spatial/            octree and per-frame spatial indices, queries
    │   ├── scene/              the presentation scene, its file, its systems, camera rigs,
    │   │                       sequences, proxies of the simulation's entities
    │   ├── input/              actions, contexts, bindings, devices, MIDI
    │   ├── physics/            Jolt integration: bodies, frames, flight, picking
    │   ├── ai/                 utility AI, behaviour trees, graph pathfinding, navigation meshes
    │   │                       and walking, courses, steering
    │   ├── transit/            motion profiles, passages, portals, slots
    │   ├── dock/               platforms' berths and the vehicles on them
    │   ├── script/             the WebAssembly host: scripts, their limits, bindings
    │   ├── host/               the CPU session a game starts through: content, definitions, world, scripts
    │   ├── net/                ENet server and client: handshake, tokens, framing, snapshots
    │   ├── console/            the developer console as text: commands, variables, the log, history
    │   ├── render/             renderer interface, frame data, cameras, materials, debug draw
    │   │   └── src/vulkan/     the Vulkan backend, private, behind IRenderer.h
    │   ├── acoustics/          how places sound: signal processing alone, over spans of samples
    │   ├── audio/              miniaudio integration
    │   ├── ui/                 RmlUi integration, data binding, string tables
    │   │   └── imgui/          the devtools module: the console's ImGui window, the views, the theme
    │   └── app/                the shell: Application, arguments, mounts, smoke sequence, and
    │                           the game a program composes into it (App::Game, app/Game.h)
    ├── tools/
    │   ├── collision/          the library that bakes a model's collision file, for the cook
    │   ├── cook/               jettison_cook: a source tree cooked into a game's asset tree, once
    │   │                       or as it changes (--watch)
    │   ├── navigation/         the library that bakes navigation meshes, for the cook
    │   └── pack/               jettison_pack: a directory into a pack file
    ├── samples/
    │   └── ground/             a rover and a truck driven under gravity: its scene, keys,
    │                           chase camera and entry point (namespace Sample)
    └── test/
        ├── main.cpp            render_test, the shell with no game, which the smoke test runs
        ├── content/            static scenes, materials, textures, models, sounds, animations,
        │                       cinematics and grades, cooked by the build; the suites read them
        ├── test_meshes.cpp     jettison_test_meshes: the dense test meshes, made for the cook
        ├── frames/             the reference frames and their views
        ├── fuzz/               a libFuzzer target an engine loader (on demand), their seeds' generator,
        │                       dictionaries and regression inputs (JETTISON_FUZZ)
        ├── consumer/           the consumer project: the CPU engine fetched as a game would
        ├── devtools_alone.cpp  devtools linked alone, with no Vulkan or GLFW
        └── dependency_probe.cpp  one executable linking every third-party library
```

Each engine module has the same shape:

```
engine/<module>/
├── CMakeLists.txt              jettison_add_module(<module> DEPENDS ...)
├── include/jettison/<module>/  public headers: #include <jettison/<module>/Thing.h>
├── src/                        implementation and private headers
└── tests/                      doctest unit tests, registered with CTest as <module>
```

`jettison_add_module` (`cmake/JettisonModule.cmake`) makes each module a static library
`jettison_<module>`, aliased `Jettison::<Module>`, in the C++ namespace `Jettison::<Module>`.
The one exception to the shape is `devtools`, which lives in `source/engine/ui/imgui` but is its
own module (`Jettison::Devtools`), with no dependency on `ui`. The helper's arguments:

| Argument | Effect |
| --- | --- |
| `NAMESPACE <Name>` | The alias and namespace; defaults to the name with a capital first letter |
| `DEPENDS <module>...` | Engine modules, linked publicly; each must already be added (below) |
| `DETERMINISTIC` | Compiles with `-ffp-contract=off` ([why](coding-standards.md#simulation-code)). The deterministic modules have it: `math`, `time`, `sim`, `spatial`, `physics`, `ai`, `transit`, `dock`, `script` |
| `HEADERS`, `SOURCES`, `TESTS` | The public header set, the sources and the suite's sources |
| `PUBLIC_LIBRARIES`, `PRIVATE_LIBRARIES` | Third-party targets, public only where a public header needs them |

A minimal module, `source/engine/profile/CMakeLists.txt`:

```cmake
jettison_add_module(profile
	DEPENDS
		core
	HEADERS
		include/jettison/profile/FrameEvents.h
		include/jettison/profile/Profile.h
	SOURCES
		src/FrameEvents.cpp
		src/Profile.cpp
	TESTS
		tests/FrameEventsTests.cpp
		tests/ProfileTests.cpp
	PUBLIC_LIBRARIES
		Tracy::TracyClient
)
```

### Consumption by the game repository

A game fetches the engine with `FetchContent` at a pinned commit and links `Jettison::Engine`, an
interface target over every module, or only the `Jettison::<Module>` targets it needs. Public
headers are the `include/jettison/` trees; anything under `src/` is private. Third-party headers
that appear in public engine headers (GLM, EnTT, Tracy's client, ImGui for `devtools`, RmlUi for
`ui`) are public dependencies. The rest (Vulkan, Jolt, miniaudio, ENet, WAMR) stay private, so a
game does not compile against the backends. A game's server builds the CPU engine alone, with
`JETTISON_PRESENTATION=OFF` ([consuming the engine](build-and-gates.md#consuming-the-engine)).

## Module dependencies

Dependencies point downward. The graph below is every module and its direct dependencies, as each
module's `CMakeLists.txt` lists them, with the edges that another path already implies left out
(`app`, for one, also lists `render`, `scene` and `sim`). An arrow reads "depends on".

```mermaid
flowchart TB
    subgraph presentation["Presentation (JETTISON_PRESENTATION)"]
        render; acoustics; audio; video; ui; devtools; app
    end
    subgraph session["Session, transport and console"]
        host; net; console
    end
    subgraph simservices["Simulation services"]
        physics; ai; transit; dock; script
    end
    subgraph world["World"]
        animation; sim; spatial; scene; input
    end
    subgraph data["Data"]
        geometry; serialise; resource; ecs
    end
    subgraph services["Services"]
        platform; profile; time; jobs; reflect; vfs; cues
    end
    subgraph foundation["Foundation"]
        core; math
    end
    render --> profile
    render --> scene
    acoustics --> core
    audio --> acoustics
    audio --> scene
    video --> render
    video --> audio
    ui --> render
    ui --> input
    devtools --> console
    app --> video
    app --> devtools
    app --> host
    app --> input
    app --> physics
    app --> platform
    app --> ui
    host --> script
    net --> math
    net --> serialise
        physics --> jobs
    physics --> platform
    physics --> profile
    physics --> sim
    ai --> physics
    ai --> spatial
    transit --> ai
    dock --> ai
    script --> sim
    script --> platform
    script --> math
    animation --> cues
    animation --> geometry
    animation --> resource
    animation --> serialise
    animation --> math
    sim --> math
    sim --> time
    sim --> ecs
    sim --> jobs
    ecs --> profile
    sim --> serialise
    spatial --> profile
    spatial --> sim
    scene --> animation
    scene --> sim
    input --> core
    input --> platform
    input --> time
    geometry --> math
    geometry --> serialise
    serialise --> reflect
    serialise --> vfs
    resource --> jobs
    resource --> vfs
    platform --> core
    profile --> core
    time --> core
    cues --> core
    jobs --> core
    jobs --> platform
    jobs --> profile
    jobs --> math
    console --> reflect
    vfs --> core
    math --> core
```

The tiers are the groups of `add_subdirectory` calls in `source/engine/CMakeLists.txt`, lowest
first. `jettison_add_module` refuses a `DEPENDS` edge on a module that has not been added yet.
So the order of those calls is a topological order of the graph, and an edge upward, or sideways
to a sibling added later, stops the configure instead of linking quietly. CMake itself would link a
cycle between static libraries without complaint.

Within a tier, a module may depend on a sibling added before it. These are the sibling edges, and
why each exists:

| Edge | Why |
| --- | --- |
| `math` → `core` | The foundation's two modules; `math` uses `core`'s asserts |
| `geometry` → `serialise` | A material file and a program's descriptor (`geometry/Material.h`), which the cook and the renderer both read, are read and written through the YAML archive |
| `scene` → `animation` | The scene's update drives the animation clip players |
| `scene` → `sim` | The scene's proxies of simulation entities are made from `Sim::Snapshot` (`scene/SimProxies.h`) |
| `spatial` → `sim` | A simulation system keeps each frame's spatial index from the world's components |
| `ai` → `physics` | Steering flies a vehicle through its flight controls and keeps it clear of bodies, and walking walks its characters |
| `ai` → `vfs` | The navigation meshes the world is loaded with are files |
| `app` → `ai` | The console draws the navigation meshes (`navigation`) |
| `transit` → `ai`, `physics` | A passage takes an entity's body out of physics and gives it back, and gives up a steered entity's destination |
| `dock` → `ai`, `physics` | Steering flies a vehicle onto its berth, and physics holds it there |
| `audio` → `acoustics` | The mixer's rooms ring by its reverb, which knows no mixer |
| `video` → `render`, `audio` | A film's picture is a `Render::Picture` a screen shows, and its sound a feed the mixer plays (`Audio::StreamFeed`) |
| `ui` → `render` | The UI draws into `Render::Overlay`, a plain draw list, and decodes images with render's CPU decoder, on the I/O worker through `resource`; it includes no Vulkan header |
| `ui` → `input` | The `<key>` element names the input an action is on, from the bindings |
| `app` → the rest | The shell composes every module it runs; it is the top of the graph |

Two edges cross the simulation and presentation line, and both point from presentation to
simulation: the scene reads `Sim::Snapshot` alone, never the world, and nothing in `sim` sees the
scene. `render` reads the scene; the scene names no device.

The rule that matters most: **the simulation modules (`sim`, `spatial`, `physics`, `ai`,
`transit`, `dock`, `script`) and the CPU host (`host`) never include `render`, `ui`, `audio`,
`video` or `input`.**
Simulation code that can see the renderer eventually reads from it, and is then no longer
deterministic or testable without a GPU. The add order enforces it for the presentation modules,
which come last, and the `JETTISON_PRESENTATION=OFF` build proves it. `input` is in the World
tier, so for `input` the rule is held by review.

## Simulation and presentation

The engine runs a game as if the simulation were a local server, even in single-player. It keeps
two separate worlds, each with its own `entt::registry`, and a narrow seam between them.

```mermaid
flowchart LR
    subgraph presentation["Presentation (once a frame)"]
        input["Input and UI"]
        scene["Scene: proxies, cameras, lights, sound, UI"]
    end
    subgraph simulation["Simulation (fixed steps)"]
        queue["Command queue"]
        world["SimWorld: authoritative state"]
    end
    input -- "commands" --> queue
    queue -- "applied at the start of a step" --> world
    world -- "snapshots, events" --> scene
```

- **The [simulation](glossary.md#simulation)** (`Sim::SimWorld`) owns authoritative state: the
  game's entities and components, positions in double precision, physics' bodies. It advances in
  [fixed steps](glossary.md#fixed-step) of simulation time, and the same save and commands give the
  same state in every build. A save is the simulation's state and nothing else.
- **The [presentation](glossary.md#presentation)** (`Scene::Scene`) owns what is drawn and heard:
  proxies, cameras, lights, particles, sound sources, UI state. It runs once a frame and can be
  rebuilt from the simulation at any time.
- **[Commands](glossary.md#command)** go from presentation into a queue that the next step applies
  at its start; the queue is the seam for replays, tests and networking.
- **[Snapshots](glossary.md#snapshot) and [events](glossary.md#event)** come back: presentation
  interpolates between the last two snapshots, and turns events into sound, effects and UI. A
  refusal carries a [reason](glossary.md#reason), a key and arguments, never English text.

[Simulation](simulation.md#the-seam-between-simulation-and-presentation) explains the seam, with a
game driving a world with no presentation at all; [scenes](scene.md) explains the presentation
scene, and [coordinate frames and units](coordinates.md) the frames positions are kept in.

## Frame and tick structure

`Application::Tick` runs one frame: six named phases (`Ecs::kTickPhases`, `ecs/Scheduler.h`)
that systems register into. The frame's systems run over the scene's registry; the simulation phase
advances the world, which runs its own systems over its own registry.

```mermaid
sequenceDiagram
    participant Tick as Application::Tick
    participant Stepper as Sim::Stepper
    participant World as Sim::SimWorld
    participant Scene as Scene registry
    participant Renderer as IRenderer
    Tick->>Renderer: WaitForFrame: the GPU's last frame of the slot, and an image
    Tick->>Tick: Input: poll devices, map to actions
    Tick->>World: Commands: push the frame's commands
    Tick->>Stepper: Simulation: Advance(frame seconds)
    loop zero or more fixed steps
        Stepper->>World: Step(): apply commands, run systems
    end
    Tick->>Scene: Sync: interpolate snapshots into proxies, take events
    Tick->>Scene: Presentation: animation, cameras, audio, UI
    Tick->>Renderer: Render: cull, record passes, submit, present
```

| Phase | What runs there |
| --- | --- |
| Input | Devices polled and mapped to actions in the active contexts |
| Commands | Actions and UI turned into simulation commands |
| Simulation | Zero or more fixed steps, as the accumulator allows (at most eight a frame by default); beside the frame, on a thread of their own until the next frame's start, where the game asks (`Game::StepsBesideFrame`) |
| Sync | Snapshots copied into the scene's proxies and interpolated; then the steps' events handled |
| Presentation | Animation, cameras, cinematics, [cues](cues.md) answered, audio, debug draw, finished loads, the UI |
| Render | The frame drawn and presented; then the smoke sequence and the benchmark judge it |

A game adds its own systems in `Game::RegisterFrame`, placed by name among the shell's
([the frame](app-shell.md#the-frame)). How systems are ordered, and what their declared reads and
writes are for, is in [the scheduler](simulation.md#the-scheduler); the render phase is in
[rendering](rendering.md).

## Threading

The main thread runs the frame loop above, every system (but a world's run side by side on its workers), physics (Jolt's step shared out over a pool
of its own where the game asks for one) and all Vulkan submission. The other threads are each owned by one
module and touch no engine state, but for the world's workers, which read the world:

| Thread | Owner | What it does |
| --- | --- | --- |
| The I/O worker | `Jobs::IoWorker` | Reads files and decodes assets for `resource`, one item at a time. Completions run on the main thread, in `Drain()`, once a frame. |
| The pieces' reader | `physics`, a `Jobs::IoWorker` a world with [keepers](physics.md#keepers) | Reads and builds the ground a keeper will soon be near, and what is read with it. Whatever it has or has not done, the step's results are the same. |
| The groups' reader | `scene`, a `Jobs::IoWorker` a scene, from the first cluster with a [group](scene.md#groups) to come | Reads and checks the groups of a terrain's clusters, and frees what is left of them. The main thread makes their entities, the same ones in the same order however fast it is. |
| The stepping thread | The shell (`StepThread`), where the game asks for it (`Game::StepsBesideFrame`) and no script is loaded | Runs a frame's steps while the main thread draws the snapshots before them; the main thread waits for it at the next frame's start, or as anything reaches the world (`Shell::World`), before it reads the world, so the world is never read part-way through a step. |
| Jolt's pool | `physics` (`JPH::JobSystemThreadPool`), as many as `PhysicsSettings::threads`, none by default | Share out a world's step, the main thread taking jobs too and waiting for it; asleep between steps. Jolt's contact callbacks come from them, recorded under a lock and kept by a total order, so the result is the same on any number ([physics](physics.md#determinism-and-saves)). |
| The script watchdog | `script` (`ScriptHost.cpp`) | Terminates a script call that runs past its time limit. |
| The pipeline makers | `render` (`PipelineCache`), half as many as the workers and not pinned | Make the pipelines asked for, several at once, and write the driver's cache of them; the main thread puts what is made in place once a frame ([pipelines made off the frame](rendering.md#pipelines-made-off-the-frame)). |
| Audio | miniaudio | Mixes and feeds the playback device; the null backend runs when there is none. A film's sound is read from its feed here. |
| A film's | `video` (`Film.cpp`), one a film playing | Reads the film's packets and decodes them a few pictures and up to a second of sound ahead of its clock, handing them to the main thread under a lock; asleep while it is far enough ahead ([video](video.md#reading-and-decoding)). |
| dav1d's | dav1d, four a film | Decode a film's pictures for its thread. |
| Tracy | Tracy's client | Sends profile data, only when `JETTISON_PROFILE` compiles it in. |
| The world's workers | `Sim::SimWorld`'s own `Jobs::WorkerPool`, made at its first use | Share out a system's per-item work in a step (`SimWorld::ComputeThenApply`): each item computed into a result of its own, the results applied on the stepping thread in item order, the lowest item's exception rethrown, so the state is the same on any number of threads ([simulation](simulation.md#work-over-threads)). Where the world asks (`SetParallelSystems`), they also run a step's systems whose declared access does not conflict side by side, to the same state ([the scheduler](simulation.md#the-scheduler)). Placed and named as the shell's are. |
| The workers | `Jobs::WorkerPool`, the shell's | Share out a frame's loops over items (the scene's own transforms and rigs' poses, the renderer's draws: their models, bounds, levels, culling, batch lists and instances) in chunks, the main thread taking chunks too and waiting for the loop. Each item writes only its own place, so the result is the same on any number of threads. One a core but the caller's, pinned to it where the platform names its cores (Linux's sysfs, a malformed description refused and none pinned), those sharing a last-level cache with the core the constructing thread was on first, among the processors that thread's affinity mask allows, which the workers inherit; the caller is not pinned, and may be moved onto a worker's core. Each thread has a home block of a loop's chunks, the same in every loop of the same count and grain, and takes from the end of the others' once its own is done, so an item's data is often, not always, in the cache of the core that wrote it last frame; the caller runs each loop's first chunk, claimed before a worker wakes. |

Each of the engine's own names itself as it starts (`Platform::NameThread`): `pool 1` onwards, `io`,
`sim step`, `script watchdog`, `film` and `pipelines`, so a profiler, `perf`, a debugger and the crash report tell them
apart.

`net` starts no thread: a game's server and clients call `Poll` from their own loop. The engine
spreads its work over threads wherever a profile shows work done item by item (the user's, 2026-12-01:
the development machine has many cores that are slow alone, and a game's CPU must not hold back a fast
GPU). The workers serve loops inside a system, the world's its per-item work and, where it asks, whole systems side by side on
their declared access; a loop a body of a pool calls runs in place on its thread.

## Lifetimes

`Application::Init` builds the shell's subsystems in dependency order, and `Application::Shutdown`
releases them in reverse ([start-up](app-shell.md#start-up), [shutdown](app-shell.md#shutdown)).
`Shutdown` is idempotent and `noexcept`, and `~Application` calls it, so a frame that throws still
stops the threads and the session in order. GPU objects use RAII as every other type does: each is
freed by its owning type's destructor, members in the reverse of their declaration, and the renderer
waits for the device before its members go ([coding standards](coding-standards.md#ownership-and-lifetime)).

A GPU resource that an in-flight command buffer references is destroyed only after that frame's
fence. Nothing the renderer caches is keyed on an address the scene owns. Models and named
materials are keyed on virtual paths (or a procedural shape's description) and held as resource
handles. What a reload or a release replaces waits out the frames in flight in a queue, rather
than the device idling. When the scene's contents are replaced, the renderer rebakes the
environment and releases what they no longer draw ([the scene and its
file](scene.md#the-scene-and-its-file)).

## Features

One document per major feature. Short definitions are in the [glossary](glossary.md), and settled
choices in [decisions](decisions.md), one heading per feature.

| Document | Covers | Modules |
| --- | --- | --- |
| [Simulation](simulation.md) | The authoritative world: fixed steps, commands, events, snapshots, reasons, quiet steps, the host session | `sim`, `ecs`, `time`, `host` |
| [Scenes](scene.md) | The presentation scene: its file, layers, proxies, camera rigs; spatial indices | `scene`, `spatial` |
| [Coordinate frames and units](coordinates.md) | Frames, local frames, units and large-world precision | `math`, `physics` |
| [Physics](physics.md) | Jolt in fixed steps: bodies, frames, flight, contacts, picking, saves of physics state | `physics` |
| [Transit](transit.md) | Travel of no genre: motion profiles, passages, portals, slots | `transit` |
| [Docks](docks.md) | Platforms' berths, and the vehicles given, queued and flown onto them | `dock` |
| [AI](ai.md) | Utility decisions, behaviour trees, pathfinding, courses and steering | `ai` |
| [Persistence](persistence.md) | Saves, sections, format versions, archives and reflection | `serialise`, `reflect`, `sim` |
| [Files, packs and mods](files-and-mods.md) | The virtual file system, packs, mods, patches, layering, resources | `vfs`, `resource` |
| [Scripts](scripts.md) | WebAssembly scripts: grants, fuel, the watchdog, bindings | `script` |
| [Networking](networking.md) | The ENet server and client: handshake, tokens, framing, snapshots | `net` |
| [Rendering](rendering.md) | The Vulkan frame: clustered forward lighting, shadows, environment, atmospheres, the budget | `render` |
| [Transparency, particles and post-processing](rendering-effects.md) | Glass, particles, ambient occlusion, bloom, masks, outlines, grading | `render` |
| [UI, input and localisation](ui.md) | RmlUi screens, the dev tools and console, input actions, string tables | `ui`, `console`, `devtools`, `input` |
| [Tags and cues](cues.md) | What is so and what happens, by name, and who answers | `cues` |
| [Audio](audio.md) | miniaudio: sound sources, event sounds, the listener | `audio` |
| [Animation and cinematics](animation.md) | Rigs, clips and sequences | `animation`, `scene` |
| [Runtime: core and platform](runtime.md) | Logging, asserts, config, handles, paths, crashes, the I/O worker, profiling | `core`, `platform`, `jobs`, `profile` |
| [The app shell and tools](app-shell.md) | The shell, `App::Game`, arguments, console commands, the smoke sequence and the packer | `app`, `tools` |
