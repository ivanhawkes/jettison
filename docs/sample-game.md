# Samples and test consumers

Jettison keeps three small consumers of its own, to test engine capabilities through the public
interfaces an external game uses. None is Manifest's game or part of the engine's contract, and none
is a second economy to grow beside Manifest's.

| Consumer | What it is | Where |
| --- | --- | --- |
| The ground sample | A small game drawn on screen: a rover driven on the ground | `source/samples/ground` |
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

- A rover of 800 kg stands on four wheels on level ground among [hills](#the-hills) in a [frame](glossary.md#frame-coordinates) of
  its own. The frame's gravity is the game's, a `Physics::FrameModel` (`src/Ground.cpp`).
- The player is at its [helm](glossary.md#helm). W and S drive it and A and D turn it, through the
  game's input context (`Sample::RoverInput`), and [its wheels](#the-rovers-wheels) answer. A gamepad drives it
  too, by how far each is moved: the right trigger ahead, the left to brake and reverse, the left stick to steer.
  Keys and stick alike, the steer eases to what is asked, 0.4 s from centre to full lock and 0.25 s back
  (`Sample::EaseSteer`, best guesses), before the command is sent, so the simulation holds nothing of it.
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
  stands for a second, walks at 1.2 m/s to the fourth, runs at 3.5 m/s to the seventh, stops, and
  sits from half a second after. The game builds its proxy too, with a child drawing the walker
  Blender made (`models/person.glb`, `scripts/make-test-models.py`) turned to face its way, played
  by a control file: its idle, walk and run blended by its speed, and its Sit while it holds
  `body.seated` ([a walker's gaits and its seat](animation.md#a-walkers-gaits-and-its-seat)). Its
  frame system gives the model its locomotion and the ground about it from the snapshot, so its feet stand
  on the steps ([feet, hands and gaze](animation.md#feet-hands-and-gaze)), and holds the tag while the
  stroll sits it. Its steps sound of what they land on, by a [surface](physics.md#surfaces) on each shape and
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
| A dip, 8 deep | x 52, z 98 | 14 degrees all round |
| Rolling ground | about x -32, z 128 | Swells 46 apart, across a join |
| A rough stretch | about x 156, z 10 | Bumps of some 20 cm, a metre and a half to three apart |
| A bank, 2 high | along z -136, but for the straight | 17 degrees up and down, to cross |
| The edge | from 200 out | Hills 16 to 34 high, steeper at the last than a wheel grips |

<a id="the-road"></a>**The road**, 500 m of [tarmac](terrain.md#roads-as-built) 8 m wide, was laid in Blender (`defs/roads/hills/ring.yaml`). It leaves the
proving ground's south edge at x 84, z 37, bridges the dip's east side by 3 m of fill, bends left and right as it climbs to 8 m
in the eastern hills, where it is cut into them, and comes back down to the grid's east edge at x 112, z -56, banked where it
turns. `sequence road` looks along it.

The hills are laid of the [test content's materials](terrain.md#materials): grass, bare dirt from 17 degrees, in patches and
round the grid, rock from 24, and a gravel track from the walker's way behind the start, round the lander's pad, to the top of the hill.
`scripts/make-ground-paint.py` paints them, all but the road. The two scripts write over what is
[made in Blender](terrain.md#ground-made-in-blender) since. Each has a surface of its own, and the walker's steps a sound for each (`defs/sounds`): his
stroll ends across the gravel. `sequence track` looks at the track's edge.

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

The console's `drive <ahead> <left>`, each from -1 to 1, holds the rover's controls in the keys' place, and
`drive off` gives them back.

### The rover's wheels

The rover's wheels are the sample's own (`src/Rover.cpp`, `src/Wheels.cpp`), a system, `ground.rover`, between `flight` and
`physics`. Each step casts a ray down from the hull at each wheel (`PhysicsWorld::CastRay`), and changes the
rover's `Velocity` by what the wheels that meet ground do:

- **They carry it** on a spring and a damper each, pushing along the ground's normal and never pulling.
- **They drive and brake it**, all four, shared by the load on each. Let go, it stops, and it holds still on a
  slope.
- **They hold it from sliding sideways**, the front pair steering. A turn at speed is held to 6 m/s² sideways, a
  radius of about 24 m at its 12 m/s; slower than 4 m/s the wheels turn 35 degrees, a radius of about 3 m.
- **Each pulls no more than its grip**, 0.9 of its load, sideways and along together.

A wheel off the ground does nothing, so in the air, on its side or on its roof the keys do nothing. It does not
turn on the spot, and in reverse it steers as a car does. "Down" is the rover's own and the ground's lean is its
normal, so it drives on a slope, a kerb or a small planet alike.

The wheels keep nothing from step to step, and the rover touches nothing in Jolt while they hold it up, so a save
holds nothing more for them and a load carries on to the same bits. Two things keep it so (`src/Rover.cpp`): it
stops dead once it is all but still, and its rotation is written at unit length each step.

They are not the engine's because no other game has wheels yet. Jolt's own vehicle constraint keeps wheel,
engine and warm-start state, which a save here may not hold
([decided](decisions.md#physics)).

A hull and four wheels are drawn, the proxy's children, the front pair turned by the controls sent
(`GroundGame::TurnWheels`). Each is drawn on its spring, by the ground under it as the snapshot says
(`Sample::WheelDrops`, neither saved nor hashed), and rolls by the ground it has covered along its way, a
stripe across its sides and tread to see it by. A wheel here is a ray with no spin of its own, so it is never
seen to lock or to spin: one that slides crosses the grid sideways, or keeps rolling as it is braked. The chase camera leans with the rover, by about a degree in a full turn.

What is left out:

- It takes the ground for still and does not push it back (`shortcut:`).
- A ray drops off an edge at once where a tyre would roll.
- Nothing rights a rover on its roof.

### The gate and the trailer

The engine's consumer of [joints](physics.md#joints) (`src/Jointed.cpp`):

- **The gate** hangs on a post by a hinge, at the head of the line of the kerb and the humps. A motor pulls it
  shut on a soft spring, so the rover pushes through and it swings to behind it. The console's `gate open` holds
  it open and `gate shut` lets it go. A blow of 60 kN takes it off its hinge.
- **The trailer**, 400 kg on two wheels, is hitched behind the rover by the console's `trailer on`, wherever the
  rover is and however it moves, and taken away by `trailer off`. It starts without one, so the rover can be
  judged alone. Its drawbar turns from side to side on the rover's hitch, and up and down on the trailer's nose,
  which rests on it. Its wheels are the rover's (`src/Wheels.cpp`): rays on springs, that hold it from sliding
  sideways and drag a little. It does not brake, and it has no lean of its own: rover and trailer roll as one.

```bash
build/clang-release/source/samples/ground/ground --run 'trailer on'
```

### The hooks it uses

Its world's hooks are `Host::Game`'s ([the host session](simulation.md#the-host-session)):

| Hook | What `GroundWorld` does |
| --- | --- |
| `RegisterTypes` | Physics' types, and the simulation's |
| `LoadContent` | The definition of the lander's parts |
| `RegisterWorld` | The components the shell draws, physics with characters and joints, the helm, the ground's, the rover's, the walker's and the lander's shapes and gravity, the lander's parts, the proving ground's, the gate's and the trailer's shapes, and the wheels of the rover and its trailer, in the order the shell registered its own before |
| `CreateInitialState` | The ground and the rover on it, the local player (`App::kLocalPlayer`) at its helm, the walker behind it, the lander on its pad, and the proving ground with its gate |

`App::Game` (`source/engine/app/include/jettison/app/Game.h`) is the contract the sample exists to
exercise. Every hook does nothing by default. These are the ones the ground sample overrides:

| Hook | When the shell calls it | What the ground sample does |
| --- | --- | --- |
| `Register` | As the shell is made: the game's input actions, and what it listens for | The rover's keys and pad, and the lamp that answers the lander's landing |
| `AddCommands` | As the shell is made | `lander` and `part`, which work the lander, `gate` and `trailer`, and `drive`, the rover |
| `RegisterFrame` | Once the shell's frame systems are registered | Its camera system, after the shell's rigs, the walker's animation and the lander's parts, before the scene's update, as the rover's wheels are, the lander's landing and its lamp, and the rover's engine, before the shell's sound |
| `SceneLoaded` | Each scene loaded, as it starts and as it reloads | Builds the rover's, the walker's, the lander's, the cones', the gate's and any trailer's proxies and draws the proving ground, takes the drive context |
| `Loaded` | A save loaded into the world | [Mends](persistence.md#a-save-and-a-changed-level) the walker's steps, named content, to what the sample has now; finds the rover, the walker and the lander again and takes their saved controls as the last sent |
| `WriteSave`, `ReadSave` | A save written; a save about to load | Marks its saves with a `ground` detail, and refuses a save without it |
| `OpenUi` | Once the game UI is made | Its settings screen's data model, the player's palette and [display settings](app-shell.md#display-settings) (`ui/settings.rml`, shown by the console's `document ui/settings.rml`) |
| `PollInput` | The input phase | Sends the rover's controls when the keys change, the walker's when its stroll does, and the lander's as its height asks |
| `Hears` | Each event: whether the player hears it | The physics events that name the rover; no sound of the sample's answers them |
| `Describe` | An entity named in the log | Names the rover, the ground and the lander |
| `PickIn` | Where a click picks | In the ground's frame |
| `DriveSmoke` | The render test's stages | Drives the rover ahead, then turning |

The other hooks (UI, panels, events taken, names for reasons, proxies synced by the
game, shutdown) are described in [the app shell](app-shell.md).

### Its tests

Its suite, `sample-ground` (`source/samples/ground/tests`), starts the world through
a session over the sample's content, as the shell does, and checks that:

- the rover drives ahead and turns on the ground, under gravity, at its helm;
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
- its wheels are drawn rolled by the ground covered, on their springs, and do not roll as it is moved sideways;
- a save taken anywhere in a drive, turning, braking, with a wheel over a hole or at rest, carries the rover on
  to the same bits;
- the same drive gives the same world, and a save taken part-way carries on to it, but for the lander,
  asleep as it was taken, which the load wakes and which settles within a tenth of a millimetre
  ([sleep](physics.md#sleep));
- W and S drive the rover, and A and D turn it, in the game's context; a gamepad's triggers and stick do by how
  far they are moved, and at rest ask for nothing;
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
- the lander, by the console, flies, draws in its gear, unfolds it, lands on it and opens its hatch, and
  its model's legs are where its body stands on them, each clip as long as its part takes; a model without
  the clips stays at rest;
- the rover's engine, mixed with no device for someone at the roadside, comes higher and goes lower by
  Doppler's share of its speed, and is quieter and duller where it passes behind a wall put there; with
  `JETTISON_PASS_BY_DIR` naming a directory, both passes are written there as WAVs to listen to;
- the walker's stroll, over its cooked clips, steps on earth, metal, rubber and earth again, each step heard: earth's
  and metal's sounds differ from each other and from the common one, which the rubber has;
- the lander's landing is one cue, and lights the lamp over its pad, which goes out;
- what stands before a sound is a body between, not the sound's own, the listener's or the ground it is on.

Its look is held by the `ground` [reference frame](build-and-gates.md#reference-frames): the sample
as it opens, the rover on level ground from the chase camera behind it, the walker out of view behind the
camera, captured by
`scripts/capture.sh --ground` as a view of `source/test/frames/views.txt`; by `ground-course`, the
proving ground as the rover drives onto it; by `ground-hill`, the rover on the hill; and by the walker's two.

The [smoke test](glossary.md#smoke-test) runs `ground` after the render test's scenes
(`scripts/smoke-test.sh`). Its piloting stages drive the rover ahead, then turning. Each waits
(`SmokeActions::piloting`) until the rover is past 1 m/s, then 10 degrees from where it faced, which
the game logs and the smoke test reads.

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
over loopback through `Net::Server`, with bearer tokens, sealed to its server's pinned key. Its composition is shown in [a game on the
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
  `src/Rover.cpp`, `src/Wheels.cpp`, `src/Course.cpp`, `src/Jointed.cpp`, `tests/GroundTests.cpp`,
  `tests/CourseTests.cpp`, `tests/HillsTests.cpp`, `tests/JointedTests.cpp`,
  `tests/AuthoredTests.cpp`.
- `source/test`: `main.cpp` (`render_test`), `content/`, `frames/`, `consumer/`.
- `source/engine/app/include/jettison/app/Game.h`,
  `source/engine/host/include/jettison/host/Session.h`.
