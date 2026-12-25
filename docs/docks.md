# Docks

The docks module gives a game's **platforms** their **berths** and decides which vehicle lands
where. A [platform](glossary.md#platform) is anything vehicles berth at: a station in Manifest, a
harbour, a car park on a ferry. Who holds a berth is state every player must see the same, so
berths live in the [simulation](glossary.md#simulation): they are entities, saved, and given out by
[commands](glossary.md#command) in the order the queue applies them, assuming no single player.

The engine owns the mechanism: fitting a vehicle to a berth, the queue, reservations, flying a
vehicle in and out, and the clamp that holds it. The game owns the rules: what a berth costs, who
may land where, and what loitering on one means.

## Concepts

| Term | What it is |
| --- | --- |
| [Platform](glossary.md#platform) | An entity built to a layout, carried on the [rails](glossary.md#rails) of a body the game's frame model moves. It owns its berths and a queue of vehicles waiting for one. |
| [Berth](glossary.md#berth) | A place on a platform's deck where one vehicle lands. An entity of its platform's, numbered from 1: free, reserved or holding a vehicle. |
| [Berth class](glossary.md#berth-class) | A [definition](glossary.md#definition): the largest vehicle a berth takes, the berth's size and a rank among the classes. The classes are the game's data. |
| [Vehicle](glossary.md#vehicle) | A definition with a size and the berth class it lands on. In the world, a dynamic body with a `Dock::Vehicle` component naming that definition. |
| Layout | A definition of a platform's structure (decks and piers, as boxes) and its berths. |
| Feature | A name of the game's that a berth offers, such as `dry-dock`. The docks match it and know nothing of what it means. |
| Display berth | A berth that is the layout's dressing. No vehicle is ever given it; the vehicle it shows is drawn by [presentation](glossary.md#presentation), never a body. |
| Docking | A vehicle's business with a platform (`Dock::Docking`): its place in the queue, or its berth and its stage. |
| Let go | A vehicle whose departure stalled, and the docks gave up: it carries `Dock::LetGo` until a request of its for a berth is admitted or it is parked on one; a refused request leaves it. |

A berth holds at most one vehicle, and a vehicle holds at most one berth or place in a queue. A
berth clamps only the vehicle it was given to.

## How it works

### Definitions

The three definition kinds are loaded through the [definition
registry](glossary.md#definition-registry), so a [mod](glossary.md#mod) can add a berth class or a
vehicle, or rebuild a platform, with no engine change. A save names definitions and holds none, so
a world a save is loaded into must be given the same ones.

| Kind | Directory | Type | Fields (as the YAML names them) |
| --- | --- | --- | --- |
| Berth class | `defs/berths` | `Dock::BerthClassDefinition` | `rank`; `largestVehicle` (length, beam, height in metres); `berthSize` (width across the heading, length along it) |
| Vehicle | `defs/vehicles` | `Dock::VehicleDefinition` | `displayName`; `length`, `beam`, `height`; `berth` (its berth class); `model` (a glTF path, presentation's alone); `collision` (a collision file's path, optional: what it collides as in place of the box of its size) |
| Layout | `defs/platforms` | `Dock::PlatformLayout` | `displayName`; `decks` and `piers` (boxes: `centre`, `size`); `berths`; `reservationSeconds` (default 60: the seconds a vehicle may come no nearer before it loses its berth) |

Each berth of a layout has a `class`, a `position` (the middle of its face on the deck), a `normal`
(the way a vehicle lands down it, default +Y), a `heading` (the way a docked vehicle's nose points,
default -Z), `display`, the `vehicle` a display berth shows, and `features`. Positions and
directions are in the platform's axes, in metres. A vehicle's axes are those of `Sim::Transform`:
nose along -Z, starboard +X, top +Y.

Each definition is checked as it is defined, and a bad one throws `Serialise::FormatError` naming
what does not fit. A name defined twice throws `std::invalid_argument`.

- A berth class has a positive, finite largest vehicle and berth, and that vehicle fits the berth.
- A vehicle names a defined berth class, and its size is positive and within that class's largest
  vehicle.
- A layout has at least one deck or pier, all boxes of positive size. Each berth's normal and
  heading are unit length and square to each other. Each berth lies wholly on a deck or a pier and
  overlaps no other berth. A berth with something of the platform over it, within the platform's
  bounding sphere (`Dock::Radius`), is covered, and needs headroom under the cover
  (`Dock::Headroom`) of twice its class's largest vehicle's height and 4 m more
  (`Dock::kCoverMargin`). Only a display berth may name a vehicle.

A clear column over a berth lets a vehicle come straight down onto it from outside the sphere; a
covered berth is flown to among the decks and piers ([below](#a-covered-berth)).

Defining a vehicle also defines its physics shape, `vehicles/<name>`: a box of its size, whatever it
is drawn as, or the collision file its definition names (`collision`, baked from its model:
[physics](physics.md#a-models-collision-shape)), read through the registry's files. A vehicle flies
as a dynamic body, so a file holding a mesh is refused. Its size still says which berths it fits and
where it rests on one. Defining a layout defines `platforms/<name>`, a mesh of its decks and piers
(`Dock::DeckShape`). Anything else solid on a platform, such as a light pole, is a thin box among its
decks: it is collided with, and the docks fly round it. Their bodies name these shapes
(`Docks::VehicleShape`, `Docks::PlatformShape`).

### Which berth a vehicle fits

`Dock::Fits` decides whether a vehicle lands on a berth of a given class: a free function over the
classes, so content validation can ask it with no world. A vehicle fits a berth of its own class, or
of any class ranked level with or above its own whose largest vehicle is no smaller than it in every
dimension. The rank orders the choice and the size is the limit. Ranks are data, and nothing
requires a higher-ranked class to be larger, so a game can add classes, a compact berth among them,
without an engine edit.

When a berth is given, the docks pick the **lowest-ranked free berth the vehicle fits**, and among
those the lowest numbered. With a feature asked for, only berths that offer it count. A display
berth never counts. `Docks::FreeBerth(registry, platform, definition, feature)` is that choice, public,
so a game places a vehicle it is about to make (`Docks::Park`) where an arrival would be given.

### Building a platform

`Docks::MakePlatform(world, frame, body, layout)` builds a platform: a kinematic body on the rails
of the named body of the frame's model, in that body's [local frame](glossary.md#local-frame),
colliding as its layout's decks and piers. Each berth is an entity on the same rails at its place,
so a vehicle's destination by a berth turns and moves with the platform. The frame and body must
already be defined in physics ([frame models](physics.md#frame-models-rails-and-gravity)).

### Asking for a berth and giving it up

Three commands drive the docks. Each carries its sender, a [controller](glossary.md#controller): a
player, the AI, or no one in particular (the game's own rules). A vehicle with a
`Sim::ControlledBy` takes them only from its controller or from no one in particular
(`Sim::MayCommand`).

| Command | Fields | What it does |
| --- | --- | --- |
| `Dock::RequestBerth` | `sender`, `vehicle`, `platform`, `fly` (default true), `feature` | Gives the vehicle the best free berth it fits, or a place at the back of the platform's queue. With `fly`, the docks fly it in. |
| `Dock::ReleaseBerth` | `sender`, `vehicle`, `fly` (default true) | Gives up a place in the queue or a reservation, which frees the berth for the next vehicle. A docked vehicle is let go and lifted; it gives the berth up once clear. |
| `Dock::FlyApproach` | `sender`, `vehicle`, `fly` (default true) | Sets whether the docks fly a vehicle that has a place, a reservation or a berth to leave, which the two above set only as they are made, and a vehicle holding a place cannot ask again. [Below](#handing-the-helm-over-and-back). |

A request is refused when:

- the vehicle is gone, or the sender does not control it;
- the platform is not one;
- the vehicle has no `Dock::Vehicle` of a defined kind, or cannot fly: it needs a dynamic body,
  `Physics::Handling`, `Physics::FlightControls`, `Physics::Velocity` and a transform;
- it is in another frame or local frame than the platform;
- it already holds a berth or a place;
- no berth on the platform fits it, or none that fits offers the feature asked for.

A release is refused for a vehicle with nothing to give up, a sender that does not control it, or a
vehicle already leaving. A `FlyApproach` is refused, with `reason.dock.holds_nothing` or
`reason.dock.not_controller`, for a vehicle with no business with a platform or a sender that does not
control it.

The docks answer with [events](glossary.md#event), each naming the vehicle and the platform:

| Event | When |
| --- | --- |
| `BerthGiven` | A berth is reserved for the vehicle (with the berth and its number). |
| `BerthQueued` | The vehicle waits in the queue (its place, from 1). |
| `BerthRefused` | A command is refused, with a [reason](glossary.md#reason). |
| `BerthLapsed` | A reservation ran out before the vehicle landed. |
| `Landed` | The vehicle is clamped to its berth. |
| `Left` | A docked vehicle is let go. |
| `BerthReleased` | A berth or a place is given up, or left behind once the vehicle has lifted clear. |
| `DepartureStalled` | A vehicle leaving came no nearer its way out for `Dock::kStallSeconds` and was let go (with the berth and its number). |

`BerthGiven`, `BerthRefused`, `Landed` and `Left` are also visible to [scripts](scripts.md). A
refusal's reason is a `Dock::Reason`, worded by the string tables under `reason.dock.<name>`
(`assets/strings/<language>/reasons.yaml`), for example `reason.dock.no_berth_fits`.

A reservation is kept while its vehicle makes progress: each time the vehicle comes 1 m nearer the
berth than it has been (`Dock::kProgress`), its lapse is put off by the layout's
`reservationSeconds` (60 by default), rounded up to whole [steps](glossary.md#step) as transit's spans are
(`Time::StepRounding::Up`, a millionth of a step forgiven). A vehicle that
comes no nearer for that long, stuck or circling, loses the berth to the next in the queue. The queue is served from the front as berths come free, each vehicle given the best free
berth it fits, so a small vehicle behind a large one can take a berth the large one does not fit.

### Handing the helm over and back

`Dock::FlyApproach` is for a player who takes the helm of a ship the docks are flying in, and
leaves it. It sets `Dock::Docking::fly` for a vehicle whatever its stage, and raises nothing but a
`BerthRefused` when refused: the flag is in the vehicle's `Docking`, which [snapshots](#saves-and-snapshots)
show. Setting what it already is changes nothing.

- **To its pilot** (`fly` false): the destination by its berth that the docks set is removed and the
  controls left neutral, and the docks no longer act on it. It keeps its berth, stage and reservation
  and is clamped when in reach, as one with `fly` false from the first. Leaving, it is lifted by its
  thrusters from the next step. A destination of the game's or the pilot's is left alone.
- **Back to the docks** (`fly` true): flown on from where it is, at once: round the sphere to the
  corridor's mouth if inbound, down onto the berth if descending, out if leaving, any destination of
  the game's or the pilot's replaced. Queued, it is flown in when it is given a berth. A departure's
  stall is counted afresh from the hand-over, as what it leaves to changes with it.

A docked vehicle takes the flag for its release, which sets it again.

### Dock control a game decides

Who may dock, who is served first and what a berth will clamp are the game's rules, not the engine's.
A game gives them as a `Dock::Control` (`Docks::SetControl`), at start-up as it gives its definitions:

| Rule | Asked | Its answer |
| --- | --- | --- |
| `admit` | For a request that has passed the docks' own checks above | A `Sim::Reason` of the game's own (`reason.<game>.<name>`) refuses it with a `BerthRefused` carrying that reason; none admits it |
| `rank` | For every vehicle in a platform's queue, each time the queue is served, and as a vehicle is queued for its `BerthQueued` place | A number: the higher served first, equal numbers in the order they asked |
| `clamp` | Each step, for a vehicle within [its berth's clamp reach](#the-clamp) | Whether it is clamped. One that is not keeps its berth and is asked for again the next step: a game's vehicle whose [gear](physics.md#a-vehicles-moving-parts) is not out |

With no rules set, every request that fits is admitted, the queue is served first come, first
served, and a vehicle in reach is clamped. The queue a save holds stays in the order the vehicles
asked; the rank is asked again each time it is served, so a rule reads the game's own saved state and saves nothing of its own. A rule
reads the world and never changes it, and must give the same answer on every run, as any of the
step's code must ([coding standards](coding-standards.md#simulation-code)). `Docks::Park`, a world's
initial state, asks none of them.

### A vehicle's stages

`Dock::Docking::stage` records how far a vehicle has got. The diagram shows the stages and what
moves a vehicle between them.

```mermaid
stateDiagram-v2
    [*] --> Queued: RequestBerth, no berth free
    [*] --> Inbound: RequestBerth, berth given
    Queued --> Inbound: berth comes free
    Inbound --> Descending: flown in, into the corridor
    Inbound --> Docked: in clamp reach
    Descending --> Docked: in clamp reach
    Docked --> Leaving: ReleaseBerth
    Leaving --> [*]: clear of the berth, berth given up
    Queued --> [*]: ReleaseBerth
    Inbound --> [*]: ReleaseBerth, or reservation lapsed
    Descending --> [*]: ReleaseBerth, or reservation lapsed
```

A vehicle with `fly` false is the game's or its pilot's to fly. It stays `Inbound` until it is in
clamp reach, and is clamped then just as a flown vehicle is.

### The way in

A berth lies inside the platform's bounding sphere, so a vehicle cannot keep clear of the sphere
and still reach it. The docks therefore fly a vehicle in (`RequestBerth::fly`) by
[steering](ai.md#steering), as one destination flown as a corridor (`Ai::Destination::corridor`),
without stopping:

1. **Round the sphere** (`Stage::Inbound`). A course round the platform's sphere (`Ai::Waypoints`)
   to the corridor's mouth, out along the berth's normal past the *point above the berth* by the
   platform's radius again (`kMouthShare`). The point above is outside the sphere by the vehicle's
   own size and steering clearance, and by 10 m more (`kAboveMargin`). The course is flown no faster
   than the vehicle can stop in the whole way left, and each waypoint is come to no faster than its
   turn allows, to a stop for one that turns back, so it comes to the mouth slow enough to turn down.
2. **Down the corridor** (`Stage::Descending`). Along the line from the mouth onto the berth
   (`Ai::ArriveAlong`): along it, as fast as it can still stop at the berth; across it, drawn back
   onto the line, and no faster along than it comes back onto it, so it is on the line before the
   end. Turned to the berth's heading about all three axes, and kept clear of the platform by its
   shape (`Ai::Destination::byShape`), not its sphere, and pushed apart from no other vehicle, only
   braked for it, so one landing on the next berth does not push it off its line. It slows to stop
   a quarter of a metre above its resting height (`kHover`), since Jolt's contacts begin a little
   before two bodies meet. The clamp takes it from there.

The course is in the berth's axes (`waypointsOnEntity`), so it turns with the platform. Flown in
from all round Highport, 2 and 4 km out, still or going across at 150 m/s, every vehicle lands,
touching nothing, 12 to 26 s sooner than the stop out along the normal the corridor replaced (the
`dock` suite's `Docks benchmark`, 2026-11-26). Without the corridor, a vehicle flown straight to
the point above, fast and sideways, overshot into the sphere and circled until its reservation
lapsed.

### A covered berth

A berth with the platform over it, one under a pier, cannot be come down onto from outside the
sphere. The docks fly a vehicle to it among the decks and piers instead, by a course round their
boxes (`Ai::Waypoints` with `Ai::Box`es, [courses](ai.md#courses)), clear of them by the vehicle's
shape and its steering clearance:

1. **In among them.** To the point over the berth midway up its headroom, at 20 m/s, each waypoint
   passed within 5 m, since a course among decks turns within metres of them. The course is in the
   berth's axes (`Ai::Destination::waypointsOnEntity`), so it turns with the platform, and the
   vehicle is kept clear by its shape (`byShape`), not the platform's sphere. The berth's four ways
   out from under the cover, straight along its sides past the sphere, are among the waypoints.
2. **Onto the berth**, as for any berth.

A vehicle 20 m long under a roof 8 m over its berth, the least headroom its class allows, lands
touching nothing but its berth from 400 m over each corner and the middle, from beside the cover and
from level with it 300 m out (the `dock` suite's low roof test): it slides back onto its course along
a face it meets aslant, and turns to the berth's heading level ([steering](ai.md#steering)). It turns
from its last waypoint, outside the cover, since the way in may leave it rolled or upside down, and a
vehicle wider than it is high does not fit under a low cover on its side.

The course needs the vehicle's radius and its steering clearance beside every box, but for those a
way out from under the cover starts nearer to, so tall structure close to that way closes it. A
berth with no way in is flown straight to, with a warning.

Flown out, it goes up to the same point and out by the shortest way out, giving the berth up past
the sphere. Lifted by its pilot, it gives the berth up at that point, as high as straight up goes.

### The clamp

The system `dock` runs after physics each step. It clamps a vehicle on its way to its own berth once
it is within a clamp's reach, whether the docks flew it or its pilot did, unless the game's `clamp` rule
([dock control](#dock-control-a-game-decides)) says no. No sensor is involved: the
docks check the vehicle against its berth. Clamping moves the vehicle to where it rests, so the
reach is how far it may be moved:

The limits are public as `Dock::kClampAcross`, `kClampAbove`, `kClampUpDegrees`,
`kClampNoseDegrees` and `kClampSpeed`, for a game's display to show.

| Limit | Value |
| --- | --- |
| Across the berth, from where it rests | 2 m |
| Above or below its resting height (its centre half its height over the deck) | 1 m |
| Its top from the berth's normal | 10° |
| Its nose from the berth's heading | 15° |
| Its speed, relative to where it would rest (which moves across on a turning deck) | under 0.5 m/s |

Clamped, the vehicle's body becomes kinematic, on the platform's rails at its place on the berth:
held exactly in the platform's frame, out of flight, and making no contacts with the deck. Its
steering destination and flight controls are cleared. Let go, it moves as that place did
(`PhysicsWorld::RailsVelocity`), so on a turning deck it does not slide off its berth.

### Where the clamps grip

A berth's clamps are presentation's ([decided](decisions.md#docks)), but where they close on a
vehicle is its definition's, so every game and every client draws them alike.
`Docks::FindClampGrips(vehicle)` gives the four (`Dock::kClamps`), found once as the vehicle is
defined: two each side, a quarter of its length fore and aft of its middle (`kClampAlong`), in the
order starboard fore, starboard aft, port fore, port aft. Each is a point in the berth's axes, the
vehicle resting on it as it is clamped, at 0.34 of its height above the deck (`kClampGripHeight`,
where the retired space sample's clamps bit).

| The vehicle | Where each clamp grips |
| --- | --- |
| Collides as its box | On the box's side |
| Collides as a collision file | Where a ray from the box's side, in across the berth, first meets the shape (`PhysicsWorld::CastRayOnShape`), within a quarter of the beam (`kClampTravel`, halfway to its middle); on the box's side where the shape stands out past it |
| No side within that | Nowhere: the clamp stays open |

A clamp with nothing in its reach stays open rather than closing to its limit on nothing: a jaw shut
in the air would show a grip that holds nothing, and the vehicle is held by its berth's rails
whatever its clamps do ([decided](decisions.md#docks)). The grips are no state: nothing in the step
reads them, a save does not carry them, and no hash moves with them. A game's dressing places each
clamp's rig so that its jaw closes on its grip, and leaves one with none stowed.

In the dock suite (`ClampTests.cpp`), a vehicle 6 m in the beam drawn as two pods and a keel is
gripped on its pods' outer sides, half a metre in from its box's; its port aft clamp, where there is
only the keel, 2.5 m in, stays open. Parked on a berth, each grip is where a ray in from beside the
berth meets its body. A box vehicle of the same size is gripped on its box's sides.

A vehicle with gear of its own ([a vehicle's moving parts](physics.md#a-vehicles-moving-parts)) is gripped
the same, by its definition's shape, wherever its gear is. It rests with its middle half its `height` over
the deck, so that height is measured with the gear out, about the model's origin, and its soles are on
the deck.

### Leaving

`ReleaseBerth` on a docked vehicle makes its body dynamic again where it lay and raises `Left`. The
berth stays held until the vehicle is clear, so no one else is given it meanwhile.

- **Flown out** (`fly` true): steered back up the normal at 20 m/s to the point above the berth,
  outside the sphere, where it gives the berth up. This suits a vehicle that goes on by steering or
  in [transit](transit.md).
- **Lifted** (`fly` false): its own thrusters push it straight up at 20 m/s, against the platform,
  and across as the berth under it moves on a turning deck;
  under a cover, slowing to stop at the point over the berth, where it gives the berth up, so it
  does not climb on into the roof.
  It gives the berth up `Dock::kLiftHeight` (40 m) above where it rested, clear of the clamps and of
  a vehicle on the next berth, and its controls are left neutral for the pilot: a few seconds,
  against the half a minute the climb out of a large platform's sphere takes.
- **Taken over**: a destination a command gives it while it leaves (`Ai::SetDestination`, by its berth
  or anything else), or the game by anything but its berth, takes it from the docks, flown out or
  lifted: they neither act on its arrival, nor clear it, nor lift the vehicle on, and the berth is given
  up once the vehicle is clear of it, as lifted or `Dock::kLiftHeight` from where it rested any way.
  One it had before its release goes with the release. A vehicle that gives up its place in a queue
  keeps the destination it had.

A departure is kept while it makes progress, as a reservation is: each time the vehicle comes 1 m
nearer where it leaves to (`Docks::LeavingTo`: the point the docks fly it to, or the point it is
lifted to) than it has been, its stall is put off by `Dock::kStallSeconds` (30 s of simulation).
One held back that long, behind a hoist or another hull, is let go where it is: the docks stop
flying or lifting it, give the berth up and raise `DepartureStalled` rather than `BerthReleased`,
and leave `Dock::LetGo` on it, naming the platform: the stall in the simulation's state, which a
game's rules read (the event queue is for presentation, and a re-simulated step sees it twice). The
docks remove it when a request of the vehicle's for a berth is admitted (it joins the platform's
queue or is given a berth) or it is parked on one; a request refused, whatever the reason, leaves it,
and the game does not remove it. What the vehicle
does next is the game's, which flies it on by its own rules.

### What the step does

Each step the system `dock` works through the entities in order:

1. Gives up what a vehicle can no longer hold: a berth whose vehicle has gone, and a vehicle's
   business with a platform that has gone or whose frame or local frame it has left (through a
   [portal](glossary.md#portal), say). A platform's berths go with it. The commands make the same
   checks: a `ReleaseBerth` whose platform has gone gives the vehicle's business up as the step would,
   and a queue served by a command passes over a vehicle no longer waiting there.
2. Lapses each reservation whose step has come.
3. Moves each vehicle on: clamps one in reach, starts the next leg of one flown in or out, gives
   up the berth of one that has lifted clear, and lets go one whose departure has stalled.
4. Serves each platform's queue from the front.

When every vehicle is docked, or queued with no berth free for it, and no reservation is held, the
system is quiet ([quiet steps](simulation.md#quiet-steps-and-fast-forward)).

### Saves and snapshots

`Dock::Vehicle`, `Dock::Platform`, `Dock::Berth`, `Dock::Docking` and `Dock::LetGo` are components saved
with the world under the names `Dock.Vehicle`, `Dock.Platform`, `Dock.Berth`, `Dock.Docking` and
`Dock.LetGo`. A docked
vehicle's hold is its `Physics::OnRails`, saved like any component, so Jolt holds nothing of a
docking that the save does not.

`Berth`, `Docking` and `Vehicle` are shown in every [snapshot](glossary.md#snapshot), so
presentation can draw a berth's lamps and its clamps closing from the simulation's state.

## Using it

### Attaching and defining

Attach physics, the frame indices and steering first, as in [steering a
vehicle](ai.md#steering-a-vehicle), then the docks: their system orders itself after physics and
sets the destinations steering flies. Then load the three definition kinds and hand them to the
docks. From the suites' fixture, `source/engine/dock/tests/Fixture.h`:

```cpp
Dock::Docks &docks{Dock::Docks::Attach(world, physics)};

// ...
Sim::DefinitionRegistry definitions{files};
definitions.Load<Dock::BerthClassDefinition>(
    Dock::kBerthClassDirectory, Dock::BerthClassMigrations());
definitions.Load<Dock::VehicleDefinition>(Dock::kVehicleDirectory, Dock::VehicleMigrations());
definitions.Load<Dock::PlatformLayout>(Dock::kPlatformDirectory, Dock::PlatformMigrations());
docks.Define(definitions);
```

`Docks::Define` defines every berth class, then every vehicle, then every layout, so a vehicle or a
layout may name any class. `DefineBerthClass`, `DefineVehicle` and `DefineLayout` do the same one at
a time from code.

### Definition files

A berth class, `source/engine/dock/tests/fixtures/defs/berths/frigate.yaml`:

```yaml
version: 2
rank: 1
largestVehicle: [60, 30, 15]
berthSize: [50, 90]
```

A vehicle, `source/engine/dock/tests/fixtures/defs/vehicles/shuttle.yaml`:

```yaml
version: 3
displayName: Shuttle
length: 9.8
beam: 6.4
height: 1.8
berth: corvette
```

A platform, `source/engine/dock/tests/fixtures/defs/platforms/ostra-anchorage.yaml`: a hub with a
pier each side, four frigate berths on the piers and two corvette berths on the hub's top.

```yaml
version: 2
displayName: Ostra Anchorage
reservationSeconds: 300
decks:
  - {centre: [0, 0, 0], size: [120, 40, 120]}
piers:
  - {centre: [180, 0, 0], size: [240, 16, 80]}
  - {centre: [-180, 0, 0], size: [240, 16, 80]}
berths:
  - {class: frigate, position: [125, 8, 0], heading: [1, 0, 0]}
  - {class: frigate, position: [235, 8, 0], heading: [1, 0, 0]}
  - {class: frigate, position: [-125, 8, 0], heading: [-1, 0, 0]}
  - {class: frigate, position: [-235, 8, 0], heading: [-1, 0, 0]}
  - {class: corvette, position: [-25, 20, -10], heading: [0, 0, -1]}
  - {class: corvette, position: [25, 20, -10], heading: [0, 0, -1]}
```

### A platform, a vehicle and a request

A vehicle the docks can fly needs a dynamic body of its definition's shape, velocity, handling,
flight controls and a `Dock::Vehicle`, in the platform's frame and local frame. Condensed from
`Fixture::Vehicle` and the approach suite, `source/engine/dock/tests/ApproachTests.cpp`:

```cpp
platform = docks.MakePlatform(world, DockTests::kHarbour, DockTests::kFerry, "ostra-highport");

const entt::entity vehicle = registry.create();
registry.emplace<Sim::Transform>(vehicle, Sim::Transform{start});
registry.emplace<Sim::InFrame>(vehicle, kHarbour);
registry.emplace<Physics::LocalFrame>(vehicle, std::string{kFerry});
registry.emplace<Physics::Body>(
    vehicle, Physics::Body{Physics::BodyKind::Dynamic, Dock::Docks::VehicleShape("shuttle"), 20000.0f});
registry.emplace<Physics::Velocity>(vehicle);
registry.emplace<Physics::Handling>(vehicle);
registry.emplace<Physics::FlightControls>(vehicle);
registry.emplace<Dock::Vehicle>(vehicle, std::string{"shuttle"});

world.Commands().Push(Dock::RequestBerth{{}, vehicle, platform, true});
```

The next step answers with `BerthGiven` or `BerthQueued`; the vehicle then flies in, and `Landed`
follows. `Dock::ReleaseBerth{{}, vehicle}` flies it out again, and `Dock::ReleaseBerth{{}, vehicle,
false}` lifts it for its pilot.

### Asking for a feature

A berth offers features by name in its layout. From `source/engine/dock/tests/PadTests.cpp`, berth 2
is a frigate berth with a dry dock:

```cpp
yard.berths = {
    {"corvette", {-100.0, 10.0, 0.0}},
    {"frigate", {0.0, 10.0, 0.0}, {0.0, 1.0, 0.0}, {0.0, 0.0, -1.0}, false, {}, {"dry-dock"}},
    // ...
};
// ...
fixture.world.Commands().Push(Dock::RequestBerth{{}, first, platform, false, "dry-dock"});
fixture.world.Commands().Push(Dock::RequestBerth{{}, second, platform, false});
```

The first vehicle is given berth 2, over the smaller free corvette berth, which the second takes. A
third asking for `dry-dock` queues until berth 2 comes free. A request for a feature no berth offers
is refused with `reason.dock.no_berth_offers`. `Docks::Offers(registry, berth, feature)` answers
from the layout, so a berth saves no features.

### Parking a vehicle at the start

`Docks::Park(world, vehicle, berth)` puts a vehicle on a free, non-display berth and clamps it, as a
game does for the vehicles it starts docked. It throws `std::invalid_argument` for a berth that is
not free or a vehicle that does not fit it. From `PadTests.cpp`:

```cpp
yard.docks.Park(yard.world, yard.Waiting("hauler"), yard.BerthNumbered(yard.platform, 1));
```

`Dock::FlyApproach{sender, vehicle, false}` hands a ship on its way in to its pilot, and `true` hands it back.
Manifest docks every ship through these commands, in its travel module
(`source/game/travel/src/Travel.cpp` in the Manifest repository).

## Limits and open work

- A course among the decks goes round the structure, not round a vehicle docked on another covered
  berth; only the shape sweep stops it short of one.

## Decisions

The settled choices (docking as the simulation's, the approach from outside the platform's sphere,
a docked vehicle on its platform's rails, a display berth's vehicle and the clamps' motion as
presentation's, a clamp with no side in reach left open) are in [decided](decisions.md#docks). How the module came to be is in
[history](history.md). Formats change in place until player testing
([decided](decisions.md#persistence)).

## Source

- Module `dock` (`source/engine/dock`), `DETERMINISTIC`. It depends on `ai`, `physics`, `sim`,
  `spatial`, `serialise` and `reflect`, among others.
- `source/engine/dock/include/jettison/dock/Definitions.h`: the definition kinds, their checks,
  `Fits`, `Radius` and `DeckShape`.
- `source/engine/dock/include/jettison/dock/Docks.h`: the components, commands, events and reasons,
  and `Docks`.
- `source/engine/dock/src/Docks.cpp`: the step, the way in and the clamp's limits.
- Tests: `source/engine/dock/tests` (`DefinitionTests.cpp`, `PadTests.cpp`, `ApproachTests.cpp`,
  `ClampTests.cpp`),
  with the retired space sample's definitions under `tests/fixtures`.
