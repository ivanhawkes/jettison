# Samples and test consumers

Jettison keeps four small consumers of its own, to test engine capabilities through the public
interfaces an external game uses. None is Manifest's game or part of the engine's contract, and none
is a second economy to grow beside Manifest's.

| Consumer | What it is | Where |
| --- | --- | --- |
| The ground sample | A small game drawn on screen: a rover and a truck driven on the ground | `source/samples/ground` |
| The sound lab | Rooms walked through in the first person, and tuned as they are heard | `source/samples/sound-lab` |
| The test content | Static scenes and assets that `render_test`, the shell with no game, draws | `source/test/content` |
| The consumer project | A CPU-only race, composed into `Host::Session` and served over loopback | `source/test/consumer` |

Each is a row of the consumer matrix in [game integration](game-integration.md#enforcement). The
space-trading sample was retired on 2026-11-22, Manifest testing all space code
([history](history.md)).

## The ground sample

A game of no space, composed into the [shell](glossary.md#shell), to prove that the shell serves a
game that is not Manifest's: its own world, scene, input, camera, saves and smoke-test stages, with
nothing of space linked. Its world, `Sample::GroundWorld`, is a `Host::Game` the shell starts
through a session; its presentation, `Sample::GroundGame`, is an `App::Game` over it
(`source/samples/ground/include/jettison/sample/GroundGame.h`). Both are run by the `ground` executable,
with its content mounted as `base` over the engine's assets. It links the shell alone
(`Jettison::App`).

What it plays:

- A rover of 800 kg stands on four wheels, and [a truck](#the-vehicles) on six beside it, on level ground among
  [hills](#the-hills) in a [frame](glossary.md#frame-coordinates) of its own. The frame's gravity is the game's, a `Physics::FrameModel` (`src/Ground.cpp`).
- The player is at its [helm](glossary.md#helm). W and S drive it and A and D turn it, through the
  game's input context (`Sample::RoverInput`), and [its wheels](#the-rovers-wheels) answer. A gamepad drives it
  too, by how far each is moved: the right trigger ahead, the left to brake and reverse, the left stick to steer.
  Space, or the pad's A (a PS5's cross), is the handbrake.
  Keys and stick alike, the steer eases to what is asked, the rover's 0.4 s from centre to full lock and 0.25 s back
  (`Physics::EaseSteer`, best guesses), before the command is sent, so the simulation holds nothing of it.
- F, or the pad's Y (triangle), gets into the next vehicle, and the console's `board truck` and `board rover` into one
  by name. The one left stops.
- With the console's `players 2` two drive, a vehicle each: the first to press A on a gamepad, or Space, has the
  one the camera follows, in the window's left half, and the second the next, in [its right](rendering.md#views), each
  [read apart](ui.md#several-players). Both engines are heard, from the first's camera. `players 1` gives the window back to one.
- A gamepad [shakes](ui.md#rumble) as the vehicle its player drives is thrown about, a tick over the humps, a thump off the end of the
  ramp and a blow against a post (`defs/shakes/jolt.yaml`). The game sends `vehicle.jolt` where a vehicle's velocity
  changes by more than 15 m/s², which its tyres and engine never do on level ground, with how hard. The first
  player's shakes as the lander comes down too (`defs/shakes/landing.yaml`).
- Its engine is a [driven sound](audio.md#driven-sounds), an idle that gives way to the drive as it
  gathers speed (`defs/driven-sounds/rover.yaml`, its loops made by `scripts/make-sample-sounds.py`): the engine's
  independent consumer of one.
- The engine's chase-camera rig (`Scene::ChaseCamera`), placed by the game's own camera system,
  follows behind the rover's proxy, which it names as what carries it. The game
  builds that proxy as each scene loads, and the scene writer leaves it out, so a scene saved while
  it drives is the file as authored.
- A walker, a character 1.7 m tall (`Physics::BodyKind::Character`), stands 14 m behind the
  rover facing away, out of the chase camera's view, with two steps, a landing and a ramp down before
  it, static boxes (`src/Ground.cpp`). Its stroll is the game's rule
  (`Sample::StrollAt`, by the simulation's clock), sent as its controls by no one in particular: it
  stands for a second, walks at 1.2 m/s to the fourth, runs at 3.5 m/s to the seventh with a jump on the way, stops, jumps
  where it stands, and sits from the ninth. The game builds its proxy too, with a child drawing the walker
  Blender made (`models/person.glb`, `scripts/make-test-models.py`) turned to face its way, played
  by a control file: its idle, walk and run blended by its speed, its jump, fall and landing one after another
  ([a character's moves](character-moves.md)), and its Sit while it holds
  `body.seated` ([a walker's gaits and its seat](animation.md#a-walkers-gaits-and-its-seat)). Its
  frame system gives the model its locomotion, how fast it rises and the ground about it from the snapshot, so its feet
  stand on the steps ([feet, hands and gaze](animation.md#feet-hands-and-gaze)), and holds the tags while the
  stroll sits it and while nothing holds it up. Its steps sound of what they land on, by a [surface](physics.md#surfaces) on each shape and
  data alone (`assets/defs/sounds`): the ground is `earth`, the steps and the landing `metal`, and the ramp `rubber`,
  which has no sound of its own and so has the common one.

- A lander, a vehicle of 4 t with four legs that fold under it and a hatch, stands on a pad 15 m to the
  walker's side, out of the reference frames' views: the engine's consumer of [a vehicle's moving
  parts](physics.md#a-vehicles-moving-parts) (`defs/parts/lander.yaml` and `models/lander.glb`, both made
  by `scripts/make-test-models.py`). The console works it: `sequence lander` looks at it, `lander up` and
  `lander down` fly it to hover and back to its pad (`Sample::LanderControls`, by its height), and
  `part gear 0` and `part hatch 1` drive its parts. Coming down onto its pad it sends the sample's own
  [cue](cues.md#sending-and-answering), `lander.landed`, and the sample's own answer lights a lamp there that fades in a
  second and a half (`src/PadLamp.cpp`):

  ```bash
  build/clang-debug/source/samples/ground/ground --run 'sequence lander' --run '@1s lander up' \
      --run '@2s part gear 0' --run '@6s part gear 1' --run '@10s lander down' --run '@16s part hatch 1'
  ```

- [A proving ground](#the-proving-ground) lies ahead and to the right of the rover's start, to drive on, and
  [hills](#the-hills) all round it.

<a id="its-sequences"></a>Its sequences are in `assets/cinematics`, each played by the console. `sequence moves` is 31 seconds of [every move a
film's camera makes](animation.md#camera-moves), a shot each: travelling beside the walker, a pan, a track that waits while the camera whips
to another subject and the focus follows, a dolly zoom, a subject held off the centre, a camera held in the hand, and one
drawn in Blender. `sequence moves-back` goes up the lander's side and down again until `sequence stop`. `moves 15`
starts at the dolly zoom. The scene suite holds each to its numbers. The walker and the lander are roles by the ids their
proxies have.

Its scene is `scene/main.yaml` in its content (`source/samples/ground/assets`), which the build
cooks as it does the test content, so the walker's clips carry the foot contacts and speeds the cook
finds. It is lit by daylight: a sun and a blue sky, a star system's as the engine has them, with no stars. The
proving ground is drawn in the engine's debug floor grid laid in metres
(`materials/ground-proving.material.yaml`): squares of half a metre, and lines a metre apart, stronger at every 2, 4 and 8.

### The hills

The ground is a [terrain](terrain.md#what-is-built) 512 m square at a sample a metre, in four clusters of one
tile that meet at the rover's start, so there is a join of tiles and of height fields to drive over either way.
`scripts/make-ground-heights.py` makes its heights, the same every run, which a build takes up when it is next
configured, as it does the models and textures:

| Ground | Where, in metres | What it is |
| --- | --- | --- |
| Level | x -78 to 110, z -122 to 40, and the straight to z -192 | The proving ground, the walker's steps and the lander's pad |
| A hill, 12 high | x -141, z 12 | A run-up of 11 to 14 degrees from the start's side, and 28 at its back |
| A dip, 8 deep | x 52, z 98 | 14 degrees all round, but for two shoals of 7; it is [a lake](#the-lake) |
| A dip, 2 deep | x -62, z 158 | [The sludge pool](#the-sludge-pool) |
| Rolling ground | about x -32, z 128 | Swells 46 apart, across a join |
| A rough stretch | about x 156, z 10 | Bumps of some 20 cm, a metre and a half to three apart |
| A bank, 2 high | along z -136, but for the straight | 17 degrees up and down, to cross |
| The edge | from 200 out | Hills 16 to 34 high, steeper at the last than a wheel grips |

The ground is held about the player (`TakeHelm`): the vehicle driven is its one [keeper](physics.md#keepers), from 256 m to 320 (`kPlayersKeeper`), so the
cluster farthest off is let go as the player nears the opposite corner, and whatever stands or walks there waits. A
development build reads a cluster again as its files change.

<a id="the-road"></a>**The road**, 500 m of [tarmac](terrain.md#roads-as-built) 8 m wide, was laid in Blender (`defs/roads/hills/ring.yaml`). It leaves the
proving ground's south edge at x 84, z 37, bridges the dip's east side by 3 m of fill, bends left and right as it climbs to 8 m
in the eastern hills, where it is cut into them, and comes back down to the grid's east edge at x 112, z -56, banked where it
turns. `sequence road` looks along it.

A second road, some 110 m long (`defs/roads/hills/bridge.yaml`), leaves it at x 77, z 98 and crosses the dip on a [bridge](terrain.md#bridges-tunnels-and-what-stands-beside-a-road), 7 m over
its bottom, with room to drive beneath. It comes round to the grid's south edge at x 10, z 37, with a barrier and a kerb along its bend and posts after that. `sequence bridge` looks at it from
above. `scripts/make-road-models.py` makes the post, the barrier and the kerb.

<a id="the-cave"></a>**The cave** goes into the hill's west side at x -165, z 25, through a [hole](terrain.md#holes-and-what-is-set-into-the-ground) in the ground, round a bend to a chamber 13 m
across, where the rover has room to turn round. Two boulders lie before it. `scripts/make-landforms.py` makes the three models and marks the hole, and `defs/landforms/hills` sets them down.
The scene's exposure [adapts](rendering.md#exposure) from EV 4.5 to what it is out of doors, so the eye opens inside, and in the [wood](#the-wood), whose shade is read at 5.
`sequence cave` looks at its mouth, `cave-inside` out from its bend, `cave-high` down on it, and `cave-drive` goes in and out again in ten seconds.

<a id="the-tunnel"></a>**The tunnel** takes a third road (`defs/roads/hills/tunnel.yaml`) through the same hill from north to south at x -112, 52 m long with a bend in it, under the hill's own ground and the track over it
([tunnels](terrain.md#bridges-tunnels-and-what-stands-beside-a-road)). `sequence tunnel` looks at its north mouth, `tunnel-inside` out from its bend, and `tunnel-drive` goes through in ten seconds. Three lamps light it, and two
the cave's chamber, which cast shadows.

<a id="the-rooms"></a>**Both ring**, as [rooms](audio.md#rooms) of three boxes and of two (`defs/rooms`), by numbers set by hand, though each says [what it is of](audio.md#what-a-room-is-of), and what sounds in them is heard out of doors from their mouths, the [rock round them](audio.md#through-the-wall) letting through next to nothing. The console's `cue clap` claps where the camera is, and `sequence rooms` goes through the
tunnel, round the hill in the open and into the cave in forty seconds. Out of doors the scene's [air](audio.md#outdoors) is a mild day's, and the hills, the cliff and the wood's edge answer a clap.

<a id="the-cliff"></a>**The cliff** hangs out by 6 m over the foot of the north hills at x -72, z -224, and runs out into them, laid of [the ground's own materials](terrain.md#the-grounds-materials-on-a-model), as the cave
and its boulders are. The rover can drive along under it. `sequence cliff` looks at it from the grid, `cliff-foot` along its foot, and `cliff-high` down on its top, which is part of the hill.

The hills are laid of the [test content's materials](terrain.md#materials): grass, bare dirt from 17 degrees, in patches and
round the grid, rock from 24, and a gravel track from the walker's way behind the start, round the lander's pad, to the top of the hill.
`scripts/make-ground-paint.py` paints them, all but the roads. The two scripts write over what is
[made in Blender](terrain.md#ground-made-in-blender) since. Each has a surface of its own, and the walker's steps a sound for each (`defs/sounds`): his
stroll ends across the gravel. `sequence track` looks at the track's edge.

[A colour and a normal map](terrain.md#maps-laid-over-it) of 4096 texels a side lie over all of it, 8 texels a metre, by `scripts/make-ground-maps.py` from the heights: dry grass on what stands high, damp in the dip, bands in the rock of
the edge, and gullies and ledges down its steep sides and the hill's, which are smooth in the heights. The proving ground has none of either. They are PNGs of 4.7 and 8.4 MB, and 14 MB as cooked.

[Grass grows](terrain.md#plants) wherever the ground is of grass (`defs/plants`), with groups of long grass thicker where it meets dirt, patches of clover, daisies in drifts and poppies at the dirt's edge; low shrubs stand on the dirt of
the slopes, and ferns and a bed of poppies by the road are painted (`scripts/make-ground-paint.py`). `scripts/make-plant-models.py` makes their models. `sequence grass-eye` stands in it, `grass-sun` looks
towards the sun along it, `grass-high` looks down on it, `grass-drive` goes slowly through it for ten seconds, and `grass-cover` stands among the shrubs and the poppies. `--plants off` takes it away and `--plants high` thickens it.

The world has a static body a cluster (`src/Ground.cpp`), in a layer steering does not go round
([layers](physics.md#layers-and-groups)), and the game draws the tiles as its scene loads. To the hill:

```bash
build/clang-debug/source/samples/ground/ground --run '@0.25s drive 1 1' --run '@3.8s drive 1 0'   # up the hill
```

### The proving ground

A course to judge the rover's driving by, in one table (`src/Course.cpp`), from which both what the rover
meets and what is drawn are made. All of it is static but the cones and the
gate.

| Piece | Where, in metres | What it shows |
| --- | --- | --- |
| Posts, orange and white in turn, one every 10 m | 5 to the right of the straight ahead, to 180 out | Speed and distance |
| Seven cones, 12 apart, which can be knocked over | x 14, from z -20 | A slalom at 6 m/s |
| A [gate](#the-gate-and-the-trailer), hung on its post | x 24 to 28, z -8 | A joint, pushed open and swung shut |
| A kerb 12 cm high, under the left wheels alone | x 25, z -20 to -32 | The springs, and the hull's lean |
| Six humps 10 cm high, 3 apart | x 26, z -50 to -65 | The springs |
| A ramp of 10 degrees that ends 70 cm up | x 26, z -83 to -87 | A drop onto the wheels |
| A bank of 18 degrees, 28 long | x 38 to 46, z -26 to -54 | Grip across a slope |
| Two painted circles, 10 and 20 in radius | about x 75, z -60 | Grip, held at 7 and 10 m/s |
| Six large blocks | some 180 out, each on level ground | Bearings |
| [The truck](#the-vehicles) | x 9.5, z 6, beside the start and behind the camera | Six wheels |

The console's `drive <ahead> <left>`, each from -1 to 1, holds the controls of the vehicle driven in the keys' place, and
`drive off` gives them back.

### The vehicles

Each is data alone, in files of one name, so another is made by adding its files (`src/Vehicles.cpp` makes and draws
whatever there are):

| File | What it says |
| --- | --- |
| `defs/vehicles/<name>.yaml` | Its mass, where it stands, its group and its engine's sound |
| `defs/wheels/<name>.yaml` | How it drives, a [kind of vehicle on wheels](physics.md#vehicles-on-wheels), whose chassis is its shape in physics |
| `defs/tyres/<tyre>.yaml` | What its tyres grip |
| `groups/<name>.yaml` | What is drawn on its body, a [scene group](scene.md#groups). Its wheels are drawn from their definition |

The truck weighs 6 t on six wheels, the front pair steering and all six driven. It gathers speed at half the rover's rate
or less, turns in a circle of some 6 m in radius where the rover's is 3, and its tyres hold less on grass and gravel.
`sequence truck` looks at it.

```bash
build/clang-debug/source/samples/ground/ground --run 'board truck'
```

The definitions are read as the world is made, as every one the simulation reads is, so a number changed (`steering.lock`
for the turning circle, say) is felt at the next start, once built. The drawn group reloads while it runs.

### The rover's wheels

The rover goes on the engine's wheels, and how is data (`assets/defs/wheels/rover.yaml`):

- **All four drive and brake it**, at up to 6 m/s², and 3 astern. Let go, it stops, and it holds still on a slope.
- **The front pair steers.** A turn at speed is held to 6 m/s² sideways, a radius of about 24 m at its 12 m/s; slower
  than 4 m/s the wheels turn 35 degrees, a radius of about 3 m.
- **Each pulls no more than its grip**, 0.9 of its load, on any surface.

They were the sample's own until J152, and it drives to the bit as it did on those: the suite holds five drives of it,
recorded before, one of them towing.

Each wheel is drawn from what the snapshot shows (`Physics::WheelsShown`): on its spring, turned as it is steered and
rolled at the rate it goes, a stripe across its sides and tread to see it by. A wheel here is a ray with no spin of its
own, so it is never seen to lock or to spin: one that slides crosses the grid sideways, or keeps rolling as it is braked.
The chase camera leans with the rover, by about a degree in a full turn.

Nothing rights a rover on its roof. The rest that is left out is [the engine's](physics.md#vehicles-on-wheels).

### The gate and the trailer

The engine's consumer of [joints](physics.md#joints) (`src/Jointed.cpp`):

- **The gate** hangs on a post by a hinge, at the head of the line of the kerb and the humps. A motor pulls it
  shut on a soft spring, so the rover pushes through and it swings to behind it. The console's `gate open` holds
  it open and `gate shut` lets it go. A blow of 60 kN takes it off its hinge.
- **The trailer**, 400 kg on two wheels, is hitched behind the rover by the console's `trailer on`, wherever the
  rover is and however it moves, and taken away by `trailer off`. It starts without one, so the rover can be
  judged alone. Its drawbar turns from side to side on the rover's hitch, and up and down on the trailer's nose,
  which rests on it. Its wheels are data too (`defs/wheels/trailer.yaml`): they hold it from
  sliding sideways and drag a little. The truck does not take it. It does not brake, and it has no lean of its own: rover and trailer roll as one.

```bash
build/clang-release/source/samples/ground/ground --run 'trailer on'
```

### The wood

Some thousand [beeches](trees.md#the-first-tree), 6 m apart or so on the level ground and the first slopes north-west of the start, x -232 to -67 and z -240 to -15
(`src/Wood.cpp`), which the console's `wood on` has stand and `wood off` takes away. It starts without them, since they cost [more than all the rest](rendering.md#trees).
Where each is, its turn and its size, of 0.75 to 1.25, come of whole numbers from a seed. Each is solid by a capsule from the ground to its fork, all of them one shape on one static body,
so a trunk stops a vehicle and its branches do not. They are drawn from one entity, as [still things](rendering.md#still-things). `sequence wood` stands in it, and `sequence wood-edge` looks at it from 30 m up.

```bash
build/clang-release/source/samples/ground/ground --run 'wood on' --run 'sequence wood'
```

### The mist

`mist on` has a morning's [mist](rendering.md#haze) lie on the ground, thinning by e every 6 m up from the level ground, and `mist off` takes it away. It is off until it is asked for,
the scene's alone and in no save.

```bash
build/clang-release/source/samples/ground/ground --run 'mist on' --run 'sequence road'
```

### The lake

The hills' dip is filled to 3 m under the level ground, a [lake](rendering.md#water) 48 m across and 5 deep at its middle, with the second road's bridge over it. `lake off` drains it, and `lake on` fills it again. It is there from the
start since 2027-01-01 (the user's): timings of the sample in these documents were taken without it unless they name the lake. It is a box where the hills' terrain has its [water](terrain.md#water), as wide and as deep as the dip, whose sides are in the ground (`DrawWater`), with three of the cave's boulders by its south shore.
It is the scene's alone and in no save, so nothing floats in it and the rover drives along its bed.

**Its edge is wet** by a [decal](rendering.md#decals) as wide as the lake, whose picture `scripts/make-ground-paint.py` makes from the heights: as far up as water soaks, from nothing to some 70 cm of height by noise, so that it is wide on flat ground, narrow on steep and nowhere a line; fainter on turf than on sand
and earth; and as strong under the water as at its edge.

**What grows there** (J222): reeds along its west and south shore and in two places across from there (`defs/plants/reed.yaml`), painted, and drawn to 150 m, so that those on the far bank are seen; olive weed in drifts on its bed from 0.8 m down (`water-weed.yaml`), by itself; and nothing of dry land. It is settled as the ground is cooked, so with
the lake off the reeds and the weed stand in the dry, and no grass does.

**What it costs,** the whole frame on the GPU at 2560 by 1440 in milliseconds, two runs of each within 1% (2027-01-01, commit 1c86abdb, Release, Ryzen 9 3900X, NVIDIA 620.85.02, the other lanes frozen), `--ray-shadows --ray-reflections --frame-step 1/600 --benchmark 400`:

| | 5060 Ti, `--plants off` | `on` | 5070 Ti, `off` | `on` |
| --- | --- | --- | --- | --- |
| `sequence lake` | 4.86 | 5.12 | 2.70 | 2.97 |
| `sequence pool` | 3.29 | 3.66 | 1.87 | 2.20 |
| `sequence grass-eye` | 4.47 | 4.94 | 2.47 | 2.95 |
| `sequence grass-cover` | 4.83 | 5.11 | 2.64 | 2.89 |

In `lake`, reeds to 150 m and not 90 are 0.03 ms on the 5060 Ti and 0.05 on the 5070 Ti. Rough, from other views with other work running (5070 Ti, medians of five): 0.05 ms of 2.65 over the marsh and 0.19 of 2.83 from the north bank, a third of it their placing and their shapes. That reeds come in four shapes and weed in three, and not
in one each, is not to be measured.

**Two ways in, to bathe from:** shoals of [sand](terrain.md#materials) some 8 m and 6 m wide, one on the north-west shore towards the start and the road (x 40, z 77), one among the reeds of the south-west shore (x 36, z 115). Each goes down at 7 degrees to where the water is 1.2 m deep.
No weed grows on them, since it grows on the material grass, and the reeds thin out and are lower towards them.

`sequence lake` looks over it from its south shore, and `lake-round` goes along that past the boulders and up over the bank, in twenty seconds.

```bash
build/clang-release/source/samples/ground/ground --ray-reflections --run 'sequence lake'
```

### The sludge pool

In a dip of its own by the rolling ground (x -62, z 158), some 20 m across: muck that nothing lives in, a second [water](terrain.md#water) of the hills, of the kind `barren`. It is not seen through, so it is no water to draw: a flat box of the program `mesh`, with a picture of muck and scum and one of how dull
each is. A decal lays the crust over its edge and out onto it. Round it up to 8 m of dead earth, which is the dirt's own images tinted grey, and dead stalks, which are models placed by hand, as the plants' rule lets none grow there. `sequence pool` looks over it from its south bank.

### The drill

The sample has no fight, so that a mod's display has one to be tried on it pretends one: `Sample::Drill`, numbers alone, which touch nothing of the world. It publishes what a game with fights would, in every form there is ([UI](ui.md#the-forms-of-what-is-published)): `fighting`, the `player` and the `target` with health and energy,
`abilities` with waits, costs and charges, `members`, `lines` said and `scores`.

`drill rest|hurt|low|ready|waits|group|raid|play|shake` in the console sets it, and `drill driver|walker` what the player is. `play` goes on by the world's clock as a fight does, a hit or a heal a second, down past any mark and back. `shake` has every value move a little each
frame, to and fro over any mark, as no fight does: it is for trying that rules with two marks hold. The test mod `source/test/mods/wings`
([making a HUD mod](hud-mods.md)) shows all of it, from a user directory of its own:

```bash
mkdir -p build/drill/data/mods && cp -r source/test/mods/wings build/drill/data/mods/
build/clang-debug/source/samples/ground/ground --user-dir build/drill --run "drill group" --run "@1s drill play"
```

### Walkers

The walker of the stroll goes by the clock alone. The console's `ramblers on` sends twenty more from the start by a
[navigation mesh](ai.md#navigation-meshes) of the hills (`src/Ramblers.cpp`, `defs/navigation/hills.yaml`): over the
bridge, through the tunnel and back, again and again, a round of some seven minutes; `ramblers off` takes them away. While they walk, all that stands on the
ground but the wood shuts it to them (`Ai::Blocks`), so a trunk is one they slide along. `navigation on` draws the mesh and their ways.
`sequence ramblers-high` looks straight down on all of it, and `sequence ramblers` stands before them as they set out, over the bridge from its
600th second, and in the tunnel from its 1,200th.

```bash
build/clang-release/source/samples/ground/ground --run 'ramblers on' --run 'navigation on' --run 'sequence ramblers'
```

### The hooks it uses

Its world's hooks are `Host::Game`'s ([the host session](simulation.md#the-host-session)):

| Hook | What `GroundWorld` does |
| --- | --- |
| `RegisterTypes` | Physics' types, and the simulation's |
| `LoadContent` | The definitions of the hills, whose collision and navigation are read as they are held, the lander's parts, and the vehicles, their wheels and their tyres |
| `RegisterWorld` | The components the shell draws, physics with characters and joints, the helm, the ground's, the vehicles', the walker's and the lander's shapes and gravity, the lander's parts, the proving ground's, the gate's, the trailer's and the wood's shapes, and the vehicles' wheels, in the order the shell registered its own before |
| `CreateInitialState` | The ground and the rover on it, the local player (`App::kLocalPlayer`) at its helm, the walker behind it, the lander on its pad, and the proving ground with its gate, and the truck |

`App::Game` (`source/engine/app/include/jettison/app/Game.h`) is the contract the sample exists to
exercise. Every hook does nothing by default. These are the ones the ground sample overrides:

| Hook | When the shell calls it | What the ground sample does |
| --- | --- | --- |
| `Register` | As the shell is made: the game's input actions, and what it listens for | The rover's keys and pad, and the lamp that answers the lander's landing |
| `AddCommands` | As the shell is made | `lander` and `part`, which work the lander, `gate`, `trailer`, `wood`, `mist` and `lake`, `drill`, the pretend fight, and `board`, `players` and `drive`, the vehicles |
| `RegisterFrame` | Once the shell's frame systems are registered | Its camera system, after the shell's rigs, the walker's animation and the lander's parts, before the scene's update, as the vehicles' wheels are, the lander's landing and its lamp, and the engine of the one driven, before the shell's sound |
| `SceneLoaded` | Each scene loaded, as it starts and as it reloads | Builds the vehicles', the walker's, the lander's, the cones', the gate's and any trailer's proxies and draws the proving ground and any wood, takes the drive context |
| `Loaded` | A save loaded into the world | [Mends](persistence.md#a-save-and-a-changed-level) the walker's steps, named content, to what the sample has now; finds the vehicles, the walker and the lander again and takes their saved controls as the last sent |
| `WriteSave`, `ReadSave` | A save written; a save about to load | Marks its saves with a `ground` detail, and refuses a save without it |
| `Publish` | Before the game UI's documents open | `speed`, with the most it may be, and [the drill](#the-drill), for a mod to show ([a HUD mod with no code](ui.md#a-hud-mod-with-no-code)) |
| `OpenUi` | Once the game UI is made | Its settings screen's data model, the player's palette and [display settings](app-shell.md#display-settings) (`ui/settings.rml`, shown by the console's `document ui/settings.rml`) |
| `PollInput` | The input phase | Sends the driven vehicle's controls when the keys change, or gets into the next, the walker's when its stroll does, and the lander's as its height asks |
| `Hears` | Each event: whether the player hears it | The physics events that name the vehicle driven; no sound of the sample's answers them |
| `Feels` | Each cue a shake answers | A vehicle's jolt is its driver's, and the lander's landing the first player's |
| `Describe` | An entity named in the log | Names the vehicles, the ground and the lander |
| `PickIn` | Where a click picks | In the ground's frame |
| `DriveSmoke` | The render test's stages | Drives the rover ahead, then turning |

The other hooks (UI, panels, events taken, names for reasons, proxies synced by the
game, shutdown) are described in [the app shell](app-shell.md).

### Its tests

Its suite, `sample-ground` (`source/samples/ground/tests`), starts the world through
a session over the sample's content, as the shell does, and checks that:

- the rover drives ahead and turns on the ground, under gravity, at its helm;
- the hills' mesh goes over the bridge, through the tunnel, into the cave and across the clusters' joins, and the
  ramblers set out by it with none held up;
- it grips: in a full turn at 12 m/s the middle of its rear axle slips under 1.5 degrees from its way, and it
  brakes out of the turn without coming round; it holds within a micrometre for ten seconds on slopes of 15 to
  30 degrees, across and up, and drives across them;
- a wheel over a hole does nothing and the others keep the rover level; in the air and on its roof the keys do
  nothing; and it drives round a planet of 200 m radius, upright to the ground;
- it goes over the proving ground's kerb, humps and ramp and lands on its wheels, climbs onto the bank and holds
  its line across it; and each piece is drawn where it is met;
- the gate hangs shut, opens to the rover and to a command and swings shut; a trailer follows through turns and over
  the course; and saved anywhere as it tows and the gate swings, the world goes on to the same bits;
- it drives over the hill, the rolling ground, the dip, the rough stretch and the bank, and across the joins, its
  wheels down and within 21 mm of the ground that is drawn, as every place on the hills is; and a world saved
  there goes on to the same bits, pinned to a state hash;
- it drives the first road from end to end, and turns off it onto the second, over the bridge and out onto the grid, its wheels down and on tarmac;
- with the player at the far corner the cluster opposite is let go, the truck there waits where it stood, and a save made then goes on
  to the same places;
- it drives into the cave through the hole in the hillside, round its chamber and out again, on rock and with a roof over it all the while, to a pinned state hash;
- it drives through the hill by the tunnel, on tarmac and with a roof over it, to a pinned state hash;
- it drives along under the cliff that overhangs, its wheels down, to a pinned state hash;
- its wheels are drawn rolled by the ground covered, on their springs, and do not roll as it is moved sideways;
- a save taken anywhere in a drive, turning, braking, with a wheel over a hole or at rest, carries the rover on
  to the same bits;
- the same drive gives the same world, and a save taken part-way carries on to it, but for the lander,
  asleep as it was taken, which the load wakes and which settles within a tenth of a millimetre
  ([sleep](physics.md#sleep));
- the rover drives five ways, each to a pinned hash, on level ground as it did before its wheels were the engine's;
- the truck, by its data, stands level, is got into by the key, the pad and the console, the rover stopping behind it, and
  drives a course, over the humps and round, its hash the same in every build; and its tyres hold less on grass;
- W and S drive the rover, and A and D turn it, in the game's context; a gamepad's triggers and stick do by how
  far they are moved, and at rest ask for nothing;
- two players drive a vehicle each, one gamepad pulled out stopping its own alone, and one may have the keyboard;
- a blow against a post shakes the gamepad of the one who drives, and a drop and the humps less; level ground, the other player's
  gamepad and a player on the keyboard feel nothing; and the lander's landing is the first player's;
- the steer takes its time to full lock and back, through centre to the other side, goes on from a save's, and
  sends nothing more once it is there;
- the game drives the rover from the keys, and a save loaded with W held stops it once the keys are
  read again;
- a save from before the walker's steps were changed loads with the steps as they are now and the rover where it was
  left, one destroyed stays destroyed, and two loads give one hash;
- the game loads its own saves, and refuses another game's;
- its settings screen switches the game UI's palette live: Latte clicked, then Mocha, its buttons'
  grounds are drawn in each, the one in use marked;
- its settings screen sets a display setting at once, says one waits for a restart and why another
  cannot be had, and is worded again as the language changes;
- a client's rover, predicted against a server's world over a line of 150 to 183 ms each way that
  loses one packet in twenty, converges to the server's, is pulled back to a shove the client could
  not predict, and never holds the server back; with every input in time, its predictions are the
  server's to the bit ([prediction](simulation.md#prediction));
- the walker stands, walks, runs and sits, its blend led by the idle, the walk and the run at their
  speeds and then its Sit played, through the game's frame system and the scene's update over the
  cooked content;
- the walker stands, jumps, falls and lands by its file, the landing run through or stood up from, and falls off none of
  its steps;
- the lander, by the console, flies, draws in its gear, unfolds it, lands on it and opens its hatch, and
  its model's legs are where its body stands on them, each clip as long as its part takes; a model without
  the clips stays at rest;
- the rover's engine, mixed with no device for someone at the roadside, comes higher and goes lower by
  Doppler's share of its speed, and is quieter and duller where it passes behind a wall put there; with
  `JETTISON_PASS_BY_DIR` naming a directory, both passes are written there as WAVs to listen to;
- the walker's stroll, over its cooked clips, steps on earth, metal, rubber and earth again, each step heard: earth's
  and metal's sounds differ from each other and from the common one, which the rubber has;
- the cave and the tunnel are rooms all the way along their sequences' rails and are heard outside by their mouths alone, which are crossed with
  no step; a clap outside, in the cave and in the tunnel is over in 0.1 s, in some 0.6 s and in 1 s, and one in the tunnel rings 10 m out by its mouth's area and distance;
- the drill is shown by the test mod with wings: each colour at its marks, and over two bouts that shake a wing turns once at each mark each way; as it plays a hit or a heal comes a second apart; an icon's looks, a group's rows and a raid's cells;
- with the numbers taken out of its definition, the tunnel is worked out to within a tenth of them, but for `across`, 12 % over;
- the cliff answers whoever stands before it, and the wood's edge does while the wood stands;
- the lander's landing is one cue, and lights the lamp over its pad, which goes out;
- what stands before a sound is a body between, not the sound's own, the listener's or the ground it is on.

Its look is held by the `ground` [reference frame](build-and-gates.md#reference-frames): the sample
as it opens, the rover on level ground from the chase camera behind it, the walker out of view behind the
camera, captured by
`scripts/capture.sh --ground` as a view of `source/test/frames/views.txt`; by `ground-course`, the
proving ground as the rover drives onto it; by `ground-hill`, the rover on the hill; by `ground-truck`, the truck where it stands; and by the walker's two.

The [smoke test](glossary.md#smoke-test) runs `ground` after the render test's scenes
(`scripts/smoke-test.sh`). Its piloting stages drive the rover ahead, then turning. Each waits
(`SmokeActions::piloting`) until the rover is past 1 m/s, then 10 degrees from where it faced, which
the game logs and the smoke test reads.

## The sound lab

A place to judge the [environmental audio](audio.md#rooms) in by ear:

```bash
scripts/sound-lab.sh        # builds it in Release and opens it in a window, with sound
```

A corridor has a hall, a lounge, a washroom and a clothes store off it, each by a door, and at its end a tunnel that opens on a yard with buildings about it: large and small, hard and soft, long, and out of doors. In the yard stands a cabin with a steel [frame](audio.md#structures) of its own, an engine bolted to its outside. In each are a
loudspeaker or two and a **plinth**, whose screen says how large the room is, what it is of, how long it rings at 125 Hz, 1 kHz and 5 kHz as [worked out](audio.md#what-a-room-is-of) and as set, how far each door is open, and what is heard there now: by which way it comes, how far, and how loud it is and its ring, in decibels of full scale.

| Key | What it does |
| --- | --- |
| W, A, S, D and the mouse | Walk and look; Shift runs. The steps are those of the floor's surface |
| E | Opens or shuts the door looked at; starts or stops the loudspeaker |
| F | Has the loudspeaker play the next thing: a voice, an engine, music, a clap, and any clip of your own |
| R | Claps |
| T | Says something from your own mouth, or stops |
| H | Puts on a [helmet](audio.md#a-helmet), or takes it off |
| V | Lets the air out of doors out, so that there is a [vacuum](audio.md#a-vacuum-outside) about the cabin, or back in |
| P | Has it heard by [headphones](audio.md#headphones), or by speakers again. Not saved here; the console's `headphones on` is |
| G | Puts a sound 1.5 m from your head: it goes round you in 12 seconds, then stands to the left, ahead, to the right and behind of where you face as you press, then goes. It comes along as you walk and stays there as you turn. The panel has a button for each. In the console `lab guide <round\|left\|ahead\|right\|behind\|off>` |
| J | Has it play the next thing: a voice, an engine, music, a clap, and any clip of your own; `lab guide next` |
| 1 to 8 | Goes to a room, the yard or the cabin |
| M | Shows the notes and pedals played on every [MIDI](ui.md#midi) instrument plugged in, and the tempo and beat of [each clock that comes](ui.md#following-anothers-clock); again, with music and [each note's place in it](audio.md#the-time-of-a-note); again, off. `midi <off\|on\|along>` in the console, and `midi feed 90 3c 64` for a message as if an instrument had sent it. `midi watch on` shows every byte that comes, and that is sent, in their place, but for clocks' ticks |
| N | Chooses the next [MIDI port to send to](ui.md#midi-output), or none after the last. Nothing is chosen as the lab starts, and nothing goes to a port until B or C. M goes on listening to it |
| B | Plays a pattern on it, a note a crotchet in time with the lab's music, or stops |
| C | Sends it a MIDI clock by that music, 120 a minute until it is turned, or stops. A clock that comes, with M, leads both instead once it has begun, and has them stand while it is stopped |
| L | Plays drums over a held chord, four bars at 120 a minute, or stops. `drums <on\|off>` in the console |
| U | A [metronome's tick](audio.md#sounds-at-a-set-time) on each crotchet of whatever music the lab has, louder on the first of four, or none. `drums ticks <on\|off>` in the console |
| [ and ] | Has the lab's music, these drums or the quiet music of M, B and C, go slower or faster by a twentieth, from 0.8 to 1.25 of its tempo, [its pitch with it](audio.md#music-by-a-clock), and what is sent with it. `drums speed 1.1` in the console. While a clock that comes leads, with M, the music goes by that |
| , and . | Has it all go 5 ms earlier or later. In the console these are `send next\|open <port>\|test\|off\|pattern <on\|off>\|clock <on\|off>\|delay <milliseconds>`; and `send message F0 7E 7F 06 01 F7` sends one typed there, of its maker's too, to the port chosen, and refuses while none is. The lab's [mods](midi-mods.md) have MIDI too, by ports that each asks the player for |
| I | Listens to the next [live input](audio.md#live-input), an instrument's or a microphone's, or to none after the last: how loud it comes, the delays JACK says it has, and the blocks dropped since. It wants `--jack` |
| O | Hears it through the mix, or stops. **It can howl**: a microphone near the speakers does, and a mixing desk that sends the computer's own sound back to the input. So the first O for each input only says so, and what to do; the second plays it, from 20 dB down up to all of it in a second. If it howls it is cut, and O hears it again |
| - and = | Turns the gain in the effects' place down and up, 3 dB at a time; the meter is of what came, before it |
| K | Tells, by a quiet click and before anything is heard, whether the output comes back to that input: at how many decibels, from what gain on it would so howl, and how long after, which by a cable is the delay. Nothing else should be playing. In the console these are `live next\|open <port>\|off\|cable\|hear <on\|off>\|gain <decibels>` |
| Tab | The panel, and the mouse with it; hold the right button to look about meanwhile |
| X | Goes between A and B |

**What is held by MIDI is seen at the foot of the screen**: on the left what is received, from all the ports together, and on the right what has been sent, by `send test` to no port at all. Each has the 88 keys of a piano, lit while held in their channel's colour and brighter for a key struck harder; a lamp for each of the 16 channels,
which blinks for any message of its own; the three pedals; bend and modulation, of whichever channel was last; and in words the last programme change, controller or system message. A clock's ticks are passed over there.

**A howl is cut.** What is heard of an input is never let out over 3 dB under full scale, and louder playing is cut off there. It is cut within a quarter of a second of staying at that, which a howl that grows slowly takes up to a second more to do; or before it is loud, if it is one pitch that grows for a third of a second. The meter and
what a game would be given are of what came in, and go on.

A note, a chord or drums, however loud, are not a howl by this. A single pitch that swells to twice as loud without a break is, a synthesiser's or a whistle; and so is a sound with no peaks, a fuzz box's, that is nearly at full scale: turn its gain down with -.

**The panel** begins with a common room to **start from**, stepped through by its arrows: it sets what the room one stands in is of and the four numbers of its ring, from `assets/defs/room-starts/common.yaml`, which is the guide's table. Then come a clap and a voice to judge by, with a clap every two seconds while a slider moves, and the numbers that matter most; the rest are under *More*. What is pointed at is explained at its foot, and a click on a changed number's name puts it back. It changes what the room's walls, floor and ceiling are of, seen and stepped on as they are heard; its ring's numbers, each worked out until it is moved and again when *by hand* is let go; how loud the ring is; how many sounds have [first reflections](audio.md#first-reflections); what its walls and a shut door let by; and how far each door is open. What its walls let by is their surface's, and so every room's of that surface. In the cabin it has its frame's numbers too, and with the helmet on, the helmet's: the pitches each rings at are moved all together, higher or lower and to ring longer or shorter.

**In a vacuum** the cabin is where to stand: the engine outside comes by the frame alone, and out in the yard there is nothing but, in the helmet, your own voice. What a loudspeaker says or claps by a cue does not go into the frame; its engine, its music and your own clips do.

What each does, and numbers to start from, are in [the guide for artists](tuning-rooms.md).

**A and B** are two whole settings of all the rooms, both as loaded to begin with; what is changed is the one in use. Each time one goes between them the one come to is brought to be as loud as the other where one stands, by the master volume, since the louder of two always seems the better; the panel says by how much.

**Nothing is written until the button is pressed.** Above it is what it would write, file by file: the keys changed, in the files of the source tree (`source/samples/sound-lab/assets/defs/rooms`, the frame's and the helmet's beside them in `defs/structures` and `defs/helmets`, and the surfaces' in the ground sample's `defs/surfaces`, their home), with all else in them, comments included, as it was. How many sounds have reflections is not saved: it is the machine's ([`rooms reflections`](audio.md#in-the-shell)).

**Clips of your own**, WAV, FLAC, MP3 or Ogg Vorbis and best mono, go in `audio/clips` in the lab's [data directory](app-shell.md#the-users-directories), `~/.local/share/jettison-sound-lab`; the script puts those of `build/show/cc0-clips` there. One whose name starts with `voice` is what is played as a voice.

The console's `lab` does all of it by words, for a run with no hands on it: `lab go hall`, `lab line walls carpet`, `lab set seconds 3`, `lab swap`, `lab vacuum on`, `lab helmet on`, `lab headphones on`, `lab head small`, `lab set head-size 95`, `lab say`.

With headphones on the panel has [whose head](audio.md#a-head-that-fits) they are by and its two numbers. They are part of A and of B, and the one in use is kept in the player's settings, half a second after a slider rests, and in no file of the lab's.

**How it is made.** `src/Plan.cpp` is a table of the rooms, doors, plinths and loudspeakers, which the bodies, what is drawn and what is heard are all laid by; a door's opening is left out of both shells it goes through. `src/LabWorld.cpp` is the world, with a [character](physics.md) that walks and doors that slide; a slab has a shape for each surface, so that a room is lined anew by giving its bodies others. `src/LabGame.cpp` is the presentation, `src/LabScreens.cpp` its documents and `src/Tuning.cpp` A, B and the files. One cannot walk through a wall or a door, and can through the furniture.

Its suite, `sample-sound-lab`, walks through every door, open and shut, and holds that what the panel sets reaches the mixer, that A comes back as it was, that the two are as loud, that in a vacuum the cabin hears by its frame alone, that every model the scene names loads, and that a save writes what was set and nothing else. The smoke test runs it too.

## The test content

`source/test/content` is the engine's test data: static scenes of a planet and a station at real
scale (`orbit.yaml`), a ringed giant (`vesper.yaml`), benches for the transparent draws and the
post chain (`effects.yaml`, `post.yaml`), for a generated asteroid's levels of detail
(`asteroid.yaml`), for the meshlet path, a generated station kit (`kit.yaml`) and asteroid field
(`field.yaml`), and for the characters, generated figures (`figures.yaml`) and faces (`faces.yaml`), with their materials, textures and models, a clip, a camera sequence, a colour
grade and a few sounds. It is what the retired space sample built, baked into
files.

The build cooks it into `build/<preset>/source/test/content`, with dense test meshes (asteroids and
a station's kit) generated beside the sources ([the engine's
content](dense-geometry-and-ray-tracing.md#the-cook)). `render_test` (`source/test/main.cpp`) is the
shell with no game, mounting the cooked content as `base`. Its scenes are the [reference
frames](build-and-gates.md#reference-frames) listed in `source/test/frames/views.txt`, and several
engine suites read the sources as test data. Its pack, `content.pack`, is built for the smoke test's
packed run.

## The consumer project

`source/test/consumer` is the smallest game build: a separate CMake project that fetches the engine
with presentation off and Vulkan refused. It runs a race with nothing of space in it through
`Host::Session`: definitions, commands, steps, a save, a load and teardown. Then it serves the race
over loopback through `Net::Server`, with bearer tokens, sealed to its server's pinned key. Last, a watcher among a thousand lanterns is sent
them as [records](networking.md#records) for six seconds over a line with loss, and it fails if one is seen to
jump, what is urgent is stale, or one hidden is sent. Its composition is shown in [a game on the
host](simulation.md#a-game-on-the-host); how to run it is in [the consumer
check](build-and-gates.md#the-consumer-check).

## When to add to a sample

Keep each consumer a small regression test of public APIs. Add gameplay only when a bounded example
is needed to test a new engine capability, and then through the interfaces an external game uses.
Manifest's order book, economy, skills, company ownership and gameplay scripts stay in Manifest, and
importing them into a sample is never an engine milestone. Before extending the engine, check
Manifest's current requirements ([game
integration](game-integration.md#checking-manifest-before-a-capability)).

## Source

- `source/samples/ground`: `GroundGame.h`, `RoverInput.h`, `src/Ground.cpp`,
  `src/Vehicles.cpp`, `src/Course.cpp`, `src/Jointed.cpp`, `tests/GroundTests.cpp`,
  `tests/CourseTests.cpp`, `tests/HillsTests.cpp`, `tests/JointedTests.cpp`,
  `tests/VehicleTests.cpp`, `tests/AuthoredTests.cpp`.
- `source/samples/sound-lab`: `src/Plan.h`, `src/LabGame.h`, `src/Tuning.h`, `tests/LabTests.cpp`; `scripts/sound-lab.sh`.
- `source/test`: `main.cpp` (`render_test`), `content/`, `frames/`, `consumer/`.
- `source/engine/app/include/jettison/app/Game.h`,
  `source/engine/host/include/jettison/host/Session.h`.
