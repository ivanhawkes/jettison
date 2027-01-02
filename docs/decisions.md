# Decisions

The engine's settled decisions, by the feature they shape. Each bullet gives the rule in bold, the
date it was settled, why, and the document where it applies. A later decision replaces an earlier
one with its own date; one that no longer applies, its code moved to Manifest or superseded, is kept
word for word in [retired decisions](history/retired-decisions.md). Open questions and work not yet
done are in the [roadmap](kanban/README.md). Every decision keeps the boundary in [game
integration](game-integration.md): the engine is genre-neutral, and a game's rules and content are
the game's ([Process](#process)).

## Simulation

- **Multiplayer in time; single-player first** (2026-11-12). Every command carries its sender
  (`Sim::Controller`), the step gives shared facilities such as berths and slots in command order,
  and no simulation module assumes one player, so a server can hold every player's commands in one
  queue without the state changing shape. A game's simulation is still single-player; the transport
  is under [Networking](#networking). [Simulation](simulation.md)
- **A controller commands an entity, and whoever holds its helm flies it** (2026-11-13).
  `Sim::MayCommand` takes a command from the entity's `ControlledBy`, or from no one in particular
  (the game's own rules); `Sim::MayFly` takes flight controls only from whoever holds its
  `Sim::Helm`, or from no one in particular, and the entity's behaviour stands down meanwhile.
  Taking the helm is a saved command, so a loaded game knows who is flying; an entity whose helm no
  one holds is flown by what the game gives it (its behaviour, the docks).
  [Simulation](simulation.md)
- **An event says why by a reason and its arguments** (2026-11-13). A `Sim::Reason` is a key named
  by an enumerator registered as `<Module>.Reason` (`Lift::Reason::OverCapacity` is
  `reason.lift.over_capacity`) and a list of positional arguments, each an integer, an entity or an
  identifier. The step makes no English, so the player reads it in their language; two modules
  cannot make one key; and the string tables' check holds a translation to the arguments. The step's
  log lines stay English, for developers. A script's own reasons are `reason.script.<script>.<name>`:
  it names them, and the host writes the prefix, so no script gives another's or a module's.
  [Simulation](simulation.md)
- **Quiet steps are passed over by each system's own word, to the same bits as stepping**
  (2026-11-20, the user's). A system says the next step it must run in and how to write what the
  steps between would have left (`Sim::Quiet`); one that says nothing runs every step, so a game's
  system is correct before it has a quiet. A save and a replay must give one hash, so extrapolating,
  or passing over steps to within a tolerance, was not considered. [Simulation](simulation.md)
- **A prediction goes back to a whole save and replays the commands** (2026-12-10, for Manifest's
  L81). `Sim::Predictor` keeps the world's own save and queued commands for each of the last 24
  steps, rather than a partial state of its own or Jolt's state recorder: one format, already
  deterministic and checked, and a corrected world is the world that had the truth all along. It
  costs a client of tens of bodies little and one of hundreds too much, measured; the cheaper forms
  wait for a client that needs them. [Simulation](simulation.md#prediction)

- **A world shares its per-item work over a pool of its own, computed then applied in order**
  (2026-12-13, the profile's determinism review). `SimWorld::ComputeThenApply` computes each item
  into a result of its own on the world's `Jobs::WorkerPool`, then applies the results on the
  stepping thread in item order, the lowest item's exception rethrown, so a step leaves the same
  state on any number of threads. The pool is the world's, not the shell's: the shell may step the
  world on its stepping thread while the frame's loops use its pool, which takes one caller at a
  time. It is made at first use, so a world that shares nothing, as most tests' do, starts no thread;
  its workers are pinned as the shell's are, so a world stepping beside a frame shares their cores.
  `DefaultThreads()` workers, which `SetWorkerThreads` sets, none for a test that compares.
  [Simulation](simulation.md#work-over-threads)
- **Whole systems side by side in batches their access fixes, off by default** (2026-12-22, J31).
  `Ecs::Scheduler` puts each system in the batch after the last holding an earlier system it
  conflicts with or is constrained after, and runs a batch on the world's own pool, so the state is the
  run in order's to the hash. Batches rather than a graph of ready systems: one barrier a batch, no
  queue, and the same batches every run. The pool is the one `ComputeThenApply` uses, not another, so
  a step never holds two sets of threads; a loop a system runs beside others runs in place. Off by
  default (`SetParallelSystems`), because switching it on costs: a system beside others loses its
  own loops' threads, and nothing checks that a system's declared access is complete. On once a
  profile shows a step gains and its systems' access is audited. Profiled on Manifest's world, its
  access audited, a step was 3 to 9% slower side by side, so it stays off.
  [Simulation](simulation.md#the-scheduler)

## Scenes

- **The spatial index is an octree** (2026-11-11), leaves of 64, not a sorted grid and not loose. A
  grid searches cells that in open space are almost all empty: at 100,000 moving entities, eight
  nearest neighbours took 4.6 µs on the octree against 36 µs on the best grid (Release, Ryzen 9
  3900X). Loose cubes overlap, which made every small query 2.5 to 4 times slower for no cheaper
  update at 60 Hz. Range results past 512 are radix sorted. The benchmark is
  `source/engine/spatial/tests/SpatialBenchmark.cpp`; the grid it was measured against is at commit
  64d5488. [Scenes](scene.md) Its smallest leaf is 32 m on a side (2027-01-01, the user's; 256 m before),
  for a town's crowd and so that several are seen from above at once; where fewer than 64 are about, leaves are larger.
  The benchmark's ships, spread out as they are, cost the same to 1,000, 10,000 and 100,000 of them; a town's crowd is not measured.
- **The spatial index is made from the components each step** (2026-11-12). It is not state: a save
  does not hold it, and a loaded world has it from its next step. One system builds it as the step
  begins (`Spatial::FrameIndices`, an index a frame), so steering, a sensor and a game system read
  the same index; how the systems are ordered round it is in [the spatial
  index](scene.md#the-spatial-index). [Scenes](scene.md)

- **A group is a scene's file, and a placement's changes are a mod's patches** (2026-12-27). One format and one way to say a change, so
  the reader, its checks and the layering serve both. The changes are a list of patches, as a mod's patch of the scene then
  adds to them by `!append` and keeps their tags. A part's id is its placement's, a `/` and its own, a letter no id had, and
  authored ids may not have it. The limits (8 deep, 65,536 parts, 16 MiB, 256 letters) are best guesses, open to change; the bytes were 1 MiB until J192,
  which some 5,000 placed models fill.
  [Scenes](scene.md#groups)
- **A group added as a scene runs is the game's, and is not saved** (2026-12-27), as anything a game builds is not, so a
  scene saved is the scene loaded wherever the camera is. [Scenes](scene.md#groups)
- **A cluster's group is read beside the frame and made by a count of parts a frame, not by the clock** (2026-12-28, J192; 256 is a best guess, open to change), so what a
  frame makes hangs on no machine's speed. The entities are the scene's, which the simulation never sees, so no world hash can move; and where loads are settled, all is placed at once as
  before, so no capture can. The thread is the scene's own: behind the resource manager's, a group of 20,000 would hold up every texture for a second. Rejected: a cluster at a cut read beside
  the frame too, which would show its far model for as long as the reading takes. [Scenes](scene.md#groups), [Terrain](terrain.md#clusters)
- **Ground is made ready by saying each frame where the camera is about to be** (2026-12-29, J199; 10 s ahead and a look each half second are best guesses, open to change). What is not said again is let go, so nothing has to be given back and nothing is held for a cut that never came. Rejected: a
  handle to a place, which a game could forget to drop. [Terrain](terrain.md#clusters)
- **A large group a frame waits for is read on every core as text cut between its entities** (2026-12-29, J199): 20,000 parts took 1.1 s, of which 95 % was the YAML's, and take 0.24. Any refusal has it read again whole, so what is accepted and what an error says are as before. Rejected: a
  binary copy made by the cook, quicker still, but another file to go stale and nothing for a mod's groups or a tool's; and another YAML library. [Scenes](scene.md#groups)
- **A world is streamed in pieces, places by name** (2026-12-27, agreed by the user; designed, not
  built). A piece is a definition for the simulation and a group to draw. What has a state stays in the
  world always; only still ground comes and goes, by saved state and never by a camera, and a loose body
  stops at the edge of ground not held. The first form holds all the ground.
  [Streaming a world](streaming-a-world.md)

## Coordinate frames and units

What moves a frame's bodies and what pulls in it are under [Physics](#physics).

- **An entity's frame is the game's** (2026-11-18). `Sim::InFrame` holds a frame, a partition the
  game defines, by its name hashed (`Sim::FrameId`). An entity in no frame has no body and is not in
  the spatial index, so even a game of one frame gives its entities that frame. The neutral snapshot
  needs a frame to stop interpolation at, and physics, AI, the docks and the spatial index must have
  one without depending on a space module. [Coordinate frames and units](coordinates.md)

## Physics

- **Physics is simulation state, on one thread** (2026-11-11). The world saves physics as a world
  service: each body's record (what it was made from, its place, velocity and sleep) and the
  contacts as the engine sees them. Body identifiers are the engine's (the lowest free index, with a
  saved sequence number), because Jolt's free list is history a save does not hold. Jolt's job
  system was single-threaded, as the simulation is; since 2026-12-02 ([J72](kanban/03-done/runtime-and-platform/p2-ft-j72-the-cpu-frame.md)) a game
  may give a world's step threads of Jolt's own (`PhysicsSettings::threads`), as Jolt's step is the
  same on any number of them. [Physics](physics.md)
- **Saves hold no Jolt state** (2026-11-29, the user's, revising Jolt's state kept in saves of
  2026-11-11 and the rebuild across Jolt versions of 2026-11-13). Every load makes each body again
  from its record, which was the rebuild of a save of another Jolt version and is now the only path.
  Jolt's author documents its state saving and restoring as for trusted data only, unvalidated for
  speed, with a format that changes between Jolt versions and build defines
  ([jrouwe/JoltPhysics discussion 2265](https://github.com/jrouwe/JoltPhysics/discussions/2265),
  [Jolt's documentation](https://jrouwe.github.io/JoltPhysics/index.html#saving-shapes)), and a save
  may come from another player. The cost: a load no longer steps on to the same bits as the world
  saved, having lost the contacts Jolt warm-starts from, though it stays within a tenth of a
  millimetre and the same pairs touch each step; two loads of one save still step alike. Rejected:
  keeping Jolt's state and patching its restore to refuse what it would assert on, which is against
  Jolt's design and grows with every Jolt version. [Physics](physics.md#determinism-and-saves)
- **A Jolt world per frame and per local frame** (2026-11-11, revising one world per star system the
  same day). Each frame (`Sim::InFrame`) and each local frame in it (`Physics::LocalFrame`) is a
  Jolt world, made with its first body, its positions metres from the frame's body and its
  velocities relative to that body's motion. That keeps Jolt's float bounds and sweeps on small
  numbers: swept in an outer frame, a ball fired at 240 m/s passed through a panel on a body moving
  at 30 km/s. A frame's change of speed between steps is taken off its dynamic bodies, so its
  rounding does not accumulate; bodies in different frames do not meet. [Physics](physics.md),
  [Coordinate frames and units](coordinates.md)
- **What moves a frame's bodies, and what pulls in it, is the game's** (2026-11-11; corrected
  2026-11-25 to the frame model). A frame's `Physics::FrameModel` places the bodies that rails and
  local frames name (`BodyAt`) and gives the frame's gravity (`GravityAt`), which physics adds to
  each dynamic body as the step begins; a frame with no model has no rails, no local frames and no
  gravity. Without gravity a vehicle beside a body on rails would fall away from it, and an assist
  could hold it only by thrusting all the while. [Physics](physics.md)
- **A frame defined while the world runs is state on an entity, its model the game's made from it**
  (2026-12-12, for Manifest's L11 and L12). A model is code of the game's and cannot be saved, but
  what it is made from can: a `Physics::RunTimeFrame` and the game's components on its entity are
  saved, hashed and replayed as any, and physics makes the model from them with the game's maker as
  its step begins and as a save loads, before the bodies in it are checked. A place added is the
  same state changed, its revision raised, so one mechanism serves a frame added and a place added to
  any frame, the start-up's included; made from the whole state at one point in the step, a frame
  and its places appear together or not at all. Rejected: a registry of places beside the model,
  which could not place one as the game's model does (an orbit), and redefining a frame by call,
  which a load could not repeat. [Physics](physics.md#frames-and-places-defined-while-the-world-runs)
- **While a save loads, physics answers for its frames** (2027-01-01). A load check asks the game for a trip's exit or
  carrier, and the game asks physics, which had the frames of the world being replaced: a save with a trip on a place
  published in play loaded only where that place already was. The queries of a frame now answer by the models the save
  makes, from physics' `Prepare` until the load is taken or refused, and the load holds those models, so a refusal
  leaves nothing behind. Rejected: a view of the frames handed to each locator, a change to every game's that one
  asking physics directly would still pass by. [Physics](physics.md#frames-and-places-defined-while-the-world-runs)
- **Contacts are the simulation's, from Jolt's contact cache** (2026-11-11). The physics world
  keeps, and saves, what the last step began and ended and what touches now, because what a contact
  means is decided in the step and presentation's event queue is never read back. Whether two bodies
  touch is asked of Jolt's cache after the step (`PhysicsSystem::WereBodiesInContact`), not counted
  from its callbacks, which add a contact per pair of sub-shapes, report a swept contact a step late
  and drop a sleeping body's. A sensor never sleeps, so a body come to rest inside it is still
  reported inside. [Physics](physics.md)
- **Picking is a command, answered by an event** (2026-11-11). `Physics::Pick` is applied as the
  next step begins and answered by `Physics::Picked` among its events, so presentation never reads
  the simulation's state. A pick is recorded like any command, and a replay raises its answer again.
  The pick carries the simulation time its ray was drawn at, and each frame is placed there for the
  cast: presentation draws behind the simulation, and a click on a fast-moving body would otherwise
  miss. [Physics](physics.md)
- **A pick presentation makes for itself reads the snapshots** (2026-11-26). What the cursor is over
  and what a click selects are presentation's, answered at once against the bodies as the snapshots
  draw them (`Physics::SnapshotPicker`), with Jolt's own ray test on shapes built from their
  definitions, so a paused world is picked and a hover costs no command a frame. It reads no
  simulation state, so a client with no physics world picks the same way. A pick a game's rule
  acts on stays the command, recorded and replayed. [Physics](physics.md)
- **A compound's parts are definitions inside it, and only a cast names the part** (2026-11-28).
  A shape's offset and turn are fields of every `ShapeDefinition`, and a compound's parts are
  definitions of their own in its `parts`, each placed by its own offset and turn, rather than
  names of shapes defined elsewhere: a compound is one file and one definition, a mod replaces it
  whole, the order shapes are defined in cannot matter, and a picker builds it from the definition
  alone. It is Jolt's `StaticCompoundShape`, a shape being fixed once built. `CastHit::part` names
  the part a ray or sweep hit, read from the hit's sub-shape for nothing. A contact names none: it
  is a pair of bodies read from Jolt's cache, which keeps no sub-shape, and `ContactEvent` is saved,
  so a part there would be a contact per pair of parts and a new save layout. An overlap answers
  bodies, each once, so it names none either. [Physics](physics.md)
- **A game's collision layers are definitions, and a body in none meets every body** (2026-11-28).
  A layer is a `Physics::LayerDefinition` naming the layers it meets, loaded by the definition
  registry as shapes are and defined all at once, before any body (`PhysicsWorld::DefineLayers`),
  since Jolt's layer tables are fixed when a world is made. Two layers meet if either names the
  other, so a mod's layer meets the base game's without editing theirs. A body in no layer meets
  every body, so the bodies the engine's modules make in none (a dock's platform, a transit's
  sensor) are met by whatever layers a game names. A body names its layer and its group in its
  `Body`, as it names its shape, both `std::optional`, because a save leaves an empty optional
  out: a world whose game names none saves the same bytes, and no hash moved. A group is a number of
  the game's whose bodies never meet one another (Jolt's `GroupFilterTable`), for a vehicle and the
  parts it carries; a cast is cast as a layer (`CastOptions::layer`), hitting what a body of that
  layer would meet, rather than given a list of layers to hit, so one table says what meets what.
  [Physics](physics.md)
- **The bodies are drawn from the snapshots, by Jolt's debug renderer** (2026-11-28). The dev tools'
  Physics bodies draws each body's shape with Jolt's own `Shape::Draw` through a
  `DebugRendererSimple` held by the snapshot picker, at the snapshots' places, rather than Jolt's
  `PhysicsSystem::DrawBodies` over the live worlds: that would read simulation state from
  presentation, draw the newest step rather than the frame shown between two, and its positions are
  each local frame's, not the scene's. The shapes are the picker's, built from the same definitions
  by the same code, so the lines are what Jolt has and what a pick hits. [Physics](physics.md)
- **A model's collision shape is baked into a collision file, world content under `collision/`**
  (2026-11-28). The server reads no model, so the shape is baked from it by the cook, through the
  collision library, into a file physics reads as it is (its own tool, unused, removed 2026-12-10).
  The format is the binary archive's `Physics.Shape`, a compound of convex hulls and meshes at
  version 1: the engine's own archive, so the version, the field names and the errors are the
  saves', its floats exact and a mesh compact, where YAML would carry each float through text; a mod
  replaces a file whole, as it does a model. The placement is a third world directory, `collision/`,
  mirroring the model's path (`models/rover.glb`'s at `collision/rover.collision`), rather than the
  file beside the model in `models/`: the server's pack and the world's digest take directories, and
  they hold no models; the data that uses a file names its path. A node named `collision-<name>` is
  a convex hull and `collision-mesh-<name>` a mesh: a convex hull is the shape a dynamic body can
  collide as, so it takes the plain name, and a mesh is asked for by name. A model without them
  collides as a convex hull of each mesh node, at most 32 points, from Jolt's own builder, with no
  convex decomposition and no new dependency. A dock's vehicle names its file
  (`VehicleDefinition::collision`), and one holding a mesh is refused, a vehicle being dynamic.
  [Physics](physics.md#a-models-collision-shape)
- **A terrain's clusters are cooked as the shapes Jolt built, checked before Jolt reads them** (2026-12-28, J195). Building one took 75
  to 115 ms, four of them as a world is entered. **Cooked content only:** a save still holds nothing of Jolt's, for the reasons
  above. Jolt's author has its restoring for trusted data, and a mod is not that, so what Jolt goes by in the bytes is checked by the
  engine first, and another Jolt's are refused by name. A signature is no guard, since a mod need not have one. The check follows Jolt's private layout, which was
  the case against it for saves; here it is of two shapes, held to one version by a `static_assert`, and an upgrade of Jolt cooks the files
  again, where a player's save cannot be made again. In place of the samples, which nothing at run time reads. Rejected: the
  samples beside them, to build from when Jolt is another, which is twice the bytes for a case the cook has already met; height fields
  alone, since a cave's or a road's mesh is some 50 ms more in its cluster; and models' own files and convex hulls, which gain little.
  [Physics](physics.md#parts-kept-as-jolt-built-them)
- **Characters are bodies walked from their records, and a world attaches them** (2026-11-29, J56).
  A character is a `Body` of a fourth kind, `Character`, walked by Jolt's `CharacterVirtual` and
  followed by a kinematic body of its own, as Jolt's inner body would be, so the records, identifiers,
  checks, casts and picks bodies have serve it. Jolt's character keeps no state between steps: each
  step sets it again from the record and finds its contacts again, so a world loaded mid-walk walks
  on to the same bits, where Jolt's character state would be a save Jolt reads unchecked. Its
  settings, controls and state are components a world registers by `PhysicsWorld::AttachCharacters`
  rather than `Attach`, because registering a component writes its storage into every save: worlds
  without characters, Manifest's among them, save and hash as before, and no pin moved. In a world a
  character walks in, kinematic bodies are moved from exactly where they were put, as a load makes
  them; elsewhere they move on from Jolt's integration as before, so the existing worlds' bytes stay.
  The locomotion velocity is the character's motion over the ground, not its controls, so one walking
  into a wall stands still. Rejected: a component on any body that makes it a character, which would
  leave `BodyKind`'s table wrong about what moves it. [Physics](physics.md#characters)

- **A vehicle's moving parts are simulation state, and carry weight only locked out** (2026-12-25,
  [J20](kanban/03-done/audio-and-animation/p4-ft-j20-a-vehicles-own-rigs.md)). Where gear or a hatch is, from
  0 to 1, is what a game's rules and a save read, so the step moves it, by seconds a definition gives, and
  the model's clip shows it. A foot is part of the body's shape from the step it locks out until it starts
  back, by the body's shape changing by name, which physics already makes again with its velocity kept.
  Feet that moved with the clip would need the shape built again each step, and would press the vehicle
  off the ground by overlapping it, which Jolt resolves whichever way is nearest; so a foot also waits to
  lock until it has room. The feet are the definition's and not baked from the model, as a server reads no
  model and a box or two is all a foot needs. In `physics`, beside the flight model: a module of its own
  would hold one component. [Physics](physics.md#a-vehicles-moving-parts)
- **A joint is a component on an entity of its own, and breaks when its ends part** (2026-12-27,
  [J143](kanban/03-done/simulation/p2-ft-j143-joints-between-bodies.md)). A body may be in any number of
  joints, so a joint is no body's; as an entity it is commanded, saved and named in events as anything else is.
  One whose ends come to be in two local frames breaks, with its reason, rather than carrying its fellows into a
  frame no rule put them in: a game that moves a train of vehicles moves them all in one step. Jolt starts a
  joint's solving from its last impulses, without which a swing would go on differently after a load, so a save
  holds them; they are the engine's own few numbers, checked before they are put in a joint made afresh, and so
  saves still hold nothing Jolt reads unchecked. Jolt solves joints in the order of their entities, given as
  their priorities, since the order they were made in is history. A world attaches joints as it does characters,
  so worlds without them save and hash as before. Rejected: a list of joints on a body, which two bodies would
  have to agree on. [Physics](physics.md#joints)
- **A vehicle's wheels are rays that keep nothing, and not Jolt's** (2026-12-28,
  [J152](kanban/03-done/simulation/p3-ft-j152-wheeled-vehicles.md)). They are the ground sample's rover's, driven and
  found good, moved into the engine with their numbers a definition. Worked out afresh each step from where the
  vehicle is, they add its kind's name to a save and nothing else, so a client's prediction and a load go on to the same
  bits. Jolt's vehicle constraint has an engine, gears, differentials, tracks and anti-roll bars, and keeps each wheel's
  spin, the engine's and what it warm-starts from, all of which would have to be saved, hashed and rewound as the
  engine's own numbers, as a joint's are. **A game wants Jolt's** when its driving is about those: wheels that lock and spin
  up, gears to change, a tank's tracks. It would be a second service beside this one, and not this one grown.
  [Physics](physics.md#vehicles-on-wheels)
- **A vehicle on wheels is driven by the flight model's controls** (2026-12-28, J152, a best guess, open to change).
  `FlightControls` has its axes already, a command, a helm's check and a refusal, so what drives, and what drives a
  vehicle for a player, is one thing on the ground and off it. Its handbrake is the demand down, `linear.y` less than 0, which
  no wheels could answer otherwise. Rejected: a `WheelControls` of its own, which is the same again and changes every save.
- **A tyre is a definition apart, and names only the surfaces it is worse on** (2026-12-28, J152, a best guess, open to
  change). Several vehicles share one, and a surface a mod adds is good to every tyre until one says otherwise. The sample's
  rover's grip as they always did, on everything, so it drives as it did; its truck's hold less on grass and gravel.
  [Physics](physics.md#vehicles-on-wheels)
- **Ground too large to hold whole is held by keepers, and what would leave it stands still** (2026-12-28, J162). What is held is
  the world's own state, by where its keepers are, so it is the same on every machine and in every save; a file that is
  late makes a step slow and never different. A body put by is a static one where it is, with its velocity kept and given back, linear
  and angular. Rejected: taking it out of physics, which [the design](streaming-a-world.md) had: what lay on it fell, what
  drove against it went through, and its place could be taken. How near and how far is the game's data, so the engine has no number for it.
  Rejected too: a tag for a piece let go, in place of `Piece::held`, which said the same by its absence and made a world start with all held.
  [Physics](physics.md#keepers)
- **A height field's edges push nothing** (2026-12-27, J136a, a best guess, open to change). Jolt has a field's
  outermost edges push whatever crosses them, so a crate sliding over the join of two was thrown 19 cm up. A ring of
  samples with no ground makes them inner edges, and the angle past which an inner edge pushes is set so that
  none does. Rejected: Jolt's enhanced removal of inner edges, which smooths a ball's way over one field and does
  nothing for a join between two bodies; and one body for all the ground, which could not be let go a cluster at a time.
  Heights are kept to a millimetre, 11 bits a sample on the sample's hills, where Jolt's 8 would save a third of
  the memory and be off by millimetres. [Physics](physics.md#height-fields)

## Transit

- **A transit is counted in whole steps** (2026-11-12, restated without the space game 2026-11-25).
  An entity in a portal comes out at a step count (`arrivalStep`), never by comparing seconds, so it
  is the same every run however its seconds round. Physics removes the entity's body the step it
  leaves and makes it again the step after it arrives. [Transit](transit.md)
- **An arrival comes out at rest, in a local frame the game names, clear of what is there**
  (2026-11-12, restated 2026-11-25). Speed carried through a passage or a portal would send an
  entity that went in fast into whatever is ahead of the exit. At rest in the exit's local frame, it
  can meet what is there, a platform's berths among them, without changing frames.
  [Transit](transit.md)
- **A trip is refused where its body could not be made** (2027-01-01). Physics makes an arrival's body in the step after
  it comes out, and throws for a local frame it does not have, when the trip is over and nothing can be undone. So the
  local frame is checked with the carrier or the exit, as a trip begins and as a save holding it loads, a portal's
  exit as it will be when the entity arrives. An entity with no body needs none. [Transit](transit.md)
- **A profile's end speeds are along its way; the rest of a velocity drifts across it** (2026-11-28,
  for Manifest's L37). A cruise leaving with its body's velocity and arriving with its target's needs
  a velocity at each end, mostly across the way. A profile with a speed along the way at each end is
  the rest-to-rest profile over a longer way, entered and left part-way, so its time, way and thrust
  stay in closed form and ends at rest keep their bits; what is left of each velocity is a cubic
  drift off the way, none at either end. The other choice, a profile in three dimensions bounded by
  the acceleration, has no closed form for its time, and a game times and prices a journey before it
  sets out. A thrust share stays the share of the way's own time, as a game prices it.
  [Transit](transit.md#end-speeds)
- **A gated portal sends only its slot's holder** (2026-11-13, restated 2026-11-25). A gated portal
  is a `Transit::Slot` with a sensor: its holder touching the sensor goes through, and any other
  body passes unsent. The slot is a shared facility given first come first, as a berth is, so an
  entity asks once and waits its turn; what a hold asks of its holder, a toll or a licence, is the
  game's. [Transit](transit.md)
- **A link is the world's state, on an entity** (2026-12-12, for Manifest's L09). A connection opened
  while the world runs has to be saved before it is acknowledged, restored with the world and
  replayed with it; a component on an entity of its own is all of that with no service or load
  order of its own, and destroying the entity removes it. The engine plans no route over links: its
  planner had no caller, since a game's routes also cross ways that are not links, and was removed
  2026-12-20.
  [Transit](transit.md#links)

## Docks

- **Docking is the engine's, as berths a platform gives** (2026-11-12). Who holds a berth is
  simulation state in the module `dock`, saved and given by commands in their order
  (`Dock::RequestBerth`): a berth is a shared facility in a world planned for several players, so
  every player must see the same holder. [Docks](docks.md)
- **A vehicle fits its own berth class and those ranked above it** (2026-11-18). A berth class
  (`Dock::BerthClassDefinition`) is a definition with a rank and the largest vehicle it holds. A
  vehicle names its own class, and fits a berth of that rank or above whose largest vehicle holds
  it; the lowest-ranked free berth is given first. Fitting by size alone would let a vehicle onto a
  berth the game means for another kind. [Docks](docks.md)
- **A vehicle comes down onto its berth from outside the platform's sphere, down a corridor**
  (2026-11-12; the corridor 2026-11-26, the user's design of 2026-11-21). The docks fly it round the
  platform's sphere by a course (`Ai::Waypoints`) to the mouth of a corridor out along the berth's
  normal, and down the corridor onto the berth without stopping: the speed falls with the way left,
  the velocity across the line is damped rather than the point pursued, and the platform is no
  obstacle on it (`byShape`), as approach paths in other games relax avoidance against the
  station. A reservation lapses when the vehicle stops coming nearer, not at a fixed time. A covered
  berth, under a pier, is flown to among the decks and piers by a course round their boxes, in the
  berth's axes, and is allowed where its headroom is twice its largest vehicle's height and 4 m
  more. [Docks](docks.md)
- **A docked vehicle is a kinematic body on its platform's rails** (2026-11-12), not a dynamic one
  held by its assist or a constraint. On rails (`Physics::OnRails`) it is exactly where its berth is
  at every step in every build, and meets nothing kinematic, so a deck and its vehicles make no
  contacts; what holds it is a saved component. Let go, it is dynamic again where it lay, at rest in
  the platform's frame. Docking uses no sensor. [Docks](docks.md)
- **A stalled departure is let go, and the game told** (2026-12-10, the user's, from the module
  review's dock 4). A departure that comes no nearer its way out for 30 s of simulation time
  (`Dock::kStallSeconds`) is let go where it is, its berth given up, with a `Dock::DepartureStalled`.
  The engine does not retry or take the controls over: the game hands the vehicle to its own
  policy. The progress is kept in the berth's lapse and nearest, as a reservation's is, so saves
  change no layout. [Docks](docks.md#leaving)
- **A clamp's motion is presentation's** (2026-11-13). The docks clamp a vehicle the moment it is
  within reach, and nothing in the simulation waits on a clamp; presentation animates the clamps
  from the snapshots, their sounds the clip's events ([Audio](#audio)). The motion changes nothing
  the step reads, so a save does not carry it. [Docks](docks.md)
- **A clamp with no side in its reach stays open** (2026-11-28). Where a berth's clamps grip a
  vehicle that collides as a collision file is found against that shape, once as the vehicle is
  defined (`Docks::FindClampGrips`); a clamp whose jaw meets no side within a quarter of the beam
  is left open rather than shut to its limit, which would show a grip that holds nothing. The
  vehicle is held by its berth's rails either way. [Docks](docks.md#where-the-clamps-grip)
- **A display berth's vehicle is presentation's** (2026-11-12). No vehicle is given a display berth:
  its layout names the vehicle definition shown, and presentation draws it. That vehicle never moves
  or docks, so a body there would be state every save carries for nothing. [Docks](docks.md)
- **The berths are shown in snapshots** (2026-11-12). `Dock::Docks::Attach` shows `Dock::Berth` in
  every snapshot, so presentation (a berth's lamp, a screen) reads a berth's state from the latest
  snapshot and never from the world. [Docks](docks.md)

## AI

- **Steering is velocities, which flight assist holds** (2026-11-12). Each behaviour returns a
  velocity, and flight assist (`Physics::FlightControls`) reaches their sum at the thrusters'
  limits, so the flight model, not steering, decides how fast a vehicle changes speed. Arrival
  brakes at half the weakest thruster, leaving the rest for turning and dodging, and its last metres
  are at the distance a second: √(2ad) alone, unbounded in slope at the end, was overshot a step at
  a time. [AI](ai.md)
- **An obstacle is the sphere that holds its shape, and the guarantee is the braking** (2026-11-12).
  Avoidance finds what is near through the spatial index, not Jolt: the index answers for a whole
  frame in identifier order, and a sphere's closest approach is arithmetic, where a cast a vehicle a
  step is a query into a Jolt world. What keeps a vehicle off a hull is that it never closes on an
  obstacle faster than it can stop before the clearance, whatever the turn aside does. [AI](ai.md)
- **Ground is a layer steering does not go round** (2026-12-27, J161; a best guess, open to change).
  A floor's sphere holds all that stands on it, so `LayerDefinition::steeredRound` false leaves a
  layer's bodies out of steering's obstacles, and collision is untouched. Where a layer is so, a
  vehicle's search is widened by the widest body it would go round in its local frame, found from
  the bodies each step, so it is the same in a world made, loaded or a client's; where none is, by
  the widest shape defined, with no scan of the bodies, of which a space world has thousands. What
  keeps a vehicle off a hillside is not this. [AI](ai.md)
- **The braking limits are met together, by iterated projection** (2026-12-10, the user's, from
  the module review's ai 2). Steering and separation propose a velocity; `Ai::Brake` holds it to
  each obstacle's limit in turn and then to its speed, sixteen passes at most (`kBrakingPasses`:
  four left needless fallbacks in the suite's gathering), so braking for one obstacle does not undo
  braking for another. Where a limit is still unmet, it slows towards rest if resting meets them
  all; where nothing does, it takes the least-bad course and brakes hardest from the nearest threat.
  [AI](ai.md)
- **A facing is turned to level, and the shape sweep slows only what closes on a face** (2026-12-22,
  J61). The short way round to a berth's heading swings a long vehicle's ends up and down, so it
  turns about the facing's up and its own nose, and its nose's pitch is only brought back to level.
  A vehicle kept clear by its shape is slowed only in its speed towards the face it would meet, so it
  slides along one met aslant rather than stopping against it. Both found flying a vehicle 20 m long
  in under a roof 8 m over its berth; neither softens thrust. [AI](ai.md)
- **Recast bakes the navigation meshes, and nothing of it runs** (2026-12-28, J156). Our own cut of the ground into
  rectangles was tried first, and a room turned by 30 degrees took 756 polygons to Recast's 62. Its bake gave the same bytes at
  every level of optimisation and on any number of threads, so long as no multiply and add are fused and its memory is cleared, for it
  reads some it has not written. Detour, which searches such meshes, is not used: it takes a file's offsets unchecked, and to
  shut a door bakes a tile as the game runs. The reader, the search and the cuts round what stands there are ours, some
  hundreds of lines, checked against damaged files. [AI](ai.md#navigation-meshes)
- **A walker's next two corners are saved, and its way is not** (2026-12-28, J156). The way is looked for again twice a
  second, so it need not be; but a world loaded that looked afresh at once would walk on otherwise than the one
  saved. [AI](ai.md#determinism-and-saves)
- **The first by entity goes first** (2026-12-28, J156; a best guess, open to change). Avoidance alone leaves two people head on in a doorway
  for ever, each waiting. A rule that ranks any two the same way in every machine cannot, and whoever makes way takes
  the rank of the one it is for, so a crowd at a door lets one through at a time. [AI](ai.md#walking)
- **A walker has arrived only where it was sent** (2026-12-31). One whose destination a crate or a door stands on was once
  taken to the nearest open ground, up to 6 m off, and said to have arrived, so a game sent it on as if it had been there. Now it
  waits beside, blocked, and gets there once it can: what else to do is the game's to say. Within the walker's own arrival
  distance the open ground is as good. [AI](ai.md#walking)
- **Agents act through commands applied at once** (2026-11-12). A behaviour tree's task sends the
  commands a player would, and `Sim::SimWorld::Apply` applies each as it is sent, through the same
  handler and checks. They are not queued, because the queue is what a session records, and a replay
  would apply them twice (its trees send them again); the trees run first in the step, so their
  commands find the world as queued ones do. [AI](ai.md)
- **Behaviour trees resume their running child, and interrupt one only with a halt** (2026-11-12;
  the halt 2026-11-26). A sequence or a selector goes back to the running child rather than starting
  from the first. Only a reactive node, a parallel once decided, a new tree or a helm taken leaves a
  running node, and each tells its tasks so (`Ai::TaskHalt`), so a task waiting on an answer can let
  go of what it holds. An entity's place in its tree is a memory and a flag a node, saved with the
  world. [AI](ai.md)
- **A mesh's parts come and go with their ground, and ground that is not held is taken to be open** (2026-12-28, J162, a best guess, open to
  change). A way to it leaves by the edge that makes the whole shortest, and is found again as the ground is held. Rejected: ending at
  the place nearest the goal, by which over a third of the ways were a quarter longer and more; and a table of what it costs to cross each cluster from edge to edge,
  cooked and always loaded, which would know a wall in ground not held. That is a file format, a stage of the cook and
  a second search, to save the 16% the worst of 10,000 ways loses on the sample's hills. A world of long cliffs or rivers would want it. [AI](ai.md#navigation-meshes)

## Persistence

- **Migrations are a chain of steps over a document** (2026-11-12; suspended until player testing,
  2026-11-23). One step a version, written once and never changed, reads only the data its version
  wrote, so a format's history is a list of small edits, each tested by its version's fixture. Each
  part of a save (the save game, the world, each game section) is versioned on its own, so a change
  to one is a step in its own chain. The machinery stays, held by its suites.
  [Persistence](persistence.md)
- **A component migrates by its own chain, over its binary record** (2026-11-13). Each component
  storage in a world's save carries its own version, and a component's chain
  (`Serialise::Migrations<Serialise::BinaryRecord>`) is given the old value as its field table, each
  field's name and bytes, so the old C++ type is never needed. Authored content has its own YAML
  chain (`YamlMigrations`); the world's own steps stay for changes to the whole world.
  [Persistence](persistence.md)
- **Definitions migrate** (2026-11-12; suspended until player testing, 2026-11-23). A definition is
  authored content that mods ship, and refusing every file of an older version would break every mod
  at each format change. A type's YAML migrations run on its files as they load, and cost nothing
  for a current file; saves hold only definitions' names, so a definition's format changes without
  touching a save. [Persistence](persistence.md)
- **Saves and settings are written durably** (2026-11-12). A whole-file write flushes the new file
  before the rename and the directory after it (`Core::WriteFileDurably`): without the first, a
  power cut can leave an empty file where the save was; without the second, the rename may be lost.
  Saves and settings are small and written when the player asks, so no one waits on the flushes.
  [Persistence](persistence.md)
- **A save's details are the game's strings** (2026-11-18). `Sim::SaveInfo::details` is a list of
  key and value strings, read with the save's info, in place of fields that named a galaxy and a
  system, so a save list reads them without decoding the game's sections and the engine defines no
  format for the game's metadata. [Persistence](persistence.md)
- **Formats change in place until player testing** (2026-11-23, the user's). Every save, definition,
  scene and other versioned file is in Jettison's or Manifest's repository, so a format change
  rewrites those files in the same commit instead of adding a version and a migration step. Versions
  are still checked, so a file of another version is refused by name, and a field whose meaning or
  type changes takes a new name. The first build given to anyone outside the two repositories sets
  the baseline: from then on every format change carries a step. [Persistence](persistence.md)
- **What content made is known by name, and a load is mended by one call of the game's** (2026-12-27,
  [J160](kanban/03-done/simulation/p1-ft-j160-authored-things-known-by-name.md)). The game gives what its content has
  now, in the same call that made it at the start, so there is one way to make a thing. A still thing is made again
  apart and its components moved over its entity's, so its identifier stands, and nothing changes where nothing differs.
  What play destroyed is each name whose entity is gone, found as a save is written, rather than told by a signal or a
  call that a game could forget; so the names are a service's and need no entity a piece. A load takes a body of such a
  thing whose shape the content no longer has, or taking away a step with its shape would lose every save. The
  engine never calls it, as only the game knows a load of a save from a client's prediction going back.
  Rejected: the component saying whether a thing is still, which is the content's to change; so `keep` is asked of a
  dropped wall too. [Persistence](persistence.md#a-save-and-a-changed-level)

- **A number's limits are its field's, and the archive holds YAML to them** (2026-12-29, J153). They were a check in each
  loader, which said no line, and which nothing could tell an agent or an editor of. Registered with the field they are
  one rule for the reader, the writer and the description. A save's binary is not held to them: what the simulation
  holds is its own to check. The scene's, the sounds' and the shakes' are so; a definition that code may also make, such as a
  physics shape or a vehicle's wheels, keeps its check where it is defined.
  [Persistence](persistence.md#reflection)

## Files, packs and mods

- **A game's content mounts under its own identifier** (2026-11-27, the user's). The shell mounts a
  game's content under its `mod.yaml`'s `identifier`, `base` when it has none, so a mod's
  `requires` can name it (`manifest`) and a dedicated server's session, which names it the same,
  agrees with the client on the world content's packages. Overlays requiring `base` instead was
  rejected. [Files, packs and mods](files-and-mods.md#the-shells-mounts)
- **A set-up as text is a mod's pack in base64, and comes in as a mod of its own** (2027-01-02, J228). So there is one form of a mod, and what bounds a pack bounds the text. It never goes over a mod the player has, which could not be undone, but beside it. It waits for the next
  start, as a mount is made at a start alone, before other threads read the files. It may hold screens and words alone, and its bounds (1,048,576 characters, 256 files, 8 MiB) are best guesses, open to change. [Files, packs and mods](files-and-mods.md#a-set-up-as-text)
- **A mod is held to its own folder, links and all** (2027-01-02, J247, the user's). Mods are strangers' files and are on by default, and a link in one could name any file of the player's. It is a check of where a path leads, at each lookup in such a folder, rather than a ban on links, so a mod may still link within itself. Development
  builds leave it off, as a modder's files are often linked in from where they work. [Files, packs and mods](files-and-mods.md)
- **Pack files are compressed with zstd, one copy shared with libktx** (2026-11-13). libktx compiles
  its own zstd with public symbols and no option for another, so the engine builds zstd 1.5.7 once
  and builds `ktx_read` against it, taking libktx's copy out of its sources in
  `source/external/CMakeLists.txt`. A file in a pack is its own frame, compressed only where that
  pays (`vfs/Pack.h`); LZ4 would have been a second compressor for the same job. [Files, packs and
  mods](files-and-mods.md)
- **Mods are directories or packs under `mods/` in the user's data directory** (2026-11-13). A mod
  is a directory for its author or a pack for its players, mounted between the game's content and
  the user's own files. Not zip archives: a pack is a small format the engine owns, which reads one
  file without the rest and checks what it reads. [Files, packs and mods](files-and-mods.md)
- **A player's mods are a list beside the settings, and a save names them** (2026-11-13). The
  player's `mods.yaml` sets the mount order and which mods are on; a mod whose engine or
  requirements are not met is refused, not reordered. A save records the mods enabled and their
  versions, and a load with others says which differ and goes on. The rules are in [the player's mod
  list](files-and-mods.md#the-players-mod-list). [Files, packs and mods](files-and-mods.md)
- **Definitions layer by patches, merged as YAML** (2026-11-13). A mod's `<name>.patch.yaml` beside
  a definition changes what it names over every layer below, and a whole file still replaces one.
  Merging the YAML before it is read keeps one reader for files and patches, with its errors and
  lines, and lets a patch say what a value cannot (a field removed, a list appended to, elements
  merged by a key, elements removed). Each layer migrates on its own. Scenes layer so too, and a
  stylesheet's `<name>.patch.rcss` is appended to it (2026-11-26); one function,
  `FileSystem::ReadPatched`, holds the rules. [Files, packs and mods](files-and-mods.md)
- **A pack is reopened when its file changes, on request** (2026-11-26). `FileSystem::Refresh`
  opens a changed pack again, and only the resource manager's hot-reload check asks, so a shipped
  build reads a pack as mounted and no thread or file watcher is added. A pack that does not open
  keeps the old one. [Files, packs and mods](files-and-mods.md#packs)
- **A pack is signed as a whole, and a mod's key is pinned on first use** (2026-12-02). Ed25519ph,
  from libsodium, which the network's seal already uses, over every byte, checked whole as the pack
  mounts: a check per file as it is read would need a cryptographic hash per file in the index and
  could not check a range without reading its whole file. Trust is the player's mod list, which pins
  the key a mod's first signed mount names, as SSH pins a host's: it shows that an update comes from
  whoever signed the release installed. A list of authors' keys would need a distributor to keep it,
  which no game has yet. [Files, packs and mods](files-and-mods.md#signed-packs)
- **Assets are cooked from a source tree outside the game's repository** (2026-11-25, the user's).
  `jettison_cook` cooks models and the images they use, once or watching as a daemon, into the
  game's asset folder, mirroring the source tree; a settings file beside a source
  (`big-ship.gltf.yaml`) layers over the game's `cook.yaml` and the engine's defaults, merged as
  patches are. A cooked model is a normalised GLB, which the rig and clips still read, and a meshlet
  page file beside it; an uncooked glTF draws on the indexed path with a warning. The engine's own
  content is cooked at build time and its dense test meshes generated, so nothing cooked or large
  is committed. [Dense geometry and ray tracing](dense-geometry-and-ray-tracing.md)
- **Device-free mesh work is the `geometry` module's** (2026-11-25, the user's). A CPU module in the
  data tier, so the cook, which builds without presentation, the renderer and later physics
  ([J12](kanban/03-done/simulation/p2-ft-j12-a-gltf-models-collision-mesh.md)) share one reader of a model's triangles. [Dense geometry and ray tracing](dense-geometry-and-ray-tracing.md)
- **A package holds both sides, split by directory; the server's bundle leaves presentation out**
  (2026-11-27, the user's). The world is the server's alone and a client is not trusted, so what a
  server reads (`defs/`, `scripts/`, and cooked collision shapes) is the world's, and models,
  textures, scenes, UI, sounds and string tables are presentation's. One package a mod, not a client
  and a server tree: most mods span both sides (a ship is a definition and a model), and a client
  needs the world's definitions to show and pre-check what it sends. The packer makes a server pack
  without the presentation directories; a mod whose `mod.yaml` says `side: client` is the player's
  own, which a server ignores and players need not match; and a client checks on connecting that it holds
  the server's world content ([files, packs and mods](files-and-mods.md#the-servers-world-content)). [Files, packs and mods](files-and-mods.md)
- **A `requires` names a mod by its identifier, on every end** (2026-11-28, the user's). A mod mounts as
  `mod:<identifier>` in the shell, its session and a server alike, and a package names a mod it needs
  by the identifier alone (`requires: [copper]`), `Host::Fulfils` finding the mount; the mount form
  (`mod:copper`) is refused as the description is read, naming the identifier, so one `mod.yaml`
  serves a client and a server. [Files, packs and mods](files-and-mods.md)
- **A client may have mods its server has not, scripts and all** (2027-01-01, the user's, J225): "clients can have mods that servers don't have, what matters is what functionality the
  mods need and what is provided. mods can have dependencies on other mods". So what decides is what a mod's scripts ask for. One of the client's alone may ask for every capability, since a command it sends is recorded as
  the player's own are and a server hears only what the game sends it, and may not answer an input, which is inside the step that server and players share. What a script needs and the game does not have is told by its name as it
  loads, as far as its definition says it. Its scripts are under `ui/scripts/`, apart from `defs/`, for the reason that [panels](#scripts) are under `ui/panels/`. Turned down: `side: both` for any mod with a script, by which a player's meter
  would have kept them off every server without it. [Files, packs and mods](files-and-mods.md#packages-and-modyaml)

- **A mod comes and goes as the game runs if it holds only screens** (2027-01-01, J230), found from its files: `ui/` and `strings/`, and no picture where another has one. Its mount is there from the start and hidden while it is off, since
  adding one under readers on other threads would need a lock on every read. Any other waits for the next start: a world made of definitions cannot have some taken out. [Files, packs and mods](files-and-mods.md#on-and-off)
- **Why a mod is not loaded is what it lacks, by name** (2027-01-01, the user's, J230), and never that a server has not got it. Turning one on asks once for all it requires, and puts them in an order that works; turning one off leaves those
  that need it on in the list, so that they are back with it. [Files, packs and mods](files-and-mods.md#the-players-mod-list)

- **Mods are trusted by default** (2027-01-01, the user's, J230): "yes, trust mods by default". Their authors and the players are trusted to behave, a bad mod is taken out by whoever has it, and guards are for what cannot be undone. So every area of a game's begins at act for a mod,
  which the player may lower, and a mod that asks for more than when it was turned on stays on, with the screen saying what is new until the player has seen it. Turned down: that it is off until the player says yes again. What stays guarded: a window that opens by itself does not take the
  keyboard until the player lets that mod's, a mod whose window the player closed opens none by itself for two seconds, and no mod reaches files outside its own. A game may begin an area lower for mods, or close it to them. It is of mods alone: what an AI model may do by default is
  [J212](kanban/02-in-progress/runtime-and-platform/p2-ft-j212-games-driven-by-an-ai-model.md)'s to settle, with the same three settings. [Files, packs and mods](files-and-mods.md#how-far-a-mod-may-go)

- **A start with a mod new to it is on probation for 120 frames** (2027-01-01, J230, a best guess, open to change). The list says so on the disk before the world is made, so a crash, a hang the player ends or a mod that stops the start leaves it said, whatever ended the program.
  All that were new are left out at the next, since which of them it was is not known. Reading the crash report for a mod's name was turned down: a mod seldom is on the stack of what it broke. [Files, packs and mods](files-and-mods.md#a-start-that-does-not-finish-and-a-saves-mods)

## Scripts

- **The engine facilitates mods, and each game restricts them** (2027-01-01, the user's). What a mod, a macro or an [AI model](kanban/02-in-progress/runtime-and-platform/p2-ft-j212-games-driven-by-an-ai-model.md)
  may see and do is a game's to grant, and within that the player's to allow. The engine forbids no way of playing, such as commands sent without a press. What it does hold for every
  game is safety: a mod reaches nothing it was not granted, keeps to its limits of time and memory, and does not read the player's files or another mod's.
  [Scripts](scripts.md)
- **WAMR, not wasmtime, runs the scripts** (2026-11-13). WAMR is C, built inside the engine's build
  with its toolchain and sanitisers; its fast interpreter counts instructions
  (`WAMR_BUILD_INSTRUCTION_METERING`), the deterministic fuel the simulation needs, and its thread
  manager lets a watchdog stop a call. wasmtime is Rust built by cargo, or a prebuilt library
  outside the sanitised build, and its JIT's speed is not needed: a handler call costs 0.27 µs
  (Release). WAMR's ahead-of-time compiler is the next step should a profile find scripts dear, and
  for handlers alone: its compiled code counts no fuel (2026-11-26), so a call inside the step
  would lose the bound that makes it the same on every machine. [Scripts](scripts.md)
- **Scripts are C or Rust** (2026-11-13). Both compile to wasm32 with the devenv's toolchain (clang
  with wasm-ld, and nixpkgs' rustc) against bindings generated for each from the same layouts. The
  script suite runs its host API modules in both languages (`source/engine/script/tests/scripts`),
  so each stays proven; the engine's shell has no scripts of its own. [Scripts](scripts.md)
- **A module carries the layouts it was built against** (2026-12-10, the user's, from the module
  review's script 1). The bindings put each type's layout identifier (`Script::LayoutIdentifier`, a
  hash of what the header declares for it and the types it holds) into a custom section of the
  module, `jettison_layouts`; the host refuses a module whose identifier for a type it handles,
  sends or reads differs from its own, naming the type, before installing any handler. A module
  built before the section existed loads with a warning, not refused, so mods built earlier keep
  working until they are rebuilt. [Scripts](scripts.md#what-a-script-sees-is-generated-from-reflection)
- **An input call starts from the module as it was instantiated** (2026-11-13). An input is answered
  inside the step, so its answer may depend only on its inputs, never on anything a script kept,
  which a save does not hold. A handler, called outside the step, keeps its instance. A trap is not
  a script's end, since a call would trap the same way again; only a call past the time limit stops
  a script, the one outcome that depends on the machine. [Scripts](scripts.md)
- **A script keeps what it hands the host by key** (2026-11-13). A script stores bytes under its own
  keys (the `store` and `load` imports), in an encoding it chooses and migrates itself, so the host
  never needs its types; saving its linear memory whole would be up to 16 MiB a script and
  unreadable by a rebuilt module. The keys are a section of the save game, not world state, since
  handlers run outside the step. Each script is held to 64 KiB and 256 keys, past which a store is
  refused, so no mod grows every save. [Scripts](scripts.md)
- **A handler reads the snapshot, and its commands carry a sender the host gives** (2026-11-13; the
  sender corrected 2026-11-25). A handler reads the newest stepped snapshot, a component at a time
  as it is granted (`read:<Component>`), through imports generated from reflection, never the
  step's state, which a handler outside the step could see half way; an input reads nothing.
  Every `Sim::Controller` in a script's command, nested ones included, is replaced by the sender the
  game names for the event its handler runs for (`ScriptHost::SendCommandsTo`'s `Sender`, decided
  2026-11-26), and with none such a command is refused, so a script cannot command as a player, an
  NPC or no one in particular. [Scripts](scripts.md)
- **The session runs the mods' scripts, not the shell** (2026-11-27). The world is the server's
  alone and a client is not trusted, yet a script answers an NPC's tree and sends commands, so the
  scripts run where the world does: `Host::Session` owns the `ScriptHost` when its options ask for
  scripts, made once the world is registered and before its initial state, and the shell takes the
  session's. The game says whose authority a script's command carries through
  `Host::Game::ScriptSender`; the session drives no loop, so what steps the world gives the host
  its events and a snapshot, as the shell does. [Scripts](scripts.md#host-scripts-in-a-game)

- **A mod's screens are kept apart by a context a mod, and by path** (2027-01-01, J224). Tried in RmlUi 6.3: in the game's
  context a mod's document read the game's data model by its name; and even in a context of its own a mod's template took
  the place of the game's of that name the next time the game's document was read, since templates, stylesheets and
  pictures are tables for the whole process. So each mod has a context, its paths carry its name, and a template is
  refused. Turned down: one context with names held to a prefix, which leaves the elements and focus shared; and a
  context a script, since one mod's scripts trust each other. [UI](ui.md#a-mods-own-screens)
- **Who opened a mod's window settles the keyboard, and nothing else** (2027-01-01, J224, the user's). A window opened by the
  player's asking is typed in at once, as a table with a filter over it must be; one that opens by itself waits. The rule
  is for comfort. World of Warcraft's rules against macro play do not apply here: no import and no check asks that a press
  came first, and how far a mod may play for the player is each game's to grant. [Scripts](scripts.md#a-screen-of-the-mods-own)
- **A panel's place is a share of the room left beside it, kept by its document** (2027-01-01, J224). A share holds it whole on the
  screen at any size and scale with no rule for when it is off, and keeps one at an edge at the edge. Turned down: pixels or
  dp from a corner, which want that corner chosen and the place clamped again at each size. A mod's panels have a context
  of their own, as a stylesheet can give any element the mouse back. [UI](ui.md#panels-on-the-hud)
- **A mod shows the game's values with no code, from a model the game publishes** (2027-01-01, J224). One model, `game`, in every mod's
  context, by address and refusing every write, so a game chooses once what all mods may show and `--describe` lists it. The panel's file is
  under `ui/panels/`, as `defs/` is the world's: a client's mod may hold none of that, and it would change the digest a server compares. Turned
  down: a grant a mod, as what is published is content for anyone; and reading the document alone for a mark of a panel, which would have
  every document of every mod read at the start. [UI](ui.md#a-hud-mod-with-no-code)
- **What is worked out of a published value is a field of it** (2027-01-02, J228). `health.share` and `dash.left` are read as `health.now` is, so a text, a bar and a rule say the same thing by the same name, and what reads a wait is known to, which is how it is
  brought up to date while it runs and left alone after. A wait is two times of the world's clock, so nothing is sent as it runs, and it stands when the world does. Turned down: a variable `now` in every model, which has every author work out
  the rest and everything that names it read each frame for ever; and the functions `left(x)` and `share(x)`, as RmlUi hands a function values and not what they are of. [UI](ui.md#the-forms-of-what-is-published)
- **A rule is an attribute of the element it is about, and gives it a class** (2027-01-02, J228). `data-rule-low="health.share < 0.25; until: health.share > 0.3"`. It is read by whoever reads the element, works in a list's row, and all that a class can do is then
  the stylesheet's, so there is one thing to learn and none of looks. The expressions are RmlUi's own, which an author writes in `{{ }}` already. Turned down: rules with names in a file or a part of their own, which want a second set of names and cannot be about a row;
  and a language of ours with `and` and `or` in words, beside the one that every other attribute has. It is added by RmlUi's own way for a data view, whose headers it keeps with its sources, so a new RmlUi may ask for a change in `Rules.cpp`. [UI](ui.md#rules-in-a-document)
- **How a rule stands is the row's, by its `id`** (2027-01-02, J228), as RmlUi keeps a list's elements by place: held by the element, a member who leaves would pass being low on to the next, with a sound. Two rules of the same words about the same row are one. [UI](ui.md#rules-in-a-document)
- **On, a rule stays while either mark says so, and the least time holds both ways** (2027-01-02, J228). So marks written the wrong way round leave it on rather than have it turn each frame, and what flickers off is held as what flickers on is. [Making a HUD mod](hud-mods.md#rules-in-a-document)
- **An arc, a sweep and a place on a circle are functions in an expression** (2027-01-02, J228), and not elements of their own or passes: `health.share | arc(215, 325)`. So an author cuts any element, sets out any list and gives a sweep any colour, by the one
  language they have, where a made bar would be one look with a list of options. A picture fills by RmlUi's own `progress`, which needs no layer. [Making a HUD mod](hud-mods.md#bars-sweeps-and-arcs)
- **500 rules a document** (2027-01-02, J228, a best guess, open to change), a raid of forty with ten each and some over. Counted a document, so that one read again beside itself has room. [UI](ui.md#rules-in-a-document)
- **A handler may ask for the time and an input may not** (2027-01-01, J225). An input is inside the step, where a clock would make the world
  another on another machine, so the import traps there; a handler's time reaches the world only in a command, which is recorded. A
  timer several times overdue is heard once, or a long frame would be followed by a longer one. Every script hears `Script.Ready`, with no
  grant: `Screen.Ready` is only for one that has screens, and a timer has to be started by something.
  [Scripts](scripts.md#time-and-timers)
- **What a mod keeps for the player is the mod's, in a file beside the settings** (2027-01-01, J225). By the mod and not the script, so a mod may split
  or rename its scripts. One file for every mod, in the save's own encoding of keys. Turned down: `settings.yaml`, which a player edits by hand and
  sends to others, and which these bytes would fill; and a file a mod, whose name would have to be made safe for a path. Nothing of a mod that
  is gone is erased, since taking a mod out is often for an evening. It is written every five seconds at the most, as a durable
  write stops the frame it is in. [Scripts](scripts.md#what-a-mod-keeps-for-the-player)
- **A mod's key gives way to everything** (2027-01-01, J225). Its context is the lowest, a binding to an input that the game or another mod has is refused, and
  one that the game comes to have later is given up and kept, so an update of the game or a mod put back never costs the player a key of the
  game's. An action has no default, since any it came with would be another mod's too. Opaque contexts do not count, or the
  shell's own would leave a pad no button. Turned down: a context a mod, which stacks as many as there are mods for nothing. [UI](ui.md#keys-of-the-mods)
- **A find answers by pages, from an entity on** (2027-01-01, J225). The answer is in the script's own array and never longer than it, so the
  host makes no room in the script's memory for a world of any size; the order is the identifiers', which the snapshot has already. Turned down: an
  event for each thing with the component as it comes and goes, which a script that wants it once pays for all the time. [Scripts](scripts.md#reading-the-world)
- **A mod that serves others is called by the host, in the game's own shapes** (2027-01-01, J233). A call is a grant by the name of the mod and the function, and
  what it hands over is a type reflection knows, so the bindings, the console and `--describe` list it and one that does not fit is found as it loads. Turned down: plain
  bytes with a number, as in World of Warcraft's shared tables and libraries, where a mismatch is found by a player; shapes that a mod declares for itself, which would want a second
  reflection whose layouts no build checks, where `Script.Values` will do for what no type fits; and sharing memory, which would end what keeps one mod from another.
  [Scripts](scripts.md#mods-that-serve-other-mods)
- **A version is a name of its own** (2027-01-01, J233). `add@2` is offered beside `add`, and a caller asks for one of them; nothing picks a version for it, as its module was built against one shape. Turned down for now: an offer named without its mod, so that two libraries can
  answer it, which is on [a card](kanban/01-to-do/network-and-scripts/p6-ft-j242-an-offer-two-libraries-can-answer.md). [Scripts](scripts.md#mods-that-serve-other-mods)
- **What a library tells waits for the end of the frame, and its values are the documents' alone** (2027-01-01, J233). Told at once, an event would call into scripts at work, or round for ever; waiting, two
  that answer each other take a frame for each. Values go to documents and to no script, which has the event and the call for that. They are one model for all mods, `mods`, as `game` is, so what a mod publishes is
  every mod's to show whatever its areas say: turned down, a model a mod with what it may not see left out, as what is published is for anyone to show. [Scripts](scripts.md#what-a-library-tells-and-publishes)
- **A library runs on its own fuel, and its caller pays** (2027-01-01, J233). On the caller's alone, one with little left would have the library trap midway and lose what it keeps for every other
  mod; on its own alone, a mod would get more fuel by calling. So a caller may overdraw by one call at the most. The time limit is the caller's, as it is the caller that the host called.
  [Scripts](scripts.md#mods-that-serve-other-mods)
- **What a mod is held to holds for what it has others do** (2027-01-01, J233). The rule is that of the least allowed script of the chain at work, so a mod that may only look sends no command
  through a library. It ends with the call: to follow a library's own later doings back to who asked would need each value it keeps to carry its askers. [Scripts](scripts.md#mods-that-serve-other-mods)
- **A mod's console command has the mod's own name** (2027-01-01, J225), as it is what the player knows the mod by. One the program has already is never taken.
  [Scripts](scripts.md#keys-of-the-mods-own)

## Networking

- **The network seam is ENet over UDP, with a game's verifier and bearer tokens** (2026-11-20, the
  user's). ENet gives reliable-ordered and unreliable-sequenced channels, so one stack carries an
  idle game's requests and a real-time game's inputs and snapshots; TCP would serve only the first,
  TLS does not run over UDP, and yojimbo's connect tokens would shape the game's accounts. The
  engine runs the handshake and asks the game's verifier, checks tokens against digests, frames and
  bounds messages, and sends each session the newest snapshot at a bounded rate. libsodium is
  fetched and built static, through robinlinden's CMake build, since nixpkgs ships it shared only.
  [Networking](networking.md)
- **A pinned server key, ephemeral keys each side, and the credential sent after both** (2026-11-26,
  J01). The client pins the server's public key, so no certificate or authority is needed; the
  connection's keys mix the client's fresh key with the server's own and with the server's fresh
  one, so a server key stolen later opens no recorded connection. The hello, with its credential,
  goes after the server's fresh key and its proof, a round trip later than sealing it to the
  server's key alone would: a recorded hello replayed on a new connection does not open and cannot
  hold one of an actor's sessions, and no credential is sent to a server that has not shown it holds
  the pinned key now, which an offer of the pinned public key as a fresh one would otherwise get. Messages are sealed above ENet, whose headers stay plain: an attacker on the
  path can close a connection, as one can a TCP connection under TLS, but not read or forge a
  message. [Networking](networking.md)
- **A long message goes packed with zstd at level 1, inside the seal** (2026-12-06, J108). One
  engine kind, `Packed`, holds any message of 512 bytes or more that packing shortens, so short
  requests keep their wire and no flag byte is spent on them; the snapshot's step goes inside the
  frame. Level 1 because on Manifest's views it is within 2% of level 3 at 1.4 GB/s, where level 19
  saves 17% more at 2 MB/s. The receiver trusts no size it has not bounded: the frame's declared size
  is checked against the limit before anything is allocated. Both ends are one build, so nothing is
  negotiated at the handshake. Only the server packs: a client's packed message would let a few
  dozen bytes make the server expand and queue the limit's worth in each of a session's 256 places,
  so the server closes a session that sends one; and no secret is compressed beside text another
  chose. [Networking](networking.md#the-wire)
- **A snapshot is a zstd frame against the view the client last acknowledged** (2026-12-06, J109).
  zstd with the baseline's bytes as its prefix needs no diffing of a game's own and knows nothing of
  its views: on Manifest's it is 37 to 65 bytes a view where the whole packs to 8 to 13 KB. The
  client acknowledges each snapshot by its sequence on the unreliable channel; both ends keep four
  views, which, as the client receives in order, always holds the baseline the server names, and
  bounds the memory a session costs. Without an acknowledged baseline the view goes whole.
  [Networking](networking.md#snapshots)
- **Bounds by address: connections, and failed attempts in a window** (2026-12-09, J112, the
  user's). Only the handshake's refusals count, not admissions or a full server, so players
  reconnecting after a restart do not lock themselves out; a barred address is closed at once as
  `TooManyAttempts`, before it holds a waiting place. [Networking](networking.md#bounds)
- **Records of single things go beside the whole view, not in its place** (2026-12-28, J176). A slow
  game's view against an acknowledged one is a few dozen bytes, less than records of the same things, so
  a game keeps it and asks for records where things are many and urgent. The game lists all a session
  knows each time, so a thing forgotten is one not sent, never one sent by mistake. What is lost is known from
  the receipt alone, since the channel drops an update older than one delivered: there is no timer, and a lost
  record goes as it is by then. A rate's interval comes from how long a thing stays within what an eye or a
  sensor can tell of where the client carries it (`UnseenFor`), in place of measures of distance, size and
  speed across the view: the client carries the speed, and size does not put a thing out of place. A record
  longer than the budget is refused, not sent alone, which at every update would starve the rest. Rejected:
  records as differences, which would have the server keep each body for each session.
  [Networking](networking.md#records)

## Rendering

- **A far hill's shadow is a height over each square, made by lines on the CPU and multiplied into the sun's light** (2026-12-30, J136l, the numbers best guesses, open to change). A line away from the sun carries
  the highest shadow it has met, so a square costs the same at noon and at sunset, and all of 8 km is some 3 ms of one core, spread over 16 frames; it needs no pass that marches and
  no new program on a card. The heights are the cook's, in the terrain's index, since nothing on the CPU has the ground's once it is loaded. By their mean and not their highest: by the highest, a slope that leans across
  the sun's way shades itself. The map comes in before the rays and the cascades begin to fade, and says how far off its hill is, so near the camera it speaks only of hills no ray meets. What is drawn goes
  between the light by two whole maps, not between their heights, by which an edge hurries and then waits; each is made for where the sun will be, since a shadow 5 km long steps by 200 m for an eighth of a degree at sunset. Rejected: a march on the GPU, whose cost grows as the sun sinks; making it from the far models, which
  are simplified, skirted and come in one by one; handing each square to the next, which blurs a hill 200 m wide away within 5 km. No setting: it costs nothing where no hill shades another.
  [Rendering](rendering.md#shadows-of-far-hills)
- **Haze is a closed form asked for by whatever is seen through it, and one pass over the opaque surfaces** (2026-12-29, J134a). Its density falls off by
  height exponentially, which a straight way integrates exactly. What covers part of what is behind it adds that part of its haze, so no draw's order
  changes. It is in nits of its own, and the sun and the lamps add to that only with light shafts on. Rejected:
  haze in each surface's own shader, which the glossy reflections laid over them after would shine through; a grid, which the closed form has no need of.
  [Rendering](rendering.md#haze)
- **Light shafts are a grid of light over the view, and the haze stays a closed form** (2026-12-29, J134b, from Wronski's and Hillaire's papers). Both keep in the grid how much is let through as
  well, which would show the cells at every edge; here the grid holds the mean light alone. What is averaged over the frames is the share that is shadowed, not the
  light, so that a lamp that moves leaves no trail, which Hillaire's leaves open. History goes by where the haze's entity was, not by the world, for a room in a ship. Two rays a
  cell, with the lamp picked by its light, so the cost does not grow with the lamps. Rejected: shadow maps for lamps, which there are none of; marching from each pixel, which every pane and particle
  would pay again. [Rendering](rendering.md#light-shafts)
- **A haze says what it sends on, a lamp how much of its light the haze takes, and a haze may fill a box** (2026-12-29, J134b). `albedo` is 0 unless given, so a haze made before is what it was. The box is one, and
  the scene's haze still one: several, and soft edges, are fog placed by hand.
- **Fog placed by hand has its thickness in closed form too, and only its light in the grid** (2026-12-29, J134c). Its card proposed adding its density into the grid, which would show the cells at
  its edge and let up to a cell of it through a wall. A box and a ball integrate as the haze does, so all that is seen through one reads it to its own depth and there is none past its faces. Its edges are given
  face by face, since mist is soft above and sharp at the floor. The billows are waves, whose mean along a way is a formula, and not a texture of noise, which would have to be marched. With
  light shafts off a volume is still drawn, by its own colour. Rejected: sorting the volumes by distance, which jumps where two that cross change places (by 30 of 255 in the test's three balls). [Rendering](rendering.md#fog-placed-by-hand)
- **A lived-in room's haze is 0.01 a metre, and 0.02 is for a room where the beams are the point** (2026-12-29, the user's, from pictures of the lounge at 0.05, 0.02, 0.01 and 0.005: 0.05 "is quite a lot of fog
  for a room"; then "0.1 is the right amount for the lounge scene, though the 0.02 shows the rays better in general", where 0.1 is read as 0.01, there having been no picture at 0.1). [Rendering](rendering.md#haze)
- **A light may light the haze by up to sixteen times its light, the sun as a lamp** (2026-12-29, J134c, for the rays of 0.02 in the air of 0.01). The lounge at 0.01 with the sun's share at 2 has beams as bright as at 0.02
  (124 against 122 of 255), and its shade is that of 0.01 (24.7; at 0.02 28.1). A beam's light is the density times the share, so a room is made as clear as it should be and the share gives the beam back. 16 is a best guess.
- **The numbers of light shafts** (2026-12-29, J134b, best guesses, open to change): 160 × 90 × 64 cells for every day and 240 × 135 × 128 on the high level; 64 m; a sixteenth
  new each frame; 0.35 for how far forwards the light goes on; off unless asked for, as other costly effects are.
- **A body's air is over what stands in it by the same function, with half the samples** (2026-12-29, J134a; 4 is a best guess from measurements, open to change).
  The `planet` program goes on laying its own over itself, with its descriptor saying so, since its clouds and rings are in the same sum. A frame
  is looked at for anything in the air by the draws alone, so from orbit nothing is paid.
- **A second view is a camera that draws onto a screen, cheap unless told otherwise** (2026-12-29, J146). A material, a mirror and a panel
  already show screens, so a view needs no target of its own kind, and a view of a view shows the last picture for nothing. It goes by a rate
  on the presentation's clock and not by a count of frames, which would draw more the faster the machine; one of them a frame, since two in the
  same frame are a hitch; and only while its screen is seen. It is recorded inside the window's frame between full barriers. Rejected: one plan
  of all views' passes, which would change the window's barriers whenever a view came or went; structures of its own, a build a view for what
  is nearly always the same rooms. [Rendering](rendering.md#views)
- **Two halves of a window are two views, each with its own exposure, heard from the first's camera** (2026-12-29, J146). A player's eyes get
  used to what is before that player. But there is one pair of speakers, and a sound at two distances at once is neither, so sound is
  heard from the left half's camera, the first player's, and both players' engines from there. Rejected: each sound from the nearer
  camera, which would pan the second player's to where nothing is in the first's half; a second view drawn to a picture of its own and laid over a window
  drawn whole, which pays for half a window nobody sees. [Rendering](rendering.md#views)
- **A document shows a view by an image whose source is `screen:<name>`** (2026-12-29, J146). RmlUi lays an image out as any other, borders,
  scaling and all, and the game says which screen a name is, so a document knows no handle. The overlay samples the screen's own image.
  Rejected: an element of our own, which would do what `<img>` does; the same on a screen's documents, which could then show themselves
  and would read an image as it is drawn into. [UI](ui.md#a-view-in-a-document)
- **A screen in the world is one image, and a draw that shows it has a material block of its own**
  (2026-12-13, J122). A component on the entity says which screen a place shows, so one material serves
  every model that names it. One image is rewritten behind a barrier however many frames are in flight,
  since they go to one queue. Rejected: several images in turn, more memory and more elements for
  nothing one queue needs; the screen's element in the instance data, which every draw would carry; a
  brightness through `emissiveScale`, which is the whole mesh's. A model file's mesh that shows one has
  a single material, since a batch binds one. [Rendering](rendering.md#a-screen-in-the-world)
- **A skinned draw's posed vertices are its share of one buffer a frame, a position, a normal and a
  tangent each, at the model's vertex indices** (2026-11-29, J51). The deform pass writes, for every
  vertex of the draw's model, a `GpuDeformedVertex` (`render/FrameData.h`; 40 bytes since the tangent
  joined the first two): the position first, so an acceleration structure's build and refit ([J42](kanban/03-done/geometry-and-ray-tracing/p6-ft-j42-ray-tracing-foundation.md)) read it at `sizeof(GpuDeformedVertex)` as it is
  (`VK_FORMAT_R32G32B32_SFLOAT`), and the normal beside it, so hit shading
  ([J47](kanban/03-done/geometry-and-ray-tracing/p6-ft-j47-sharp-ray-traced-reflections.md)) and the raster fetch a vertex's two from one place. The indices are the
  model's, so its index buffer and stream table ([J64](kanban/03-done/content-and-mods/p2-ft-j64-texture-coordinate-sets-by-role.md)) serve the deformed vertices
  unchanged and nothing of the sets is copied. The buffer is bound as a storage buffer, so the
  smoke test's synchronisation validation sees the pass's write and the draws' reads, and there is
  one a frame in flight, grown after its slot's fence as the instance buffer is. Rejected: positions
  and normals as two streams, tighter for a refit, but a vertex stage would need the vertex count to
  find its normal and hit shading two fetches; a buffer for each instance, a descriptor or an address
  and a growth of its own each; one buffer shared by the frames in flight, half the memory, but a
  growth would rewrite the descriptor sets of frames still in flight; the deformed vertices
  bound as a vertex buffer, which needs a draw for each instance and serves neither J47 nor a mesh
  shader. Mesh shaders
  ([J40](kanban/03-done/geometry-and-ray-tracing/p2-ft-j40-gpu-culling-and-mesh-shader-drawing.md)) leave skinned draws on the indexed path.
  [Rendering](rendering.md#the-deform-pass)
- **A model file is a model for each mesh, drawn once for each node** (2026-11-29, J51). A file's
  geometry is a `Render::Model` for each glTF mesh a node draws (`Render::ModelSet`), and each
  mesh node of its rig is a draw of its own with its node's transform and its own skin, so every
  per-model path (levels of detail, materials and their roles, bounds, batching) works on a mesh
  unchanged, and two nodes drawing one mesh share its model. A draw is told from another across
  frames by its entity and the node's place in the rig. Rejected: one model holding every mesh as
  runs of primitives, which would have made each of those paths learn of meshes.
  [Rendering](rendering.md#models-and-textures)
- **The cooked GLB is compressed with `EXT_meshopt_compression`, and its levels and cook key are in
  its mesh's and default scene's extras** (2026-11-28, J37a). fastgltf 1.0.1, the pinned reader and
  writer, parses both meshopt extensions but writes only `EXT_meshopt_compression`
  (`src/exporter.cpp`, its buffer and buffer-view writers), and writes no extras for the asset or a
  primitive, where the plan put them. `KHR_meshopt_compression` adds the vertex codec's version 1 and
  a colour filter, a few percent smaller; patching fastgltf's exporter for it, or writing the GLB's
  JSON ourselves, was rejected for that. The vertex codec is version 0, the only one the `EXT`
  extension allows. A model with no scene is refused, as nothing would carry its key.
  [Rendering](rendering.md#the-cooked-model)
- **A model file is parsed once, in animation, and its model and rig are made from the parse**
  (2026-11-28, J27). The parse is `Geometry::GltfFile`, its loader registered in the module the rig's reader is in and
  render already depends on, so no module's dependencies widen; the resource manager makes the model
  and the rig from it as resources of their own (`Resource::DerivedLoader`), each keeping its own
  handle, references and reload, which the scene and the renderer hold apart. The parse is dropped
  once they have it rather than kept for a type asked for later, which reads the file again: keeping
  it would hold every model file in memory beside its rig and its GPU copy. Rejected: the bytes read
  once and handed to two parses, which parses twice; one resource holding the rig and the CPU
  geometry, which would move the geometry's reader out of render and keep it resident; and a
  `geometry` module now, which is [J37](kanban/00-epics/geometry-and-ray-tracing/p6-ep-j37-geometry-the-cook-and-levels-of-detail.md)'s.
  [Rendering](rendering.md#models-and-textures)
- **Programs are read again from their SPIR-V, whole, between frames** (2026-11-28). The engine
  takes no shader compiler for development alone (shaderc or glslang would be a dependency), so a
  developer rebuilds and the running program reads the SPIR-V the build wrote. A changed program's
  pipelines are built again together and swapped in, and the old ones destroyed after a wait on the
  device: a reload is a developer's edit, too rare for a queue retiring pipelines over the frames
  in flight to earn its code. Holders read a pipeline through the cache's slot (`PipelineRef`)
  rather than each fetching theirs again, which would have spread the reload into every pass, the
  materials, the overlay and the environment. A changed file is read only once two polls in a row
  find it the same, since glslc writes in place; then only its words, its magic number and a `main`
  for its stage are checked before a driver sees it, and spirv-val is not carried.
  [Rendering](rendering.md#programs-reloaded)
- **No frame waits for a pipeline: they are made on the pipeline cache's own threads, and a draw waits instead** (2026-12-28, J171). Rejected:
  `VK_EXT_pipeline_creation_cache_control`'s fail-if-it-must-compile on the frame, since even one that is in the cache has its shader modules made and
  hashed there, and a material asked for as its scene loads is made by then; and graphics pipeline libraries, which link in a frame at the price of a slower
  pipeline until a whole one is made, and of a second way to make each. The threads are the cache's own, as a frame waits on the worker pool. They are half as
  many as the pool's, a best guess, open to change. [Rendering](rendering.md#pipelines-made-off-the-frame)
- **Models and ray structures are submitted with the next frame, and nothing waits for them** (2026-12-29, J199), as textures were already. The compacted copy of a structure is made two frames later, by the count
  of frames and not once the device has the size, so that a run's frames hang on no card's speed. Rejected: a submission and a fence for each, which cost 0.7 ms a model where hundreds come at once.
  [Rendering](rendering.md#placing-models-and-ray-structures)
- **Textures are copied in by the frame's own commands, and loads are finished for 4 ms a frame** (2026-12-28, J174). Each texture had been submitted by itself and the
  queue waited for. Where that cost more than reading a texture did, each frame placed more than the one before, until one placed all there were. Both parts are needed: with a limit alone,
  a jump on a machine where a texture costs 1.5 ms took twice as long to be whole, and with no wait alone, one frame still placed 270. The limit is in time, as a loaded machine
  takes several times as long over a texture. Its 4 ms and the 24 MiB a frame copies at the most, some 1.8 ms of an RTX 5060 Ti, are best guesses, open to change. Rejected: a queue for transfers, whose
  images change hands between queues, for copies that take the graphics queue under 2 ms. [Rendering](rendering.md#placing-textures)
- **The driver's pipelines are kept in the user's cache directory** (2026-12-28, J171), not beside the logs in the state directory: they are made again where they
  are gone, which is what XDG has a cache for, and a backup leaves out. The driver has a cache of its own, which most players' runs would find, but not after it is cleared or
  full. [Rendering](rendering.md#pipelines-made-off-the-frame)
- **A material whose pipeline cannot be made falls back to its model's own** (2026-12-28, J171), as one with a missing texture or program does, and not to
  nothing: the same mistake by a mod looks the same whichever file it is in. [Rendering](rendering.md#pipelines-made-off-the-frame)
- **A draw's glow is scaled per instance** (2026-11-28, `Scene::MeshComponent::emissiveScale`). The
  scale multiplies the material's emissive parameter and travels in the instance buffer with the
  draw's transform, so a glow a game moves each frame makes no material, no model and no batch of
  its own. A material parameter set per draw was rejected: each value would be a block of its own,
  and its draws a batch apart; so was a model per value, as a shape's colour makes one today. It is
  a vec4, a tint with the scale, since the instance is padded to 16 bytes anyway; and authored,
  written only when it is not one, so a scene file without it reads and saves as before.
  [Rendering](rendering.md#a-draws-own-glow)
- **Every level of detail weighs its normals, by one weight, a tenth** (2026-12-29, J165, a best guess from measurements, open to change). By shape alone flat plates had their edges' light drawn out over them, at no error. A quarter is nearer
  the finest still, for 0.1 ms and half as many triangles again; a twentieth leaves plates shaded. Terrain had a half of its own, and is as good by a tenth. Rejected: a setting for each model, which none has needed; weighing texture coordinates,
  which slip no further than the shape; and the sloppy simplifier for a mesh that is stuck, whose error never counts the light: the permissive one takes its place, told where the textures' seams are.
  [Rendering](rendering.md#light-on-the-levels)
- **A meshlet's vertices in its page, as the GLB stores them** (2026-11-29, J39). A page holds each
  of its meshlets' vertices in every attribute of the primitive's, at the GLB's component types, so
  a streamed page is drawn without the GLB's streams resident and one fetch, by stream, serves both
  ([J64](kanban/03-done/content-and-mods/p2-ft-j64-texture-coordinate-sets-by-role.md)). Indices into the GLB's vertices alone were rejected: the streams would
  have to stay loaded whole, and they are the bulk of a model's memory, which [J43](kanban/00-epics/geometry-and-ray-tracing/p6-ep-j43-geometry-streaming.md)
  streams. The meshlet size, 128 vertices and 128 triangles, was chosen by the cooked meshlets'
  fill, 99% against 74 to 82% for the plan's other two, before a GPU drew them; J40 timed the
  three drawn and found none 15% faster, so it stands. [Rendering](rendering.md#the-meshlet-page-file)
- **Each meshlet's normal cone is cooked into its page file** (2026-11-30, the user's; J40). The cull
  pass leaves out a meshlet turned wholly away from the viewer by its cone, an axis and a cutoff
  from `meshopt_computeMeshletBounds`, four words a meshlet. Computing the cones at load was
  rejected: it decodes every page's positions on the I/O worker for what the cook can do once;
  so was culling without them, which draws the back of every closed model.
  [Rendering](rendering.md#the-meshlet-page-file)
- **Meshlets culled in the task stage and drawn by direct dispatch** (2026-11-30, J40). The task
  stage tests a workgroup's meshlets and hands on the kept ones in index order within it, then
  launches their mesh workgroups, which the API orders after their task workgroup's: the order the
  plan wanted from a prefix sum, with no compute pass, no visible list in memory and no draw by
  indirect count. The batch's draws are known on the CPU, so each is one `vkCmdDrawMeshTasksEXT`.
  Rejected: a compute cull writing a compacted list and indirect draws, which two-pass occlusion was
  thought to need for last frame's visible list and did not (J41, below). The
  meshlet check (J40d) reads back what the task stage kept. [Rendering](rendering.md#drawing-meshlets)
- **Occlusion culling keeps no list of what was visible** (2026-12-24, J41). The prepass's early phase
  draws what the last frame's depth pyramid does not hide, tested where that frame's camera saw it, and
  its late phase the rest that this frame's does not. A bit a meshlet of each instance, set as it was
  seen, was rejected: it needs an instance's place kept from frame to frame, and its bits thrown away as
  pages, levels and scenes change, where the last pyramid is right about none of that and need not be,
  as the late phase tests again all it hid. The opaque pass tests against this frame's pyramid too,
  rather than read back what the prepass drew. [Rendering](rendering.md#occlusion-culling)
- **Occlusion culling stays on, though it saves nothing yet** (2026-12-24, J41): the frame is up to 0.08 ms longer
  with it, since the prepass already spares the shading and the scenes measured are light in triangles. It is
  insurance for heavy interiors, within its budget, and is measured again with real content.
  [Measured](dense-geometry-and-ray-tracing.md#performance-budgets)
- **The depth pyramid is a buffer, reduced and read with plain loads** (2026-12-24, J41). A mip chain
  read through a sampler with a min reduction was the plan: its levels halve rounding down, so an odd
  row needs a wider footprint to stay conservative, an image does not keep its contents between frames
  in the pass list, and it needs `samplerFilterMinmax`. A buffer's levels round up and are exact, the
  one function that indexes them is checked on the CPU, and any device with the meshlet path has it.
  What four loads cost against one sample is not measured. [Rendering](rendering.md#occlusion-culling)
- **A hidden meshlet's pages stay wanted** (2026-12-24, J41). Leaving them out of the streaming feedback
  would free slots, but what comes out from behind something would be drawn coarser until its pages
  came, and the image would differ from the one with no occlusion culling.
  [Rendering](rendering.md#occlusion-culling)
- **A draw is culled whole on the CPU, its meshlets on the GPU** (2026-11-30, J40). The plan had the
  GPU cull instances too; the CPU already walks every draw to collect it and culls it in double
  precision against the horizon, which a float test far from the origin cannot match, so the GPU
  takes the meshlets within the draws that pass, and the CPU's tests stay one source for both paths.
  Meshlets are tested one by one rather than by each depth's tree, and the benchmark measures.
  [Rendering](rendering.md#culling-meshlets)
- **Streaming marks groups resident rather than walking the tree** (2026-11-30, J43a). The plan had
  the GPU walk each depth's tree and stop at resident nodes. Instead each group carries a flag:
  resident when its meshlets' pages are in the pool and every coarser group its simplified
  meshlets went into is resident too, so the resident groups are closed towards the root, as the
  groups a threshold refines are, and the one-by-one test stays whole with the flag in it. It is a
  word in the group table and a pass over the meshlets on the CPU when residency changes, where a
  walk would have replaced the task stage, its index order and the CPU reference. A walk may still
  pay for its speed, which [J41](kanban/03-done/geometry-and-ray-tracing/p6-ft-j41-occlusion-culling.md)'s measurement or [J72](kanban/03-done/runtime-and-platform/p2-ft-j72-the-cpu-frame.md) measures.
  [Rendering](rendering.md#culling-meshlets)
- **A model's indexed levels are runs from the start of its buffers, loaded a level a frame**
  (2026-11-30, J43c). Laid out coarsest first, the levels a model has loaded are its buffers' first
  bytes, so loading or giving up a level makes the three buffers again at the new length from the
  CPU copy, and no draw, offset or deform range changes; a buffer a level was the alternative, at
  the cost of binding and pushing a level's own addresses and of the deform pass's ranges. The
  model keeps the CPU copy of its levels (a shortcut until a scene's models show in the process's
  memory; its file's ranges would do). A level a frame, the fewest loaded first, brings every model
  near its want before any is finer, and a draw is never given a level that is not on the device,
  so none draws nothing.
- **A skinned draw deforms the level it is drawn at, and gives way to the budget farthest first**
  (2026-11-30, J43d). Its level's vertices are the first of its model's, so a draw deforms that run
  alone, and a coarser level is a shorter one: a draw gives way by deforming less, with no buffer
  of its own to remake. The deformed vertices are fixed share, so the finer levels give way to them,
  wanted or not; their room is what the rest of the fixed share leaves, not what the finer levels
  leave, so the two do not trade places frame by frame, and a buffer once grown keeps its room for
  the same reason. The farthest go fully to their coarsest before a nearer one goes coarser, then
  to rest in the same order: the simplest order that spends the loss where it shows least.
  [Rendering](rendering.md#the-geometry-budget)
- **Pinned pages take the slots of streamed ones, in use or not** (2026-11-30, J43e). A model's
  pinned pages are its coarsest cut, which the overflow order never drops, so streamed pages give
  way to them, the least recently used first, though the last frame drew them: that model draws
  coarser until its pages fit again, where the model arriving would otherwise draw indexed for as
  long as it lives. The evicted models' group tables are copied in at once, before the slots are
  written, since the frame recorded next draws with them. In the same way an upload first frees
  what a reload retired just before, once the device is idle, rather than finding the pool full of
  slots waiting out the frames in flight. Found by the smoke test's small budget: in pools of 7 and
  11 slots, three and two of the field's four rock models drew indexed after its reload.
  [Rendering](rendering.md#the-meshlet-page-pool)
- **Streaming reads a wanted group whole or not at all** (2026-11-30, J43b). A group's pages, with
  those of the coarser groups its residency waits on, are asked for only when the pool has room for
  all of them. Read page by page as room allowed, a pool too small for the view placed part of a
  group, which drew nothing finer, so its pages went unused and were evicted for the next read: on
  the 5060 Ti, in a window the compositor made larger than asked, the reading never ended, and with
  it the held clocks of a fixed-step run. Whole groups make each read add pages the cut uses, so the
  reading ends, with the view drawn coarser where the pool runs out. The feedback is a stamp of the
  frame in the model's own buffer, a word a page and a group, written without atomics and never
  cleared, and copied out at the frame's end, rather than an append buffer to reset and count.
  [Rendering](rendering.md#streaming-meshlets)
- **A model's sets are fetched by address through a table of streams, and a material's roles are
  resolved into its block** (2026-11-29, J64). A model has one buffer of its texture coordinate and
  colour sets: a table of sixteen entries, each a stream's offset from the table, stride, components,
  type and, for texture coordinates, its range, then the streams as the cooked GLB stores them. A
  draw pushes the table's device address and the vertex stage fetches the sets its material's block
  names, so the mesh shaders ([J40](kanban/03-done/geometry-and-ray-tracing/p2-ft-j40-gpu-culling-and-mesh-shader-drawing.md)) read a page's streams through the same entries
  at the page's address, and hit shading ([J47](kanban/03-done/geometry-and-ray-tracing/p6-ft-j47-sharp-ray-traced-reflections.md)) a geometry's table by its address,
  with one decoder for all three. A material's roles are matched to a model's on the CPU, once for
  each set of roles it is drawn on, and the sets written into its block, which hit shading reads as
  a draw does. Rejected: matching roles in the shader from a per-model table of role names, a lookup
  on every fetch; a descriptor per model's streams, which a table of addresses makes unneeded. The
  position, normal and skin stay in the fixed vertex until J40 pulls them, so this change leaves the
  depth and shadow passes as they were; buffer device addresses become a device requirement, as
  descriptor indexing is. A set's range is in the mesh's extras rather than in
  `KHR_texture_transform` on each material's texture, as `KHR_mesh_quantization` suggests: a range
  is the mesh's, the material library ([J65](kanban/03-done/content-and-mods/p2-ft-j65-the-material-library.md)) replaces the glTF's materials, and the
  engine is the cooked GLB's reader; another viewer shows a set outside [0, 1] squeezed into it.
  [Rendering](rendering.md#texture-coordinate-sets)
- **Texture coordinate sets by role, fetched by vertex pulling** (2026-11-27, the user's). A mesh
  carries up to eight sets, each named by a role in its asset's cook settings, and a material's slot
  reads a role; the shaders fetch only the sets a material reads, from per-mesh streams, on the
  indexed, mesh-shader and ray-traced paths alike. A fixed vertex with every set, or a variant per
  count of sets, was rejected. [Rendering](rendering.md#texture-coordinate-sets)
- **The material library holds the look** (2026-11-27, the user's). A glTF material's name binds the
  library material of that name, and the glTF's own material values are not read, so a shared
  material changes in one file. [The material library](rendering.md#the-material-library) Since J74b
  (2026-12-01) the normal map and the principled extensions are the exception, filled in where the
  file leaves them unset, into a per-model copy so the shared file stays one; and since J74's close
  (the user's, 2026-12-01) the core's base colour, metallic, roughness and emissive factors too, so a
  Blender-made material draws as authored with a file that only binds it. The core's textures
  (base colour, metallic-roughness, occlusion, emissive) stay the file's.
  [The principled parameters](rendering.md#the-principled-parameters)
- **The library is found by the cook, and its path carried in the material's extras** (2026-11-29,
  J65). The cook knows the source tree, so a name found twice or not at all is refused there, naming
  the model, rather than at draw time; the GLB carries the virtual path, so a mod can shadow the
  file, and the loader reads no directory. The cook first read only a material file's roles
  through yaml-cpp, since the material format's reader was render's, which the CPU-only cook does not
  link. Since 2026-12-10 (the DRY audit's D2) the format is geometry's (`geometry/Material.h`), and
  the cook reads a material file with `Geometry::ReadMaterial`, refusing what the material cache
  would; it still edits the file it writes in place through yaml-cpp, so a cooked material keeps the
  source's fields and their order, and its bytes. A transparent library material on a model's
  primitive draws in the transparent pass: since J70 (2026-11-29) a draw whose level has primitives
  of both passes is a batch in each, which replaced drawing the default there, logged. [The material
  library](rendering.md#the-material-library)
- **A program's optional parts are variants by specialisation constant** (2026-12-01, J74c). A
  descriptor lists its variants, a material's values choose the mask, and the mask is the stages'
  specialisation constant 0, one pipeline per mask in use, so a material pays only for the lobes it
  uses. A define variant per lobe was rejected: four lobes make sixteen SPIR-V files, build rules and
  descriptors, and their meshlet stages again. [Program variants](rendering.md#program-variants)
- **Multiple scattering is compensated on every material** (2026-12-01, J74c). Single-scattering GGX
  loses up to about 60% of a white metal's light at roughness 1; Turquin's scale gives it back, as
  Blender's default multiscatter GGX does, so a material drawn here matches the one authored there.
  [The principled lobes](rendering.md#the-principled-lobes)
- **The Blender add-on converts anisotropy and absorption to glTF's meaning** (2026-12-01, J74's
  close, the user's). Blender's Anisotropic stretches the roughness along the tangent and narrows it
  across (Cycles' aspect, sqrt(1 - 0.9a)), glTF's strength only stretches it along, and a Volume
  Absorption lets through exp(-(1 - c)ρd) where glTF's attenuation lets through c^(d/D); Blender's
  exporter copies both across, so a ball authored in Blender drew 20.8 and 48.3 levels of 255 off
  Cycles'. The add-on, renamed `jettison_gltf_export` for its wider work, writes the roughness and
  strength of the equal glTF lobe and the colour exp(-(1 - c)) at the exporter's distance 1/ρ, so the
  engine keeps glTF's lobes and the glTF means what Blender draws; following Blender's meanings in
  the engine instead was rejected, as other glTF content would then draw wrong. glTF has one roughness
  for reflection and transmission and Cycles keeps the plain one for transmission, so a material with
  both is exported with its transmission sharper (roughness 0.5 at Anisotropic 0.8 transmits at about
  0.364); the add-on warns of it, and a transmission roughness of the engine's own was rejected
  (2026-12-02, the user's, from J74's cross-review) while anisotropic glass is rare. [Authoring in
  Blender](characters.md#authoring-in-blender)
- **The principled BSDF is compared with Cycles** (2026-12-01, J74g). The reference for the
  Blender-made material balls is Blender's own render of them, Cycles on the CPU at a fixed seed and
  1024 samples: the Principled BSDF as Blender defines it, the same on any machine, with no GPU. EEVEE
  renders headless here too, but needs a GPU and is itself a real-time approximation of the node (its
  sheen, subsurface and refraction); Khronos' glTF Sample Viewer would be a new dependency, a browser,
  and draws glTF's lobes rather than what the user authored. Cycles is held to what the engine draws:
  the direct light alone (no diffuse or glossy bounce, the glass's own bounces kept), the world's
  background at strength 0 (Blender 5's world draws through its nodes, whose grey of 0.05 otherwise
  lights everything), the glowing ball lighting nothing else, the glass casting no shadow, and the
  engine's tonemap, Khronos PBR Neutral, as the view transform. The tolerance, 6 levels of 255 on a
  ball's mean colour in every channel, is measured: the lobes agree within 2.3 once the add-on
  converts Blender's anisotropy and absorption. [The comparison with
  Blender](rendering.md#the-comparison-with-blender)
- **Sheen is Charlie, and the bench excepts it; subsurface has no ball** (2026-12-01, J74's close, the
  user's). Blender's sheen is a microfiber model (Zeltner, Burley and Chiang, 2022) and glTF's is
  Charlie (Estevez and Kulla); the engine keeps glTF's, and the sheen ball is allowed 12 levels by name
  in `compare-principled.py` at the 11.4 measured, rather than the shared tolerance being widened.
  The subsurface ball was taken off: on a ball of 0.5 m, Cycles' random walk came 7.5 levels darker
  than a Lambertian of its colour, which pre-integrated skin is at that curvature, and skin is for
  faces, which the `skin` and face views draw. [The comparison with
  Blender](rendering.md#the-comparison-with-blender)
- **Wrinkles are a variant of `mesh`, weighed by instance** (2026-12-01, J52b). The skin program
  the plan named is J58's, so the wrinkles are a specialisation-constant variant of `mesh`, which
  J58 can take over. Their weights ride in the frame's skin palette by instance, never in the
  material, and deformed draws are instanced like any other, each instance reading its own pose, so
  faces of one material posed apart are one draw. The block's slots went from 16 to 32
  (`kMaterialTextureSlots`) for the variant's seven, `mesh` having filled all sixteen; a mask's
  four regions crease one map, as MetaHuman's masks are a map's (since J81g a mask may be read by
  several maps, below). [Wrinkle maps](characters.md#wrinkle-maps)
- **A MetaHuman's animated maps on the wrinkle scheme, not a scheme of their own** (2026-12-03, J81g).
  Its three wrinkle maps, three blood-flow colour maps and ten masks draw through `mesh`'s wrinkles
  variant, changed as little as draws them: a mask may be read by several maps, each with its own four
  regions (the lips' mask is read by maps 1 and 3 with different weights), which keeps the masks at
  ten and the block's slots at 32 where a mask a map would take eleven; up to 48 regions, in three
  palette matrices a wrinkled draw; the maps whole, faded in over the base's rather than added, as
  MetaHuman's are, the same for the generated face, whose base has no normal map; and a colour map a
  map, weighed by its normal map's regions, since Betty's DNA gives each of the 41 colour outputs its
  normal output's conditions. Unreal's order of blending where two maps overlap is not knowable
  without its source; the engine's sum is the same in any order. The head's regions are listed by the
  import script, from the masks' channels read on Betty's (each family in its names' order), not
  guessed by the cook. [Wrinkle maps](characters.md#wrinkle-maps)
- **Skin is a variant of `mesh`, its curvature from screen-space derivatives** (2026-12-01, J58a).
  Pre-integrated skin is `mesh`'s `skin` variant, a lobe as the principled BSDF's are, rather than a
  program of its own, so a face's material takes the wrinkles, the normal map and the lobes with it
  and nothing is copied. The curvature is the vertex normal's change over the surface's across the
  pixel, not cooked per vertex as the plan had it: cooked curvature is the rest pose's, which a face's
  shapes and joints bend away from, and storing it would have grown the cooked vertex, its meshlet
  stream, the deformed vertex and the cook's format for one program's input. The derivative steps
  from triangle to triangle on a coarse mesh, which faces are not. The lookup table is integrated on
  the device when the renderer starts, as the split sum's is, rather than written at build time: one
  GLSL source makes the table and runs in `BrdfTests`. [Skin](rendering.md#skin)
- **Blender's subsurface reaches the cook as custom properties** (2026-12-01, J74e). Blender's glTF
  exporter writes none of the Principled BSDF's subsurface, so the material's custom properties carry
  its weight, radius and scale into the glTF's extras, and the cook makes them skin's parameter. Reading
  `KHR_materials_diffuse_transmission` with `_volume_scatter` was not built, since nothing the user
  authors writes them; an exporter hook that copied the sockets followed as J74f, the same day, so
  they are not typed. [The principled parameters](rendering.md#the-principled-parameters)
- **The eye is a variant of `mesh`, and a program takes up to 32 parameters** (2026-12-01, J58b). As
  the wrinkles and the skin are, so an eyeball's material takes the specular lobe at the cornea's IOR,
  the skin on its sclera and the normal map with it, and nothing is copied. `mesh` had filled its
  sixteen parameters, and `kMaxMaterialParameters` limits a descriptor, not a layout (a block holds
  its program's own parameters alone), so it went to 32 and no material moved. A program of its own
  was rejected: a second `mesh.frag` with its lobes, variants and meshlet stage, for two parameters.
  [Eyes](rendering.md#eyes)
- **The iris is read through the cornea by parallax** (2026-12-01, J58b). The view, refracted at the
  cornea's IOR, is followed down the cornea's height above the iris to a plane parallel to the
  surface, and the iris read that far along it, the height a dome from the material's value at the
  iris's centre to nothing at its rim. An iris placed as a plane across the eye's axis, the ray met
  there, was rejected: the fragment stage has neither the object's axis nor its space, and MetaHuman's
  eyeball paints the iris flat over its texture coordinates, as this reads it. The plane is the
  surface's, not the axis's, so the error is greatest where the cornea tilts most, at the rim, where
  the height comes to nothing. MetaHuman's map of the iris's depth can take the dome's place as a slot
  if J76 shows the dome falls short. [Eyes](rendering.md#eyes)
- **Manifest defines the art standards** (2026-11-27, the user's). Names, layout, scale and
  authoring rules are Manifest's [art standards](../../manifest/docs/art-standards.md); the engine
  supports the workflow and its test content follows them. [Roadmap J64 to
  J67](kanban/README.md#groups)
- **Bindless textures, with descriptor indexing required** (2026-11-27, the user's). Every material
  texture is in one descriptor array, indexed by slot from the material buffer, so a program's slot
  count is not the descriptor layout's. Device choice refuses a device without descriptor indexing:
  of those today's 1.3 check accepts, that leaves out Intel's Broadwell on `hasvk`, and NVIDIA's own
  driver is unchecked ([devices](dense-geometry-and-ray-tracing.md#devices)); those limits are
  accepted. Raising the fixed slot count to sixteen, past the per-stage sampler minimum, was
  rejected. [J68](kanban/03-done/geometry-and-ray-tracing/p2-ft-j68-bindless-textures.md)
- **Clustered forward rendering** (2026-11-10). Lights are assigned to view-space clusters in
  compute, and every surface is shaded once in its own material program. There is no G-buffer:
  ambient occlusion reads the depth prepass's depth and normals instead. [Rendering](rendering.md)
- **The cluster grid is 32 × 18 × 48** (2026-11-11), with the index list at 32 entries a cluster on
  average. Against 265 lights, the opaque pass fell from 0.43 ms at 16 × 9 × 24 to 0.34 ms on an RTX
  5060 Ti, with the assignment no dearer. [Rendering](rendering.md)
- **The depth prepass runs every frame, with no option** (the user's, 2026-12-06). Kept and off on
  2026-11-11, when it cost more than it saved (3.4 ms for 0.5 ms saved on lavapipe), because the
  opaque pass wrote depth past its fade's discard and so tested only after shading. Drawn instead
  where the prepass laid the depth, tested for equal with no discard, the opaque pass shades each
  pixel once, and the prepass pays for itself: 2.26 to 2.04 ms in the meshlet benchmark and 3.13 to
  2.03 ms for Betty's face on the 5060 Ti. [Rendering](rendering.md#the-depth-prepass)
- **A CPU device gets RGBA8 textures, not BC7** (2026-11-11). Lavapipe decodes BC7 in software at
  every fetch: an opaque pass took 469 ms with BC7 against 23 ms with RGBA8 at 640 × 480.
  Transcoding to BC7 is tested without a device, and uploading it on hardware.
  [Rendering](rendering.md)
- **A CPU device filters without anisotropy** (2026-11-12). A CPU takes each anisotropic tap in
  software: at 16x through the triplanar program's nine fetches a pixel, an opaque pass on lavapipe
  took 59 ms against 22 ms without. Hardware filters at 16x. [Rendering](rendering.md)
- **Screen-space reflections stay out** (2026-11-11). They would need each pixel's roughness,
  metalness and a colour of the scene to march through, most of the G-buffer clustered forward does
  without. Where a reflected ray leaves the screen they fall back to the environment cube, a seam
  plain to see against a dark environment. [Rendering](rendering.md)
- **A draw under a pixel across is not drawn** (2026-11-12, `Render::TooSmallToSee`). It draws
  nothing a viewer could tell from its absence, and each triangle left out is a block of shading
  saved on lavapipe. How a draw's breadth is measured, and what is exempt, is in [collecting and
  culling](rendering.md#collecting-and-culling). [Rendering](rendering.md)
- **The GPU drawn with is the one with the monitor** (2026-11-12). A card kept for compute with no
  monitor still says it can present on Wayland, through the compositor's copy across the bus. So a
  device is ruled out for what it cannot do, each reason logged, and of the rest the one whose DRM
  card has a connected connector is chosen, then by type, then in Vulkan's order; `--gpu` overrides
  it. [Rendering](rendering.md)
- **A run with no display draws offscreen, on GLFW's null platform** (2026-11-20). NVIDIA's driver
  cannot present to Xvfb and has no headless surface, and tests must not put windows on the desktop,
  so the frame is drawn into the renderer's own images with no surface. The swapchain stays for
  every run with a display, and one reference view holds the offscreen frame to the swapchain's byte
  for byte. [Rendering](rendering.md)
- **Ray tracing comes in, on ray queries, with Mega Geometry where NVIDIA offers it** (2026-11-25, the
  user's). The sun's and opted-in local lights' shadows, ambient occlusion and reflections are traced
  by `VK_KHR_ray_query` inside the forward pass, on plain KHR acceleration structures, which every
  vendor and lavapipe run. `VK_NV_cluster_acceleration_structure` is an optional accelerator behind
  the device's capability table: no cross-vendor equivalent exists on Vulkan, and AMD's
  `VK_AMDX_dense_geometry_format` is a compressed input for future hardware. It replaces the scope's
  "not worth its cost", since Manifest's art now asks for dense kits and reflections. [Dense geometry and ray tracing](dense-geometry-and-ray-tracing.md)
- **The acceleration structures are built only in a frame that something traces in** (2026-12-24, J42).
  Until an effect traces, that is the rays debug view and the ray check, so every other frame's passes,
  memory and image are what they were. The passes are declared where the path is on and left out of the
  other frames' plans, as the opaque copy is. [Rendering](rendering.md#ray-tracing)
- **What rays need is a descriptor set of its own, set 2** (2026-12-24, J42), so the frame's set and every
  program that does not trace are the same on a device without the path. A hit's vertices are read by
  buffer address and its textures through the one table. [Rendering](rendering.md#ray-tracing)
- **The structures are held to the raster, pixel by pixel** (2026-12-24, J42): the ray check compares what
  a ray hits with the prepass's object ID and depth, in the smoke test, where the two draw the same
  triangles. Comparing pictures alone would pass a figure a frame behind its pose.
  [Rendering](rendering.md#ray-tracing)
- **A deformed draw's structure is refitted for as long as its level holds** (2026-12-24, J42), with no
  rebuild on a timer: a refit keeps the tree of the pose it was built in, which a pose far from it
  traces slower, never wrongly. A rebuild every so often is for when an effect's time shows it.
  [Rendering](rendering.md#ray-tracing)
- **The rays' instances are written whole every frame, by the worker pool** (2026-12-24, J42). Render space moves
  with the camera, so writing only those that changed would save nothing in a frame whose camera moves. Most of
  the time was not the writing but sorting them by distance for a budget they all fitted, so they are sorted only
  when some are left out. [Rendering](rendering.md#ray-tracing)
- **The sun's shadows by rays are a path of their own, on where the ray-tracing path is, but not on a CPU
  device** (2026-12-24, J44), `--ray-shadows` and `--no-ray-shadows` either way: lavapipe's rays are slow, and
  its reference views hold the cascades, with a few forced to rays, so both stay drawn.
  [Rendering](rendering.md#sun-shadows-by-rays)
- **A ray looks into what is cut out, and only that comes to the query's loop** (2026-12-25, J59c), by the cascades'
  threshold, at the level whose texels are as broad as the ray. Ambient occlusion does not look, and
  takes a share of each. A ray stops at the sixty-fifth it meets: a best guess, since hair is dozens of cards deep. A
  light's goes on through soft coverage, less the share each strand stops: one hard yes or no a pixel left black and
  red specks along the hairline.
  [Rendering](rendering.md#rays-through-cut-outs)
- **Rays towards a light from hair and skin are twice as broad as the close map's texel** (2026-12-25, J59c), 1.6 mm. As
  fine as a close-up's pixel they passed between Betty's strands, and her hair was a sixth brighter than by the map it was
  matched to Unreal's with; and a strand's shadow on skin was a row of steps.
  [Rendering](rendering.md#rays-through-cut-outs)
- **The sun on hair and skin is the close map's where it reaches, with rays on too** (2026-12-25, J59c). Hair's depth and
  the light between strands by rays nearly doubled the opaque pass close up on Betty, and looked harder than the map she
  was matched to Unreal with. The map is drawn in such a frame alone, and no cascade with it.
  [Rendering](rendering.md#close-map-with-rays)
- **A lit program's rays are traced at one place, and a material that never mirrors is built without the
  reflections** (2026-12-25, J59c). The program's size cost Betty's close-up 1.6 ms where hardly a ray was traced, in
  every surface it drew. The trace and its cut-outs were inlined up to a dozen times, 297 KB for a plain surface
  against 51 now, by the driver's count; its raster program is 90. Marking the functions not to be inlined made it
  larger. Skin loses the scene's reflection, which only very smooth skin had; an eye keeps it.
  [Rendering](rendering.md#reflections-by-rays)
- **What is cut out is baked into opacity micromaps by the cook, four states each** (2026-12-25, J59c). They take a third off the
  opaque pass by a lamp close to Betty's hair, and the shader's own look stays for what they leave undecided and for
  devices without them. Undecided is one state, not leaning either way: taken as they lean, ambient occlusion was further from
  looking into every card than its share of one in eight is. Looking into the undecided there is all but exact, and cost
  0.36 ms more close by the lamp, for nothing that shows in the sun. Whole-only rays go by an instance's mask, since a
  micromap makes a cut-out opaque to the ray's flags. [Rendering](rendering.md#opacity-micromaps)
- **Skin under strands has the share of its one ray that they let through** (2026-12-25, J59c). The ray lifted over a
  solid caster's edge clears hair that lies on the skin, so each strand's shadow kept all of its red and no other
  colour. Two rays about the point in its place showed grain close up. [Rendering](rendering.md#rays-through-cut-outs)
- **Hair finer than a pixel is blended, not dithered** (2026-12-25, J59c, the user's: a strand must not become dashes). A
  dither over 4x MSAA's quarters drew a loose strand as dots, and a cut at a half under temporal anti-aliasing as
  dashes. What is all but whole keeps its depth; only the fringe is drawn again, over it.
  [Rendering](rendering.md#alpha-tested-materials)
- **What is cut out hard is not dithered under temporal anti-aliasing** (2026-12-26, J59d). Cut at the cutoff it is nearer
  the truth than under MSAA at every distance measured, and a dither over the edge would make it worse. Far off both
  lose it; a dither for that waits for a game that needs it ([its
  design](kanban/03-done/characters/p6-ft-j59d-the-alpha-dither-with-j49.md)).
  [Rendering](rendering.md#alpha-tested-materials)
- **Hair has two qualities, everyday and cinematic** (2026-12-25, J59c, the user's: "being able to switch on expensive
  looking hair for close up cinematics would be valuable, then have lower cost hair the rest of the time"; the look of
  both accepted that day). One number in the frame that the same programs read, so a shot switches from one frame to the
  next with nothing to load; two programs drew no faster. Everyday's cuts are those that paid by the clock
  ([every step](kanban/03-done/characters/p6-ft-j59c-alpha-tested-geometry-for-ray-queries.md#everyday-hair-step-by-step));
  one ray shared by a quad of pixels, which should have cost a quarter, cost 2.2 ms more, by the lighting it kept helper pixels
  at. [Rendering](rendering.md#two-qualities-of-hair)
- **An everyday strand lies as deep in hair as what its one ray met lies off** (2026-12-25, J59c). Taken for one fibre
  deep it glowed, in fair hair, beside the solid hair about it, as dots; at any one depth the hair was too light or too
  dark. It costs nothing, the ray being there. [Rendering](rendering.md#two-qualities-of-hair)
- **Blended strands fade out as a pixel grows from 3.5 to 5 mm broad on them** (2026-12-25, J59c), the prepass laying more
  of the hair as they do. Left out whole, the hair shrank from her brow and ears. Fitted to Betty's hair alone: two
  constants (`kFringeFades`, `kFringeEnds`) to look at again with the next character's.
  [Rendering](rendering.md#two-qualities-of-hair)
- **A shadow ray tests bodies as spheres, from a list of its own** (2026-12-24, J44). Nothing else casts a
  planet's or a moon's shadow on a ship but the cascades: the frame's body list, which the air and the
  rings read, leaves out a body with neither. [Rendering](rendering.md#sun-shadows-by-rays)
- **A shadow ray starts off the surface by what its triangles were measured to stray, not by the level's error**
  (2026-12-24, J44). The simplifier's error understates the distance two or three times, up to eight, and a ray
  started by it left patches of skin in their own shadow; the cook measures each level's `stray` as it does an
  authored level's error, and levels are chosen by the error as before. The start is also lifted to the smooth
  surface the normals describe (Hanika, "Hacking the Shadow Terminator", *Ray Tracing Gems II*, 2021), by
  one interpolated number rather than the triangle's corners, which would need another device feature, and
  only where the sun is low over the triangle: elsewhere it moves nothing but the shadows cast on it, and
  scalloped the hull's shadow on the station's flat panels. [Rendering](rendering.md#sun-shadows-by-rays)
- **Rays are traced against the coarsest level within a ten-thousandth of the mesh's extent**
  (2026-12-24, J44), where J42 had one percent for want of anything traced. A hard shadow shows the
  level's outline, and grazing light stretches its error: at a percent an eyelid's shadow was a polygon,
  the hab's hull shadowed out of place, and light leaked over a ridge onto the asteroid's dark side. A half,
  a quarter and an eighth of a percent left the hab as it was, and the eyelid a polygon still at an eighth;
  a ten-thousandth is the coarsest of nine values at which neither shows from the benches' closest views at
  1080p. The finest level costs the station kit three times the memory and shows little better. It is a share of
  the extent, not of the distance, so a large model seen from close by may want a finer one of its own.
  [Rendering](rendering.md#the-cooked-model)
- **Shadows by rays reach 2 km, and so do their casters** (2026-12-24, J44), the ray-tracing range, where the
  cascades reach 400 m with casters from any distance sunwards. An instance the geometry budget leaves out casts
  none, as the overflow order says. [Rendering](rendering.md#sun-shadows-by-rays)
- **A pixel traces at most four local lights' shadows, the nearest, and the rest light it unshadowed**
  (2026-12-24, J45). Four stay now that they are [measured](dense-geometry-and-ray-tracing.md#performance-budgets): with
  twelve lights casting they cost less than half their budget. Leaving the rest out would darken a place as lights
  are added to it. The choice is by the vertices' normal and the distance, with a
  margin before a later light displaces an earlier one, so neither the camera nor rounding moves it.
  [Rendering](rendering.md#local-shadows-by-rays)
- **A local light's ray ends 0.25 m short of it, and a wider housing has its light outside it** (2026-12-24,
  J45). A distance of each light's own would be a field to author for every lamp, for what placing the light
  already does; a mark on the housing would need its instance masked for one light and not the others.
  [Rendering](rendering.md#local-shadows-by-rays)
- **Local lights' shadows have the sun's path and setting, `rayShadows`, and no fallback** (2026-12-24, J45).
  A light that asks is lit unshadowed where nothing traces, and the log says so; shadow maps for them
  stay in [J27](kanban/01-to-do/rendering/p4-ft-j27-rendering-not-yet-placed.md). [Rendering](rendering.md#local-shadows-by-rays)
- **A pane's colour is found by the shadow's own ray, in its candidate loop** (2026-12-30, J209). Tried apart, at 2560x1440 through 0, 1, 2, 4 and 8 textured
  panes: 1.31, 1.54, 1.74, 2.16 and 3.00 ms on the RTX 5070 Ti, and an any-hit shader 1.31, 1.50, 1.67, 2.06 and 2.84 ms; on the 5060 Ti 2.55 to 5.73 ms and 2.55 to
  5.44. An any-hit shader cannot be called from a fragment shader, so it would want a pass, a pipeline and a binding table of its own for 2 to 5%.
  [Rendering](rendering.md#coloured-shadows)
- **A pane lets by what a camera behind it would see of the lamp** (2026-12-30, J209), so what is drawn and what it throws agree, and there is nothing to author.
  [Rendering](rendering.md#coloured-shadows)
- **A plain pane is told by its geometry's record before anything else of the hit is read, and the sun's tint is in its colours before a lamp's ray is traced**
  (2026-12-31, J209). On the RTX 5070 Ti at 2560x1440 the first takes 0.03 ms off a frame at the lounge's window, by trees built alike on the base before this one, and the
  second 0.06 in the lounge and 0.07 at the window: held, the tint took registers across every ray that followed. Not taken: the tint in the instance itself, with no
  record read, for 0.03 to 0.05 ms more by a trial that drew it wrong; it would want eight bits a channel in place of ten, and a way for panes of two colours in one structure.
  [Rendering](rendering.md#coloured-shadows)
- **A sheet of glass is a whole pane, both of its surfaces** (2026-12-31, J209). A window was a slab 2 cm thick, so each of its pixels was shaded, and its
  mirrored ray traced and lit, twice for two mirrors that far apart: half of all the glass cost (at the lounge's window at 2560x1440, 7.54 ms a frame to 5.62 on
  the RTX 5070 Ti and 14.31 to 10.63 on the 5060 Ti, the machine busy). One face told to stand for both by a parameter would have
  kept slabs and been one more thing to know. A closed thing of glass is two panes to look through, which a jar is. The cook does not warn of a slab: it would have to
  tell one from a jar. [Transparency](rendering-effects.md#transparency)
- **A tile of soft shadow says how far it has changed and not which way** (2026-12-31, J209). A window bar's shadow that moved was a string of beads: its two sides fell in two tiles, and between
  those their signs cancelled, so the history was kept. The worst of the four tiles about a pixel in place of their mean mends it too, but takes the history from still shadows. [Soft shadows](rendering.md#soft-shadows)
- **Light past a bar between two panes keeps the colour of the way to the sun's middle, or none** (2026-12-31, J209). Rays to the sun's rim have it right, for 2.9 ms in the lounge on the RTX 5070 Ti and 0.49 with
  soft shadows off, by the code alone; without them it is a few pixels nobody sees. [Coloured shadows](rendering.md#coloured-shadows)
- **The split blend stays 0.8** (2026-12-31, J209). 0.9 is better in rooms and a little worse out of doors, and moves nearly every sunlit view drawn by maps. [Sun shadows](rendering.md#sun-shadows)
- **Bounced light takes a pane's colour, and light shafts and mirrors do not** (2026-12-31, J209). The probes' rays hold a room for many frames, so theirs costs a frame
  at rest nothing, and white light about a room behind red glass is seen. The shafts keep one number for the sun and would want three. [Rendering](rendering.md#coloured-shadows)
- **Skin takes one ray a local light** (2026-12-24, J45), where the sun takes up to three, so the bound on lights
  is a bound on rays; its shadows' edges are not coloured by it. [Rendering](rendering.md#local-shadows-by-rays)
- **Ambient occlusion by rays has a path and a setting of its own, `rayOcclusion`** (2026-12-24, J46), on where
  the ray-tracing path is and off on a CPU device. It costs a pass of its own, so a player gives it up without the
  shadows. [Ambient occlusion by rays](rendering-effects.md#ambient-occlusion-by-rays)
- **Its rays are the samples' length and are fitted to the samples' darkness** (2026-12-24, J46), so a scene tuned
  by one looks as it did by the other where both see the same things. The plain cosine-weighted answer, or a fall-off
  by the third power, is lighter or out by twice as much. [Ambient occlusion by rays](rendering-effects.md#ambient-occlusion-by-rays)
- **Four rays a pixel, the same ones every frame** (2026-12-24, J46). They stay, and the pass's budget on the
  RTX 5060 Ti becomes 1.1 ms in place of 0.75: it takes 1.03 ms in the interior and 0.93 with the eye close up, and at most
  0.36 in the other scenes. The interior's whole frame is still under 3 ms, of which the sun's shadows by rays would
  spare the cascades' 0.22, and the eye's is 3.8, 3.1 by the samples
  ([measured](kanban/03-done/geometry-and-ray-tracing/p6-ft-j46-ray-traced-ambient-occlusion.md#as-built)). Directions
  that change by the frame would crawl until something accumulates them
  ([J49](kanban/00-epics/geometry-and-ray-tracing/p6-ep-j49-temporal-foundation-glossy-reflections.md)). [Ambient occlusion by rays](rendering-effects.md#ambient-occlusion-by-rays)
- **Everyday, ambient occlusion is found for one pixel in four and spread by the plane of each pixel's surface** (2026-12-30, J25), fine for every pixel with `render.fineOcclusion`: 0.18 to 0.52 ms at 2560 x 1440 on the RTX 5070 Ti where it was 0.44 to 1.65. Rejected: the same pixel of
  every four, by which a seam came out as dashes; weighing by depth alone, which lights the gaps between boards. Keeping it from frame to frame was not tried: it risks trailing behind what moves, and half
  the size saved most of it. [Two levels](rendering-effects.md#two-levels-of-ambient-occlusion)
- **Every other occlusion ray passes an everyday plant by, and the rest count it twice** (2026-12-30, J205), and its own
  pixels take the screen's samples: with rays alone five pot plants took 1.4 ms over the whole view at 2560 x 1440 on the
  5060 Ti, and so they take nothing, the view's mean brightness within 0.1%. Rejected: passed by for all, which was 0.3 ms
  less and had the view 5% lighter, the pot's earth most. The full level, `render.plants` at `high`, meets them all, as
  before. [Ambient occlusion by rays](rendering-effects.md#ambient-occlusion-by-rays)
- **An everyday leaf takes the laid light by probes, and its back is as bright as its front** (2026-12-30, J205): 0.2 ms less close
  up than reading them itself, and the view's mean brightness within 0.4%. Rejected: the back's light from how the laid light
  leans, which was no nearer and reads it twice. [Light through a leaf](rendering.md#light-through-a-leaf)
- **Pot plants keep one set of triangles at both levels** (2026-12-30, J205): half as many saved some 0.2 ms, and
  a coarser level would show as the camera came up. [Pot plants](rendering.md#pot-plants)
- **An occlusion ray is stopped by back faces too** (2026-12-24, J46). It starts off its surface, and where another
  stands on that surface it starts inside it; passing out through the back left a ring of light round every
  figure's feet. [Ambient occlusion by rays](rendering-effects.md#ambient-occlusion-by-rays)
- **Bodies do not occlude by rays** (2026-12-24, J46). The mesh drawn is not the sphere that shadow rays test, and
  to rays of 2 m the difference counts. [Ambient occlusion by rays](rendering-effects.md#ambient-occlusion-by-rays)
- **Reflections by rays are traced by the shadows' programs, with a switch of their own** (2026-12-24, J47).
  A path beside `rayShadows` would need every lit program built once more, for a player who wants mirrors and not
  shadows.
  [Reflections by rays](rendering.md#reflections-by-rays)
- **The cut-off is a material's, 0.3 by default, eased from half of it** (2026-12-24, J47). A sharp ray stands for a
  lobe about as wide as its alpha: at 0.15 that is a degree or so, and at 0.3 five, where a sharp image is plainly
  wrong and the cube's blur is not. [Reflections by rays](rendering.md#reflections-by-rays)
- **Each lobe that is smooth enough traces, so a coated smooth surface traces two** (2026-12-24, J47). One ray shared
  between the coat and the base would need a rule for which has it, and a line where the rule changes its mind.
  [Reflections by rays](rendering.md#reflections-by-rays)
- **A reflection's first hit on a back face is looked into** (2026-12-24, J47). Its ray starts a few pixels' breadth
  off the surface, inside whatever stands there; stopping at back faces, as an occlusion ray does, would show the
  inside of every one-sided wall the raster sees through. [Reflections by rays](rendering.md#reflections-by-rays)
- **A program's descriptor says how a hit reads its material** (2026-12-24, J47), not its name, so a game's own
  program can be mirrored whole; one that says nothing is mirrored by its first colour, never by a parameter taken for
  a glow. [Materials and programs](rendering.md#materials-and-programs)
- **A reflection's hit is lit by every local light that reaches it, and shadowed as the surface itself is**
  (2026-12-25, J128). The strongest two or three would have to fade as another comes level, which darkens a hit
  between lamps of one strength, as a row of ceiling lamps is; and finding them takes the same walk, sparing only
  the lighting of the rest. With another number of shadow rays than a surface seen directly takes, a mirror would
  show shadows the room does not have. [Reflections by rays](rendering.md#reflections-by-rays)
- **The hits' lights are the whole list within the rays' range, not a structure over the world** (2026-12-25, J128).
  The most a scene of ours holds is 128 lights, and 382 with the light-budget script's; a walk costs a hit one distance test a
  light, and a grid a build each frame and a lookup. Many hundreds would change that.
  [Reflections by rays](rendering.md#reflections-by-rays)
- **Today's paths stay as the fallback, kept under test** (2026-11-25, the user's). A device without
  mesh shaders or ray queries draws as now: indexed draws, cascades, screen-space ambient occlusion,
  the environment cube. Each new path is a switch whose off reason is logged, and reference views
  run with each forced off. Older cards (AMD before RDNA 2, NVIDIA before Turing) have neither and
  run every fallback, with no other path planned for them (2026-11-26, the user's). [Dense geometry and ray tracing](dense-geometry-and-ray-tracing.md)
- **No AMD device measures the plan** (2026-11-26, the user's). None is at hand: lavapipe checks
  the paths' correctness on a driver that is not NVIDIA's, and AMD's performance is measured later,
  or by others. [Dense geometry and ray tracing](dense-geometry-and-ray-tracing.md)
- **Models are drawn as meshlets, culled on the GPU, with occlusion culling and streaming**
  (2026-11-25, the user's). Named meshlets because the light grid owns "cluster". Occlusion culling
  comes in for station interiors and dense fields; virtual shadow maps stay out, ray-traced sun
  shadows serving instead. [Dense geometry and ray tracing](dense-geometry-and-ray-tracing.md)
- **Reflections are ray traced, sharp first** (2026-11-25, the user's, at the art team's request).
  One ray a pixel below a roughness cut-off, with no denoiser; glossy reflections wait for the
  temporal stage. Screen-space reflections stay out, as decided above. [Dense geometry and ray tracing](dense-geometry-and-ray-tracing.md)
- **A point or spot light casts a shadow only when it opts in** (2026-11-25, the user's), and at most
  a fixed number of a pixel's lights trace one, nearest first, so a scene cannot ask for an unbounded
  cost. [Dense geometry and ray tracing](dense-geometry-and-ray-tracing.md)
- **Temporal AA replaces MSAA** (2026-11-25, the user's), in J49, on the frame history the denoisers
  need. One anti-aliasing path is kept, not two. The user found it the better one on their own monitor
  (2026-12-26), and MSAA went that day, its setting with it: a settings file that still names it is read past, and
  `--antialiasing` is ignored with a warning, so neither stops a program
  ([J49d](kanban/03-done/geometry-and-ray-tracing/p6-ft-j49d-temporal-aa-the-default-msaa-gone.md)). It lets the visibility buffer and software raster
  (J50) in, since they give one sample a pixel. [Dense geometry and ray tracing](dense-geometry-and-ray-tracing.md)
- **A camera is cut where its last step does not lead, and a cut starts every history afresh with no pass left out** (2026-12-31, J219; the metre is a best guess). A speed alone cannot tell
  a door that leads three metres off from a craft that flies at 200 m/s. Rejected: keeping the last frame's depths, which would find what covered a surface and has since left the view, for an image and
  a read a pixel in every frame, to mend one in thousands. [What a cut is](rendering-effects.md#what-a-cut-is)
- **The sun's soft shadows are filtered in house, not by FidelityFX v1.1.4's denoiser** (2026-12-26, J49b), which was
  the first candidate. Read in its source: it finds what has come into view by the last frame's kept depth and camera,
  where the engine has a motion for every surface, those that deform included; it takes one bit a pixel for a ray, so
  what comes through a cut-out or the fade at the range's end has no share; and it holds the history to half a deviation
  about the mean of 17 pixels square. From a model of its arithmetic, not from its shaders run: an edge under
  three pixels wide comes out up to three times as wide, and its images would take 77 MB at 1440p to our 67. Its shaders were compiled and never run on
  our scenes; should ours be seen to shimmer or trail, that is the next thing to try. [Soft shadows](rendering.md#soft-shadows)
- **One lamp a pixel has a soft shadow, the strongest there, and goes hard towards where another is as strong**
  (2026-12-26, J132; a best guess). A mask for each of a pixel's four lights would be four times the passes. The nearest, the other
  choice, leaves a line: where its range or its cone ends its light is nothing and the next lamp's
  shadow would go from hard to soft at once, while the light sent falls to nothing evenly at both. One lamp for the whole
  view was not needed. [Soft shadows by a lamp](rendering.md#soft-shadows-by-a-lamp)
- **A lamp's size is a breadth in metres, on the light** (2026-12-26, J132; a best guess), 0 by default, and it
  widens shadows alone: its highlight is still a point's, unless it has a [shape](rendering.md#light-shapes). [Soft shadows by a lamp](rendering.md#soft-shadows-by-a-lamp)
- **A light's shape is a key of its own, `shape`, not what a `size` means** (2026-12-29, J133c), so the lamps that had a size for their shadows draw as
  they did. A tube and a panel are point lights that spread their light by how they are turned; a spot is a point's or a ball's,
  since a cone is a reflector's and a panel has none. [Light shapes](rendering.md#light-shapes)
- **A profile and a pattern take nothing from the light's lumens and add none** (2026-12-29, J133c). A maker's file has its own lumens, but one number, in one
  place, says how bright a lamp is, and a profile can be changed for another without the room's light changing. A pattern
  stops light, as a grille does, so the lumens are those before it. [Light shapes](rendering.md#light-shapes)
- **All three shapes are lit by linearly transformed cosines** (2026-12-29, J133c), the authors' table taken with their licence into `LightLobes.h`. The representative
  point is cheaper for a ball and a tube, but is a second way to light, wrong at an edge and at a wall's horizon. The table is data in the program and not
  a shader's constant array or a file: a fragment shader that indexed an array of 4,096 hung an RTX 5070 Ti, and a file could be missing. [Light shapes](rendering.md#light-shapes)
- **The shapes' code is compiled in only once a scene has such a light** (2026-12-29, J133c). A branch round it, and a second loop for those lights, were both
  measured on an RTX 5060 Ti: a plain lamp's pixel still cost 34% and 14% more. With the constant it costs what it did. The programs are not built back when the scene goes,
  as a game that has such lights has them again in the next one. [Light shapes](rendering.md#light-shapes)
- **A ball has an everyday level beside its full one, and a tube and a panel have one** (2026-12-29, J201; the ball's the user's). It was the dearest shape, and a disc's highlight in closed form costs a third
  or less with little to see. A tube or a panel is 0.31 ms on an RTX 5060 Ti and could not cost less than the ball's 0.16, so at most 0.15 ms a light would be saved, by a second way to light for each. [Light shapes](rendering.md#light-shapes)
- **A ball's level goes by `render.softShadows`** (2026-12-29, J201; open to change), and is no setting of its own: that one is what says how well a lamp's breadth is drawn, is off by default, is on in
  `--best`, and is each screen camera's own. The light list carries the level, so it changes at once and no program is built again. [Light shapes](rendering.md#light-shapes)
- **A ball small in the view takes the level of the others** (2026-12-29, J201; open to change). One of a hundredth of its distance is the same to the eye by either (5 of 255 at the worst pixel, on floors of
  roughness 0.5 and 0.12 and on steel). But changing from one to the other within the full level would be a line across a floor, since on rough surfaces seen from along them the two part by up to 18% of a
  highlight, there by the full one's own fit. [Light shapes](rendering.md#light-shapes)
- **What a ray hits is lit by its lamps in one loop with one call** (`AddHitLights`, 2026-12-30, J201), those with no shadow ray and then those with one. With a loop for each,
  `probe_fill` never ended on NVIDIA's driver 620.85.02, on an RTX 5060 Ti and a 5070 Ti, where a scene has a posed mesh and lamps with a shape that cast shadows, and the device
  was lost. No loop of ours ran on: it hung as well with each held to a constant number of turns. The two ways are the same sums in the same order, and the same pictures to the
  byte. Why it hangs, within the driver, is not known, so another change there may bring it back. [Light shapes](rendering.md#light-shapes)
- **The probes' rays are traced by one program and gathered by another** (2026-12-30, J211). In one, on an RTX 5070 Ti, they lost the device, and why is not known; in two they have not. At `on` it costs 0.11 ms a
  frame on an RTX 5070 Ti, 0.16 at 2500 x 1338, and 0.12 and 0.10 on an RTX 5060 Ti; at `high`, whose three rounds each wait, 0.32 on the first, and on the second less than its runs differ among themselves. All of a round's rays go before one wait, which is right as none of its runs reads what another writes; with a wait in each run the pass came to 1.6 to 1.8 ms. The
  one program stays behind `--one-step-probes`, only to try a new driver by. Two steps are the default for as long as the cause is not known: with the far hills in it the one step hung too, in 4 runs of 10,
  and nothing known says what the next change to a hit's shading will do. [The probes in two steps](faults-of-others.md#the-probes-in-two-steps)
- **A decal is a box and a material of the program `mesh`** (2026-12-29, J133d). No program or format of its own: what authors a surface authors a marking, and
  a ray's hit reads both alike. [Decals](rendering.md#decals)
- **A decal's relief is added to the surface's and its colour covers it** (2026-12-29, J133d; open to change), as paint and soot lie on plates whose joints still show. Replacing
  the normal, the other choice, would fill every joint a stripe crosses. [Decals](rendering.md#decals)
- **A surface refuses decals by its material** (2026-12-29, J133d), not by a flag on its entity, which every vertex of every frame would have to hand on. So a
  figure's clothes say so in their file. [Decals](rendering.md#decals)
- **What a ray hits shows the decals** (2026-12-29, J133d). To test all of a hundred at every hit cost 1.6 ms for a mirror over a whole 1440p view on an RTX 5070 Ti, and by the
  slabs 0.22 ms. A second grid of clusters over the world was not needed: the slabs keep the decals' order, never overflow, and are made
  on the CPU. [Decals](rendering.md#decals)
- **Decals have one level, not a costly one and an everyday one** (2026-12-29, J133d; open to change). At 0.42 ms for one over the whole view on an RTX 5060 Ti there is little to
  save, and what would go, their relief or their place in mirrors, would be seen to go. [Decals](rendering.md#decals)
- **A light whose picture is loading is dark, and one whose picture failed shines without it** (2026-12-29, J133c). A blind that shone through whole for its first
  frames would flash; a lamp that never came on for a file's sake would be a dark room. [Light shapes](rendering.md#light-shapes)
- **A room's probes are filled by rays as its scene loads, not by the cook** (2026-12-29, J135a). The rays light what they meet by the code reflections have, so lamps with shapes, glowing panels and the sun through a window
  came with it, and [J135b](kanban/03-done/rendering/p4-ft-j135b-probes-kept-up-by-rays.md) goes on from the same step. The cook would serve a device with no ray queries too, which keeps the sky's light. [Rooms lit by probes](rendering.md#rooms-lit-by-probes)
- **A probe volume's grid stands in the middles of its cells, and a probe is moved only as it is filled** (2026-12-29, J135a, J135b). A box goes from wall to wall as a room's does, so a probe on its edge would be in the wall. One moved later would have
  to be filled again, which would show; so one a crate is put down over is left out, by its rays, till it is free. [Rooms lit by probes](rendering.md#rooms-lit-by-probes)
- **Probes follow a change by casting the same rays again, and rest when nothing changes** (2026-12-29, J135b). Averaging new rays, as the papers do, flickers by the rays' noise at any share that follows a lamp in half a second, and a share
  that is still takes seconds; spotting a change by its size took the noise for one. What the same rays bring otherwise has no noise where nothing changed. New ones are asked slowly beside them, against the same light and before it is shown, or
  the bounces still to come would be lost. [Rooms lit by probes](rendering.md#probes-follow)
- **A leaf reads the probes itself, not the light laid at half size** (2026-12-29, J135b). Its back would want a third image, written in every room with a volume; read by the leaves alone it costs what they cover, 0.36 ms at 1440p on an RTX 5060 Ti with
  a planter filling the view. [Light through a leaf](rendering.md#light-through-a-leaf)
- **What changes is told by the scene, not by the rays** (2026-12-29, J135b): lamps, the sun and what is drawn near a volume are compared from frame to frame, so a room at rest casts no ray at all. What is not watched, a screen's picture and a level of
  detail, does not wake it, nor does a pose that takes no joint 0.1 m, or a swaying plant would keep its room awake. [Rooms lit by probes](rendering.md#probes-follow)
- **What a probe's ray meets is at least as rough as 0.6** (2026-12-29, J135b; a best guess). A lamp's highlight on polished metal, found by one ray in hundreds, was most of the probes' noise. [Rooms lit by probes](rendering.md#rooms-lit-by-probes)
- **Occlusion leaves some light wherever a place is not wholly shut, and what is near sends on its share by the surface's own colour** (2026-12-31, J204; before that only by the colour, and only where probes were, J135a). Taken straight
  off, the light was gone with two thirds of the ways shut: a coat's lining was black. Rejected: the colour alone, everywhere, which hardly helps where nothing is left to send on. The curve and the strength of the rays are one
  number, 1.7, which fits the rays to the screen's samples closer than two did. [Ambient occlusion](rendering-effects.md#ambient-occlusion)
- **Where probes light a surface, occlusion's access is raised to the power 0.4** (2026-12-31, J204). The probes have most of a corner's darkness already, so whole it was taken twice: a white room's edges were 23 to 29% darker than a path
  tracer's, and its top corner 66%. Left out, they are up to 16% too light and the corner 34%, and small things lose the shade the probes are too far apart to hold. A half is as near but at the foot of a wall, which it leaves 11% dark by samples.
  Not tried: rays of a shorter reach there, which would need the volumes in the occlusion's pass and leave the edge itself as dark. [Rooms lit by probes](rendering.md#rooms-lit-by-probes)
- **Occlusion takes no sample past the frame's edge** (2026-12-31, J204). Each was taken at the edge's own pixel, so a box near the camera had a black blot at one foot, where the edge showed the floor close before it, and none at the other.
  Rejected: counting the samples that are left for the missing ones, which made a wall's foot too dark by the edge. [Ambient occlusion](rendering-effects.md#ambient-occlusion)
- **Opaque surfaces take the probes' light, and the sky's with it, from a pass at half size** (2026-12-29, J135b). Light by probes varies over metres, and it is the reading that cost: 0.4 to 1.1 ms in the lit programs at 1440p on an RTX 5060 Ti, and under
  nothing so, for the sky's irradiance goes from them too. Which of the two a program reads is fixed when it is built, since a branch between them cost as much as both: so the pass goes on for a scene with no volume that is loaded after one that had some. [Rooms lit by probes](rendering.md#rooms-lit-by-probes)
- **Reading probes is compiled in only once a scene has a volume, and has one level** (2026-12-29, J135a); the two levels are how they follow. Behind a branch it cost a room without any 0.3 ms at 1440p on an RTX 5060 Ti; so it is a bit of the constant that light shapes have.
  [Rooms lit by probes](rendering.md#rooms-lit-by-probes)
- **The two rooms have no lamp that stands for bounced light** (2026-12-29, J133a), however dark that left them until their probes (J135a).
  Their lamps have the lumens of fittings that are sold. [Two rooms](rendering.md#two-rooms)
- **A pot plant's leaves are triangles, not cut-outs** (2026-12-29, J133e). A few plants are seen from near and by the hundred thousand triangles at most, which their levels of detail thin with distance; a cut-out has no edge to
  anti-alias, costs every ray that crosses it a test, and thins out as its texture shrinks. The cook can keep a cut-out's cover for what does use one (`cutoff`), and does so only where it is asked, since it changes
  every such texture. Plants by the thousand are [J136b](kanban/01-to-do/rendering/p6-ft-j136b-plants-by-the-thousand.md)'s to judge. [Pot plants](rendering.md#pot-plants)
- **A lamp lights a leaf's back by the leaf's own normal, and the sun keeps its rule** (2026-12-29, J133e). The sun's bends the normal to it, which was matched to a path tracer's wood; for a lamp near by it would light a leaf the same from
  every side. Changing the sun's would have moved every view with a tree in it. [Light through a leaf](rendering.md#light-through-a-leaf)
- **A glTF leaf lets half its light through at the most** (2026-12-29, J133e). `through` is a share of what the front sends back, and a `diffuseTransmissionFactor` of 1 would leave no front for it to be a share of.
  [Light through a leaf](rendering.md#light-through-a-leaf)
- **A plant sways by a clip on a rig, each at its own speed** (2026-12-29, J133e), so that the motion, the shadows and the mirrors need nothing new and no two keep time. Wind that bends plants is J136b's. [Pot plants](rendering.md#pot-plants)
- **A bevel in their models shares no corner with the flat it rounds** (2026-12-29, J133a): its faces are mapped one repeat along. Where they shared one, a coarser
  level of detail moved the flat's corner to the bevel's and shaded a whole wall panel by a normal that was the bevel's, seen from 5 m. [Two rooms](rendering.md#two-rooms)
- **Glossy reflections are traced in a pass of their own, not in the lit programs** (2026-12-26, J49c). The forward opaque pass is
  where a pixel's roughness and mapped normal are known, so they were first traced there. The tracing's code cost every
  pixel of a glossy material some 2.9 ms at 1440p on the 5060 Ti whether it traced or not: with a ray for a quarter of the pixels
  the pass cost all but what it did with one for each. It now leaves a pixel's normal, roughness and weight in two images, and costs
  what it does without them. [Glossy reflections](rendering.md#glossy-reflections)
- **Glossy reflections are filtered in house, not by FidelityFX v1.1.4's reflection denoiser** (2026-12-26, J49c), which was the
  first candidate. Read in its source: its blur is fifteen taps within three pixels, whatever the roughness and however far off
  what is mirrored, where a lobe here is a few pixels wide or two hundred; it weighs a ray by how near it is to its tile's mean,
  which by its own comment "removes quite a bit of energy", and ours must neither lose light nor gain it; it holds the
  history to a deviation or so about the mean of nine pixels square; and it looks for the history where the image in a flat, still
  mirror was, not a round or a moving one. Reckoned, not measured: that these would show in our scenes, as it was neither compiled nor
  run. [Glossy reflections](rendering.md#glossy-reflections)
- **Glossy reflections have two levels beside off, `on` for most cards and `high` for good ones** (2026-12-26, J49c; the three values
  are the user's wish, the numbers a best guess). They are the same passes with other numbers, not two effects to keep alike. `on` is to cost at
  most 2 ms more at 1440p on the 5060 Ti in the worst scene, and `high` what it does. A ray for each four pixels, with the history kept at the
  rays' size too, looked better than the same rays into a history of every pixel, and cost less: a texel has a ray in each frame. A
  ray for each two pixels cost 2.9 ms. What others spend, as published: Unreal's Lumen traces under a roughness of 0.4, a ray for one, two or
  four pixels, and says of full lighting at each hit that it is expensive for games (its guide); Battlefield V took 6.29 ms, 1.98 of it
  tracing and 2.69 filtering (DICE, GTC 2019); Far Cry 6 traced at half size, its hits lit with no lamps (Ubisoft and AMD,
  GDC 2022); NVIDIA's NRD filters diffuse and specular in 2.55 ms at 1440p on an RTX 4080. No engine's source was read.
  [Glossy reflections](rendering.md#glossy-reflections)
- **They reach twice the roughness one sharp ray does, at either level** (2026-12-26, J49c; a best guess): 0.6 where a material says nothing. A
  lower reach costs a screen full of rough walls nothing less until they are past it, and the station's own are at 0.45: at one and a half times
  they show nothing of the room and at 1.3 they cost nothing. The target was met without. [Glossy reflections](rendering.md#glossy-reflections)
- **A glossy history is worth what the tiles about say of it, and little once they say it is off** (2026-12-27, J49c). Asked of one
  tile, a frame at a time, whether its rays were further from the history than chance has them, a thing that keeps moving was never
  found, for each frame's change is within chance: 0.23 of the display's white was left behind the test's plate at `on` and 0.14 at
  `high`. The tiles about are pooled, every ray of a tile is counted, and a history is worth the fewer frames the further past
  chance it is (`GlossyWorth`, steeply and by tuned numbers): 0.07 and 0.04. At the frame's edge, where the tiles read are the same
  few over again, they count for no more than they are (`GlossyTilesTold`), or it flickers. Not kept: half of what the rays were off by held over to
  the next frame, which left 0.06 at `on` and, with every other ray, 0.04 at `high`, and took chance for change at the foot of a
  still wall, a patch of it stepping by 7 to 10 of the display's 255 steps some ten times in a hundred frames; and the rays' spread
  remembered for as long as the history is (a lamp taken away stays, 0.05 to 0.08 of white after fifteen frames where 0.02 is the
  bound). Every ray costs `high` 0.7 ms more than every other. What newer work would add, and what it would cost, is in
  [the card](kanban/03-done/geometry-and-ray-tracing/p6-ft-j49c-glossy-reflections-denoised.md#what-could-come-later). [Glossy reflections](rendering.md#glossy-reflections)
- **A highlight a glossy ray meets is no sharper than the lobe the ray is of** (2026-12-27, J49c): it is lit as broad as the lobe and from
  its middle, so that the few rays which would each have been a spark are many dim ones. It is the regularisation of a path (Pharr,
  Jakob and Humphreys, 2023), by the lobe's own breadth and not a fixed one, and it moves light: nothing says none is lost. Measured
  against the same passes given 64 rays a pixel each frame, a ray's light unbounded and the highlight as sharp as it is, five places at
  the foot of the interior bench's wall have 0.99 to 1.02 of the light, where they had 0.98 to 1.00, and five on the reflections
  bench 0.55 to 1.01, where they had 0.54 to 0.98. [Glossy reflections](rendering.md#glossy-reflections)
- **A texel with no history reaches as far as anything, and one on an edge at `on` takes its neighbours'** (2026-12-27, J49c). A history
  that found nothing behind it was given a reach of nothing, and one over that was blended, at no weight, into what is kept: not a number,
  which the blur and the frames after spread, so that the blur was at its widest along every edge of a glossy surface and all over one
  under a turning camera. The tests' bounds had been met with it; none was moved to meet them without. At `on` it began at the edges,
  where a texel's ray is from one surface in one frame and from the other in the next and its own history is another's: mended alone,
  such texels began afresh each frame and flickered by up to 20 of the display's 255 steps. They take the history of the texels about
  that are of their own surface, as a moving one does: 3 steps. [Glossy reflections](rendering.md#glossy-reflections)
- **A shaped lamp's fitting is not mirrored beside its highlight** (2026-12-29, J203). The two are one light, and a mirror of either kind showed it twice: 1.97 times
  what the fitting alone or the highlight alone gives, by the sharp ray and by a lobe's. It was the most of the noise on shiny metal too, for few of a lobe's
  rays find a lamp and the highlight is worked out whole. What the highlight gives is taken from the glow a ray meets, and not the fitting
  left out, so that a lamp fading to its range's end does not leave the mirror all at once; and it is shadowed as the highlight is, by a ray to the lamp's middle, or the end of a
  panel whose middle is hidden went from a window that sees it. [Light shapes](rendering.md#light-shapes)
- **Glossy reflections keep their history in a film, however many samples a picture is of** (2026-12-29, J203). From eight it was dropped with
  the others', and a film had more noise than play: eight rays a pixel for up to thirty-two. Against 128 samples with no history the walk down the
  corridor is nearer with it, 0.94 levels of 255 for 1.10 (the root of the mean square). Not done: soft shadows' history kept too, which has a third of the
  flicker among leaves at eight samples and is further off where the camera walks. [Recording](recording.md#many-drawn-for-each-written)
- **A recorded run's timed lines run between two ticks of one frame** (2027-01-02, the app's review, 11). The first takes the world to the frame's time and draws nothing, and the second is
  the frame. Not chosen: running them before the frame's only tick, which starts a sequence a step early with one sample and half a step early with sixteen, so a preview's camera, and a lead's,
  would be elsewhere than the film's. A line is a frame's own from a microsecond before its time, as a time in decimals may be that far off. [Recording](recording.md#what-the-engine-does)
- **A sheet seen from behind does not mirror itself** (2026-12-29, J203). Where a reflection's ray first meets a back, what stands between the surface and
  the ray's start is looked for, from the surface; on a double-sided sheet seen from behind that was its own triangle, or not, as rounding had it,
  so whole triangles of a leaf flashed as the camera's jitter moved. The look begins a twentieth of the way off. [Reflections by rays](rendering.md#reflections-by-rays)
- **A glossy program keeps its sharp ray wherever the ray program has one** (2026-12-27, J49c). It was built without for a material
  rougher than the roughness a lobe begins to spread from, by a test the shader's own did not agree with: at that very roughness, 0.15
  by default, neither traced and the mirror showed the cube alone, and an anisotropic lobe, which is never spread, lost its sharp ray
  from there to 0.3. The ray is compiled in where it is never traced, for materials from 0.15 to 0.3. [Glossy reflections](rendering.md#glossy-reflections)
- **Decals, fog, light shapes, bounced light, terrain, foliage and water are the engine's to have** (2026-12-27, the user's).
  Decals, terrain, water and global illumination were out of [scope](scope.md#rendering) because no game needed them, not for a fault in any; more games than
  Manifest are expected, and the aim is a full engine. They are cards [J133](kanban/00-epics/rendering/p4-ep-j133-decorated-station-interiors.md) to
  J136, the first shown in two decorated station rooms. [What a new effect keeps to](rendering.md#what-a-new-effect-keeps-to)
- **Mega Geometry is checked on Lythir, not by the gate** (2026-11-25, the user's). Lavapipe lacks
  the extension, so `scripts/mega-geometry-check.sh` compares the frames with and without it on the
  RTX 5060 Ti before a push that touches it. [Dense geometry and ray tracing](dense-geometry-and-ray-tracing.md)

- **Skin's light through it reads a thickness the cook bakes per vertex, not the sun's shadow maps**
  (2026-12-06, J105, the user's). The cascades' texels are a centimetre or so across at a face close up
  with the default shadow distance, wider than an ear is thick, and the hair's cards cast into them;
  a thickness baked from the mesh at rest is as fine as the mesh, ignores the hair, serves the local
  lights as the sun, and costs one colour set a vertex. The sun's share is shadowed by one comparison
  past the flesh, so skin in another's shadow lets none through ([skin](rendering.md#skin)).
- **Hair cards are shaded as fibres, coloured as Unreal colours a MetaHuman's melanin** (2026-12-06,
  J59b, the user asking for hair to come up to Unreal's). A card shaded as a surface was brown and flat where
  Unreal's hair is near black with highlights running across the strands; Marschner et al.'s R, TT and
  TRT, as Karis fits them, along the strand direction Unreal's card atlases give, are what makes it
  hair. The colour takes Unreal's own melanin coefficients so a MetaHuman's melanin shows as there,
  and Epic's code was read for the principles alone ([hair](rendering.md#hair);
  [what is left](metahuman-shading.md#hair-cards)).
- **Hair shadows itself through a finer sun shadow, not a map of its own** (2026-12-06, J59b). With
  the sun's shadow distance cut to 3 m for a trial, Betty's backlit hair went from a lit mass to
  Unreal's rim, so what was missing was resolution, which a close map gives every surface near the
  camera (an eyelid on the eye too) for 0.05 ms, where a deep opacity map or contact shadows would be
  hair's alone ([the close map](rendering.md#close-map)).
- **A film's WebM is read by nestegg, not libwebm** (2026-12-21, J123). nestegg is one C file of 4,300
  lines that only reads, built here as mikktspace is, with AV1 among its codecs; Firefox demuxes WebM
  with it and fuzzes it. libwebm is C++ several times the size, most of it the writer, which a game
  that only plays films does not need. nestegg cuts no releases, so it is pinned to a commit of its
  main branch and reviewed with the other pins
  ([video](kanban/03-done/rendering/p3-ft-j123-video-on-a-screen.md)).
- **A film decodes on a thread of its own, not the engine's workers** (2026-12-21, J123). The workers
  (`Jobs::WorkerPool`) run a loop the caller waits on, one caller at a time; a film decodes beside the
  frame, a few pictures ahead of its clock, for as long as it plays. So each film has a thread that reads
  and decodes its packets, and dav1d spreads a picture over four threads of its own, which is where the
  work is: one film at 30 a second is about a sixth of a core ([video](video.md#reading-and-decoding)).
- **A scene that gives no exposure shows its white at 1,000 nits** (2026-12-27, J133b; a best guess, open to change), an exposure value of 9.70, and it is by that one number that
  the lights there were became lumens, lux and nits. The test content's suns of 3 to 5 became 3,000 to 5,000 lux, a bright overcast day; its room lamps of 5 or so 60,000 lumens, a workshop's 1,000 lux at two metres; and
  its glows of 1 to 6 as many thousand nits, a lit sign's. At 100 a sun would be a well-lit office, and at 30,000, where a sun is the real one, a lamp in a corridor would be a stadium's.
  One number for all, since the scenes share their materials. A scene that wants the real sun gives it 100,000 lux and itself an exposure value of 15. [Light units](rendering.md#light-units)
- **A light's lumens are all it gives off, a spot's within its cone** (2026-12-27, J133b), its falloff taken in, so that what a card
  at a distance has is physics and can be tested as such. glTF and Unreal's candelas would leave a spot as bright when its cone is narrowed; that is handier for an artist who tunes a cone by eye, and is not what a lamp in a box says.
  [Light units](rendering.md#light-units)
- **The fields have the units' names** (2026-12-27, J133b): `lumens`, `lux` and `starLux`, where they were `intensity` and `starFlux`, so a scene in the old units is refused by name and not drawn a thousandth as bright.
  A material's glow had no name to change: its fourth value alone says nits now. [Light units](rendering.md#light-units)
- **Light is exposed as it is shaded, and the exposure is a value on the GPU** (2026-12-27, J133b). In nits the sun on white paint is past half of what a half float holds, and its highlights over it. The output pass multiplying by the exposure, as it did, would need
  wider targets. The scale is in a buffer of one, not in the frame's constants, since an adapting one is known to the GPU alone: a readback in the loop would make it lag by the frames in flight, and a run's frames would depend on how many
  there were. [Exposure](rendering.md#exposure)
- **The exposure is metered by a histogram, the darkest 70% and the brightest 2% left out and the middle counted eight times** (2026-12-27, J133b; the numbers are best guesses, open to change). The mean of everything, which costs less, takes black space round a hull for dimness and burns the hull out.
  The dark share is large for the two views there will be most of, a hull in space and a windscreen from a dark cabin, in each of which what matters is the brighter part. It adapts by 3 a second
  towards brighter and 1 towards darker; eyes take minutes for the dark, which no player would wait for. [Exposure](rendering.md#exposure)
- **At a cut the exposure settles at once** (2027-01-01, J220, the user's, over a film of three ways). As it was, an eye's own pace, a cut from a tunnel to the day was white for half a second, and one back nearly black for a second;
  starting most of the way there and closing in half a second still read as a small flash or a dip. A cut is no movement of an eye. The first frame is metered before it is shown, one small pass in that frame alone, and not drawn twice. One flag on a shot, `exposure: eye`, has the
  slow way, and there is no other setting. A walk with no cut adapts as before. [Exposure](rendering.md#exposure)
- **An outline's colour and a debug line's stay in the display's whites** (2026-12-27, J133b): they are marks on the screen, as bright in a dark cabin as in the sun. [Light units](rendering.md#light-units)

- **Ground is tiles cooked to models, painted by weights and loaded in clusters** (2026-12-27, the
  user's on eight materials a tile, on tracks and on clusters; designed, not built). A tile of
  heights becomes a model with meshlets, so culling, levels, streaming and rays are those there are.
  A tile lists eight materials at most, and the three strongest at a pixel blend by their relief.
  Tiles are loaded 4 by 4, each such cluster with one far model, since every tile's coarsest page
  always held would pass the pool long before 16 km. Roads are curves, and the cook works the
  heights and the paint out from them afresh, so that what is drawn and stood on agree and the
  source is never written to. Tracks and snow are seen and not felt: no save holds them and no wheel
  sinks. What costs more is an option, for the game or the player to switch on, and free when off,
  in time and in files. Blender is where ground is made, with a view near enough to paint by.
  [Terrain](terrain.md)
- **A terrain's error is held at every point, by measuring** (2026-12-27, J136a). meshoptimizer's error is a mean, in
  floats over the whole tile, and strayed 23 cm where 2 were asked. The cook measures what it made against the
  heights, keeps the samples it strayed from and simplifies again, for a second or so a tile. Rejected: asking
  for a smaller error, which left the worst places as they were. [Terrain](terrain.md#measured)
- **A terrain keeps to its normals as to its heights** (2026-12-27, a best guess at 5 degrees, open to change). Light beside a
  fold was smeared down flat slopes, which no error in height shows. [Terrain](terrain.md#measured)
- **Terrain weights are kept as they are, not encoded** (2026-12-27, J136f). UASTC and BC7 encode blocks of 16 texels, and a block at a
  tile's edge holds different texels in each tile, so the same edge came out up to 67 of 255 apart. Four times the memory, 1.4 MB a tile
  for four materials, buys no seam and a cook of milliseconds, so a watch needs no quick settings either. [Terrain](terrain.md#the-paint)
- **A tile's materials are worked out, not listed by hand** (2026-12-27, J136f). The design had the cook refuse a material that crossed into a
  tile that did not list it; since the cook has every tile's weights, both simply list it, and only more than eight is refused. [Terrain](terrain.md#the-paint)
- **A terrain's rules are laid before all its paint** (2026-12-27, J136f, a best guess, open to change), so that a stroke of grass shows on a steep place that rock has
  by rule. How a material is laid is its own, in a `mesh` parameter no mesh reads, so a material is one file for a model and for the ground.
  [Terrain](terrain.md#the-paint)
- **Grass is greener, and rougher than a blade is** (the user's for the colour, 2026-12-27; its numbers are best guesses, open to change). A field as smooth as one
  blade had a pale shine towards the sun, since a pixel of it holds many, leaning every way: roughness 0.95, where a blade's is near 0.7. [Terrain](terrain.md#materials)
- **The blend's numbers** (2026-12-27, J136f, best guesses, open to change): what lies within a fifth of the relief of the highest shows, and a second projection
  begins at 35 degrees. A share weighs what shows as well as lifting it, or a trace of gravel would show its highest stones whole. The ground mirrors nothing,
  wet ground being J136j's. [Terrain](terrain.md#the-paint)
- **Blender draws the ground by the game's own blend, as nodes** (2026-12-27, J136q): the rules, the three strongest, the relief and the two
  projections, a node for a line of `ground.glsl`, so that an edge painted there is the edge seen here. Sixteen materials drew in a quarter of a second.
  Rejected: Blender's box projection, simpler, which turns a texture a quarter round on the flat. The two are kept alike by hand. [Ground made in Blender](terrain.md#ground-made-in-blender)
- **A save from Blender writes only what differs, whole or not at all** (2026-12-27, J136q; best guesses, open to change). A point moved sideways keeps its height
  and one out of range is cut off, each with a warning, since refusing would hold up the rest of the work; points added or taken away are refused, for then no
  point is known by its place. A mask painted away has its file removed. The terrain's file is only ever added to, by a line, and its rules stay a matter for a text editor.
  [Ground made in Blender](terrain.md#ground-made-in-blender)
- **A road's ground is worked out by the cook, and by Blender for its view, from one formula written twice** (2026-12-27, J136m). A table of places
  holds the two to a millimetre. Rejected: the add-on running the cook, a second or more behind the hand. [Terrain](terrain.md#roads-as-built)
- **A road goes evenly between its nodes and never past them** (2026-12-27, J136m, a best guess, open to change): a monotone cubic by the distance
  travelled, for height, width, bank and shoulder alike. Rejected: an ease at every node, which would make a long climb a flight of steps.
- **A road's file keeps its curve's handles** (2026-12-27, J136m), so the way is Blender's curve as it is drawn, and not a second kind that has to agree with it.
- **A road's lines are the ground's own, by an image of where it lies, and not decals** (2026-12-27, J136m). Nothing is drawn twice, and they are sharp at any
  distance and unbroken over a join. The image is of half floats: 8 bits would put the lines out by 1.5 cm.
- **The road's numbers** (2026-12-27, J136m, best guesses, open to change): 8 m wide with 8 m of shoulder, a warning past 8 degrees of climb or bank, the ground
  the road's to a square and a half past its edge, gravel thinning out evenly over the shoulder, and a crossing's height by one over one and the square of the distance to
  each middle.
- **For the ground a road ends where a bridge begins** (2026-12-28, J168), just as it ends at its side. So a bridge needs no shape of its own in the height field, and has a
  bank to rest on at each end. Rejected: ground cut away under the deck's whole length, which leaves its ends in the air.
- **A bridge is built by the cook from an outline** (2026-12-28, J168), since a model made for one place is wrong once its road moves. A game's own model may still take
  its place. [Terrain](terrain.md#bridges-tunnels-and-what-stands-beside-a-road)
- **What a road has built is in its clusters' groups and collision files** (2026-12-28, J168), so loading, drawing and driving on it are what they were, with nothing for a game to
  add. Rejected: a body for each bridge and post, which every game would have to make, and which each saved world would hold.
- **What is between two nodes is kept in whole turns of the first one's tilt in Blender** (2026-12-28, J168): a curve's point has no field to spare, and this way undo, copying and
  deleting take it along. Rejected: a list beside the curve matched up by place, which undo in the midst of an edit does not bring back.
- **The numbers of bridges and rows** (2026-12-28, J168, best guesses, open to change): a deck 3 cm over the ground's road, risen in a metre; nothing within half a metre of another
  road's edge; the sample's posts every 12 m at 1 m, its barrier at 0.6 m.
- **A hole is marked by the square, and the ground's samples amid the marks are what is cut** (2026-12-28, J136i). It is the rule Jolt has, so what is drawn, driven on and hit by
  rays agree with nothing worked out twice. Rejected: a hole of exactly the squares marked, which a Jolt height field cannot have.
- **What is set into the ground is a file by its terrain, a landform** (2026-12-28, J136i, a best guess, open to change), and goes where a bridge does, into its cluster's group and collision file. So the cook
  can say which hole has nothing in it, and a game has a cave to drive into with no code. Rejected: an entity of the game's scene, whose body each game would have to make.
  Its shape is a part of its cluster's, not a body beside it: a game makes one body a cluster, from the one file the index names, so a second would be work for every game, and would be
  in every save.
  [Terrain](terrain.md#holes-and-what-is-set-into-the-ground)
- **A model is laid of the ground by its materials' names, and the cook makes it of its tile's** (2026-12-28, J136i). The ground's program draws it, so nothing of how the ground looks is written twice. Rejected: a
  program of its own that finds the tile as it draws, which would need every tile's masks at hand in every draw.
- **A tunnel is a stretch of a road, and the cook makes its mouths** (2026-12-28, J136i). The ground goes level into the mouth and is cut away before it rises, behind a wall as deep as that, so the artist marks no hole and
  the hill's heights are not changed. Rejected: a hole marked by hand at each mouth, which has to be marked again whenever the road moves; and the hill sloped down to the road's shoulder over the tunnel, as at a
  bridge's end, which would bare the lining's outside.
  The wall's top follows the ground from side to side and inwards (2026-12-28, best guess, open to change). Rejected: a level one, which stood metres out of the low side of a hill that leans across the road.
- **How much sky a landform or a tunnel sees is worked out by the cook, for each corner, with light sent on four times at 0.4** (2026-12-28, J136i, best guesses, open to change). Without the light sent on a cave was black a few
  steps in. Light by place, for what goes in, is left to the probes (J135a). [Terrain](terrain.md#the-grounds-materials-on-a-model)
- **Ground is drawn by a far image of its own from 200 m, by distance** (2026-12-27, J136h; its numbers are best guesses, open to change): from 40 m, with no line where it
  takes over, since the cook makes it by the blend's own source. Rejected: taking over where a texel of it is a pixel, some 700 to 1,100 m off, which leaves the repeats in
  sight until then; and finer texels, four times the memory for each halving. [Terrain](terrain.md#far-off)
- **Plants are real triangles, placed by the GPU, with nothing kept for one** (2026-12-28, J172). Each is a small opaque model, so the prepass, occlusion and temporal
  anti-aliasing draw it as they draw anything. Rejected: cards cut out by alpha, which shade many pixels to show few. [Plants](rendering.md#plants)
- **A map of colour laid over the ground tints each material by that material's own mean** (2026-12-28, J169), so where grass gives way to dirt both are the map's colour. Rejected: one tint for the blend, which left the
  borders pink and green; and the map in place of the materials, which takes their grain. [Terrain](terrain.md#maps-laid-over-it)
- **A map of normals takes the place of the ground's own** (2026-12-28, J169), as terrain tools write them, hills and all. Rejected: adding it as detail, which counts the hills twice. Paint by slope goes by the heights
  still, so that a map changes no material.
- **Maps that differ where two meet are named by the cook, and laid** (2026-12-28, J169), at the mean of both along the line. Areas of free shape are left out: a map's alpha has any shape.
- **What grows on a tile hangs from its ground's material** (2026-12-28, J172), so painting it reloads as the ground's paint does, and one place darkens the ground beneath. Rejected: files of its own a tile, with their own streaming.
- **Plants cast no shadow, and no ray hits them** (2026-12-28, J172, open to change): the ground is darkened by how much grows there, for a read of a texture. A cascade would draw them all
  again, and a ray structure would hold each. A mirror shows bare ground.
- **Plants thin by a rank of their own, shrink, and go over to the ground's look** (2026-12-28, J172). Rejected: fading by a dither, which temporal anti-aliasing smears in what moves; and a last level that is a card.
- **Long grass is a kind of its own, in groups** (the user asked for groupings; its numbers are best guesses, 2026-12-28, J172). Rejected: a longer setting of the short grass, which could not be
  painted apart. A kind says how much of it grows amid its material and how much at that material's edge, so it is thicker where grass meets dirt.
- **A plant's paint is over what grows by itself, the middle grey leaving it** (2026-12-28, J172), so a brush can add and take away. Rejected: paint times what grows, by which a stroke
  could only thin it, and a mask for each.
- **A tree sways by one rule of a place in it, and its bones are left out** (2026-12-28, J173; its numbers are best guesses, open to change). Every vertex asks the same of the wind, so no branch comes away from its limb,
  and the last frame's place is the same rule. Rejected: bones posed by the CPU with weights in the meshlets' pages, for which limbs would turn about their joints. [Trees](rendering.md#trees)
- **What stands still is a row in an array its holder has, and no entity** (2026-12-28, J192). A thing's place, turn and scale are three rows of a transform in float, 48 bytes: what the rays' instances take, and to
  a float's last place what an entity there is drawn by (a cluster of ground is 256 m, 0.03 mm in a float). Arrays are behind a shared pointer to what is const, so a copy on the GPU cannot fall behind. A draw is known from frame to frame by its holder and the thing's place among all of them. Rejected: an entity a model, which would be a mesh component that
  most of its own fields must not be used of; a million things a holder and 1,024 mesh nodes a model are what a draw's 32-bit part has room for. [Rendering](rendering.md#still-things)
- **Which of a group's parts have no entity is worked out from its file, and naming one makes it an entity** (2026-12-29, J192). Nothing is written in the file for it, and one lookup (`Scene::FindById`) serves a game, a
  sequence and the console, so none of them can miss a part or needs to know. It takes the registry to change, so that code which could not make the entity does not compile. A thing out is a row of zeros in a new array, not a list beside
  it: every reader of the array would have had to ask the list, and a removed row would have moved the others' keys. That copies one model's array for each thing named. Only a group that asks is parted, which a terrain's clusters do:
  a game's own `AddGroup` may walk what it made. [Scenes](scene.md#groups)
- **Still things in the view are chosen by the GPU, nearest first, and nothing of it is read back** (2026-12-29, J192). The order is by shells of distance, ten to a doubling, near enough to the CPU's: depth drawn from the back costs more than the choosing saves. What
  textures want is found by the CPU from the groups, exactly. Rejected: the arrays' own order, 1.6 ms dearer in the prepass for ten thousand trees, and groups sorted by the CPU, 0.2 to 0.4 dearer; each model's nearest distance read back, which would be a frame or two late and have captures wait; and draws
  counted by the device, a feature more for what a count of nothing does; and small things far off left out of the rays' structure, which was built over 64,838 in 0.28 ms on the RTX 5070 Ti where 13,178 took 0.20 and none 0.13. The CPU's way stays, for models and devices with no meshlets and as what the test holds the pass to. [Rendering](rendering.md#still-things-chosen-by-the-gpu)
- **What still things keep from frame to frame is kept for all of them or none** (2026-12-29, J192): one comparison finds whether every holder is whole and where it was, and one that moves has the lists made again, which costs what every frame did. Rejected: lists kept
  a holder, which nothing yet needs, and what textures want found a share a frame, which would have a picture depend on the frames before it. What is left goes by the models, some 8 microseconds a mesh, and is accepted. [Rendering](rendering.md#still-things-chosen-by-the-gpu)
- **The numbers of plants** (2026-12-28, J172, best guesses, open to change): the costly level has half as many again half as far again; the grass is 36 clumps to a square metre and gone at 70 m; a breeze of
  3.5 m/s everywhere; a leaf shows 0.3 of what it would mirror alone, the rest being hidden by its neighbours. The budget was set beforehand: 1 ms and 2.5 ms at 1440p on the RTX 5060 Ti.
- **A terrain says where its water is and of what kind, and a plant says what water it wants** (the user's, 2027-01-01, J222: "plant distribution needs to know the depth of the water and if it is salty or fresh as well"; "add brackish water now, and water in which no plant can
  survive"; "add a dead ring of ground around poisoned water"). A plant that says nothing is of dry land. Settled by the cook, so no frame pays, and a lake drained as the game runs leaves its plants standing. The nearest shore counts, never a barren one's. Widths and
  falling off are best guesses. Rejected: a rule by height alone, which knows one lake. [Terrain](terrain.md#water)
- **A young kind of plant is many small and few tall, and low where it thins out** (the user's, 2027-01-01, J222: "all the weeds being the same height is distracting, need some plant size vairation"). One number in its file, `young`, does both, since they are one look: 0 is as it was. The size goes by the cube of an even
  chance at the whole of it, and the edge is half as tall, best guesses. Different shapes do the rest, up to four models a kind. Rejected: a curve of sizes and a rule for the edge, each to be set. [Terrain](terrain.md#plants)
- **Dead ground is uneven by itself** (2027-01-01, J222): between half of what its water says and the whole, by noise of the place, so that every pool has it and none asks. An even ring was the first thing seen of the lake from high up. [Terrain](terrain.md#water)
- **A sludge pool is a picture and not water** (the user's, 2027-01-01, J222: "a filthy muck pool of toxic sludge"). It is not seen through, so it needs none of what water does, and water made murky would still mirror as a lake. Glow and bubbles may come after. [The sample](sample-game.md#the-sludge-pool)
- **The ground sample's pool and shoals move no pinned hash** (2027-01-01, J222): a height field's collision is stored in blocks whose steps go by their own range, so ground changed beside a pinned drive moves it by hundredths of a millimetre. The pool stands that far off the swells.
- **A terrain has twelve kinds of plant, and the ground is darkened beneath the first eight** (2027-01-01, J222): a pixel of ground reads two images as before, and a third is read only where plants are placed. With biomes it is a limit of each of them, below.
- **The card is told which biome each half metre is, and the cover's channels are that biome's** (2027-01-01, J223a, the user's choice of two). Rejected: a channel for each kind of the whole terrain, as without biomes. On the RTX 5060 Ti at 2560 by 1440, three biomes of four kinds meeting in one tile, the same plants both
  ways, placing them took 0.183 ms by the map and 0.182 to 0.183 by the images, and the frame 4.17 to 4.18 and 4.17 to 4.19; the textures loaded were 64.0 and 67.0 MB. So the look-up costs nothing that can be measured. A tile's cover is 1.4 MB for every four channels: 2.8 by the map there and 4.2 by the images, and with three biomes of ten
  kinds 4.2 and 11.2, worked out. Not tried: the bare map, [J223d](kanban/01-to-do/rendering/p6-ft-j223d-biomes-by-the-bare-map.md). [Terrain](terrain.md#biomes)
- **A tile lists the biomes each 16 m has, so that a kind is not sought where it cannot grow** (2027-01-01, J223a). Four biomes of five kinds, on the RTX 5060 Ti at 2560 by 1440, in milliseconds, the middle of four runs of 300 frames in turn, the processor busy with other work:

  | View of the border | Placing, with the list | Without it | Frame, with the list | Without it | Frame with no biomes, four kinds |
  |---|---|---|---|---|---|
  | Eye height, the dry side | 0.186 | 0.226 | 4.22 | 4.31 | 3.88 |
  | Eye height, the heath's side | 0.153 | 0.231 | 4.76 | 4.92 | 4.12 |
  | 16 m up | 0.199 | 0.233 | 4.88 | 4.96 | 4.62 |

  [Rendering](rendering.md#plants)
- **Where two biomes meet the cook picks one for each half metre, by chance** (2027-01-01, J223a), so the frame pays nothing for the mixing and no texel needs both lists. The paint is looked up a little aside, by chance too, which widens a hard edge to the border's width with no blur to work out. A coarser level of the image is one of the four texels and no mean:
  the mean of two biomes' numbers is a third's. [Terrain](terrain.md#biomes)
- **Ten kinds a biome, sixteen biomes, 120 kinds a terrain** (2027-01-01, J223a; the user finds them reasonable). Three images have twelve channels, and two are the biome's number and how dark the ground is; a kind's channel in each biome is four bits of its model's record, which has room for sixteen. [Terrain](terrain.md#biomes)
- **A biome lists plants, pebbles and the like, and lays no ground** (2027-01-01, J223a, open to change). Materials have rules and paint of their own, so a biome that laid them would be a second way to say the same. Trees come with [J223b](kanban/01-to-do/rendering/p2-ft-j223b-trees-placed-by-biome.md). [Terrain](terrain.md#biomes)
- **Biomes are turned off in the terrain's file, when it is cooked** (2027-01-01, J223a): `growByBiome: false`. What grows is settled by the cook, so a switch in the running game would need both covers on the card. [Terrain](terrain.md#biomes)
- **Water is a program and a material, and no component** (2026-12-30, J136e): any level mesh is a lake, drawn as a refractive surface is, so nothing new is collected, sorted or synchronised.
  [Rendering](rendering.md#water)
- **The bed under water is looked for by the screen's depth, four reads by the secant rule** (2026-12-30, J136e). One guess left a post broken in two under water, and eight plain corrections looked no better than these four, which cost 0.02 ms.
  Rejected: the picture turned over past the frame's edge, as it is bed from far off, dark and with stones upside down. [Rendering](rendering.md#water)
- **Where those four come to no bed it is looked for from both sides, on flat water as under a swell** (the user's, from a film, 2027-01-01, J136e: "yes, switch on the softer lake bed"). Low by the shore flat water had shown a hard line, a strip
  of dry sand and posts cut in bands. It costs 0.03 ms from the shore on the RTX 5060 Ti and nothing looking down. It takes the place of the bed read beside what hides it, 0.25 or 0.75 m to a side. [Rendering](rendering.md#water)
- **To a camera in it water is a haze, by the one function that lays the scene's** (2027-01-01, J136e), in closed form and in the lake's own colours. Rejected: the grid of light shafts for it, which costs 0.3 ms on the RTX 5070 Ti where this is 0.055, and is for its beams, later;
  a depth that follows the swell overhead, which makes the whole picture breathe; and the code for it in the surface's own program too, which cost 0.01 ms from over the water, where it is never needed. [Rendering](rendering.md#under-water)
- **Seen from beneath, water keeps its rays, everyday at half the size** (2027-01-01, J136e), the user's from pictures of each, with the mark raised from 0.25 ms to 0.65: without them the posts end at the surface. Rejected: the mirror read from the screen, which looking up has too little of what is mirrored. [The numbers](kanban/02-in-progress/rendering/p6-ft-j136e-water.md#the-view-from-below-and-its-mark)
- **What is thin is held only on a surface that keeps a whole turn of the jitter** (2027-01-01, J136e): on water, which keeps four frames, and on a screen drawn anew, which keeps one, it has changed by the next frame, and held it stays as rings and dots. Rejected: a softer filter over the marks, which
  would have hidden the cause. [Rendering effects](rendering-effects.md#temporal-anti-aliasing)
- **Water's rays are traced at half size everyday, and nothing else of it is** (2026-12-31, J136e): with its light at half size too the waves went soft for no less time, and the pass gave nothing without rays. Each small square of
  pixels shares out the slopes of the waves too fine to mirror by and is averaged over itself. Rejected: soft shadows' pattern of directions, which stood in the picture as a grid, and no blur, which printed a tower's edge in dots. That the mirror is
  softer for it is accepted (the user's, 2026-12-31). [Rendering](rendering.md#water)
- **Water's waves are many, drawn at random and summed into tiles once a frame** (2026-12-31, J136e): few enough to sum in the pixels, 14, crossed in a grid the user saw at both levels. By a trial in numbers a patch of those is as like
  itself further off as 0.98, of three tiles of 128 each 0.38 to 0.44, and of 300 with no tile 0.39. Rejected: the 14 bent by slower ones, which left rings, or in groups, still 0.67 to 0.84 alike; and the Fourier transform, as the plain
  sum is 0.016 ms on the RTX 5070 Ti. [Rendering](rendering.md#water)
- **Water is ruffled in patches by the wind's own field, and tuned by two numbers** (2026-12-31, J136e): ripple strength and ripple spacing, in the material and live over it, as the user asked. The short waves are
  a little steeper than the long, against the lozenges that even crests crossed in; steeper still, the water was rougher across the wind than along it, as no sea is. How much the picture is like itself a step along both slants, over the
  water of four moments at a low sun: 0.185 before, 0.176 with these, and 0.163 with a breeze of 0.6, which looks like mist, so it is 0.3. Rejected: waves nearer to one way, or more to one side, which were worse, and heights at random, which did nothing. The controls are for whoever makes the look and are no player's setting. [Rendering](rendering.md#water)
- **A swell lifts the water itself, and is off unless its material asks** (2027-01-01, J136e; the user's, from films of 0.2, 0.5 and 1.5 m): 0.4 m on the test lake, the ground sample's lake calm. Its cost is accepted, 0.21 ms from the shore at 0.5 m on the
  RTX 5060 Ti, over the 0.15 set beforehand, since only water that has one pays. It is drawn by rings of cells about the eye, in order from the furthest in, and so writes no depth. Rejected: the author's own mesh, which would need cells of a metre everywhere; all the
  waves in the pixels, for 0.09 to 0.15 ms more on the RTX 5070 Ti; and an `if` in the one program, which moved flat water by a level in some pixels. [Rendering](rendering.md#water)
- **The numbers of water** (2026-12-30, J136e, best guesses, open to change): 128 waves a tile, four frames of history, and a budget set beforehand of 0.5 ms for the everyday level and 1.5 ms for the full one at 1440p on the RTX 5060 Ti.
- **Its nearer half keeps the materials' fine light and dark** (2026-12-27, J136h, best guesses, open to change), what is finer than its texels alone, gone from 400 to 800 m. Without it the
  ground at 160 m looked out of focus, and all of the materials' light and dark would bring the repeats back.
- **A cluster's far model gives way at 1 km, and its files come in at 1.25** (2026-12-27, J136g, best guesses, open to change), with 20 m of slack either way: at 50 m/s that is 5 s for what
  took 0.17 s from a cold disk. It has 7,000 triangles and 512 of skirt, its edge raised until it is nowhere under the ground. [Terrain](terrain.md#clusters)
- **A far model and its tiles change places as one draw's two halves** (2026-12-27, J136g): the renderer knows a stand-in by a component, and gives it the dither's values the others do not
  have. Two fades side by side would leave a quarter of the pixels with neither half-way through. [Rendering](rendering.md#a-stand-in-and-what-it-stands-for)
- **Four models at most take finer levels in one frame** (2026-12-27, J136g, a best guess, open to change), since each is packed and copied by the frame, and a cluster has sixteen come in at once.
- **A terrain's index is a definition** (2026-12-27, J136a, a best guess, open to change), under `defs/terrain`: a server
  reads it, a client's content is checked against it, and a mod patches it, by the ways there are.
  [Terrain](terrain.md#the-files)
- **A road strip's alpha is its height, and so where there is road** (2026-12-27, J164, a best guess, open to change).
  White is the surface and black the ground the tarmac was laid on, 4 cm under it, to which its broken edge falls, so a
  cut-out, a decal and a blend by relief read the one image. Rejected: a height image of its own, which each of them
  would have to bind. [Terrain](terrain.md#materials)

- **What a lamp does is one function of a seed and the time, and light, sound and sparks all read it** (2026-12-27, J166). A flicker has no state,
  so a recording's stretches agree and nothing drifts apart; its arcs are found by asking for those between two times. A sequence's
  keys are the camera's own kind, and a lamp it holds stays its own until the scene is loaded again, another sequence lights it or a game
  removes the level. How a tube, a flame and a bad contact behave is by best guesses, open to change (`Flicker.cpp`), as is that a light changing by a
  fifth of itself in a frame has come on or gone out. [Lights](animation.md#lights)
- **Flashing is held down by sampling every light at one clock's moments, six a second, and easing between** (2026-12-27, J166, a best guess, open to
  change). Each light on a clock of its own would be calm and their sum not. A light's average is not kept: a flash that falls between two moments is
  not seen, and one that falls on one is seen for longer. [Flashing held down](rendering.md#flashing-held-down)

## Transparency, particles and post-processing

- **Refraction runs a second plan, in the frames that refract** (2026-12-01, J74d). A frame with a
  refractive draw takes the transparent draws out of the opaque pass into a pass of their own, after
  a copy of the colour with its mips; a frame without one runs the plan as it was, the two
  passes left out with their barriers. Taking them out in every frame was rejected: it stores and
  loads the targets and moves the colour's layout twice, for a frame that reads
  no copy. The copy is the frame's size, its mips blitted (0.070 ms at 1920 × 1080 on the 5060 Ti),
  where the Sample Viewer renders the opaque surfaces again into a 1024² target. A refractive surface
  covers what is behind it, unblended and with its back faces culled, since what it lets through is
  already in what it draws; the copy is of the opaque surfaces alone, as the Sample Viewer's is.
  [Refraction](rendering-effects.md#refraction)
- **A particle's picture is a material, lit once a puff** (2026-12-28, J145a). A material file, as any surface has, so a sheet is named,
  cooked, loaded and streamed as other textures are, and the emitter gains one line. Its light is a mean and a slope at the
  puff's middle, worked out in the vertex stage: 3.63 ms for twenty large puffs at 2560 × 1440 on the 5060 Ti, against 8.39
  at each pixel, which is kept for `--best` and good hardware. The four corners' light, interpolated, was tried and left: a lamp in a
  large puff fell between them, and one beside it showed the quad's diagonal. The slope is read as a square and
  not a line, which goes below nothing on the side away from a lamp and was cut off at an edge where the compressed normals' blocks
  showed. The mask keeps the glow's square root for the same reason: one step in 255 of a bright flame shows on
  a night sky; a flame 16 pixels high loses 5 % of its light by it. Two frames are mixed, with no motion vectors
  between them. [Particles with pictures](rendering-effects.md#particles-with-pictures)
- **A flame's sheet holds heat, and its material the colour** (2026-12-28, J145a), so that one sheet burns orange, blue or green
  by a line an artist edits as the game runs. A ramp's stops are worked out at sixteen even heats as it is loaded and follow the material's
  parameters, so a pixel reads two of them, or four to blend in the ramp of a particle's end, whatever the stops. A strip of
  a texture was built first and left: a picture to keep in step with a flame, and a slot, for sixteen colours. A black body of
  1,900 K is a deep orange in the display's own colours, so the pale foot of a flame is given as a colour. What a flame hides is apart from what it
  gives out: flames that only add go to white, or to pink, where they lie over one another.
  [The colour of fire](rendering-effects.md#the-colour-of-fire)
- **A lamp takes its colour from a flame's material by name** (2026-12-28, J194), so a green fire cannot throw an orange light: `flame` in place of `color`, both refused,
  worked out once as the scene is read and saved as the name. The colour is the mean of the ramps over the sixteen even heats, each weighed by how little hot a sheet holds of it,
  taken as the square of how far a heat is below the most: an even mean gave the jet, whose blue is its hottest heats alone, a white light. Weighing by the sheet's own heats would read a texture as the
  scene loads. [The colour of fire](rendering-effects.md#the-colour-of-fire)
- **A flame round what it heats is a volume, and not layers of pictures** (2026-12-29, J196): a sheet whose frames are drums of heats, gone through at each pixel as far as the
  opaque surface. Tried beside it from level, from 25 and from 50 degrees up: two pictures, one before the pan and one behind, are right from level alone, and from above the front one lies over the pan's
  inside; one skirt of mesh loses the fire at the pan's two edges, where it is seen edge on, and four nested ones show as four lines; slices round the axis show as blades. Kept by the
  user on condition of its cost, so four pixels share their samples everyday, and `render.fineSmoke` gives each all of them until the camera is close.
  [Flames with depth](rendering-effects.md#flames-with-depth)
- **A small flame with a shape is dots, and a flame from a nozzle is pinched in the bake** (2026-12-28, J194). A torch's inner cone is a stream of round dots that shrink as they go, so
  no sheet is baked for it; the narrow flame's frames are drawn in towards their foot, which Blender's column leaves as a blunt block.
- **A smoky emitter is sorted on the GPU, and a soft one puts the transparent draws after the
  opaque pass** (2026-12-12, J24). An emitter is sorted when its opacity is above 0, with no switch
  of its own: one of light alone needs no order, and one that hides what is behind it is wrong
  without one. The sort is bitonic, on the GPU, since the CPU never reads the pool back: each run
  of 512 slots in shared memory, then the merges across runs, rather than every step from global
  memory (36 dispatches for the largest emitter, not 136). Softness is an emitter's `soft`, 0 by
  default, so the frames without it keep the transparent draws in the opaque pass; one with a soft
  emitter in view runs them in `soft-transparent`, the refracting frame's pass without the copy,
  reading the depth the opaque pass left. Making every particle soft was rejected: every frame
  with particles would store and load the targets again. [Particles](rendering-effects.md#particles)
- **glTF's `BLEND` is `mesh`'s `alphaBlend` variant, its alpha coverage** (2026-12-01, J58b). A
  `BLEND` material is shaded as any `mesh` material and drawn among the transparent draws through
  their transmissive blend, its light times its alpha added and what is behind multiplied by one less
  it, so no blend state is added. MetaHuman's overlays' own Unreal materials (the occlusion's
  modulation, the tear line's translucency) are taken as library materials over it, not reproduced. A
  blended surface that reflects nothing, a black dielectric with no specular, gathers no light, which
  would come to none: the eye's two overlays over a frame-wide eye cost 0.626 ms lit and 0.177 ms so
  on the 5060 Ti. [Transparency](rendering-effects.md#transparency)

- **glTF's `MASK` is a masked blend; `doubleSided` is glTF's** (2026-12-03,
  J59a). A masked material is `mesh`'s `alphaTest` variant, drawn with the opaque surfaces, cut
  at the cutoff (J59d; by alpha to coverage while the engine had MSAA); the depth prepass and the cascades draw it by programs of their own that compute
  the same coverage, rather than leaving it out of the prepass, so the ambient occlusion and the
  outlines see the cards. Back faces are culled by material, opaque and blended alike, and drawn where
  glTF's `doubleSided` says, as the specification has it, though Blender writes it for every material
  whose Backface Culling is off, its default: such a model is double-sided unless its material or its
  library file says otherwise (the conservative reading of the format, recorded for the user). Two
  choices kept narrow: a refractive material's back faces stay culled whatever it says, since what it
  lets through is read from the opaque copy; and a masked material is drawn indexed, off the meshlet
  path, until foliage or the cost of a groom asks for masked meshlet programs (J59b). A double-sided
  draw by meshlets culls none by their cones. [Alpha-tested
  materials](rendering.md#alpha-tested-materials)

- **A masked program whose coverage files are not one build's draws its masked materials opaque**
  (2026-12-03, J59, the batch's cross-review F10). `mesh` is paired with the masked depth programs
  only where its descriptor, its stages and theirs come from one asset mount and its fragment stage
  declares the bit of the descriptor's masked variant; otherwise its masked materials are drawn
  whole in every pass, with a warning. Rejected: refusing the program, which for `mesh`, the
  default, would stop the renderer for a mod that restyles its shading; and pairing by the
  program's name alone, which let a mod's colour stage cut out other samples than the depth.
  [Alpha-tested materials](rendering.md#alpha-tested-materials)

- **Ambient occlusion is off on a CPU device by default** (2026-11-13). It runs the depth prepass,
  which on lavapipe took a test frame from 44.2 ms to 53 ms against a 50 ms budget; hardware has it
  on. The smoke test and the reference views therefore draw without it, except the post chain's
  view, which asks for it. [Transparency, particles and post-processing](rendering-effects.md)
- **Stencil and an object ID buffer, both** (2026-11-11). The stencil, on a `D32_SFLOAT_S8_UINT`
  depth target (reversed-Z needs float depth), is the cheap mask the hardware tests before shading,
  for crisp outlines and for keeping post-processing off chosen surfaces. The ID buffer, written by
  the depth prepass, is the flexible one any pass can read, for wide, soft highlights; its cost is
  the prepass running whenever outlines are on. [Transparency, particles and
  post-processing](rendering-effects.md)
- **A grade is applied to the display's colours, after the tonemap** (2026-11-13). The table is
  looked up with the tonemapped colour encoded sRGB, what a screenshot holds and a grading tool
  shows, so a grade made from a capture is that capture graded, which the `graded` reference frame
  checks. The tonemapper is fixed (Khronos PBR Neutral), so what a display-space table cannot reach
  is little, and the format is the `.cube` that grading tools write. [Transparency, particles and
  post-processing](rendering-effects.md)
- **What is transparent is drawn again for its depth, in a frame with a lens** (2026-12-30, J22). A second target in the transparent pass was the
  plan and cannot be: every transparent program blends by dual source, and with that a device has one target. The second draw leaves the light it
  scatters out, costs nothing without a lens and changes no program that is drawn without one. The two circles of a pixel are mixed by their radii and
  only between a quarter and three quarters of what counts, a best guess: mixed evenly, a clean window near the camera
  softened the subject seen through it. A layer of its own, blurred apart and laid over the frame, would have both right, and
  wants another image, another gather and temporal anti-aliasing of its own. [What is transparent](rendering-effects.md#what-is-transparent)
- **Depth of field's near field has a target of its own and is found by tiles** (2026-12-30, J22), the widest circle over each tile and its
  neighbours (McGuire and others, "A Reconstruction Filter for Plausible Motion Blur", 2012; Jimenez, "Next Generation Post Processing in Call of Duty:
  Advanced Warfare", 2014), and four neighbours share out one spiral of taps. One level and not two: gathering from a half-size image that holds its circles takes 0.23 ms, and 0.11
  to make that image and the tiles, where it took 0.56 from the frame itself, which pays for part of what was added. What the taps leave between them is filled by a mean of nine
  samples in the mix, as wide as the circle asks: a median of three by three loses a point of one or two pixels, the brightest of them makes it uneven, and sixteen
  neighbours for four left a pattern on the screen and ragged edges.
- **Depth of field, then motion blur, then bloom** (2026-12-30, J140). A circle is chosen by the depth at its pixel, so the lens needs the frame before anything is drawn along its way; and a lamp
  glows as the streak or the disc it is drawn as. Motion blur is after McGuire and others ("A Reconstruction Filter for Plausible Motion Blur", 2012), Guertin and others ("A Fast and Stable
  Feature-Aware Motion Blur Filter", 2014) and Jimenez (2014): tiles of the longest sweep, and what passes before a pixel gathered apart from its own blur, so what stands still stays clean. What moves together is one picture
  whatever its depths: by depth alone a camera's sweep cut the hall up at every edge. One level, the full one being the recorder's many samples, which leave it out so that the two do not
  add. In play it is off until the player asks. What is transparent goes by what is behind it: J22's second drawing gives a depth and no motion, and costs 0.24 ms where there is no lens.
  Best guesses, open to change (`post.glsl`): a sweep of a thirty-second of the frame's height each way at the most, 16 taps, a shutter of a half in play. [Motion blur](rendering-effects.md#motion-blur)
- **Lens flares are taken from the frame, and are a camera's** (2026-12-30, J140): from the light on the screen past four whites, so a light half behind a wall flares by half with no ray or query, at the price
  that one out of the frame gives none. They ride on bloom's image, so the output pass has nothing new and what is unprocessed has none. A shot or a camera has them, and the player has no setting: a pilot's eye has no
  glasses to mirror a lamp. Best guesses, open to change (`post.glsl`, `lens_flares.frag`). [Lens flares](rendering-effects.md#lens-flares)
- **Bloom is taken from the blurred frame** (2026-12-30, J22): the blur goes over the copy the particles' light is drawn on, before the bloom chain, and not in the
  output pass. [Depth of field](rendering-effects.md#depth-of-field)
- **A particle lands on what the camera sees, by this frame's own depth and normals** (2026-12-27, J167, the user's sparks). The prepass is
  before the step, so no surface is a frame old. What decides is the surface's plane, crossed in the step, and not how deep behind the picture the
  particle is, which says pillar and floor alike and grows without end on a floor seen aslant. A ray for each was not needed: in the hall and in
  `scene/sparks.yaml` what a screen does not know is not missed. It stays with
  [J145c](kanban/03-done/rendering/p4-ft-j145c-particles-pushed-and-stopped.md) for a view that does miss it. Best guesses, open to change (`particle_landing.glsl`): of its
  speed into the surface a spark keeps 0.2 to 0.4 and of its speed along it 0.65, is thrown aside by up to 0.35 of the first, keeps 0.6 of the life it had left at each
  landing, and lies where a hop would last less than 0.05 s. [Particles that land](rendering-effects.md#particles-that-land)
- **What pushes particles is a field of its own, that knows nothing of them** (2026-12-29, J145c). `fields.glsl` says what the air does at a place and what pulls there,
  from whatever frame a reader keeps its places in, so leaves can bend to the vent that blows dust, by the same function. A field of air is a speed to be dragged to and
  not a push, as the scene's wind is, so nothing outruns it and heavy things stay by it. It is taken at the middle of each frame's step, the rest of which stays in closed form: taken at its
  start, a whirl threw dust out by the frame rate. The scene's own breeze stays apart (`wind.glsl`): it has no place, and every plant asks it. A wind comes back
  round its sides, so that dust does not heap up where it ends. Best guesses, open to change: the others whole within half the reach, a whirl fastest a quarter of it off, six waves in a turbulence, each 0.7 as long as the last. [Fields](rendering-effects.md#fields)
- **What a particle leaves is born in a slot that is its own** (2026-12-29, J145c). Births on the GPU are counted as a rule by an atomic, and which comes first is
  then chance: another order, and another picture, each run. A slot for a slot needs no count, no indirect draw and nothing read back, at the price of one wisp
  at a time for each slot, and of slots that stand empty. [What a particle leaves](rendering-effects.md#what-a-particle-leaves)
- **A ribbon's joints are the emitter's own particles** (2026-12-29, J145b). Each is joined to the next born, which the ring of slots already says, so a trail is stepped, pushed, culled and
  lit as any emitter is, and adds one vertex shader. A list of places kept beside the pool was the other way, and would have had each of those again. The price is a strip no
  smoother than its `rate`: a fast turn needs more of them. Best guesses, open to change (`ribbon.glsl`, `Particles.cpp`): the inside of a turn takes 0.4 of the shorter part, a turn sharper than a
  square corner ends the strip and begins another, and three births' time without one is a gap. [Ribbons](rendering-effects.md#ribbons)
- **Debris is read back and drawn as any model is** (2026-12-29, J145b). The other way was for the GPU to write its instances, their motion and the rays' structures itself, as it does for
  [still things](rendering.md#still-things-chosen-by-the-gpu): nothing read back, and a second path through each of those to keep right. A thousand pieces are 32 KiB, and the copy is two frames old, which is the
  same in every pass and in every run. Rays see it for the same reason: left out of them, it casts no shadow where the sun's are traced. Best guesses, open to change (`Debris.cpp`): a piece is two
  thirds of the way to lying flat in 0.05 s. [Debris](rendering-effects.md#debris)

## UI, input and localisation

- **A joystick is named by its device** (2026-11-12). A bound joystick is named by its device's
  GUID, so a binding follows the device wherever it is plugged in, and defaults are unchanged
  ([bindings as settings](ui.md#bindings-as-settings)). Two devices of one model share a GUID;
  telling them apart from run to run needs more than its path, which changes as it is plugged in again. [UI, input and
  localisation](ui.md)
- **An action is read for one player by naming their device** (2026-12-29; J198, for Lexagon). Each read takes an
  `Input::PlayerDevice`, all of them by default, rather than each player having an `InputSystem`. With one each, a game
  would define, bind, rebind, save and push contexts once a player and keep them alike, and could not ask who pressed
  the button to join before that player had one. The read names the device and not a player's number, so who has which
  is held once, by the game. A binding has no gamepad's number: it is on whichever the read names. A second
  gamepad of another model stays a joystick as well, since GLFW has mappings for some flight sticks, whose saved
  bindings must read as before. [UI, input and localisation](ui.md#several-players)
- **Rumble is the kernel's force feedback, beside GLFW, and no library for all input** (2026-12-29, J149). GLFW 3.5.1 has no
  call that shakes a gamepad, and SDL has, with gyros and touchpads; but the one thing against going round GLFW was finding
  the pad it has. GLFW holds each slot's event device in a field its interface does not give, so a file of ten lines
  compiled into GLFW reads it (`source/external/glfw/JoystickPath.c`). That is GLFW's own answer and no guess by GUID or by the order devices came in,
  and a GLFW that moves the field fails the build. SDL is to weigh again if [typing in Japanese and
  Chinese](kanban/01-to-do/ui-and-localisation/p3-ft-j151-typing-in-japanese-and-chinese.md) wants it too. [Rumble](ui.md#rumble)
- **A shake answers a cue, and the game says whose hands it is in** (2026-12-29, J149). A shake is a definition of its own beside the
  sound for the same cue and not a field of the sound, since one may be had without the other. The mixing is the engine's and not
  the kernel's, whose rumble has neither a fade nor a bound a player sets. The strength is listed among the display settings, as the
  subtitles' are, so a game's settings screen shows it with no code. The numbers are best guesses. [Rumble](ui.md#rumble)
- **MIDI is the kernel's own sequencer, by a small client of ours, and neither a library nor JACK** (2026-12-30, J207). What decides it is a
  message's time: a game judges a player by it. Read in the sources that day:
  - **By JACK the time comes late.** PipeWire's JACK hands a message on one whole cycle after it came (`diff` and `offset` in its 1.6.12
    `alsa-seq.c`): 21.3 ms at the user's 1024 frames, and from 0.7 to 43 as other programs change that. It takes the messages from this same sequencer.
    A program that is JACK's client besides needs a JACK there.
  - **libremidi 5.4.3** does hand on JACK's index in its block, alone or as nanoseconds, but not the cycle it is late by. Over the sequencer
    it either stamps a message as its own thread wakes, or by the kernel from a start it has to be asked for; it loses messages with a line in
    a debug log; and sending ahead (`schedule_message`) is not implemented there: it sends at once. Its headers for it, ALSA's, are not in the devenv.
  - **The sequencer** stamps each message as the instrument's bytes come in, tells of ports that come and go in the same
    stream, and its interface is the kernel's own header (`sound/asequencer.h`). It takes 400 lines and no dependency.
    A sanitised run meets none of the leaks of PipeWire's JACK.

  **Sending** is why it stays the choice (the user's, 2026-12-30: "it will need to send MIDI eventually"). The kernel keeps what it is given ahead and
  sends each at its time with the program asleep, and takes back what has not gone (`SNDRV_SEQ_IOCTL_REMOVE_EVENTS`). It looks at its queue 1000
  times a second unless asked for more, to 6250: 400 ticks of a MIDI clock given ahead, to a port of our own, went at most 0.84 ms late at the first
  and 0.16 at the second. A message to send is the one there is, with its time and its port. Windows wants another way in, libremidi's perhaps.
  [MIDI](ui.md#midi)
- **MIDI is in `input`, and its messages are the game's to take** (2026-12-30, J207). It needs the mixer's clock for nothing, each having its time by the
  steady one, so `audio` and `input` do not know each other. It is no `InputSystem` device: an action is read once a frame and has no time.
  The shell makes none, so a game that wants none has no thread and no port for it. [MIDI](ui.md#midi)
- **Another's MIDI clock is followed by a line fitted to its ticks, and what is off it is explained before it is believed** (2026-12-30, J207; that the engine follows is the user's). The line is the least squares one, tick by tick,
  which with its gains held is a phase-locked loop of the second order: it locks as fast as can be, and is steady after. That loop alone will not do: one steady against a computer's jitter
  is 10 ms and more late in a change of tempo, and a lost tick pulls it out for a crotchet and leaves the place wrong for good. So Page's test (1954) finds that ticks are out by more than jitter, and whether they
  are late by whole ticks or by more each time says which it is. The noise is measured, since gear's goes from 0.04 ms to 5. Its numbers are best guesses, tried on simulated gear and not yet on any real.
  It is in `input`, which so needs `time`, and `time` stays free of MIDI. A clock that falls silent leaves the music going unless the game asks otherwise: a loose cable should not end a performance. One that asks
  for a stop has it stand until it is started again, where the gear got to meanwhile being a guess. [Following another's clock](ui.md#following-anothers-clock)
- **What is sent by MIDI is given to the kernel two seconds ahead, and a clock goes one way a port** (2026-12-30, J207; that it plays parts and keeps gear in time are the user's). A thread of ours that woke for each tick would be late as the machine is busy; the kernel is not.
  - **Two seconds** is longer than any frame should be. What is given is taken back by its time, but for the next 10 ms, which might go between the taking and the giving and so be sent twice. All is worked out before it is taken back: the other way about, one tick in 4700 went 7 ms late while following.
  - **Half a tick out is a jump.** Less is taken up by the ticks to come; more, and whoever follows would take it for a lost tick.
  - **The clock goes one way a port**, by its name and in the whole program: gear may send it back, and the music would follow itself. Notes go both ways, since a game that hears a piano and plays a part on it, by its one USB port, is what this is for. What comes back is not marked: MIDI does not say where a message is from, and a guess by its bytes and its time would now and then take a player's own note for an echo, which is the game's to weigh.
  - **The end of the program is a hook on its signals** (`Platform::AtSuddenEnd`), since the kernel drops what a dead client had waiting and lets nothing go for it. The releases are written by the handler, straight to the sequencer.
  - **`kill -9` is not answered.** A second process that watched could let go, for a process to every game that sends. MIDI's active sensing could, for gear that knows it, which then goes silent 0.3 s after we do; it also cuts what the player holds as we close. Neither is worth it until it is asked for.

  [MIDI output](ui.md#midi-output)
- **System exclusive messages are sent, of any length, in pieces of our own timing** (2027-01-02, the user's; J248: "I want to be able to send and receive SysEx data to and from synthesisers and samplers"). It was ruled out before, as it can change what an instrument has stored; so nothing of the engine's sends one unasked.
  - **The pieces are ours, since the kernel does not wait for the cable.** Read in Linux 6.18 (`sound/core/seq/seq_midi.c`, `sound/core/rawmidi.c`): a port has 4096 bytes waiting for its cable, and what comes as it is full is dropped with a line in the kernel's log and no error to who sent it. The sequencer's own memory for a client is at most
    2000 cells of 28 bytes, and an event of more than it has is refused whole. So each piece is an event with a time of its own, no faster than the cable, and a message is no more than 500 cells ahead.
  - **A piece is 28 bytes unasked**: one cell, and 9 ms of the cable, so a clock's tick never waits longer behind one, and is mostly sent before it.
  - **An output subscribes to its port** before it sends. What goes straight to a hardware port that nobody has subscribed to is dropped with no error (seen on the user's own machine, 2027-01-02).
  - **The end of the program sends `F7`** by the hook that lets go of the notes. `kill -9` leaves the message open, which most gear ends at the next status byte.
  - **One question at a time a port**, for all who use it, since an answer does not say whose it is. Each asker having a port of its own would not help: the instrument answers on the one.

  [System exclusive messages](ui.md#system-exclusive-messages), [asking](ui.md#asking-an-instrument)
- **A mod's script has the instruments by a grant of its own, and is told of what comes** (2027-01-02, J248; that a mod controls an instrument from a panel with tabs is the user's).
  - **Of the client's scripts alone.** The world is to come out the same with and without an instrument, and the server has none.
  - **An answer is an event, and its bytes are read by the handler.** An event's own memory is 64 KiB in a script, and a sampler's dump is not. A call that waited would stop the frame.
  - **The engine asks, matches, waits and asks again**, and not each mod: two mods at one port would take each other's answers.
  - **The player can turn it off for a mod, and it is on until then**, as every area is ([files and mods](#files-packs-and-mods)). Whether a port was the player's choice is not checked, which would take a chooser of the engine's own.
  - **The ways makers pack data are a library in the mod's language**, not imports: they are arithmetic, and a mod may need one that no other does.

  [A mod for an instrument](midi-mods.md)
- **A game replaces the shell's defaults, and its own screen edits the bindings** (2026-12-13, the
  user's; J120). The shell's actions are ordinary ones in the input system, so a game sets its
  defaults and lists them among its own controls; the engine has no controls screen.
  [UI, input and localisation](ui.md#the-shells-actions)
- **A text names the action, and shows the input it is on** (2026-12-13, the user's; J121), on the
  device the player last used. The names of inputs are the engine's, in its languages.
  [UI, input and localisation](ui.md#naming-an-input)
- **The UI draws into an overlay the renderer reads** (2026-11-12), not a Vulkan render interface
  for RmlUi inside `render`, nor RmlUi's own backend. The overlay (`render/Overlay.h`) is a plain
  draw list, so Vulkan stays private to `render`, and the UI suite reads what a document drew
  without a device. [UI, input and localisation](ui.md)
- **RmlUi is used through its own interface** (2026-12-10, the user's). The shell and a game reach
  RmlUi's context (`UiSystem::Context`); `ui` keeps only what RmlUi cannot: its adapters to the
  VFS, the log, the string tables and the overlay, data models bound by reflection, and the
  generational document handle. [UI, input and localisation](ui.md)
- **Data models read reflected types in place, from snapshots** (2026-11-12). A screen binds any
  type registered with Reflect, with no code per type, and reads presentation's copy of what a
  snapshot carries, never the world (`SimWorld::ShowInSnapshots`). The model is told only when what
  it shows has changed, so a still screen costs a comparison a step. [UI, input and
  localisation](ui.md)
- **String tables merge key by key, and the language is a setting** (2026-11-13). A mod's table at
  the same path changes the keys it names and keeps the rest, with no patch files. Arguments are
  `std::format`'s, by position, and a translation is held to its base text's arguments as it is
  read, and one whose format a call's arguments do not suit falls back to the text below it
  (2026-12-10), so no translation can show a pattern in place of its text. The language is the player's setting, chosen at
  the first start from the environment's locale and kept (2026-11-27, the user's); a test's run (the
  smoke test, a fixed frame step) never reads the locale, so it reads the same on every machine.
  [UI, input and localisation](ui.md)
- **A game ships the fonts for its scripts** (2026-11-27, the user's). The engine's fonts (Roboto,
  Hack, Droid Sans) have no Chinese, Japanese or Korean, so Manifest's Japanese table drew as boxes.
  Every face under a game's or a mod's `fonts/` is loaded as a fallback after the engine's, and a
  character no face has is logged and counted a problem. Rejected: the engine shipping a CJK face,
  which would put several megabytes and a third-party licence into every game's assets for the
  scripts one game uses, and a choice of subset only the game can make. [UI, input and
  localisation](ui.md#the-game-ui)
- **`em` draws in Roboto Italic, Tracy's copy** (2026-11-28). RmlUi gives a style its family has no
  face of nothing to draw with, so the engine loads an italic of its UI family. Roboto Italic 3.009
  is taken from the Tracy pin (`profiler/src/font`), the family's only italic among the dependencies,
  under the SIL Open Font License its name table states, which travels beside it
  (`assets/fonts/Roboto-Italic-OFL.txt`). It is the regular weight beside the UI's Medium, as no
  Medium Italic is in any dependency. A text with no face was already reported: RmlUi logs each one
  it lays out, naming the element and the face, and the UI counts it a problem, so no font engine of
  the engine's own wraps RmlUi's to report it again. [UI, input and localisation](ui.md#the-game-ui)
- **The game UI follows the palette by RmlUi's themes** (2026-11-28). The base's plain rules are
  Mocha's, and each other variety is an `@media (theme: <name>)` block restating the rules that
  carry a colour, activated by the palette's name; Mocha has no block, so a run that never changes
  the palette draws as before. RmlUi 6.3 has no variables, so the blocks are the cascade's.
  [UI, input and localisation](ui.md#the-game-uis-palette)
- **The console is a CPU module of its own** (2026-12-10, the user's; devtools review, finding 1).
  `console`, namespace `Jettison::Console`, holds the text console, which needs only `core` and
  `reflect`; `devtools` keeps the ImGui window, the views and the theme, on it. Inside the ImGui
  module it was in no build without presentation, so a server and Manifest's terminal console on
  the CPU engine had none. The palette's plain half stays in `devtools` for now.
  [UI, input and localisation](ui.md#the-console)
- **The UI's edges are smoothed by four samples a pixel, its layers and clip mask too** (2027-01-02, J245). Three ways were weighed. Samples let two shapes that meet share each pixel's out exactly, whatever cuts, turns or mirrors them, for 0.08 ms at 2560x1440 on an
  RTX 5070 Ti, the same however much is shown. A soft rim a pixel wide on each shape costs next to nothing, but two rims that meet let a quarter of what is behind through, a line between every border and its picture, and the clip mask stays in or out. A shader for a rounded box is the smoothest and as cheap,
  but draws no ring that a picture is cut by, no arc, no turned fill, and would have RmlUi's boxes made another way. Eight samples cost 0.184 ms and looked the same at six times the size. [The game UI](ui.md#the-game-ui)
- **A display's value glides by a stylesheet's `transition`, and the true one is there at once** (2027-01-02, J245): the one thing an author may know already, and it works for whatever `data-style` sets. Rejected: an attribute of our own with a time, and a value smoothed before it is published, by which a rule
  would be late. [The game UI](ui.md#the-game-ui)
- **The engine cuts a subtitle's rows, and by columns, not by the font** (2026-12-27, J150; best guesses, open to change:
  42 columns, 17 letters a second or 6 of Chinese and Japanese, a second at least). RmlUi breaks at spaces or
  anywhere, which is wrong for Japanese, and two rows at most needs the rows known before they are drawn. By columns
  the parts are the same whatever the font, size and window, so a line keeps the same times for every player; the cost is
  that a document must leave room for a full row. Rejected: ICU or another library's line breaking, a dependency for a
  table of marks. [Subtitles](ui.md#subtitles)
- **A line's text is found by its voice's file name** (2026-12-27, J150), as its lip sync is, so nothing pairs the two. What
  plays once on the voice bus is a line, asked of the mixer, so every way to play one has words with nothing more said.
- **Subtitles are on until the player turns them off, and captions off until they turn them on** (2026-12-27, J150; the first a best
  guess, open to change). Whoever needs them cannot always find the setting without them.
- **A film's subtitles are SubRip files beside it** (2026-12-27, J150). A number, two times and the text: the simplest
  format that every tool writes. Rejected: WebVTT, whose styles, regions and cue settings a game's document would
  have to ignore; and a track in the film, which would put every language in every copy and a film's cook behind a translation.

## Audio

- **A mechanism sounds as its clip's events** (2026-11-13). An event sound (`Audio::EventSound`)
  answers a clip's event (`clamp.closed`), and is heard from where the entity playing the clip is. A part is then heard as it is seen to move, and for every
  entity that plays the clip, not only the player's. [Audio](audio.md)
- **Ogg Vorbis is played by stb_vorbis inside miniaudio, patched, and that one library is fuzzed** (2026-12-31, J213). miniaudio reads
  it already, and by a patch rather than a decoder of our own a game that decodes by the engine's miniaudio has it too. Rejected: libvorbis, which needs libogg besides.
  - **Their newest, not the 1.22 miniaudio carries**, by a commit of their `dev` branch. Most of what was mended here in 1.22 they have mended since October 2026, 5.1 among it, and our patch is 11 lines on theirs for 37 on
    1.22. Not their release, 1.25, which has an open crash (their issue 2073) that `dev` mends. Their newest as it comes is no good either: it refuses a file with a cover's picture. [What is left](faults-of-others.md#stb_vorbis)
  - **Read whole as it opens**, not streamed: only its last page says its length, and stb_vorbis given pieces seeks back by decoding from the start. A song is a few megabytes.
  - **Fuzzed, though it is not ours**, against the rule for every other library: players bring their own files, and though it is mended upstream, and lately often, its newest version had new faults that the target found within minutes.
  - **A length is not believed because a file says it.** What is decoded whole is allocated by it, so it is bounded by what the file's bytes could give, and by four hours of stereo (a best guess).
- **A film's sound is decoded by libopus directly, not through miniaudio** (2026-12-21, J123).
  miniaudio's Opus decoder reads Ogg Opus files through libopusfile, which needs libogg and libopus
  besides; a WebM holds bare Opus packets, which libopus decodes alone, and the PCM goes to miniaudio
  as a streamed sound. One library, not three, and miniaudio's Opus stays off
  ([video](kanban/03-done/rendering/p3-ft-j123-video-on-a-screen.md)).
- **A sound's velocity is its proxy's, from the last step's move** (2026-12-24, J21). `Physics::Velocity` is relative
  to a body's local frame, is not in the snapshots and is absent from what rides on rails; two snapshots'
  places are in one frame for all of them and are there already. A step that jumps is recognised by its change of
  speed and given no speed of its own. The listener's is that of what carries its camera, not the camera's own
  movement, which a cut or a swing would make a chirp. [Audio](audio.md#doppler)
- **Doppler and the muffling filter are the engine's, over miniaudio's pitch and node graph** (2026-12-24, J21).
  miniaudio's Doppler has no bound, and its low-pass is set by writing coefficients its mix reads unguarded. The
  engine works out one pitch and gives it to `ma_sound_set_pitch`, and its filter node takes one atomic amount.
- **What stands before a sound is one ray through the snapshots, four sounds a frame** (2026-12-24, J21), asked through an
  interface so audio links no physics, and eased over 250 ms, which hides that a ray says only yes or no. An
  entity's sound is occluded unless it says otherwise; an event's only if it says so, since what is placed at a berth
  is often inside the platform's body. [Audio](audio.md#muffling-and-occlusion)
- **A bus gives way to what is heard on another after the player's volume** (2026-12-27, J147; a best guess, open to change).
  Before it, a voice the player has muted would still push the music down, for no reason they could hear. The cost is that
  a voice turned well down may fall under the rule's threshold in its quiet parts. The rules are given as the
  audio system starts, so the mix thread reads them with nothing shared. [Audio](audio.md#giving-way)
- **A sound that asks for a value takes the place of those that ask for none** (2026-12-27, J142, a best guess, open to
  change). Of the sounds for one cue, one whose `match` is met plays instead of the common ones, so a surface nobody recorded
  is heard and a recorded one is not heard twice. The alternative, a list of what the common one leaves out, would be edited
  for every surface added. [Event sounds](audio.md#event-sounds)
- **A surface is named on the shape, not on the body** (2026-12-27, J142, a best guess, open to change). A shape is a definition,
  so the name is in no save or hash with nothing done to keep it out, and a compound's parts each have one at no more cost,
  since a pick already says which part it hit. What is underfoot is found by a ray as the step is heard, not kept by the
  character, so physics gained no state. Two bodies of one shape and different surfaces need two shapes. [Surfaces](physics.md#surfaces)

- **A room's ring is the engine's own reverb, not verblib** (2026-12-28, J148; the user has heard both, and leans towards our own). verblib 0.5 (MIT-0 or
  public domain, in miniaudio 0.11.26's `extras`) was read and measured first. Its delays are fixed, so its first echo comes 25 ms after a sound in a cabin
  and in a hangar alike, where the engine's comes at 4 and 41; its shortest ring, by the settings it documents, is some 0.6 s, where a cabin's is 0.25;
  and its settings are plain numbers its mix reads unguarded, which click as they change, so it would have needed most of the
  same node about it. It costs less, 0.14 % of a core to 0.23 when the two were compared. The engine's is one class behind two calls, so another can still take its place. [Rooms](audio.md#rooms)
- **A room is a box by its entity's transform, and what it sounds like a definition** (2026-12-28, J148, a best guess, open to change). Boxes
  that name one sound and meet are one room, which a tunnel's bend and a cave need, so no other shape is wanted. The smallest box has a place first, for a room in
  a room needs no order written down. [Rooms](audio.md#rooms)
- **Doors are placed by hand, as empties in Blender, and nobody writes down what they join** (the user, 2026-12-28, J181). A model's rooms and doors are read from its rig where it stands, not made into entities: nothing to
  make, reload or tidy up. A mouth is a door nobody shuts, and in a scene's file one word on the box. Rejected: links by name, which two ships docking would have to rewrite. [Doors](audio.md#doors)
- **Three rooms are heard at once, each sound rings in one, and it sends straight to that room's ring** (2026-12-28, J181). A twin of every bus carried the sends before; for three rings that would be twelve, and it cost 5 µs more for one.
  The bus's volume and what a rule lowers it by go into the send instead. [Rooms](audio.md#rooms)
- **The rings give way to speech by 6 dB**, tails too (the user, 2026-12-28, J181, and kept once they had heard it: it "helped with voice clarity"). The rings stay as loud as their rooms have them; twice that was heard as a lot. [Giving way](audio.md#giving-way)
- **A sound in another room comes by the shortest way through the doors, pulled tight, and no step is let into it** (2026-12-28, J185; the numbers are best guesses, open to change by ear). Which side of a door one is on goes by the door's middle and not by the boxes, which are drawn by hand and
  overlap, for there the way by the door is the straight line and nothing is left to ease. Two ways much alike are both heard, by their lengths and not over a time, so a camera's cut has nothing to catch up with. Rejected: easing the place a sound is heard from, which lags behind whoever walks; and
  two copies of a sound for two doors, which is twice the mix. [Audio](audio.md#the-way-it-takes)
- **A room with no door has no walls** (2026-12-28, J185, a best guess, open to change). A wood or a yard is a place that rings and nothing stands round it, and a level whose rooms were drawn before there were doors sounds as it did. A room with one door shut is walled in. [Audio](audio.md#the-way-it-takes)
- **What a wall lets through is its surface's, in a definition of audio's own by the surface's name** (2026-12-28, J185). Physics knows a surface by its word alone, as it does for a tyre's grip and a footstep, and the rooms' own absorption can go in the same file. It is for walls between rooms only: a body before a sound in the
  listener's own room muffles it as it did, whatever it is of. [Audio](audio.md#through-the-wall)
- **A room says what its walls are of, by one word, and what it leaves out is worked out from its boxes** (2026-12-29, J187, the numbers best guesses, open to change by ear). A floor and a ceiling are the walls' but where they say otherwise, and walls of none an ordinary room's, so a file with nothing
  in it still follows its size. What is written always wins, so a room set by hand does not move. An absorption is its surface's, in the file that says what a wall lets through. Rejected: asking the collision's surfaces by rays, for a baked collision file names none and a server's shapes
  are not the room's; and counting a door as open, which would have a room's ring go by who left it so. [Audio](audio.md#what-a-room-is-of)
- **First reflections are taken out of the ring, not laid over it** (2026-12-29, J186, the numbers best guesses, open to change by ear). As the walls would have it they are as loud as the sound itself by a wall, and would be the louder part of every place whose `amount` was set by ear before there were any. So they are of that amount too,
  the ring gives up as much energy as they have, half at most, and those that come together are weighed as one, or the middle of a small cabin would be a tin pipe. For the eight loudest sounds and no more: six shared by the rest, which the research had, would lie under eight louder ones. Fewer, down to none, is one setting and not a second
  way of doing it, as each sound costs the same. A delay moves between samples, for crossing from one to another, as an echo does, would be a flutter so near its sound. [First reflections](audio.md#first-reflections)
- **A sound is fixed to a structure by one number, and what it is fixed to is where its entity hangs** (2026-12-29, J189, the numbers best guesses, open to change by ear). A share, 0 unless it says, as its share of the room is, so no sound that was there before changes and what hangs from a ship without touching it, a voice, does not come through its hull.
  Rejected: everything under the entity as fixed, and naming the structure in each sound. It is heard by whoever is in the structure's rooms, the same on both sides and at any distance, which is how a hull is heard and costs one filter for all sounds together. [Structures](audio.md#structures)
- **A scene with a structure and no `air` has a vacuum outside, and nothing crosses it** (2026-12-29, J189, a best guess, open to change). A scene with no air was already said to be a vacuum's, but was heard as if it were not, and content was written so. A structure is new, so having one is what makes the engine hold to it: no switch to set, and no level that has none is
  altered by a bit. Rejected: a pressure of 0, which the scene refuses as a second way to say it; and air for each room, until a game lets it out of one. [Audio](audio.md#a-vacuum-outside)
- **A helmet is a shell and a few pitches, not a small room** (2026-12-29, J189, the numbers best guesses, open to change by ear). The engine's reverb starts at half a metre across, and in so small a space echoes run together into pitches. What is the wearer's own says so, and flat sounds pass the shell by, so a radio needs nothing said.
  The shell is on what comes round the listener as well as on each sound, so the tail of a hall goes dull as the helmet goes on. Rejected: a muffle on a bus, which dulls the wearer's own voice with the rest. [A helmet](audio.md#a-helmet)
- **The air's loss is a few taps, and an echo is found by rays round the listener** (2026-12-28, J184; the user chose the echo at twice what the face sends back). The filter that muffles a sound has one number and could not follow the air within a decibel at every distance; a filter of the shortest delay, worked
  out from the loss itself, does, in four to nine taps up to 100 m. Echoes are looked for from where the listener is and not from each sound, so two rays a frame serve all of them. Rejected: an echo for every sound, which is twice the mix for what nobody hears, and faces placed by hand, for
  the ground is already there to be met. [Outdoors](audio.md#outdoors)
- **The mixer's resampler is the engine's, giving miniaudio's samples to the bit** (2026-12-28, J182). miniaudio runs every sound and bus through its linear
  resampler a sample at a time, pitched or not, which was 58 % of the mix. It takes another through its own interface. A
  sound at its own pitch is copied, and 40 of them mix in 52 µs for each 10 ms, not 137; pitched, in 95, not 152. Dividing four at once was tried and was slower.
  The loop that gives a sound its gains, the next dearest, has no such way in, so it is patched (`miniaudio-gains.patch`): 34 µs, to the same bits.
- **A room rings by eight lines on every machine, and there is no setting for it** (2026-12-28, J183, open to change by ear). Sixteen everyday and eight for slow machines was the plan. With two more all-passes before
  them eight are as dense as soon, and as even to within half a decibel, for 6 µs where sixteen take 13 and the ring before took 26. A setting would have changed nothing that is heard. [What is built](environmental-audio.md#what-is-built)
- **Past its `maxDistance` a sound goes to nothing** (2026-12-28, J182). It was held there at what it had fallen to, however far off: a footstep 60 m
  away was as loud at 5 km, so nothing was ever too far to be mixed. Within the distance nothing changed. [Audio](audio.md#sounds-nobody-hears)
- **Of too many sounds, the loudest and those a game says matter are heard** (2026-12-28, J191; the numbers are best guesses, open to change by ear). How much one matters is decibels over how loud it is, one number a game sets on an entity for all that is heard from it, and not a
  list of kinds or a rank named by hand: a game that says nothing has the loudest, and nearest, first. None rises more than once a second, but one the game raises comes at once, since a threat a second late is no warning. A sound that loses its place
  is mixed until it has eased out, so for some 0.3 s more are mixed than have places: the other choices were a click, or a shot that waits. Rejected: raising the few that stand for a quiet crowd to be as loud as all of it, for a crowd is better one loop. The test content has no ranks, as its hall would have changed. [Audio](audio.md#the-sounds-that-matter-first)
- **How far sounds are ranked is the author's to say, by level and by moment** (2026-12-28, J191; the user's, by ear: a tight fight is clearer for it, a large battle lost its chaos). A level names a set as its default, and a part of the play may ask for another over it and let go. One thing is asked for at a time and not
  a stack of them, and a new level drops it, so a part that forgets to let go spoils no more than its own level. The two sets to begin from are best guesses. [Audio](audio.md#which-set-is-in-force)
- **A note and the music are set against each other by the machine's steady clock, not by a sound card's samples** (2026-12-30, J207). A piano's
  MIDI has no part in the card's clock, and JACK's own time is this one too (`jack_get_time`, PipeWire 1.6.12), so blocks of live sound will fit it. The mixer's place by it is
  the mean of when its blocks came, since a sound server asks for them in bursts. Rejected: the time of the last block alone, which is out by half of one and more.
  [The time of a note](audio.md#the-time-of-a-note)
- **Tempo is a clock of its own, which whoever leads sets** (2026-12-30, J207; the user's, that the engine leads other gear or follows it). It is a list of when the
  tempo changed and in `time`, where neither `audio` nor `input` is needed: a player is judged by where the music was, and what is sent ahead by when
  it will be somewhere. A follower and a leader are then the same to all that go by it. [The time of a note](audio.md#the-time-of-a-note)
- **Recorded music goes by a clock by being resampled, and is bent to it, not jumped** (2026-12-30, J207; that it goes by one whoever leads is the user's). [Music by a clock](audio.md#music-by-a-clock)
  - **Resampled:** what is struck stays as sharp as it was and is where the clock has it within 0.01 ms, for a sixth of a millisecond of every 100 mixed. Its pitch moves, 17 cents for 1 %, which the few in a hundred that gear drifts by do not show, and a tempo a quarter off does.
  - **Not stretched, by the engine.** Read of and tried on drums over a held chord, at 0.8 to 1.25 of their tempo. Cutting the sound into pieces laid closer or further apart is cheap, but put struck notes up to 15.6 ms off and
    had a held chord warble, its noise up from -67 dB to between -10 and -46. A phase vocoder holds a chord and dulls what is struck, and costs some fifteen times the resampling. Which of these is wanted, and with what library, is one sort of game's to say, so the engine has
    a place for a game's own and no stretcher (the user's question, 2026-12-30). That place gets frames and gives frames: reading, laps, the clock and the delay stay the engine's, being what is easily got wrong. `StreamFeed` was there already and has none of these.
    [A game's own stretcher](audio.md#a-games-own-stretcher)
  - **Taken up over half a second and by 1 % at most**, since a jump clicks or repeats, and a bend of 17 cents for so short a time is not heard as one. Rejected: following each time told, which gives jitter as warble.
  - **Decoded whole**, not streamed: a song position may be anywhere, and a page read then is late.
- **A sound at a set time begins by miniaudio's own start time, which is moved till 50 ms before** (2026-12-30, J207). [Sounds at a set time](audio.md#sounds-at-a-set-time)
  - **By the mixer, not by a feed of ours**, since miniaudio begins a sound within a block at the sample it is told, and such a sound is then as any other: placed, ringing, ranked and at rest. Music is a feed because it is bent all along; a tick is only begun.
  - **Let be in the last 50 ms**, longer than the longest block a sound server asks for. The mix thread reads the time as it comes to it, and one moved later as it began would stop and begin again.
  - **An argument of `Play` and `PlayFlat`**, not parts of a tune as [MIDI output](ui.md#midi-output) has. A game that has a part gives its next second each frame, as the sound lab's metronome does in twenty lines.
- **Sound with little delay comes first, in the engine and in every game on it** (the user's, 2027-01-01): "as wide a support for audio as possible, but without making sacrifices for the musicians who need really low latency input and output e.g. a DAW". So a DAW on the same machine is what its delay, in and out, is measured beside. JACK is that path on Linux, and Windows is to have one as good. Every other way in or out is for players who do not need it, and may cause it no grief: it shares no lock, buffer, thread or device
  with it, does not change the server's block, and never takes its place without the game being told. A change to the sound is held to that by test: no block dropped, and the delay as it was. [Everyday microphones](kanban/01-to-do/audio-and-animation/p3-ft-j232-everyday-microphones.md)
- **JACK is a small client of our own, one for sound out and in, and is met only when it is asked for by name** (2026-12-30, J207). Read in the sources of miniaudio 0.11.26 and PipeWire 1.6.12, and tried
  against a server of our own with a dummy card. [By JACK](audio.md#by-jack)
  - **Not miniaudio's JACK.** It has one device, the default, and joins every port in order, so an input cannot be chosen; and it begins its duplex two blocks ahead, though JACK gives both sides in one call. Ours is fewer than twenty
    functions of `libjack.so.0`, loaded as it is asked for, by the interface JACK has had since its first version, so nothing is linked and no package is needed. miniaudio still mixes, asked by our callback and not by a device of its own.
  - **One client, not two devices.** Two have two clocks, and a buffer between them, which is the delay there was to be rid of. In one callback what comes in is heard in the block it came in.
  - **An input is chosen by its port's name**, as JACK lists what is physical: `Scarlett 2i2 USB:capture_FL`. An interface's channels are its ports, so a guitar in the first and a microphone in the second are two names, and two instruments may be
    on two interfaces. A number would change with what else is plugged in. A name is waited for, and joined again when it comes back, as MIDI's are.
  - **A sanitised run opens no JACK unless it is told to, and then its leaks are shown.** PipeWire's library leaves 34 allocations, 3,677 bytes, for a client opened and closed properly, seen under AddressSanitizer with nothing of ours in it. The suite has a JACK of its own,
    a library of the same name that it loads first, so all of our client is covered with no server and no leak. Rejected: a suppression, which would hide a leak of ours made by the same call.
  - **A server at another rate than the mixer's 48 kHz is refused**, with a warning, and sound goes the usual way. Resampling both ways would add the delay JACK is there to take out. The rate and the block are the server's, and we never set them, since they are every program's.
- **What comes in live is a bus apart from the five, and starts unheard** (2026-12-30, J207). The five are what every game's options go through, and most games have no instrument in them. A microphone heard by speakers howls, so hearing it is always asked for. One listener has all the channels, clean and then to
  treat, on the mixing thread, as only there is it in time for the same block. Rejected: a source like any other sound (`PlayStream`), whose resampler reads ahead of what has come; and a queue to the game's thread, which a game can make itself and which would be late for its effects. [Live input](audio.md#live-input)
- **JACK's reported delays are what a game goes by** (2026-12-30, J207). An input's is taken off the time a block was caught at, so a note by MIDI and the same note by its sound have one time; the output's is the game's to take off, since only it knows whether the player went by what they heard. A cable from output to
  input measures the two together, which the [sound lab](sample-game.md#the-sound-lab) does. [The time of a note](audio.md#the-time-of-a-note)
- **A room tuned as it is heard goes over to another ring, and two settings are compared at one loudness** (2026-12-29, J200, best guesses, open to change). A ring set up anew while it rings clicks, so the changed room takes a free one and the two cross in 50 ms, as two rooms do. A structure or a helmet has one set of pitches and no spare, so with others it fades out and comes back. The [sound lab](sample-game.md#the-sound-lab)
  brings B to be as loud as A by the energy of all that is heard where one stands, since the louder of two always seems the better, and writes nothing until its button is pressed: then only the keys that changed, a line each, in the files of the source tree. It is a sample of its own and not a part of the ground sample,
  whose keys drive a vehicle and whose hills would be loaded each time. [Audio](audio.md#tuning-by-ear)
- **Headphones hear by a dummy head's ears, each placed sound by itself, and nothing else does** (2026-12-29, J190, the numbers best guesses, open to change by ear). The head is SADIE II's KU100, whose terms are plain (Apache 2.0) and which listeners preferred to their own ears; MIT's KEMAR, to be cited and no more, was measured at 44.1 kHz and would have to be resampled.
  A filter that starts at once and a delay apart from it blend between two sides, where whole responses would blur, and are 64 taps for the measured 512. Rejected: a field of sixteen channels shared by all sounds, whose cost no longer grows with them, since forty are under the mark without; filters for the first reflections, more than all the sounds have; a second, cheaper level, for the same reason as the field; and
  on by default, as it colours what comes from speakers. [Headphones](audio.md#headphones)
- **Headphones are made to fit by a size, a shadow and one of four heads, and the walls' first reflections come to each ear apart** (2026-12-30, J190, after the user heard ahead and behind but not the sides; numbers best guesses). The dummy's filters were right to a third of a decibel, but the ears' times were up to 36 µs out, being found by the highs too, and a sound at the side was 1.6 dB too loud, by the mixer's pan: both mended. What is left is that it is a large head, later at the side than any of the 17 people measured with it.
  The size holds the lows' time and the shadow the decibels, pitch by pitch, each without moving the other. The default stays the dummy as measured, since most of that study's listeners preferred it to their own ears. A reflection has an ear's time and three bands for each ear, from the copies it was made of already, so all eight sounds have it. Rejected: the ears' own filters for the reflections of two or three sounds, dearer for fewer; and measuring the wearer. [A head that fits](audio.md#a-head-that-fits), [the studies](environmental-audio.md#hull-helmet-and-headphones)
- **The sound of a place stays the engine's own** (2026-12-28, J180; the user leans to it, so that it can be tuned and made cheaper for slower machines). Doors, reflections and distance are
  worked out as it runs from boxes a scene has, and nothing is baked: worlds here move and open, and a bake takes hours and tens to hundreds of megabytes a map. Rejected: recorded responses for the late ring, two to
  five times the cost of ours; velvet noise, which saves no more than fewer lines do; Project Acoustics, no longer offered; and Steam Audio, the one library that could be used as it is, which is kept to measure against.
  [Environmental audio](environmental-audio.md#what-is-not-worth-it)

## Animation and cinematics

- **A sequence blends the point it looks at, not its orientation** (2026-11-13). Slerping the
  orientation from the game's camera to a shot's turned the camera off its subject half-way through
  a blend; moving the point looked at along a line, as the camera's position is, keeps the subject
  in view, and only the up and the roll are blended (the up slerped between two views could lie along the
  blended one, which leaves a camera no orientation, 2026-11-30). The camera still moves on a line, so a rail is drawn to start
  on the game camera's side of what it circles, unless the shot names a role its blend swings round
  (`around`, 2026-12-12, J22): opt-in, since an arc about one point sweeps wide between two shots
  whose subjects are far apart, where a line does not. [Animation and cinematics](animation.md)
- **One kind of key track moves everything in a shot** (2026-12-27, J158). The rail, the aim, the pan and tilt, the zoom,
  the roll, the focus and the fade are each times, values and easings, read by one function, and the two values a shot
  had before are the short way of writing two keys. A key may be written as its value alone, by a mark on that field any
  reflected class may carry (`Reflect::Attribute::Alone`), rather than by a second name for each field.
  [Sequences](animation.md#sequences)
- **A sequence's event may be of a role, and is then heard from it** (2026-12-27, J166). Before it all were flat, which
  still suits what is the shot's own. [Event sounds](audio.md#event-sounds)
- **A dolly zoom is given as the metres the frame takes in, not as a field of view to start from** (2026-12-27, J158, a best
  guess, open to change). It is then a matter of where the camera and its subject are now, with nothing to remember of
  where they were as the shot began, so it holds a subject that moves and a sequence started part-way.
  [Camera moves](animation.md#camera-moves)
- **A loop's events are heard on the way there alone, and its tags held both ways** (2026-12-27, J158, a best guess, open to
  change). An event is a moment, most often a sound's, and a door heard to open as the film runs back is wrong; a tag is a state,
  as true backwards. [Looping](animation.md#looping)
- **A camera from Blender is one file of one camera and one clip, under `cinematics/`, which the cook copies** (2026-12-27,
  J158, a best guess, open to change). Its lens is a `KHR_animation_pointer`, which fastgltf neither reads nor writes: the reader finds it in the
  file's JSON, and a cooked file would have lost it. [A camera from Blender](animation.md#a-camera-from-blender)
- **Locomotion plays in place** (2026-11-25, the user's). The simulation moves a character through
  the character controller; a blend space follows its velocity at a rate matched to its speed, and no
  clip moves the simulation, so animation stays presentation. [Characters](characters.md)
- **Players, cross-fades and layers, chosen by the game's code** (2026-11-25, the user's). No
  graph of blends is built, and no state machine was until the user opened one on 2026-12-27 (J155), the aim by then a
  full engine and not only what a game had asked for. [Characters](characters.md)
- **A state machine is what a control file's rule plays, beside a clip and a blend space** (2026-12-28, J155). A layer keeps
  its one player and the rules their say, so what breaks into any state (sitting down) is a rule above the machine's, and
  there is no way from any state to be written or explained. A state's own machine is laid out in its place as the file is read, so
  the frame walks one list of ways and keeps no stack. A way that is true for a frame alone, a foot off a kerb, is held
  back in the file (`after`) and not in each game's code. One way at most is taken a frame, so no file can loop within
  one. A layer goes on by its state's name when the file is read again, since a place in a list moves as the list is edited.
  [A character's moves](character-moves.md)
- **A pose covers what its clips move; a fade starts from the player's own pose, held** (2026-12-01,
  J53). Each value of a pose carries a cover, so a layer moves only what its clip moves (a face layer
  of weight tracks needs no mask) and a fade to no clip hands a value back to the layer below rather
  than pulling it to the rest; one cover a node, its translation, rotation and scale together, as a
  clip moves a joint. A player fades from its own pose as it was at the change, a fade part-way
  included, not from the rig's final pose, which its layers would then lay twice; a player's first
  clip does not fade, so a scene opens on its clips' poses. A blend is summed from its heaviest pose,
  a tie by its place in its list, so no order of evaluation changes a bit.
  [Poses, cross-fades and layers](characters.md#poses-cross-fades-and-layers)
- **A MetaHuman is cooked from its DNA** (2026-12-02, the user's). The cook converts a MetaHuman's
  body and head DNA to glTF with Epic's DNA library, which knows every version of the format, rather
  than through Blender or a reader of the project's own; from there it is cooked as any model is.
  Blender stays where a MetaHuman is animated. [A MetaHuman from its DNA](characters.md#a-metahuman-from-its-dna)
- **Cooked morph targets are sparse where that holds less** (2026-12-02, the user's). The reader
  counts a target by what it holds and the renderer reads only the deltas that move a vertex, so a
  MetaHuman's 737 shapes fit the reader's limit without raising it; the cook still reads a source's
  targets whole, under the same limit. [The cooked model](rendering.md#the-cooked-model)
- **Animation is authored in Blender; the engine replays it** (2026-12-01, the user's). Shapes,
  rigs, clips and wrinkle weights are made in Blender and exported, lip sync in Unreal first (below); the engine builds no
  tool that makes animation (no shape generation, no lip-sync solving). It replays what was authored,
  and a tag-based control chooses what plays: tags on an entity select clips, layers and weights
  through a control file, as a selector over the same players and layers, not a graph.
  [Characters](characters.md#tag-based-control)
- **Tag-based control as built: a file names its layers, the first rule wins, tags are counted
  holds** (2026-12-01, J52d). The control file names every layer it plays, with its masks, rather
  than the design's built-in `face`, `upper` and `base`, whose joints and shapes differ by rig; its
  layers lie over the entity's player and under the game's, so the game still drives a layer
  directly. A rule has one fade, in and out. On each layer, and for each shape, the first rule that
  holds wins, so the outcome is the file's order, not the tags'. A layer's weight moves between two
  rules' over the fade but is set at once from none, as its clip already fades in by its cover, which
  a weight fading too would square. Tags are counted holds by string id, each with its parents, so a
  parent's query is one lookup and the game and a sequence may hold one tag apart; a sequence holds
  its tags again each frame rather than on entering and leaving a span, so a player removed by any
  path lets them go. [Tag-based control](characters.md#tag-based-control)
- **A glTF clip's events are its action's custom property, in seconds** (2026-12-01, J54). Blender
  5.2.3's glTF exporter writes no marker of any kind, pose or timeline, and writes an action's custom
  properties to its animation's extras with Custom Properties on, as it does a material's subsurface
  (J74e); so events are one property, `events`, each name to its times, and no exporter hook or
  add-on is needed. Times are seconds of the exported clip, the frame over the frame rate, since the
  file carries no frame rate for the cook to convert frames by. [Clip events](animation.md#clip-events)
- **A clip's tag events are holds, not spans** (2026-12-01, J54). `hold:<tag>` and `release:<tag>`
  each take or let go one counted hold, so a clip may leave a tag held after it stops (a sit's end
  holding `body.seated` while the control plays a seated idle), where a sequence holds its tags as
  spans again each frame; what a clip changed between the two leaves held is the game's to let go.
  [Clip events](animation.md#clip-events)
- **The cook finds a clip's stride from its feet, sampled as a cycle** (2026-12-01, J54). Landings
  where each foot first comes within a tenth of its rise above its lowest; the velocity from the middle
  half of each contact plus each foot's travel over the clip, so clips played in place and clips that
  move their root agree; the feet named in the cook settings, Blender's `foot.L` and `foot.R` by
  default, and an artist's own markers or velocity standing over what is found. It runs in the cook
  tool, which links `animation` to pose the rig, and `Geometry::CookModel` is given the results, so
  geometry needs no rig. [Sync markers and clip speed](characters.md#sync-markers-and-clip-speed)
- **A blend space's axes are the locomotion velocity's, and its clips are a player's** (2026-12-01,
  J55). A file names one or two of `speed`, `x`, `y` and `z` and clips at points, no model and
  no ranges: the clips are found by name on whatever rig plays it, as a control file's are, and the
  samples' own extent bounds the space. The game sets one velocity on the entity
  (`LocomotionComponent`), which picks the point and sets the rate both, so the two cannot disagree;
  a space over other parameters (an aim's) waits for a consumer. A player plays a blend space in
  place of its clip, so the entity's player, a game's layer and a control file's rule (`blend`) all
  reach one, and a change of it cross-fades as a clip's does. [Blend spaces](characters.md#blend-spaces)
- **Two axes blend by Delaunay triangles and barycentric weights, not gradient bands** (2026-12-01,
  J55). Barycentric weights give back the point: a blend of clips placed at their own velocities
  moves at the velocity asked, so the rate stays near one and a diagonal of forward and strafe walks
  diagonally. Gradient-band weights do not (the blend's direction drifts from the one asked, a sideways
  slide no rate removes) and weigh every sample, where a triangle weighs three. The triangulation is
  every triangle whose circle holds no other sample, taken in the order of its corners and kept
  unless it overlaps one kept before, which settles samples sharing a circle (a grid's squares) the
  same way every run; a point past the hull goes to its nearest point on it, and samples on one line
  are refused, as two axes cannot blend across them. [Blend spaces](characters.md#blend-spaces)
- **A blend's phase is counted in its markers' segments; its rate matches its travel to the
  velocity, after sync** (2026-12-01, J55). The first sample with markers sets the group's, and a
  clip with the same markers in another rotation is mapped onto them; one with none, or others,
  follows in normalised time, so an idle needs no steps. The phase moves by the velocity over the
  blend's travel a segment (each weighed clip's velocity times its own segment's length, the retiming
  sync gives it), by speed for a speed axis and by projection for the velocity's parts, and below
  5 cm/s of travel the heaviest clip plays as authored. Measured on the Blender walk and run, a planted
  foot then slides no more than 1e-5 m/s from 1.2 to 3.5 m/s. [Sync markers and clip
  speed](characters.md#sync-markers-and-clip-speed)
- **A blend's events are its heaviest clip's, in the group's phase** (2026-12-01, J55). Delivering
  each weighed clip's would give one step a clip a contact, and a threshold would drop or double them
  as weights cross it; the heaviest's alone, crossed by `AdvanceClip`'s looping rules from where the
  phase was to where it is, give one a contact, and a lead passed on mid-step delivers from the phase
  already delivered to. A follower's own events are not heard: an event every gait must give (a
  footstep) is a marker or authored on each clip, and a tag's hold and release on the same one.
  [Sync markers and clip speed](characters.md#sync-markers-and-clip-speed)
- **Correctives are weighed by an exponential of a joint's swing or its twist, solved as the file is read**
  (2026-12-24, J78). The angle between two quaternions would let a forearm's roll take its elbow's shape away, so a
  driver measures where the bone points or how it is rolled, never both. A Gaussian, tried first, needs a radius fitted
  to the poses' spacing, and brought the far one of three poses 65 degrees apart back by 4% at 20 degrees past the
  end; the exponential of the angle needs neither radius nor poses evenly spaced, and solves for any poses a
  degree apart. Its weights are cut off at 0 and divided by their sum, so they never pass the authored ones and hold
  the nearest pose's beyond the last. The solve is at the read, not stored by the cook, as it is small and a stored
  one would have to be checked. A clip that keys a shape stands over its driver by its cover, as the stage asked.
  [Correctives driven by the pose](characters.md#correctives-driven-by-the-pose)
- **The engine's sampler is extended, ozz-animation not adopted** (2026-11-25, the user's). Blends,
  masks and sync markers are small beside the clips, events, cook and reference frames they keep as
  one system. [Characters](characters.md)
- **Gaits keep in step on sync markers the cook finds** (2026-11-25, the user's). Normalised time
  alone needs every clip to have the same steps from the same foot. [Characters](characters.md)
- **Morphing and skinning run in one compute pass** (2026-11-25, the user's), built in the characters
  track and reused by ray tracing, rather than in every pass's vertex shader. [Characters](characters.md)
- **A model may have several mesh nodes** (2026-11-25, the user's), sharing one hierarchy, its clips,
  and shape weights addressed by name. [Characters](characters.md)
- **Faces use ARKit's 52 shape names** (2026-11-25, the user's), so lip sync, expressions and capture
  data serve every face. [Characters](characters.md)
- **Lip sync is made in Unreal first, Blender second, and replayed with the voice** (2026-12-24, the
  user's; Blender alone from 2026-12-01, in place of the cook's Rhubarb run of 2026-11-25): MetaHuman Animator makes
  a MetaHuman's face controls from a line's audio, corrected there and exported as a clip; Blender serves faces that are
  not MetaHumans, and whoever prefers it. The engine makes none, and plays the clip in step with the line's audio. [Characters](characters.md#lip-sync)
- **A line's lip sync is the model's clip of its sound file's name, held at the voice's time** (2026-12-24, J52c).
  A MetaHuman's controls move only through channels in her own model's clips, so a clip file beside the audio could not
  reach them; and a clip held at the mixer's time cannot drift, where one advanced by the frame would need correcting.
  A game with many lines will need a file a line, as a head's clip costs a weight for every shape at each key.
  [Characters](characters.md#lip-sync)
- **Skin is pre-integrated; hair is alpha-tested cards** (2026-11-25, the user's). Neither adds a
  pass or a buffer to the forward renderer; hair brings the first alpha-tested materials and
  non-opaque ray-query geometry. [Characters](characters.md)
- **The character controller is the engine's** (2026-11-25, the user's), in physics over Jolt's
  `CharacterVirtual`, neutral of genre. [Characters](characters.md)
- **Cloth is a solver of our own, for the picture alone** (2026-12-30, the user's, on J204's trial). Rejected: Jolt's soft
  bodies, which cost as much and let a running leg through the coat, and would have tied what is seen to the physics. The
  way a garment is brought in counts as much as how it moves.
  [The trial](kanban/00-epics/characters/p0-ep-j204-cloth-on-characters.md#the-trial)
- **A free vertex of a garment is a joint of its own** (2026-12-30, J204a). The deform pass, the depth, the shadows, the rays and the
  motion vectors then draw cloth as they do skin. Rejected: a buffer of its own that each would have to read. It costs a
  matrix a vertex, of the two million a frame may have. [Clothes](characters.md#clothes)
- **A garment is a mesh's mark and one painted number a vertex, and its cloth a file by name** (2026-12-30, J204a), so one wool is tuned
  for every coat of it, and a tuned number is no export from Blender. [Clothes](characters.md#clothes)
- **Cloth has a damping of its own, along its links and folds** (2026-12-31, J204, the user's finding that a coat flapped), set to Blender's own cloth by the same motion. Rejected: more hold by the air, which also holds back what falls and
  is carried; and a leg's push held to the leg's own speed, which measured no different. [Clothes](characters.md#clothes)
- **A finished garment is bound to the simulated one as the model is read**, not by the cook (2026-12-31, J204b): it takes no format of its own, and a file that was not
  cooked draws the same. Rejected: only garments coarse enough to simulate, as a coat with pockets and a lining is far finer. [Clothes](characters.md#clothes)
- **Make a Garment fills in what is missing and never puts anything in place of what is there** (2026-12-31, J204b), so that an artist may press it again over his own
  paint; each part's own button is the one that starts it anew. [The guide](clothes.md#what-make-a-garment-does)
- **What the cook would refuse stops the export in Blender** (2026-12-31, J204b), where it can be put right. [The guide](clothes.md#what-can-be-wrong)
- **A garment is kept off the body by one kind of rod, from a round limb to a box, narrower at one end** (2026-12-31, J204c, the user's finding that a coat was clipping), and by its triangles, not
  its vertices alone. Rejected: a finer cloth in their place, which costs more for less; the skin's own triangles; and several round rods to a chest. [Clothes](characters.md#clothes)
- **Arms go over a coat, and the clips hold them off it** (2026-12-31, J204c). Cloth found on an arm's far side is drawn back through it, by which way the skin has it facing and by nothing
  remembered. Rejected: letting a hand off until it had once come out, which left the skirt hung on it after a turn; and letting an arm through what stayed over it, by which a coat in a wind
  swallowed it. [Clothes](characters.md#clothes)
- **The air holds cloth by the way each triangle faces, and goes along with its wearer at 0.8 of their speed** (2026-12-31, J204c). Rejected: air that stands still, which had to blow a coat out behind on
  a run to stop its swing as soon; and more damping, which does not reach a skirt that swings as one. [Clothes](characters.md#clothes)
- **Clothes are blown by the scene's fields, and past a run by the weight of the air they meet** (2026-12-31, J204c). Rejected: the plants' breeze, which is in every scene, indoors too; and the air's hold
  alone, which grew with the speed and not its square and blew silk as little as leather. [Clothes](characters.md#clothes)
- **Clothes have two levels, by their wearer's size in the view** (2026-12-31, J204c), and are stepped after the camera is placed. Rejected: with the pose, before it, which has a cut's first frame wrong; hanging them anew at a
  cut, which shows them fall; and the level of detail the renderer drew, which is a frame late likewise. [Clothes](characters.md#clothes)
- **Clothes are put on anew only on someone set down elsewhere who does not go on as they went** (2027-01-02, J220), which the frame after tells. Rejected: taking the old speed off the cloth alone, after which a coat still fell for a third of a second from
  where a run or a fall had it, up to 66 cm; and putting it on anew at every leap, which had the coat of a runner through a door 33 cm off for half a second. [Clothes](characters.md#clothes)
- **A room carries the air in it** (2026-12-31, J204c): the boxes that say how a place sounds say where the wind of its own way is not felt. Rejected: a guess by how fast someone goes, which cannot tell a
  cabin from a cart; and going by the entity they are under, which cannot either. [Clothes](characters.md#clothes)
- **A fold is held by how far its edge is out of line, not by the length across it** (2026-12-31, J204c), which hardly changes while the fold is shallow and left a coat crumpled after a turn. Rejected
  untried: stiffer cloth, which would feel a shallow fold as little, and smoother normals, which would hide dents that are there. [Clothes](characters.md#clothes)
- **A garment's levels of detail are judged bent** (2026-12-31, J204c), not as it lies at rest. Rejected: its finest alone, which twenty of a crowd would pay for. [Clothes](characters.md#clothes)

## Runtime: core and platform

- **Work is spread over threads** (2026-12-01, the user's). The development machine's CPU has many
  cores that are slow alone, and a game's CPU must not hold back a fast GPU, so a frame's work done
  item by item is shared out to a worker pool, `Jobs::WorkerPool`, each item writing only its own
  place so the result is the same on any number of threads. One worker a core but the caller's: the
  benchmark scene took 2.35 ms a frame with a worker a hardware thread and 2.25 ms with one a core.
  [Architecture](architecture.md#threading)
- **A worker keeps its items and its core** (2026-12-01, J75). On a CPU of several last-level
  caches, a chunk handed to whichever thread comes first finds its data in another cache each frame;
  so each thread has a home block of a loop's chunks, the same in every loop of the same count and
  grain, and each worker is pinned to a core, the constructing thread's cache's first, stealing from
  the end of another's block once its own is done. An item's data is then often, not always, in the
  cache of the core that wrote it last frame: a steal, or a loop of another count or grain, moves it.
  The benchmark's CPU frame went from 1.84 ms to 1.56 ms. Pinning on its own terms: a worker cannot
  move off a core another program keeps busy, which a game shares with little else. The caller is not
  pinned (2026-12-03, J75's review): it is the game's thread, whose placement the pool does not own,
  so the workers are placed around the core it was on as the pool was made, a preference the
  scheduler may undo by moving it. Its separation is not offered: the cores are read from the
  constructing thread's own affinity mask, which its workers inherit, so a thread pinned before it
  makes the pool confines its workers to its one processor.
  [Architecture](architecture.md#threading)
- **The worker pool guards only what its callers can do** (2026-12-10, the user's; jobs review,
  finding 2). This takes back three answers given to Codex's rounds of J75's review on 2026-12-03:
  a stop that reached every worker from any thread's stop, for a starter that throws after starting
  a thread; three guards on a worker woken late for a pass with no seat for it; and loops of more
  than 2^32 − 1 chunks, run in passes. Only the pool's own suite made those cases: its starter
  returns the thread it starts, a worker with no seat finds its range empty and takes the others'
  chunks, and the engine's loops are over entities and draws in chunks of hundreds. The pool stops
  its workers and joins them; a loop of more chunks is a programming error, asserted.
  [Architecture](architecture.md#threading)
- **Topology is read as the kernel writes it** (2026-12-10, the user's; platform review, finding 4).
  This takes back the cross-checks given to Codex's second to fourth rounds of J75's review on
  2026-12-03: every processor's sibling list and caches, at every level and type, compared with every
  other's, and siblings' caches with each other, a disagreement pinning nothing. Linux writes none for
  them to catch (its v6.18 sources, read 2026-12-10): it links each sibling mask from both ends
  (`link_mask` in `arch/x86/kernel/smpboot.c`, `update_siblings_masks` in
  `drivers/base/arch_topology.c`) and each cache's sharers likewise, matching level and type
  (`cache_shared_cpu_map_setup` in `drivers/base/cacheinfo.c`, x86's `__cache_cpumap_setup`), and
  unlinks both ends as a processor goes offline. An offline processor, SMT turned off among them, is
  left out of every list and of the affinity mask; a cpuset or container narrows only the mask, the
  lists still naming the whole machine, of which the reader takes a lowest alone; hybrid cores differ
  in their caches, not in agreeing on them. A read can meet a disagreement only while a processor goes
  offline, since the files are read one at a time and its cache directory goes before its topology
  (`include/linux/cpuhotplug.h`), and the pin to that processor is then refused, which the pool
  tolerates. On this machine (Ryzen 9 3900X, Linux 6.18.64, SMT on, 24 processors online) every check
  held over the 24 sibling lists and 96 caches. Placement and the default worker count use a
  processor's core and last-level cache alone, so each is read from the processor's own files, which
  must be whole and name it, an unreadable one pinning nothing as before; of two caches at the last
  level, which Linux never writes, the lower group is taken, so the directory's order changes nothing.
  [Architecture](architecture.md#threading)
- **The cook's threads are a budget of its own, shared between its sources and a model's morph
  targets** (2026-12-10, the user's; geometry review, finding 1). A MetaHuman's head has 737 shapes,
  and each target's tangent deltas are a MikkTSpace run over the whole head, which were made one
  after another on the thread cooking the model. The worker pool keeps its rule of one caller and no
  loop inside another's body; the cook's loops run on `Cook::ThreadBudget` instead, a count of
  threads, one a core, which a loop borrows from as it starts and as they come free, so a cold cook
  of many sources is held to the cores and one character cooked alone takes those the others leave.
  Rejected: letting the pool's loops nest, which would take a pass's state per caller where the
  frame's loops need none, and a pool for each model, which puts more threads than cores on a cold
  cook. Betty's model cooked in 87.2 s before and 19.5 s after, Release, to the same bytes.
  [The cook](dense-geometry-and-ray-tracing.md#the-cook)
- **A slow frame is told by events of the engine's own, in every build** (2026-12-28, J170). A hitch comes once a run and on another's machine, where no
  profiler is attached, so each place a frame can stall is timed always, at some 60 ns, and only a frame over the limit writes a line. An event's time is
  its own, less those inside it, so the kinds add up to the frame; and a wait for a copy or a build submitted by itself counts to the texture or the model
  that asked, since "the device" would hide the cause. Rejected: Tracy alone, which must be compiled in and connected beforehand. Best guesses, open to
  change: 50 ms, four names a line, a twentieth of the frame to be named. [Slow frames](runtime.md#slow-frames)
- **spdlog for logging, on `std::format`** (2026-11-10). spdlog is built with
  `SPDLOG_USE_STD_FORMAT`, so the engine carries one formatting library, checked at compile time,
  not spdlog's bundled fmt as well. Engine code logs through `Core::Log`, never spdlog directly, so
  categories and sinks stay the engine's. [Runtime: core and platform](runtime.md)
- **A crash report names its frames in a child process, after the rest is written** (2026-11-13;
  corrected 2026-11-25). The handler takes the frames with glibc's `backtrace` and writes each as a
  module and an offset from `/proc/self/maps` with system calls alone; only then does it run
  `addr2line` per module by `vfork` and `exec`, ended by SIGALRM if it hangs. Naming frames in the
  handler would need a library that reads DWARF without allocating; a release build carries line
  tables alone (`-gline-tables-only`, 2026-11-28), which leave its machine code unchanged and give
  `addr2line` a file and line; without a symboliser, `scripts/symbolise-crash.sh` names the offsets against the
  build. [Runtime: core and platform](runtime.md)
- **The last five crashes are kept, each with its run's whole log, and what no handler sees is found by a mark** (the user's five, 2026-12-30, J210). A log
  of one fixed name was written over by the next start, and three runs were lost so. The next start sorts out what the last left, since a signal
  handler may do little and a killed process nothing. A run that ends as asked is no crash, SIGTERM's included, but its log stays for one start more, for a hang that was
  ended by hand. Rejected: a log for each run by its time, which a player would have to choose from. [The last five
  crashes](runtime.md#the-last-five-crashes)
- **A lost device writes its report by a call, not by the abort's signal** (2026-12-30, J210). NVIDIA's shader compiler takes SIGABRT in every process that compiles a program, so the
  user's two device losses had no report. SIGABRT is also taken back each frame, for the aborts that are not ours. Rejected: standing in front of `signal` for every
  library. [Crash reports](runtime.md#crash-reports)
- **A crash report stays on the machine until players outside development have the game**
  (2026-11-13). Each module's GNU build ID is in the report; an upload on the next start with the
  player's consent to an endpoint speaking Sentry's protocol is the plan, not built
  ([J11](kanban/01-to-do/runtime-and-platform/p3-ft-j11-crash-reports-sent-and-minidumps.md)). Crashpad and sentry-native are not used, since they would replace the
  handler with minidumps, unless the frames and the log's tail prove not to be enough. [Runtime:
  core and platform](runtime.md)

## The app shell and tools

- **A game's screen is given the display settings as a list, with every rule the shell's** (2026-12-25,
  J127). `Shell::DisplaySettings` says each one's value, choices, why not the others and whether it
  takes a restart, as text and string keys, so a screen loops over it and a new setting reaches every game.
  Rejected: a getter and a setter each, which leaves every screen the rules of what depends on what.
  [Display settings](app-shell.md#display-settings)
- **A ray-traced path changes without a restart only if the run started with it** (2026-12-25, J127). Its
  programs and structures are then there, and the frame already chooses what it traces. Rejected: making
  every path's on every device, which costs start-up and memory for what is off; and building the
  renderer again. [Presenting](rendering.md#presenting)
- **A setting never asks a CPU device for rays; only the command line does** (2026-12-25, J131). A file kept on a graphics
  card, where on is the default, is no wish to trace at seconds a frame. The reason is one of its own, so a screen
  knows such a device. [Display settings](app-shell.md#display-settings)
- **The frame waits for the GPU and for its image before it reads the input, whatever the vsync** (2027-01-02, J236). The input is then as old as the CPU's work when
  the frame is sent, 1.1 ms for 18.6 where the card holds the frame back. With mailbox the frame is 0.2 ms longer by it, of 5.0, and the input 3.8 ms newer; waiting for the image there as
  late as before would give back the one and lose the other. Rejected: a wait for the fence alone, since with vsync it is the image that is waited for.
  [The wait before the input](rendering.md#the-wait-before-the-input)
- **The frame limit is one sleep to a deadline, with no spin** (2026-12-25, J127). A spin's last fraction of
  a millisecond costs a core, and the lateness of a sleep does not add up, since each frame is due from the
  one before's due time. [Display settings](app-shell.md#display-settings)
- **The engine's shell is generic; gameplay is the game's** (2026-11-18, the user's). The shell
  (`app`) gives what any game needs: the window, renderer, game UI and console, saves, mods and
  settings, input, the developer views, and a camera and controlled-entity seam a game drives.
  Gameplay is composed into it through `App::Game` and built on the engine's neutral modules
  (`transit`, `dock` and the rest). A shell with a game of its own and a neutral mode would leave
  every other genre carrying and switching off a game it does not play. [The app shell and
  tools](app-shell.md)

- **Each job has one way in, open to a game's own kinds** (2026-12-27, the user's). CRYENGINE had three editors and ways to
  trigger a sound, which did not work together and could not be extended. Here what is so is a tag and what happens is a
  cue, and sounds, rumble and the rest answer them by one call that a game may use for its own.
  [Tags and cues](cues.md)
- **Cues are answered once a frame, before the sound, and are presentation's alone** (2026-12-27, J157, best guesses, open to
  change). One place in the frame, after everything that sends and the camera, so what answers sees this frame's
  scene and no answer runs in the middle of a sender. A tag's cue has its name after `tag.held.` or `tag.released.`, and
  an event's its type after `event.`, so no clip's event is taken for either. Answers may send within the frame, up to
  1,024 cues. Scripts send none: a grant for presentation would be a second kind of grant, for a script that can already
  raise an event by a command. [Tags and cues](cues.md#when-cues-are-delivered)
- **The engine builds what makes things happen, not the tools people author with** (2026-12-27, the user's). Levels, sound
  events and the like are made by a game's own editor or by an AI agent that knows the engine, so the engine gives text
  formats, a description of them, checks and a way in, and no editor. Flotsam, the entry point kept for one since
  2026-11-25, was the shell with no game in it, and is gone.
  [What agents and editors work through](kanban/03-done/runtime-and-platform/p3-ft-j153-what-agents-and-editors-work-through.md)
- **What a game reads is told by the game itself, asked by a flag** (2026-12-29, J153). `--describe` starts the game's own world and
  prints its registrations as text. Rejected: a tool beside it, which would have to link each game; and a schema in JSON,
  since what reads it is an agent or a person, and a line a field says the limits and the default as well.
  [A description of what is read](app-shell.md#a-description-of-what-is-read)
- **The way in to a running game is the console, over a Unix socket, in development builds alone** (2026-12-29, J153). The console
  already does what a tool would ask, so there is one set of lines and no protocol beside it: one line a connection, answered and
  closed. The user is checked by the socket's mode and again by the kernel's word on who connected. Rejected: a port on
  localhost, which every user of the machine and any web page may reach; standard input, which a game started from
  elsewhere has not; and a file watched for lines, which gives no answer. Best guesses, open to change: 16 connections at once
  (`kMostCallers`) and lines of 4,096 bytes (`kLongestLine`).
  [A way in to a running game](app-shell.md#a-way-in-to-a-running-game)
- **What is at a pixel is answered by the pick's cast, not by the renderer** (2026-12-29, J153). It costs nothing and names what has a
  body, as the game does. What is drawn alone waits for the object IDs' readback in
  [J25](kanban/01-to-do/rendering/p4-ft-j25-the-post-chains-leftovers.md).
- **A check of the content is a run that stops before it draws** (2026-12-29, J153). `--check` reads by the loaders the run has, told
  every fault in place of throwing the first, so it cannot say other than the run would. The world is made only of
  definitions that all read, since a world of half of them would tell faults that are not there. It takes the whole content and
  not a file by name, as what is wrong with a definition is often seen in what uses it, and the ground's takes a fifth of a second.
  [A check of what is written](app-shell.md#a-check-of-what-is-written)
- **A recording draws a picture again until it is whole, and gives what it draws raw to a pipe** (2026-12-27, J159). The
  other way, a wait of so many frames after a change, guesses. What only the graphics card knows a picture lacked is learnt before the picture is
  written and not as it is drawn, so the card is kept busy, and a stretch with one is made again with a wait for each (2026-12-29, J197). The encoder is a program of its own, which the script runs, so the engine holds none. Best guesses, open
  to change: five seconds drawn and unwritten before a recording's first picture (`kLeadSeconds`).
  [Recording](recording.md)

- **A recording is a master: 10-bit HEVC by the graphics card, at the smallest size that is over a floor of likeness** (the user's, 2027-01-01, J234, over H.264 at one quality made smaller afterwards, which was two compressions). The floor is 45 dB over all and
  43 at the worst picture: at 42 a film like YouTube's loses 1.5 dB more than it would of perfect pictures, at 45 0.7, at 48 0.4 for twice the size. No one quality does for all, so each film's is found, against a lossless copy that is there only meanwhile.
  What cannot play it is not catered for. Its colour is of a quarter of the pixels (4:2:0): whole colour (4:4:4) adds 3 to 11%, is much nearer only on small coloured letters and thin lines, and is not to be told apart there enlarged three times. A whole picture every half second, so that films are cut and joined with the least drawn again. [Recording](recording.md#each-films-own-quality)

- **Recordings are at 2560 x 1440 and finished films at 3840 x 2160, all at 60 pictures a second** (the user's, 2027-01-01, J234). Films of a game played, and shots that show the engine off, are recorded at 3840 x 2160 too. Sixty is what players take for the least a game should run at.

- **A recording's pictures stay as the engine gives them, 8 bits a channel and dithered** (2026-12-29, J175). Tried and not kept: pictures of 10 bits from the engine, which made the video no
  smoother and take a pass, 66 MiB and a format more. The steps in a slow sky came of the change of colour, which rounded a dithered picture again; at 10 bits it does not. [Recording](recording.md#each-films-own-quality)

- **A recording asks for the pages of meshes ahead of its view, by a tenth of their distance** (2026-12-29, J197). By the camera's own
  speed was no better and more to keep. A best guess, open to change (`kRecordedPagesAhead`). [Streaming
  meshlets](rendering.md#streaming-meshlets)
- **A picture that is the mean of many is a mean of light, before the tonemap, and takes no history from eight samples** (2026-12-27,
  J159). A shutter gathers light, so a lamp's streak is as bright as the lamp was; after the tonemap it is a grey smear. The
  histories are softer than the mean and trail what moves: the measurements are in
  [recording](recording.md#many-drawn-for-each-written). Best guesses, open to change: a shutter open for half of each picture's step, eight samples
  (`kSamplesWithoutHistory`), one pixel of blur in a soft shadow's (`kMeanShadowBlur`), and a cut where the camera turns faster than 50 radians a second
  (`kCutTurn`).
- **A video is made in stretches, by an engine a card, and joined without being encoded again** (2026-12-27, J159). No frame is shared, so
  the cards need not be alike, and a run that stopped has lost a stretch and not the video. A frame's place in a pixel and in a
  light goes by its time and not by what was drawn before it, so a join does not show. Best guesses, open to change: stretches of 30 s
  that end at a cut within half that, and `--best`'s quarter of a pixel, 4 GiB and 6 GiB. [Recording](recording.md#in-stretches)

- **A screen in the world may be 3840 pixels a side** (2026-12-27, J159; 2048 before). A film on one that fills a 4K frame was soft. No
  size is a default, so only what asks for it pays its 42 MiB. The same limit holds for a mod's film, whose pictures are then 12 MiB
  each, four at a time. [A screen in the world](rendering.md#a-screen-in-the-world)
- **Every debug view and overlay is in one list, which the panel, F3, the console and a run's option read** (2027-01-02, J238; the
  user's). They had been a table of names, two commands, a box and F2's switch, each with a part of them. F3 goes on from the views to
  each overlay alone, so that it has all of them. What shows is `view`, which a model may be given, and what writes the player's
  settings is `views`. [The debug views](rendering.md#the-debug-views)
- **What things cost is measured in a pass of its own, and no lit program has a branch for it** (2027-01-02, J238). The other views are
  branches of the lit programs, paid for in each of them; these need the thing's number, its textures' sizes and a buffer to
  write, which a lit program does not. Drawing the scene twice is slower while one is on and costs nothing with none. Best guesses,
  open to change: 1 texel a pixel with a span of 4, 512 texels a metre with a span of 2, 16 pixels a triangle and 500 triangles a
  square metre with a span of 4.
  [The views of cost](rendering.md#the-views-of-cost)
- **A level of detail is in a colour a level, red for the finest, and what has one alone is white** (2027-01-02, J240; the white is the
  user's). The finest costs the most, so red says what it says in the other views. What is drawn by meshlets is coloured meshlet by meshlet, each by how
  deep it is in its hierarchy, since the whole has no one level. [The views of cost](rendering.md#the-views-of-cost)
- **Culling held still is another set of programs, and what is chosen is chosen afresh each frame from the held place** (2027-01-02, J240). Keeping the
  lists of what was drawn would have held them too, but the GPU's are rebuilt each frame in buffers of its own, and what moves or loads would have been
  missing or wrong. A word in the frame for where to choose from, read always, would have cost every frame a little; the programs are swapped instead. Shadows, lights
  and reflections are not held, as they choose by themselves and the screen says so. [The culling held still](rendering.md#the-culling-held-still)
- **What a lit program makes of a surface is shown by that program, built a second time** (2027-01-02, J239), its light left out, and
  not by a pass that works the surface out again and may come to differ. A branch in the lit programs was the other way, and would
  be paid for in every frame. Each has one more program to build, and its pipelines are made only once such a view has been on.
- **A layer that is cut out is counted with its holes, and where it is behind another too** (2027-01-02, J239). The device asks each pixel of a
  card whether it is there, which is the cost, and may skip one behind a leaf it has drawn, by an order that changes from frame to
  frame; the most there may be is the same every time and can be reckoned by hand. Best guess: 4 layers are right, with a span of 4.
- **The view of shadows' cost has the sun's maps drawn where rays shade the sun** (2027-01-02, J239), for itself, or on such a card there would
  be nothing in it to see. [The views of cost](rendering.md#the-views-of-cost)
- **The views of a surface's own values mark what no real one has by a few numbers** (2027-01-02, J241): coal at 0.02, snow at 0.9, and half a
  metal from 0.2 to 0.8 where it does not change from a pixel to the next. Best guesses, and a game's to set. It is striped and not refused, as what an
  artist means is theirs. The checker is laid at the texture's own size, and not at one size over all, or it would
  hide that a neighbour has other texels a metre. [A surface's own values](rendering.md#a-surfaces-own-values)
- **How much of a texture was ever wanted is kept for each path, whatever its file** (2027-01-02, J238), not only for those that are
  loaded by levels: a colour map packed the smallest way is always loaded whole, so it is the one that most needs saying.
- **What costs most is listed by a thing's largest share of any of the scene's totals** (2027-01-02, J238), not of the marks: a small
  scene's one draw was a larger share of its mark than ten times its neighbours' triangles were of theirs. The marks are for the
  totals. Best guesses, open to change: 2048 MiB of textures, 1,000 million triangles at the finest (a wood of a thousand trees has 650),
  2000 draws and 512 MiB for rays. [The worst first](rendering.md#the-worst-first)

## Build and platform

- **C++20** (2026-11-10). `std::expected` and `std::print` are not available; [coding
  standards](coding-standards.md#errors) say what is used instead. [Build and
  gates](build-and-gates.md)
- **Linux only, on x86-64** (2026-11-10): Wayland for the desktop, X11 for the headless tests, both in the one Debug tree since 2027-01-01 ([one Debug
  tree](build-and-gates.md#one-debug-tree)), one
  toolchain (Clang 21 from the devenv shell). [Build and gates](build-and-gates.md)
- **Windows comes near the end of this development phase** (2026-11-25, the user's). Until then the
  code is designed for Linux alone, with no compromise made for a Windows build; platform code stays
  behind `platform`, and every dependency chosen builds on Windows, so the port is work, not a
  redesign. [Scope](scope.md)
- **Android, if it ever comes, is for high-end phones and tablets of the last six years** (2027-01-01, the
  user's). It is not intended now. The narrow choice is meant: supporting the widest range of devices would
  hold the engine back. [J221](kanban/01-to-do/runtime-and-platform/p6-ft-j221-android-on-high-end-phones-and-tablets.md) has what it would take.
- **x86-64 with AVX2 is the minimum CPU** (2026-11-10): Intel Haswell (2013), AMD Excavator (2015)
  and later. Jolt adds its AVX2 flags publicly, so they reach `physics`, which links it privately,
  and nothing above it; the engine accepts that rather than building Jolt for an older instruction
  set. Raising the minimum further (AVX-512) is a new decision. [Build and
  gates](build-and-gates.md)
- **KTX-Software stays on v4.4.2** (2026-11-11). Its newest tag is still v5.0.0-rc2, and v4.4.2
  reads every file the engine needs (KTX 2, Basis Universal ETC1S and UASTC, zstd supercompression);
  revisit when v5 is released. [Build and gates](build-and-gates.md)
- **Vulkan 1.4** (2026-11-25, the user's; built in J36). Every device with mesh shaders and ray
  queries reports 1.4 on a current driver, and it makes scalar block layout and push descriptors
  required. Devices whose drivers stop at 1.3 (GCN 1 and 2, Mesa before 25.0) can no longer run the
  engine. [Dense geometry and ray tracing](dense-geometry-and-ray-tracing.md)
- **No dependency under the GPL** (the user's, 2027-01-01): it would have the engine and every game on it take its licence. Where a library is offered under the GPL or another, as [Mbed TLS](https://github.com/Mbed-TLS/mbedtls) is, it is taken under the other, and that is written down. [Coding standards](coding-standards.md#dependencies)
- **No dependency under a licence that forbids open-source use** (2026-11-25). NVIDIA's RTX SDKs
  licence (NRD, RTXDI, RTXGI, RTXMG) forbids use that would put the SDK under an open-source licence,
  and FidelityFX 2 ships as binaries only; FidelityFX v1.1.4's MIT shader sources are the denoisers'
  starting point.
  [Coding standards](coding-standards.md#dependencies)
- **The model's helper asks by cpp-httplib over Mbed TLS, and libcurl is kept in view** (2027-01-01, J212; the user's). In the helper alone, never in the engine or a game. A trial of both had it smaller, quicker to build and in modern C++; libcurl is far more widely used and may be
  the better kept in the long run. So whenever the libraries are brought up to date, both are looked at: cpp-httplib's releases, and how soon its holes are mended. libcurl takes its place if it goes half a year without a release, leaves a known hole open for a month,
  or if HTTP/2 or a server that it cannot speak to is wanted. What speaks HTTP stays in one file of the helper, so that the change is small.
  [The trial](kanban/02-in-progress/runtime-and-platform/p2-ft-j212-games-driven-by-an-ai-model.md#the-chat-in-the-game)
- **A driver is tried, not trusted** (2026-12-30, J206; the user's, from a hang the gate had passed). The gate remembers the drivers it passed by, and another has everything
  tried again. The reference views, with every scene of the test content, are then drawn on every card, the monitor's last. After a change of a shader they are
  drawn on the first card alone: one driver serves both. They are drawn beside lavapipe's reference frames, which use the cores and not the card. A gate that could not draw them leaves
  them owed to the next, and does not take the driver as tried. [Tried on the cards](build-and-gates.md#tried-on-the-cards)
- **A fault met in a library, a driver or a tool is listed with the test that fails without its mend** (2026-12-30, J206), so that a patch goes when its fault has.
  [The faults of others](faults-of-others.md)
- **Every compiled program is checked by `spirv-val` in the build** (2026-12-30, J16), since `glslc` wrote one that is not valid and said nothing. It costs some 4 s
  of a whole build. [What the build produces](build-and-gates.md#what-the-build-produces)
- **A fault under Vulkan is put in by the test's own function in front of the loader's** (2026-12-30, J16), found by the linker with nothing in the engine for it.
  Rejected: a Vulkan layer, a library and a manifest to build and find; and function pointers in the engine that only a test would change. A swapchain is
  tested on `VK_EXT_headless_surface`, which needs no X server, so it is in the suite. [Unit tests](build-and-gates.md#unit-tests)
- **What may hang a card is run by hand alone** (2026-12-30, J16), when its user says so: no gate runs `driver-probe.sh`, though it knows a new driver by itself.
  [A probe that may hang a card](faults-of-others.md#a-probe-that-may-hang-a-card)

## Process

- **Blender is the content tool** (2026-12-01, the user's). Asset content is made in Blender wherever
  Blender can make it (models, Principled BSDF materials, rigs, shape keys, clips, wrinkle
  data; lip sync comes from Unreal first, since 2026-12-24), so the engine can ship with no editing tools if Blender covers what is needed. The engine
  reads, cooks, replays and controls what Blender exports; a need Blender cannot meet is raised before
  an engine tool is planned. [Characters](characters.md#authoring-in-blender),
  [J74](kanban/00-epics/rendering/p6-ep-j74-the-principled-bsdf.md)
- **The engine is genre-neutral, and its examples are separate** (2026-11-15). Jettison provides
  capabilities for several kinds of game; a game's rules, content and policy are its own, and the
  engine's samples live in sample and test targets the engine cannot depend on. It supersedes older
  decisions that scoped the engine to one game. [Game integration](game-integration.md)
- **The space setting is Manifest's** (selected 2026-11-22, done 2026-11-23, the user's). The engine
  keeps a concept only when it has a neutral name and is useful in more than one genre; the space
  sample was retired, and Manifest tests all space code. The configure's dependency checks and the
  `neutral_words` suite hold the boundary. [Game integration](game-integration.md#enforcement),
  [samples](sample-game.md)
