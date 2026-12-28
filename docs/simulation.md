# Simulation

The simulation is the authoritative state of a game: what exists, where it is, who owns it and what
it is doing. Jettison keeps it apart from everything drawn and heard, advances it in fixed steps,
and makes it deterministic, so the same save and the same commands give the same state in every
build. This document covers the four modules that make that so: `sim` (the world, commands, events,
snapshots, definitions), `ecs` (the scheduler), `time` (the clocks) and `host` (a game's session
with no window).

The split is the engine's central rule. Simulation code never includes `render`, `ui`, `audio` or
`input`: code that can see the renderer eventually reads from it, and is then neither deterministic
nor testable without a GPU ([architecture](architecture.md)). The determinism rules are in the
[coding standards](coding-standards.md#simulation-code).

## Concepts

| Term | What it is |
| --- | --- |
| [Simulation](glossary.md#simulation) world | `Sim::SimWorld`: its own `entt::registry`, a clock, a command queue, a scheduler and a random generator: all the state a save holds. |
| [Entity](glossary.md#entity), [component](glossary.md#component) | An EnTT entity, and a plain struct registered with Reflect whose `Saved` fields are its state. |
| [System](glossary.md#system) | A named function over the registry, run in a phase of the frame, in an order the scheduler fixes. |
| [Step](glossary.md#step) | One advance of the world by its [fixed step](glossary.md#fixed-step): commands applied, systems run, clock advanced. |
| [Tick](glossary.md#tick) | One frame of the application: six phases, the simulation phase among them, running zero or more steps. |
| [Presentation](glossary.md#presentation) | What is drawn and heard, in its own registry, once a frame. It reads the simulation only through snapshots and events. |
| [Command](glossary.md#command) | A reflected struct presentation (or a script, or the network) queues for the next step: the only way in. |
| [Event](glossary.md#event) | A reflected struct a step raises for presentation: the way out, with snapshots. |
| [Snapshot](glossary.md#snapshot) | A copy, taken after a step, of every entity's transform and of the components the world shows. |
| [Reason](glossary.md#reason) | Why a step refused or gave something up: a key and typed arguments, never text. |
| [Controller](glossary.md#controller), [helm](glossary.md#helm) | Who sends a command, who commands an entity, and who flies it. |
| [Definition](glossary.md#definition) | A typed piece of game data loaded from YAML, such as a vehicle class, held by the [definition registry](glossary.md#definition-registry). |
| [Prediction](glossary.md#prediction) | A client's world stepped ahead of its server's on its own commands, and taken back to the server's state as it arrives (`Sim::Predictor`). |
| [Quiet step](glossary.md#quiet-step), [fast-forward](glossary.md#fast-forward) | A step in which nothing happens but what a formula of the clock gives, and passing over such steps exactly. |
| [Session](glossary.md#session) | `Host::Session`: one game's files, definitions and world, started in phases, with no presentation. |

## How it works

### The seam between simulation and presentation

The game runs as if its simulation were a local server, even in single-player. The diagram shows
what crosses between the two worlds, and in which direction.

```mermaid
flowchart LR
    subgraph Presentation["Presentation (once a frame)"]
        Input["input, UI, scripts"]
        Scene["scene, proxies, audio, UI"]
    end
    subgraph Simulation["Simulation (fixed steps)"]
        Queue["CommandQueue"]
        Step["SimWorld::Step"]
        Events["EventQueue"]
    end
    Input -- "commands" --> Queue
    Queue --> Step
    Step -- "snapshots (Stepper)" --> Scene
    Step --> Events
    Events -- "events, each frame" --> Scene
```

The world advances only in steps, on simulation time, and never reads the wall clock. The time is the count
of steps times the fixed step (`Time::SimClock`), so it does not drift as the world ages, and a save loads
only in a world of the same step. Commands go in
through `SimWorld::Commands()`, the seam for replays, automated tests and networking. Presentation
never holds a reference into the world's registry: the UI's data models and the scene's
[proxies](glossary.md#proxy) read snapshots ([scenes](scene.md), [UI](ui.md)).

### A step

`SimWorld::Step` is one fixed step. The flow below is the whole of it.

```mermaid
flowchart TD
    A["Every queued command has a handler?"] -- no --> X["throw std::logic_error; nothing applied"]
    A -- yes --> B["Stamp the event queue with the step number"]
    B --> C["Apply each queued command in order (recorded if recording)"]
    C --> D["Run the simulation-phase systems in scheduler order"]
    D --> E["Advance the clock by the fixed step"]
```

A system receives the registry and the fixed step as its delta time. An exception from a command or
a system leaves the world part-way through a step; only a load recovers it.

A system that acts for an agent, such as a behaviour tree's task, sends the commands a player would
through `SimWorld::Apply`. That applies the command at once, through the queue's handler and so its
checks. It is not recorded: a replay's systems send it again ([AI](ai.md)).

The world's generator (`SimWorld::Random()`, a `Math::Random`) and its event queue live in the
registry's context (`registry.ctx().get<...>()`). The generator is state: its draws are part of the
replay, so a system draws in an order its step fixes.

### The scheduler

`Ecs::Scheduler` orders and runs systems. The application has one for the frame, and each world one
for its simulation phase. A system is an `Ecs::SystemDescription`:

| Field | Meaning |
| --- | --- |
| `name` | Unique; what others order themselves by. |
| `phase` | One of `Ecs::kTickPhases`: Input, Commands, Simulation, Sync, Presentation, Render. A world accepts Simulation only. |
| `access` | The components it reads and writes: `Access::Of<Reads...>().Writing<Writes...>()`. Left out (`{}`), the system may touch anything, and conflicts with every other. |
| `after` | Systems it runs after, in its phase. They must exist by `Validate()`. |
| `run` | `void(entt::registry &, double deltaTime)`. |
| `before` | Systems it runs before: how a module goes ahead of one that cannot name it. |
| `afterIfRegistered` | Systems it runs after only if they are registered: how an optional module orders itself against another it does not depend on. |

The order is a stable topological sort, the constraints first and then registration order, so it is
the same every run. `Register` refuses a system with no name or no `run`, a duplicate name, a
constraint across phases, and a cycle, as soon as the system closing it arrives. `Validate()`
refuses a constraint naming a system never registered. `Run` validates on its first call; the shell
validates after registration, so the error comes at start-up.

Declared access does not change the order. `Ambiguities(phase)` lists the pairs whose access
conflicts and which no constraint orders: what registration order decides now, and what a parallel
scheduler would have to keep apart. A system that declares nothing conflicts with every other, so it
is listed against each system nothing orders it with. The app suite holds the shell's frame and world
to none, and the dock suite a world of spatial, steering, physics and the docks. The shell's frame
systems are in [the app shell](app-shell.md#the-frame).

`Run(phase, registry, deltaTime, workers)` runs a phase's systems side by side on a `Jobs::WorkerPool`, to
the state the run in order leaves, to the hash. Each system goes in the batch after the last one
holding a system before it in run order whose access conflicts with its own or which a constraint puts
ahead of it, so conflicting systems keep the order above and the rest commute. A batch of one runs on
the calling thread, its own loops still shared over the workers; in a batch of more, a system's own
`ParallelFor` or `ComputeThenApply` runs in place on its thread. Before a batch of more, each type its
systems name has its storage made, since making one changes the registry's table of storages as
another thread reads it. Where systems of a batch throw, the first's in run order is rethrown after the
batch, and no later batch runs. Side by side, a system's access names everything it touches: a context
value (the world's generator, written by every system that draws from it; the event queue, by every
system that emits). One that creates or destroys entities declares nothing: destroying one touches every
storage, and both change the entity storage that `valid()`, and EnTT's own checks, read.

A world steps so on its own workers with `SimWorld::SetParallelSystems(true)` (the shell's
`--parallel-systems`, [the app shell](app-shell.md#the-command-line)); by default it runs its systems in order
on the stepping thread ([decisions](decisions.md#simulation)).

### Work over threads

A system whose work is done item by item shares it over the world's own threads with
`SimWorld::ComputeThenApply(count, grain, compute, apply)`, and the state it leaves is the same to the
bit on any number of them:

1. `compute(item)` runs for every item, on several threads at once, in chunks of `grain`, from
   read-only inputs into a result of its own (`Jobs::WorkerPool::ComputeInOrder`). It reads only
   what no thread writes, through a `const` registry, whose views create no storage, and writes
   nothing but its result: no entity created or destroyed and no component added or removed, since a
   save keeps the storages' packed order, which would then depend on which thread came first. A
   debug build asserts every storage's size is as it was once the items are computed.
2. `apply(item, result)` then runs on the stepping thread, in item order. Everything that reaches
   shared state goes here: a sum among the results, a draw from the world's generator, a command
   (`SimWorld::Apply`), an entity made. It happens in one order on any number of threads.
3. Where items throw, the lowest item's exception is rethrown, whichever threw first in time, and no
   result is applied, so a failure is the same on any number of threads too.

The items are numbered in an order the step fixes, such as `Sim::InEntityOrder`'s, never a
storage's. A system whose items each write only their own component may run
`Workers().ParallelFor` instead. The world's pool is made at its first use, with
`Jobs::WorkerPool::DefaultThreads()` workers beside the stepping thread (one a core) unless
`SetWorkerThreads` gives another count; none runs every item on the stepping thread, as a test may
ask to compare. Items of uneven cost took 546 ms on the stepping thread alone and 46 ms with the
default 11 workers beside it (release, 200,003 items, the 3900X, 2026-12-13). Why the world has a
pool of its own is in [decisions](decisions.md#simulation).

### Time

The `time` module has two clocks and an accumulator between them.

- `Time::RealClock` is wall-clock time for presentation: frame deltas, UI animation, profiling. It
  is monotonic and clamps a tick to a quarter of a second, so a breakpoint held for a minute does
  not become a minute of animation.
- `Time::SimClock` is the simulation's: its step count and time in seconds.
- `Time::FixedStepAccumulator` turns a frame's seconds into whole steps and keeps the remainder as
  `Alpha()`, the fraction of a step not yet simulated.
- `Time::StepsFor` turns a span authored in seconds into whole steps, rounded as its
  `StepRounding` says (`Up`, forgiving a millionth of a step; `Nearest`; or `Exact`, refusing a
  span that is not whole), and `FixedStep.h` holds the seconds a minute, an hour and a day.

The accumulator caps the steps a frame (8 by default), so a slow frame cannot make the next slower
still. Steps over the cap are dropped and counted in `DroppedTime()`; a growing
count says the simulation cannot keep up.

### Snapshots and the stepper

`Sim::Capture(world)` takes a `Sim::Snapshot`: the clock's step and time, every entity with a
`Sim::Transform` with its frame, and a copy of each component the world shows. A game shows a
component with `SimWorld::ShowInSnapshots<T>()`; a screen reads it with `snapshot.Get<T>(entity)` or
`Components<T>()`. Every list is sorted by entity identifier, so a lookup is a binary search. Each
capture copies, so a shown component should be small.

`Sim::Transform` is a position in metres and an orientation, both double precision. `Sim::InFrame`
names the [frame](glossary.md#frame-coordinates) the position is in. A game of one frame still gives
its entities one: an entity without it is in no frame (`Sim::kNoFrame`), so physics makes it no body
and the spatial index leaves it out ([coordinate frames and units](coordinates.md#frames)).

`Sim::Stepper` is the frame's simulation phase. `Advance(seconds)` is given the seconds of simulation
the frame is to run, its real seconds at the pace the caller keeps, runs the accumulator's steps, and
keeps the snapshots either side of the last one; a
frame of many steps captures twice, not once a step. Presentation draws `Alpha()` of the way from
`Previous()` to `Current()`. What it shows is therefore exactly one step behind real time, and on
average half a step behind the newest state: the price of moving smoothly at any display rate.

`Advance` is `Accumulate`, `RunSteps` and `Publish` in turn, and a game whose world steps beside the
frame (`App::Game::StepsBesideFrame`) has the shell call them apart: `Accumulate` counts the steps on
the main thread, `RunSteps` runs them on a thread of their own while the frame draws the snapshots
published before them, writing only the world and snapshots not yet published, and `Publish` makes
those `Previous`, `Current` and `Alpha` in the next frame's simulation phase, even for a frame of no
steps, so a frame shows one pair of snapshots throughout. Anything that reaches the world first waits
for the steps without showing them; a step that fails fails every later reach for the world. The stepper's snapshots are swapped round rather than made
anew, and `Capture(world, into)` fills one with the memory it already holds, so a step's capture
sorts and allocates nothing while the entities stay the same. The world steps to the same states either way, and the
frame shows them one frame later ([the frame](app-shell.md#the-frame)).

`Sim::Interpolate` moves the position along the line and the orientation along the shorter arc. An
entity only the current snapshot has stands where it is; one only the previous has has no transform.
One whose frame changed in the last step stands where it is now, since its two positions have
different origins. After a load, or any change made outside a step, `Stepper::Resync()` makes both
snapshots the current state, so nothing is interpolated across the change.

### Commands, controllers and the helm

A command is a plain struct registered with Reflect. Its `Saved` fields are what it carries, so it
can be saved with the queue, recorded for a replay and sent over a network. The game registers how
the world applies each type with `RegisterCommand<T>(handler)`.

A command that acts on an entity carries its sender, a `Sim::Controller`: a kind (`None`, `Player`
or `Ai`) and a player's number (`slot`). No simulation module assumes one player, so a server can
hold every player's commands in one queue. Two checks use the sender:

- `Sim::MayCommand(registry, entity, sender)` holds when the entity has no `Sim::ControlledBy`, when
  the sender is its controller, or when the sender is `None`: the game's own rules, or a test.
- `Sim::MayFly(registry, entity, sender)` holds when the sender is at the entity's `Sim::Helm`, or
  is `None`. An entity no one holds the helm of is flown by what the game's rules give it, such as
  its behaviour's steering.

The docks, steering and behaviour trees check `MayCommand`; the flight model checks `MayFly`
([physics](physics.md), [AI](ai.md), [docks](docks.md)). A refused command only raises an event
saying why.

### Events and reasons

A command handler or a system raises an event with `world.Events().Emit(event)`. The queue stamps it
with the step and keeps every type in one list, in the order raised, so presentation sees "docked"
before the "trade filled" that followed it. Presentation calls `Take()` once a frame and tells
events apart with `entt::meta_any::try_cast`. The queue is not state: a save leaves it out, a load
empties it, and no simulation code may read it back.

An event that says why something was refused carries a `Sim::Reason`, never English: a key and
positional arguments, each an integer (which keeps currency whole), an entity or an identifier from
the game's data. Presentation words it in the player's language ([UI, input and
localisation](ui.md#wording-a-reason)). A developer reads it with `Sim::Describe`, as
`reason.reasontests.short_of_stock(entity 0x2a, -12, Shell.Good 'copper', 'Corva')`
(`source/engine/sim/tests/ReasonTests.cpp`).

A module's reasons are an enumeration registered with Reflect as `<Module>.Reason`. The key is made
from the module's name and the enumerator's registered name, so two modules cannot make the same
key: `Lift::Reason::OverCapacity`, registered as `over_capacity` in `Lift.Reason`, is
`reason.lift.over_capacity`. The engine registers `Ai.Reason`, `Dock.Reason` and `Physics.Reason`.
`Sim::ReasonKeys` lists a module's keys: what its string table has to word.

### Saving, hashing and replay

`SimWorld::Save()` writes the whole state in the binary archive's layout: each component's version,
the clock, the generator, the commands still queued, the entities, every registered component and
every service. It goes through EnTT's snapshot, which keeps the entity storage as it was (packed
order, free list, next identifier), so a loaded world creates the same entities and its views visit
them in the same order. So a saved component is never one EnTT deletes in place (`in_place_delete`),
whose empty places a save does not keep: `RegisterComponent` does not compile for it. How `Load()` checks a save and commits it whole is in
[persistence](persistence.md#the-worlds-save). `StateHash()` is FNV-1a over the save: the same seed
and commands give the same hash in every build, which is what the suites pin.

A **world service** (`Sim::WorldService`) is state the world keeps outside its registry, such as
physics' bodies and contacts. The world owns it, saves it after the components and hashes it
with them. A service loads in two halves: it reads its state against the registry and queue being
loaded and the time the save was taken at (`Prepare`, const), then moves it into place once they
are the world's (`Commit`, which cannot throw). Physics is the engine's one service
([physics](physics.md#determinism-and-saves)).

With `SetRecording(true)`, every command the queue applies is kept with its step (`Recorded()`). Fed
back to a world started the same way, the commands replay the session to the same hash. A load clears the recording. Content changed under a running world, as [edited ground](physics.md#keepers) is, leaves it one
whose recording does not replay (`Replayable()`), until a load.

### Prediction

A client of a server's world sees its own commands act at once by predicting: it makes a world of its
own from the same content, steps it ahead of the server's on its own commands, and when the server's
state for a step it has passed arrives, goes back to that step, takes the server's state and steps
forward again. The server's world stays the truth and waits for no client (Manifest's
[L81](../../manifest/docs/kanban/03-done/graphical-client/p0-ft-l81-piloting-a-ship-by-hand.md)).
`Sim::Predictor` does it with what the world already has, its save and its command queue:

- `Step()` keeps the world's `Save()`, the commands queued for the step among it, and runs the step.
  It keeps the last `kWindow` steps: 24, 400 ms at 60 Hz, the 320 ms a player may be held to between
  them and the server and 80 ms of jitter.
- `Correct(step, truth)` loads the save kept at the step, has `truth` write whatever of the server's
  state the client is sent (its own vehicle's transform and velocity, say), and runs the steps to the
  present again on the commands each had, keeping each again. A step older than the window, or one
  the world has not run, is a snap: `truth` writes into the world as it stands, and nothing is run.
- Like a load, a correction drops the events not yet taken, and the steps run again raise theirs
  again, with their steps, so presentation that has heard a step's events drops them the second time.
  The commands queued for the next step stay queued.
- `SimWorld::StartAt(step)` puts a world's clock at a step with no save loaded, so a client that makes
  its server's world from the same content joins it part-way, ahead of it by its lead. Physics puts the
  rails, the frames and what rides in them where the new time has them (`WorldService::StartAt`), as a
  skip does, so a body moving in a frame keeps its place in it, and the save the next
  `Predictor::Step` keeps is of the new time.

A correction moves the client's vehicle outside a step: its proxy is drawn pulled back to it rather
than jumping ([scenes](scene.md#proxies-of-the-simulation)), and the client resyncs its stepper
(`Stepper::Resync`) so the snapshots are not interpolated across it. A client in the shell has it
draw its predicted world in place of the session's with `App::Shell::Show`
([the app shell](app-shell.md#the-game-a-program-composes)), stepped at the game's pace and through
its predictor: `App::ShownSteps` gives the seconds of simulation a frame's real seconds make, from
the server's measured rate (so its `--speed` and catching up are followed), and the step,
`Predictor::Step`, which the shell's `Sim::Stepper` runs in place of `SimWorld::Step`, beside the
frame where the game steps there. The stepper has been given `Alpha` of a step past its clock's step, so
`(target - step - Alpha)` fixed steps of seconds run the steps to a target the game counts. What is
shown is a step behind that: `Alpha` of the way from the step before the clock's to the clock's.

The ground sample's suite flies a client's rover against a server's world over a line in the
process (`Net::DelayLine`, [networking](networking.md#simulated-conditions)), 150 to 183 ms each way
and one packet in twenty lost, the client 12 steps ahead
([its tests](sample-game.md#its-tests); measured 2026-12-10). The server steps every step and waits on
nothing. The client joins with a snap, snaps until it has kept steps to go back to, and then goes
back for every snapshot. With every input in time its predictions, made from a load with the
server's rover written over its own, are the server's to the bit since the rover went on
[wheels](physics.md#vehicles-on-wheels): it touches nothing in Jolt, so it has no warm start for a load
to lose ([physics](physics.md#determinism-and-saves)). A shove of the server's that
the client could not predict puts them 1.8 m apart until its snapshot arrives, and the rover is then
the server's again.

What it costs, with crates at rest about the rover (`Ground benchmark` in the sample's suite,
Release, 2026-12-10):

| Bodies besides the rover's | Step | Save | Its size | Load | Correction 24 steps deep |
| --- | --- | --- | --- | --- | --- |
| None | 0.009 ms | 0.023 ms | 2.8 KiB | 0.5 ms | 1.2 ms |
| 100 | 0.04 ms | 0.38 ms | 54 KiB | 0.8 ms | 14 ms |
| 1,000 | 0.34 ms | 3.5 ms | 512 KiB | 4.7 ms | 132 ms |
| 4,000 | 22 ms | 15 ms | 2.0 MiB | 21 ms | 1,060 ms |

A save is about 3.6 µs and 512 bytes a body, and a correction runs its steps and saves on a world
just loaded, whose bodies all wake. So a full save a step suits a client's world of tens of bodies,
and not of hundreds; Manifest's whole hosted world takes about 60 ms to save (its
[architecture](../../manifest/docs/architecture.md#threads)). Two changes would serve a larger one,
neither built until a client needs it: the client skips a correction whose truth is what it
predicted for that step, to within a tolerance, which its own record of its predictions tells it and
which in-time inputs make the usual case (a micrometre, above); and the predicted world holds only
what is about the client's own vehicle.

### Quiet steps and fast-forward

A long, uneventful stretch, such as Manifest's 4.49-day cruise of 23 million steps, should not take
23 million steps of work. `SimWorld::FastForward(until)` passes over steps in which nothing happens
but what a formula of the clock gives, and leaves the state stepping through them would, to the bit.
Each system may be registered with a `Sim::Quiet`:

- `next(world)` gives the first step the system has to run in, given the world as the last step left
  it and no command applied. It changes nothing.
- `skip(world, passed, lastBegan)` puts what the system writes where the passed steps would have
  left it. The clock is already at their end; `lastBegan` is when the last of them began. It is empty for a system that writes nothing when
  quiet.

A system registered without a `next` runs every step, so no step is passed over while it is
registered. The diagram shows one call. The clock moves to `to` in one addition, however many steps
that passes, so the cost of a skip is finding the next step due and running the systems' skips.

```mermaid
flowchart TD
    A["FastForward(until)"] --> B{"until reached?"}
    B -- yes --> R0["return 0"]
    B -- no --> C{"command queued, or any system without a quiet?"}
    C -- yes --> S["Step(); return 1"]
    C -- no --> D["to = min(until, each system's next)"]
    D --> E{"to beyond the current step?"}
    E -- no --> S
    E -- yes --> F["advance the clock to 'to', one addition"]
    F --> G["run each skip, in step order"]
    G --> R["return the steps passed"]
```

A caller loops until it reaches its target, as Manifest's console and fixture tests do. The quiets
see a change made to the registry between steps other than by a command only once a step runs.
`FastForward` validates the systems' order as a step does. The engine's systems each have a quiet:

| System | Has to run while | Detail |
| --- | --- | --- |
| Physics | it has not yet rested two steps (nothing dynamic or awake, no body made or removed), or a body is to be made, removed or placed | [physics](physics.md#quiet-steps) |
| Flight | a vehicle's velocity would change, or it is flown against a reference with a velocity, or is on rails | [physics](physics.md#quiet-steps) |
| Transit | a passage brings one out, or a portal's arrival ends; a slot's hold lapses | [transit](transit.md) |
| Steering | a steered vehicle has a destination in a frame | [AI](ai.md#steering) |
| Behaviour trees | a running path ends: a wait, a task's wake, a node about to start | [AI](ai.md#behaviour-trees) |
| Docks | a vehicle is neither docked nor queued for a full berth, or a reservation is held | [docks](docks.md#what-the-step-does) |

The spatial index is not state and never has to run: it is rebuilt in a step before anything reads
it ([scenes](scene.md#the-spatial-index)).

### Definitions

A definition is game data the simulation reads: a vehicle class, a good, a piece in a race. The game
declares each type with Reflect, and `Sim::DefinitionRegistry` loads every YAML file of the type
under a directory. A definition's name is its path under the directory without `.yaml`:
`defs/vehicles/military/corvette.yaml` loaded from `defs/vehicles` is `military/corvette`.

`Load` replaces the type's set only once every file has read; a bad file throws `FormatError` naming
it and its mount, and the previous set stays. A type whose definitions are each optional, a mod's
scripts, passes a `Refused` callback instead: a bad file is given to it and left out, and the rest
load (`Script::LoadDefinitions` logs it). `Find<T>(name)` returns the definition or null, and
`Names<T>()` the sorted names. The sets are ordered maps, so any walk over them is the same every
run. A save refers to definitions by name and holds none. The files come through the virtual file
system, so a mod replaces, patches or adds a definition by its mounts
([layering](glossary.md#layering); [files, packs and mods](files-and-mods.md#layering-definitions)).

### The host session

`Host::Session` is the CPU host a game starts through: one game's file system, definitions and
world, and the mods' scripts when it is asked for them, with no window, renderer or sample content.
A server, a tool or a test runs a game through it. A game composes itself as a `Host::Game`, with one hook a phase, run in order:

```mermaid
flowchart LR
    O["Options: content sources, fixed step, seed"] --> M["Mount: each source read-only"]
    M --> T["Types: Game::RegisterTypes"]
    T --> C["Content: packages checked, Game::LoadContent"]
    C --> W["World: SimWorld made, Game::RegisterWorld"]
    W --> S["Scripts: ScriptHost made, Game::ScriptSender, every script loaded"]
    S --> I["Initial state: Game::CreateInitialState"]
```

A constructed session is ready. A phase that throws becomes a `Host::StartupError` naming the phase
and the source being read; no later hook runs, and the session has released what it built. Options
are refused with no content source, a writable mount or a step that is not positive. `Shutdown()` is
idempotent and destroys the scripts, the world, the definitions, the file system and then the game,
so state a world callback captures from the game outlives the world. Reflection is process-wide, so
`RegisterTypes` must be safe to run again for a second session.

The scripts phase runs only for options whose `scripts` holds the script host's limits: the
content phase then loads the scripts' definitions after the game's, and the session owns the
`Script::ScriptHost`, sending its commands into the world's queue as the game's `ScriptSender`
says ([host scripts in a game](scripts.md#host-scripts-in-a-game)).

The content phase reads each source's `mod.yaml` as a `Host::PackageDescription` and refuses a
[package](glossary.md#package) for a newer engine or one requiring a package not mounted before it.
`Host::DescribePackages` runs the same check with no world, for a validator ([files, packs and
mods](files-and-mods.md#packages-and-modyaml)).

The rendered shell starts its world through a session too, with a fixed step of 1/60 s, and
composes the game's presentation over it through `App::Game` ([the game a program
composes](app-shell.md#the-game-a-program-composes)). Manifest's server, console and tests start
through `Host::Session` ([game integration](game-integration.md)).

## Using it

### A game on the host

The consumer project, `source/test/consumer/main.cpp`, is a race with nothing of space in it. It
registers its types, loads its definitions, and registers a component, a command and a system:

```cpp
void RegisterWorld(Sim::SimWorld &world, const Sim::DefinitionRegistry &definitions) override
{
	world.RegisterComponent<Token>();
	world.RegisterCommand<Place>(
	    [&definitions](Sim::SimWorld &target, const Place &command)
	    {
		    JETTISON_VERIFY(definitions.Find<Piece>(command.piece) != nullptr);
		    target.Registry().emplace<Token>(target.Registry().create(), command.piece, 0);
	    });
	// A piece goes its stride, and a die the world's generator rolls may add a square.
	world.RegisterSystem(
	    {"advance",
	     Ecs::TickPhase::Simulation,
	     Ecs::Access::Of<>().Writing<Token>(),
	     {},
	     [&definitions](entt::registry &registry, double)
	     {
		     auto &random = registry.ctx().get<Math::Random>();
		     for (auto [entity, token] : registry.view<Token>().each())
			     token.square += definitions.Find<Piece>(token.piece)->stride + random.Range(0, 1);
	     }});
}
```

Its definitions are YAML under `content/defs/pieces`, loaded with
`definitions.Load<Piece>("defs/pieces", {1})`. This is `hare.yaml`:

```yaml
version: 1
displayName: Hare
stride: 3
```

It starts a session, pushes commands, steps, saves, and checks that a second session with the same
seed and commands, and a third loaded from the save, reach the same hash:

```cpp
auto session = std::make_unique<Host::Session>(
    Host::Options{{{"race", CONSUMER_CONTENT}}, 1.0, 7}, std::make_unique<Race>());
Sim::SimWorld &world = session->World();
world.Commands().Push(Place{"hare"});
world.Commands().Push(Place{"tortoise"});
Run(world, 5);   // world.Step() five times
const std::vector<std::byte> save = world.Save();
const std::uint64_t hashAtSave = world.StateHash();
```

### A handler that refuses with a reason

The ground sample sends its rover's controls as `Physics::SetFlightControls`, with the local
player as sender, only when they change ([physics](physics.md#flying)). Physics applies it only from
the one at the vehicle's helm, and otherwise raises an event with a reason
(`source/engine/physics/src/PhysicsWorld.cpp`):

```cpp
world.RegisterCommand<SetFlightControls>(
    [](Sim::SimWorld &target, const SetFlightControls &command)
    {
	    entt::registry &registry = target.Registry();
	    if (!registry.valid(command.vehicle))
		    return;
	    if (!Sim::MayFly(registry, command.vehicle, command.sender))
	    {
		    target.Events().Emit(
		        FlightControlsRefused{
		            command.sender, command.vehicle, Sim::MakeReason(Reason::NotAtHelm)});
		    return;
	    }
	    registry.emplace_or_replace<FlightControls>(command.vehicle, command.controls);
    });
```

### A system with a quiet

From `source/engine/sim/tests/FastForwardTests.cpp`: an alarm system that has to run only in the
step its earliest unrung alarm is due. It writes nothing when quiet, so it needs no `skip`:

```cpp
world.RegisterSystem(
    {"alarm",
     Ecs::TickPhase::Simulation,
     Ecs::Access::Of<>().Writing<Alarm>(),
     {},
     [&world](entt::registry &registry, double)
     {
	     for (const auto [entity, alarm] : registry.view<Alarm>().each())
		     if (!alarm.rung && alarm.at == world.Clock().Step())
			     alarm.rung = true;
     }},
    {.next = [](const Sim::SimWorld &target)
     {
	     std::uint64_t next = kNever;
	     for (const auto [entity, alarm] : target.Registry().view<const Alarm>().each())
		     if (!alarm.rung)
			     next = std::min(next, alarm.at);
	     return next;
     }});
```

The same test checks that 40,000 steps fast-forwarded in six calls save to the same bytes as 40,000
steps run one by one.

### A replay

From `source/engine/sim/tests/SimTests.cpp`: the recorded commands, pushed at their steps into a
world started the same way, reach the session's hash:

```cpp
std::size_t next = 0;
while (replay.Clock().Step() < kSteps)
{
	for (; next < recorded.size() && recorded[next].step == replay.Clock().Step(); ++next)
		replay.Commands().Push(recorded[next].command);
	replay.Step();
}
CHECK(replay.StateHash() == session.StateHash());
```

## Limits and open work

- Systems run one at a time on the stepping thread by default, sharing their per-item work over the
  world's workers ([work over threads](#work-over-threads)). Side by side
  ([the scheduler](#the-scheduler)), Manifest's world stepped slower, most of its systems running
  alone ([J31](kanban/03-done/simulation/p3-ft-j31-a-parallel-scheduler.md)).
- The shell's stepper steps its world itself, not through a `Predictor`: a client of the shell's
  predicts with one once Manifest's client flies a ship
  ([L81](../../manifest/docs/kanban/03-done/graphical-client/p0-ft-l81-piloting-a-ship-by-hand.md)).
- Prediction keeps a full save a step, which suits a world of tens of bodies
  ([prediction](#prediction)).

## Decisions

The settled decisions on stepping, reasons, controllers, quiet steps and prediction are in
[decided](decisions.md#simulation); agents' commands applied at once are under
[AI](decisions.md#ai). The modules' history is in [history](history.md).

## Source

| Module | Key headers |
| --- | --- |
| `sim` | `source/engine/sim/include/jettison/sim/SimWorld.h` (the world, `Quiet`, `WorldService`), `CommandQueue.h`, `Events.h`, `Reason.h`, `Controller.h`, `Snapshot.h`, `Stepper.h`, `Predictor.h`, `DefinitionRegistry.h`, `SaveGame.h` and `Authored.h` ([persistence](persistence.md)) |
| `ecs` | `source/engine/ecs/include/jettison/ecs/Scheduler.h` |
| `time` | `source/engine/time/include/jettison/time/Clock.h`, `FixedStep.h` |
| `host` | `source/engine/host/include/jettison/host/Session.h`, `Package.h` |

`sim` and `time` are `DETERMINISTIC` modules
([coding standards](coding-standards.md#simulation-code)); `host` is not. The suites are
`source/engine/sim/tests`, `source/engine/ecs/tests`, `source/engine/time/tests` and
`source/engine/host/tests`, and the consumer project is `source/test/consumer`.
