# How far the sound of a place can go

An investigation of 2026-12-28, asked for by the user after hearing the engine's first [rooms](audio.md#rooms): what games, engines and papers do for the sound of a place, what it costs,
where the engine's reverb stands, and what to build next. It is a record of that day: what has been built since is in [audio](audio.md#rooms) and in [its cards](#in-what-order). Numbers in brackets are the [sources](#sources). **Measured** is ours, by trial programs outside
the engine; **inferred** is reasoning, by nobody measured.

## The answer

**The ring itself is nearly done. What is missing is everything before it and beside it.** The engine's reverb costs a quarter of a percent of a core and is within reach of a perfect one. What a
listener would notice next, most first:

1. **A room heard from outside it.** A clap in a hangar, heard through its open door, is dry today. By the usual sums for a room, a hangar's ring is some 4 dB louder there than the clap itself (a door of 10 by 5 m at 9 m, the clap 8 m behind it).
2. **Sound that comes by the way it takes**: from the door, not through the wall. Every shooter that sells itself by its sound does this, and it needs no research, only [rooms](audio.md#rooms) that know their doors.
3. **Distance outdoors**: air that takes the highs, and an echo off a cliff. Cheap, and most of what the ground sample's hills lack.
4. **First reflections** that come from where the walls are. Real, but subtler than their fame: with the ring as loud, they change a small room's sound by a part 12 dB under it, and a hangar's by one 18 dB under.

Not worth it here: simulating waves, tracing every sound's echoes each frame, long recorded responses for each room, a ring by velvet noise. The reasons are [below](#what-is-not-worth-it).

**Can ours be better than verblib by more?** Yes, and cheaply. A trial made it smoother and gave it three bands of decay for 11 µs more, and a version of half the size, smoother than today's, takes under half the time.

## What shipped games do

| Game | What it does | What it cost, and what they say of it |
| --- | --- | --- |
| Tom Clancy's The Division 2 (2019) | Rays traced offline in the editor give each room its response, some 2,200 of them; a reverb of its own plays them. "Slapback" casts physics rays from the CPU for echoes [1] | |
| Avatar: Frontiers of Pandora (2023) | The GPU's rays, thousands a frame, for what stands before a sound and what leaks by windows and doors, with hand-placed volumes for rooms and doors [2] | Their architect in 2021: "almost free" for obstruction, and "not quite there" for reverb [1]. A fully real model was dropped as "sensory overload" [2] |
| Rainbow Six Siege (2015) | Nodes placed in the map; a sound takes the cheapest path by length, turns and damage, and is moved to where it comes from. Weapons' reverb is baked into their sounds [3] | Recorded responses were too dear to use everywhere [3] |
| Hitman 2 (2018) | Recorded responses of 1 to 3 s, 8 to 10 reverbs at once, each a task on some core [4] | Up to 1 ms for one task at the best quality; with eight, 17 % of a core's frame. The consoles kept the older system of two or three [4] |
| Gears of War 4 and 5, Sea of Thieves, Borderlands 3 | Waves simulated offline (Triton); the game looks up a few numbers for each sound [5] | Tens to hundreds of MB a map, hours on a cluster ([below](#waves-and-other-peoples-libraries)) |
| Call of Duty: Black Ops 6 (2024), Modern Warfare 4 (2026) | Triton again, the later with over 200 recorded responses [6] | Not published |
| Half-Life: Alyx (2020) | Steam Audio's hybrid reverb and baked paths were made during it [7] | Not published |
| Forza Horizon 5 (2021) | Rays find walls, buildings and ceilings, and the car's sound comes back off them [8] | Not published |

What they share matters more than what sets them apart:

- **Nobody ships a full simulation each frame.** The expensive part is baked, or the rays only steer something cheap.
- **Rooms and doors are placed by hand** even where rays do the rest.
- **How a sound gets there** (paths, doors, obstruction) is where the work went, more than the ring.

In a survey of 2025, though, those who make sound for games said reverb is what players notice most, and that the CPU and handwork are what hold them back [9].

## Where our reverb stands

This is how it stood before [a smoother ring](kanban/03-done/audio-and-animation/p4-ft-j183-a-smoother-ring-of-three-bands.md), which built what is in bold, and [what is built](#what-is-built).

It was a feedback delay network: sixteen lines that feed one another by a matrix that loses nothing, one low-pass a line, four all-pass filters in. The literature takes sixteen lines as the fewest that
sound smooth in a plain network [10], and calls such networks among the most used there are [11].

Measured on three places, their decay worked out from tables of materials. "Unevenness" is how much the late ring's spectrum varies from one pitch to the next, which is heard as metal:
**5.5 dB is what a perfect ring has**, by chance alone. "Dense" is when single echoes become a wash. The time is the least of 6,000 for 10 ms of sound, on one core of a Ryzen 9 3900X, by clang -O3 with no
instructions past SSE2, as the engine is built. The matrices of 8 and 32 lines turned three times as fast as that of 16.

| | Unevenness, tunnel | Unevenness, hangar | Dense, tunnel | Dense, hangar | Decay, worst of 7 octaves, hangar | Time |
| --- | --- | --- | --- | --- | --- | --- |
| As it was | 7.9 dB | 8.9 dB | 42 ms | 84 ms | out by 59 % | 26 µs |
| with a third band | 7.9 | 8.9 | 42 | 84 | 13 % | 36 |
| **and a turning matrix** | **6.8** | **7.1** | **32** | 102 | **13 %** | **37** |
| 32 lines, both | 6.5 | 6.1 | 26 | 42 | 11 % | 50 |
| 8 lines, both | 6.9 | 7.3 | 74 | 116 | 15 % | 12 |

Its weaknesses, named, the first two of which are gone:

- **One low-pass a line.** It says how long the middle and the highs ring, and the lows ring as the middle does. A hangar of thin panels loses its lows sooner, and a padded cabin keeps them more than twice as long
  as its middle. A listener can tell a change of some 5 % by the figure ISO 3382 gives [12], though one study found 18 % for the early decay in halls [13].
- **Nothing moves.** A few pitches outlast the rest, up to 21 dB over their neighbours in a hangar. That is what is left of the metallic sound.
- **No first reflections**, and the first echo comes at one time wherever the sound and the listener stand.
- **One room's ring is fed by every sound**, whatever room each is in, and is heard only from within.
- **Its edge is the box's.** The ring comes from everywhere alike, also at the mouth of a cave.

**The turning matrix** is the trial's best find. Before the lines are mixed, pairs of them are turned into one another, by an angle that creeps round about once in ten seconds. Nothing is lost by it, no
line is read between samples, and a held note strays by under 0.2 Hz. The idea is Schlecht and Habets' [14]. What it does not do: at any one moment the ring is as uneven as before, as a real room's is. No
pitch stays favoured, that is all. A slow glide through the tunnel's ring varies as much in both (3.6 and 3.8 dB). Turned ten times faster a held note strays by 2 Hz, which a low note would show.

### What is built

Eight lines, with six all-pass filters in where there were four, and what is worked out for whole blocks and four lines at once. The same measures of it:

| | Unevenness, tunnel | Unevenness, hangar | Dense, tunnel | Dense, hangar | Decay, worst of 7 octaves | A held note strays | Time |
| --- | --- | --- | --- | --- | --- | --- | --- |
| **8 lines** | 7.1 dB | 7.0 dB | 38 ms | 56 ms | tunnel 15 %, hangar 12 % | up to 1.3 Hz | 6.1 µs |
| 16 lines | 6.7 | 7.2 | 32 | 54 | 11 %, 10 % | 0.2 Hz | 12.6 |

- **Two more all-passes bring a clap to a wash** in a third to a half of the time that eight lines took with four, for 0.6 µs. That was all that told eight lines from sixteen.
- **Eight lines' matrix turns four times as fast** as sixteen's. At 440 Hz what it moves a held note by is a twentieth of a semitone at most.
- **So eight are what there is**, on every machine. Sixteen stay in the class, for the tests and for whoever hears a difference.
- **In a cabin** of half a second or less the lowest octave rings a fifth shorter than its surfaces say, by either: there are too few pitches so low between walls so near.

What makes the good commercial ones good, as far as it is published: movement. Lexicon's 480L has random delays in its best-known algorithm, and controls for how much the tail wanders [15].
No maker's own account of how it works could be read, so more than that is not claimed.

## What is worth it

### A room heard from outside, and doors

Wwise, the middleware behind many of the games above, has **rooms** and **portals**: a portal is a box open at two ends, the ring of the room beyond is heard from it, spread wider as the listener nears, and since 2023
a sound also excites the rooms next to its own [16]. That is the model to follow. The engine has the rooms.

What was needed is [built](audio.md#doors) (J181): a **door**, a box and how far it is open; each sound's own room, by the boxes; a ring for each of three rooms heard, fed by its own sounds; and a ring from another room placed at its door and
lowered by the door's size and distance.

Two rooms with a door between ring as one with a bend in its decay: quick, then slow. A network in groups does it properly [17]. Feeding a little of each ring into the other does nearly the same
(inferred), and can wait.

### The way it takes

[Built](audio.md#the-way-it-takes) by J185: the shortest way, the last door, the turns, and what a wall's surface lets through as one number and a muffle, not three bands. The several rays for the last metres are not.

A sound in another room should come from the door. Over the graph of rooms and doors a shortest path is a handful of steps, so 40 sounds cost next to nothing (inferred). The sound is then placed at the last door,
as far off as the whole way is long, and muffled by how sharply it turns.

- **[Navigation meshes](ai.md#navigation-meshes) do not serve.** They know where a walker's middle may be: not a window, a shaft, a gap over a crate or a cockpit. Rooms and doors do.
- **Collision serves for the last metres.** Today's one [ray](audio.md#muffling-and-occlusion) a sound says yes or no. Five to eight spread over the sound's width would say how much, over several frames.
- **Transmission**: the bodies a ray meets have [surfaces](physics.md#surfaces), and a surface could say how much gets through and how dull. Steam Audio does it in three bands [18].
- **Bending round an edge**: a published filter does a wedge in one to four low-pass sections [19]. The [muffle](audio.md#muffling-and-occlusion), set by the angle, is near enough to begin with (inferred).

### Outdoors

- **Air.** At 20 °C and 50 % humidity it takes 0.5 dB from 1 kHz in 100 m, 3.0 dB from 4 kHz and 10.5 dB from 8 kHz, by ISO 9613-1's formula [20]. So a clap at 300 m has lost 32 dB at 8 kHz, and is dull. The filter is there already, one a sound; only the
  number is missing. The air of a planet, or a cabin's, would be data.
- **An echo off a cliff or a hill.** A few rays a second round the listener against the terrain and the [collision](physics.md) find what is large and far; two to four delays return the loud sounds only. The Division 2
  did it by CPU rays [1], Hunt: Showdown for shots and explosions alone [21]. An echo is heard apart from its sound after 5 to 10 ms for a click and later for speech, and people differ widely [22]: past some 50 ms,
  9 m to a wall and back, it is an echo to anyone (inferred).
- **A wood** rings by its trunks: sparse at first, brighter than a room, gone soon. Microsoft worked out a forest of 100,000 trunks in 1.2 s in Python [23]. One response baked for a wood and played by a short convolution
  would do; or a `room` with its own numbers, first.
- **Weather**: Hunt casts rays from the sky and puts drips on what they strike, by its material [24]. That is sounds placed well, not acoustics, and belongs with the weather.

### First reflections

[Built](audio.md#first-reflections) by J186, for the eight loudest and from the room's box: some 5 µs a sound for six. The rest share none: what they would add is under eight louder sounds, and their ring has all of its own. What it changes, in a hall of 8 by 14 m, in a carpeted room and in the
sample's tunnel, is 7 to 9 dB under a voice and 5 to 7 under footsteps, by thirds of an octave 0.5 dB on the whole and 2 to 5 at most: more than the pairs [above](#the-answer) had, as one walks by the wall.

The walls of a box mirror the sound, and each mirror image is one more delayed copy from its own side. **Six are enough:** 27 listeners could not tell six from all of them, for speech in nine empty box-shaped rooms [25].
A study of 2025 in a living room, a pub and an underground station found that images of the first order alone sounded most like the full model with three orders, so long as the late ring was right, and that a plain box
stands in well for the real shape [26].

- **From the room's box**, which we have. No rays, no baking, right in a moving ship. Measured: 9 µs a sound for six, 37 µs for the twenty-four of two orders, written plainly; blocks of whole samples should halve that (inferred).
- **For the eight loudest sounds** near the listener. The rest share six from the listener's own place, 9 µs in all.
- **From traced rays** when a place is no box: a cave, a street. Rays on another thread, a few hundred a frame, the hits kept and eased. The GPU's come frames late, and a reflection may be 50 ms late
  without harm if it moves smoothly (inferred). Only when boxes are found wanting.

### Rooms' numbers without handwork

Size, decay and brightness follow from the volume, the walls' area and what they are of (Sabine's and Eyring's formulas, with the air's loss). The trial, against the values set by hand:

| | By hand | Worked out | |
| --- | --- | --- | --- |
| Tunnel, `seconds` | 2.2 | 2.3 | concrete, open at both ends |
| Tunnel, `bright` | 0.45 | 0.47 | |
| Tunnel, `across` | 5.3 | 4.6 | four volumes over the area |
| Cave, `seconds` | 1.2 | 4.7 to 1.9 | rock that absorbs 3 to 10 %; 1.2 asks for 19 % |

So it is a **good first value and no more**: the tunnel came out right, and the cave shows how much hangs on one guess. The values written by hand must win. Published tables are open to read [27]; the largest, PTB's of over 2,000 materials, is offered with
no support, and its terms could not be read [28]. We would write our own dozen numbers, one a [surface](physics.md#surfaces), in three bands.

[Built](audio.md#what-a-room-is-of) by J187. With the sample's own boxes and surfaces:

| | `seconds` | `bright` | `low` | `across` |
| --- | --- | --- | --- | --- |
| Tunnel, by hand | 2.2 | 0.45 | 1.2 | 5.3 |
| worked out | 2.20 | 0.48 | 1.27 | 5.9 |
| Cave, by hand | 1.2 | 0.6 | 1.2 | 7 |
| worked out: `rock`, its floor `earth` | 1.6 | 0.49 | 1.5 | 6.2 |

The tunnel's `across` is 12 % over because its two boxes are a metre wider than it is; by its own outline it is 5.3.

**Why the cave came out anywhere from 1.9 to 4.7 s.** How long a room rings goes as one over what its sides take. A tunnel's open ends take 58 % of what it loses, and nobody has to guess at an opening: concrete of twice the 0.04, or half,
moves it only from 1.8 to 2.5 s. The cave has one small mouth, so most of what it loses is one guess at the rock. By its boxes:

| What rock takes at 1 kHz | 0.03 | 0.06 | 0.1 | 0.16 |
| --- | --- | --- | --- | --- |
| Rock all about, `seconds` | 4.0 | 2.7 | 1.8 | 1.2 |
| with a floor of `earth` | 1.9 | 1.6 | 1.3 | 1.0 |

Two things bring it to what the ear chose. Its floor is trodden earth and not rock: under a third of its inside, and half of what it loses. And its boxes hold 2,140 m³ where the cave, measured by the script that makes it, holds 1,200: by its own shape,
with `rock` and `earth`, it comes to 1.3 s against 1.2 by hand. So a room of one hard thing, with no large opening or in boxes much too large, wants its `seconds` [written by hand](rooms-and-doors.md#when-to-write-a-rooms-numbers).

Where no box is placed, rays give a rough size. The Division 2 is said to cast three a frame, smoothed over time, for its outdoor sounds (second-hand [29]).

### Hull, helmet and headphones

- **A hull heard from within.** In cars, the low part of the noise inside comes mostly through the structure [30]. The same picture suits a ship: what is bolted to it is heard dull, everywhere and at once, with the cabin's
  own ring on it; what is outside in a vacuum is not heard at all unless it touches the hull. A bus with its own muffle and a few resonances of the hull does it (inferred), and agrees with [sound being
  diegetic](audio.md).
- **A helmet** is a very small room, 0.1 s or less, with the wearer's voice and breath in it, and a radio that is dry.
- **Both are [built](audio.md#structures)** by J189, on one filter: a few pitches that ring, beside the sound under a mark for a hull and alone for a helmet. A space of 25 cm has sixteen pitches under 1.5 kHz and no echo that could be told from the sound, so it is no reverb. The cabin's ring on what comes by the hull
  is left out until an ear misses it.
- **Headphones.** Filters of the head and ears (HRTF) put a sound outside the head. Measured: 12 µs a sound for two ears of 128 taps, so 0.5 ms for forty; through a shared field of sixteen channels the cost no longer
  grows with the sounds (inferred). SADIE II, of 20 heads, is Apache 2.0 [31]; MIT's KEMAR asks only to be cited [32]; SONICOM, of 300, does not state its terms where we looked [33]. Another's ears blur up from down and
  front from back, less when the head is tracked [34]. Strictly a setting: on speakers it colours the sound and must be off. [Built](audio.md#headphones) by J190, on SADIE II's KU100: 64 taps do for 128, and forty sounds take some 0.2 ms, or 0.5 as the head turns.
- **What puts a sound at the side where it should be**, looked for on 2026-12-30, when the user heard ahead and behind but not the sides. In order of what the studies found it to be worth:
  1. **The first reflections, each ear by itself.** Six listeners in a lecture room rated a voice significantly further outside the head with a room's early reflections than without, and about the same with the late ring besides; in a room with no echo of its own they gained nothing sure [47]. What rings alike in both ears does not help, and for a sound at the side it is what the far ear has that counts [48].
  2. **The time between the ears.** Of all that makes a head one's own, taken out part by part, only the time and the fine colour changed where a sound was heard to the side, by 1 to 2 degrees in sounds of a quarter of a second; the broad loudness by side did not [49]. It goes with the size of the head, so one number scales it [50].
  3. **The loudness between the ears** helps to put a sound outside at every pitch, the time only under 1 kHz [48].
  4. **Whose ears** is disputed: some studies find one's own better outside the head [47] and some no different [48], and with the head turning one's own were better placed [34].
  So all eight sounds' reflections go by the ears, the head has a size and a shadow, and three people's heads stand beside the dummy's, which cost no more than their files.
- **Speakers.** What the user listens on needs none of that, only that the ring has no phase tricks. Ours sums to one speaker with no loss, and the trials' two channels have as little in common.
- **Surround.** The mix is stereo, and widening it touches every bus. Nothing asks for it yet.

## What is not worth it

| | Why not |
| --- | --- |
| **Recorded or computed responses for the late ring** | Measured: the multiply-adds alone take 74 µs for 2 s in stereo and 187 µs for 5 s, twice to five times our network, and a response is one place, not a room walked through. A response of 80 ms costs 3 µs: right for a wood, a helmet, a radio's horn |
| **Velvet noise** (sparse random taps) | About 40 % of a sixteen-line network's operations by its authors' count [10]. Eight lines with a turning matrix save as much, measured, and keep one design |
| **Tracing each sound's echoes every frame** | On a CPU, 100 to 1,000 rays and one or two changing responses, by AMD and Valve in 2019 [35]. On the GPU it fights the picture for time, and the one studio that has the rays judged reverb by them not there yet [1] |
| **Simulated waves** | [Next section](#waves-and-other-peoples-libraries) |
| **More than 32 lines** | From 16 to 32 the unevenness falls by 0.3 to 1 dB. Doors and distance are heard first |
| **Exact decay in ten bands** | Published filters come within 5 % below 2 kHz [10], for ten or more filters a line. Three bands are out by some 8 % on the whole, and nobody knows a fictional hangar's true decay |

### Waves, and other people's libraries

| | State and licence | Bakes | For us |
| --- | --- | --- | --- |
| **Project Acoustics** (Triton), Microsoft | Its public repository was archived on 2024-07-01, and held documents, not source [36]. A developer reported that it goes on for Microsoft's own studios [37], which the games of 2024 and 2026 bear out | Published: maps 135 to 360 m long, 4 to 20 hours on 140 machines, 21 to 54 MB, for waves up to 500 Hz [38]. Later, 32 to 650 MB with directions; 6 to 8 hours a probe up to 1 kHz [39] | Cannot be used. **Its lesson can:** a few numbers a place (loudness, direction, decay) looked up at run time, and a fixed set of reverbs that all sounds share |
| **Steam Audio**, Valve | Apache 2.0, all of it since 2024; 4.8.1 of 2026-02-11 [40] | Reflections, reverb, and paths by probes, some 2 m apart in its example [18] | The only one usable as it is. Large, with a ray tracer and an HRTF of its own; its parametric reverb is a delay network like ours. **Keep as a measuring stick**, and as the fallback for HRTF or baked paths |
| **Resonance Audio**, Google | Apache 2.0, archived 2023-11-11 [41] | Reverb by probes | Dead, but clear code to learn from |
| **Meta XR Audio** | Meta's own licence, for hardware and software it approves unless the documents say otherwise [42] | Points at least 0.5 to 1 m apart, six reflections each [43] | No. That it stores six agrees with the studies above |
| **Wwise Spatial Audio** | Commercial | Nothing: rooms, portals and rays as it runs | No. The model of rooms and portals is the one to follow |
| **TrueAudio Next**, AMD | MIT, last changed in 2020 [44] | | No |

Our worlds move, open and are flown through, and a bake forbids that or costs hundreds of megabytes. Boxes and doors move with a ship for nothing.

## Tiers, and what really costs

**The reverb is not where a slow machine's time goes.** Forty sounds are mixed in 134 µs for each 10 ms, and today's room adds 48. **A thousand sounds take over 3 ms, a third of a core**, though only forty are near enough to be heard: a sound too
far off is still read, resampled and muffled, 3.1 µs each. Resting those is worth a hundred times what a smaller reverb is.

All for 10 ms of mix on the 3900X, with forty sounds heard. A Steam Deck has the same Zen 2 cores at 3.5 GHz, so 1.3 to 1.5 times this; a four-core machine of ten years ago perhaps twice (both inferred).

| | Low | Everyday | High |
| --- | --- | --- | --- |
| **Late ring** | 8 lines, three bands, turning: 12 µs a room | 16 lines, the same: 37 µs | 32 lines, the same: 50 µs |
| **Rooms at once** | 2 | 3, by doors | 4, by doors |
| **First reflections** | none | six for the 8 loudest, six shared: 83 µs | twenty-four for the 16 loudest: 587 µs |
| **The way it takes** | doors, one ray a sound | doors, one ray | doors, eight rays, bending by angle |
| **Outdoors** | air | air, two echoes | air, four echoes, a wood's own response |
| **Headphones** | none | none | a choice, 0.5 ms |
| **In all, over the sounds' 134 µs** | **some 50 µs**, 0.5 % of a core | **some 230 µs**, 2.3 % | **some 0.9 ms**, 9 %; 14 % with headphones |
| **What is lost by it** | Claps grain a little as they die: 74 ms to a wash in the tunnel, not 32 | Little (to be heard) | |

The totals are the parts measured apart, with 22 µs for each sound's share (once to twice that with more rooms) and no measure yet of rays or echoes ([since](audio.md#outdoors): the air 17 to 63 µs, two echoes some 6). **The target proposed:** everything the place adds stays under 3 % of a core everyday and 15 % at high.

Said honestly: a low tier of the reverb alone saves 25 µs a room, a quarter of a percent of a core. It is worth having because it costs one number in a template, not because a handheld needs it. The high tier is the one that could use more than one core; Hitman 2
gave each reverb a task and gained 1.45 to 2 times [4]. That is wanted only past the numbers above.

## A library of our own

Yes, and small. The engine's audio module has the pieces in one place already; what they need is to stand without the mixer.

- **`source/engine/acoustics`**, built: C++, the standard library and `core`'s assert, nothing else. No miniaudio, no entt, no files, no logging. Every class is the same two calls as `Reverb` today: one that sets it up on the main thread and may allocate, and
  `Process(in, out)` over spans, which does not, does not lock, and copes with silence, NaN and any block length.
- **What is in it:** `Reverb` (8 lines, or 16), then `Reflections` (delays that move), `Air` and `Muffle` (one filter), `Echo`, later `Convolver` and `Head`; and plain functions: images of a box, decay from materials, the way through rooms and doors.
- **What stays in audio:** the nodes, buses, sends, definitions, and who is heard.
- **Its tests** need no device and no assets: an impulse in, and decay by octave, echo density, unevenness, left against right, energy, all held to numbers. They are the measures of this document, so a change that makes a ring metallic fails.
- **Its own small program**, `acoustics_render`: a WAV and a room in, a WAV out. That is how pairs are made to listen to, and it proves that another program can use it.

It is a module of the engine and not a repository of its own until a second program wants it.

## In what order

Each is a card of [its epic](kanban/00-epics/audio-and-animation/p4-ep-j180-environmental-audio-of-our-own.md), small enough to build and hear by itself, which says what it is done by, measured and by ear.

| | Card | Why there |
| --- | --- | --- |
| 1 | [A room heard from outside it](kanban/03-done/audio-and-animation/p4-ft-j181-a-room-heard-from-outside-it.md) | The largest change of the three tried: as loud as the sound itself, where the ring's is 3 dB under it and the reflections' 12 to 19 dB under |
| 2 | [Sounds nobody hears, rested](kanban/03-done/audio-and-animation/p4-ft-j182-sounds-nobody-hears-rested.md) | Heard by nobody, and worth most to a slow machine |
| 2b | [The sounds that matter, first](kanban/01-to-do/audio-and-animation/p4-ft-j191-the-sounds-that-matter-first.md) | Rests what the second card would still mix, when there is too much. Added after this was written |
| 3 | [A smoother ring of three bands](kanban/03-done/audio-and-animation/p4-ft-j183-a-smoother-ring-of-three-bands.md) | Tried, cheap, and it brings the module and its measures |
| 4 | [Air and echoes outdoors](kanban/03-done/audio-and-animation/p4-ft-j184-air-and-echoes-outdoors.md) | One number for each sound, and a few delays |
| 5 | [Sound by the way it takes](kanban/02-in-progress/audio-and-animation/p4-ft-j185-sound-by-the-way-it-takes.md) | Stands on the doors |
| 6 | [First reflections from the walls](kanban/02-in-progress/audio-and-animation/p4-ft-j186-first-reflections-from-the-walls.md) | Subtle, and dearer than the ring |
| 7 | [Rooms' numbers from their surfaces](kanban/02-in-progress/audio-and-animation/p4-ft-j187-rooms-numbers-from-their-surfaces.md) | Saves handwork once there are many rooms |
| 8 | [The sound of a place at its best](kanban/01-to-do/audio-and-animation/p6-ft-j188-the-sound-of-a-place-at-its-best.md) | Only if it is heard |
| 9 | [A hull heard from within, and a helmet](kanban/02-in-progress/audio-and-animation/p4-ft-j189-a-hull-heard-from-within-and-a-helmet.md) | As a game needs it |
| 10 | [Headphones](kanban/02-in-progress/audio-and-animation/p4-ft-j190-headphones.md) | A choice, off by default |

## How to judge

**By number**, each a test: decay by octave (T60); the early decay; clarity (energy before 50 or 80 ms against after; 1 dB can just be told by ISO 3382, 3 dB by one study in halls [13]); echo density as Abel and Huang count it, which follows the texture people hear, from
"sputtery" at 100 echoes a second to "smooth" at 20,000 [45]; the unevenness above, against 5.5 dB; left against right; the sum to one speaker.

**By ear, alone, at home:**

1. **Alike in loudness first.** The louder of two is liked better. The WAVs here are made alike by the broadcast weighting (BS.1770's filter, over the whole file). Do not touch the desk between two.
2. **Can it be told at all?** An ABX test: A, B, and an X that is one of them by chance, sixteen times. Twelve right happens by luck once in 26. Free programs do it.
3. **Is it better?** Only then, and blind: shuffled names, a mark out of 100 for each, today's hidden among them and one deliberately poor. That is the broadcasters' MUSHRA in small; it wants sounds of 10 s or so and no more than 12 at a time [46].
4. **Four sounds:** a clap for grain, real speech for clarity, a held or gliding note for metal, an engine for the lows.
5. **Monitors, then small speakers, then headphones,** on different days. Twenty minutes and stop.

## What was not checked

- Nobody has listened to the trials yet, on any speaker.
- The first reflections were weighted by the usual sums for a room, and the ring held 3 dB under the direct sound in every pair, so the pairs show the kind of a change more than its true strength.
- The trials' costs are of loops by themselves, on a machine that other work shared, and without miniaudio's share.
- The 2.2 m high cabin, the hangar and their materials were made up; only the tunnel is a place in the sample.
- Audiokinetic's pages and Valhalla DSP's refused us, so what is said of Wwise is from a search engine's extracts. The [sources](#sources) mark every other that was read so, and those are the weakest.
- What is said of a GDC talk is from its abstract or another's notes: the recordings are for members.

## Sources

Read on 2026-12-28. "Extract" means a search engine's summary of the page, not the page.

1. Ubisoft, [How next-gen audio improvements in Snowdrop could mean real-time raytracing audio](https://news.ubisoft.com/en-us/article/6ArQkb9jpo9w7gCvh61bVA/how-nextgen-audio-improvements-in-snowdrop-could-mean-realtime-raytracing-audio), 2021-03-04.
2. Massive Entertainment, [Ray tracing audio in Snowdrop: creating a living Pandora](https://www.massive.se/blog/news/ray-tracing-audio-in-snowdrop-creating-a-living-pandora/), about April 2024. Their talk, [Finding Space for Sound](https://gdcvault.com/play/1034363/Finding-Space-for-Sound-Acoustics), GDC 2024, by its abstract alone.
3. Game Developer, [Dynamic audio in destructible levels in Rainbow Six: Siege](https://gamedeveloper.com/design/game-design-deep-dive-dynamic-audio-in-destructible-levels-in-i-rainbow-six-siege-i-), 2017-01-18.
4. Intel, [Hitman 2: enhancing reverb on modern CPUs](https://www.intel.com/content/www/us/en/developer/articles/case-study/hitman-2-enhancing-reverb-on-modern-cpus.html), not dated.
5. Microsoft Research, [Project Triton](https://www.microsoft.com/en-us/research/project/project-triton/), not dated.
6. Windows Central, [Infinity Ward on Triton](https://www.windowscentral.com/gaming/call-of-duty/infinity-ward-using-microsoft-audio-tech-for-modern-warfare-4), 2026, and [Black Ops 6's audio](https://www.windowscentral.com/gaming/its-beginning-to-sound-a-lot-like-call-of-duty-a-new-intel-drop-details-black-ops-6s-audio-innovations), 2024. Extracts.
7. Valve, [Steam Audio's news](https://steamcommunity.com/app/596420/allnews/). Extract.
8. Wccftech, [Forza Horizon 5 uses raytraced audio](https://wccftech.com/forza-horizon-5-raytraced-audio/amp/), 2021-07-13.
9. Han and others, [a survey of spatial audio in game development](https://eprints.whiterose.ac.uk/id/eprint/232212/), IEEE Conference on Games, 2025.
10. Välimäki and Prawda, [Late-reverberation synthesis using interleaved velvet-noise sequences](https://acris.aalto.fi/ws/portalfiles/portal/94807831/Late_Reverberation_Synthesis_Using_Interleaved_Velvet_Noise_Sequences.pdf), 2021: 802 operations a sample against 2,065 for sixteen lines with exact filters.
11. De Sena and others, [Efficient synthesis of room acoustics via scattering delay networks](https://arxiv.org/abs/1502.05751), 2015. A network shaped like a box, with first reflections of its own: the alternative to card 6 above if one network a sound were ever wanted.
12. Odeon, [The ISO 3382 parameters: can we simulate them, can we measure them?](https://odeon.dk/pdf/ISRA2013_Paper_The_ISO_3382_parameters_Can_we_simulate_them_Can_we_measure_them.pdf), 2013. Extract.
13. Penn State, [A study of the just noticeable difference of early decay time](https://pure.psu.edu/en/publications/a-study-of-the-just-noticeable-difference-of-early-decay-time-for/), and Vigeant and others on clarity. Extracts.
14. Schlecht and Habets, [Time-varying feedback matrices in feedback delay networks](https://cris.fau.de/publications/212195437), 2015, by its abstract. The turning by pairs, and its rate, are ours.
15. Universal Audio, [Lexicon 480L manual](https://help.uaudio.com/hc/en-us/articles/33194625601044-Lexicon-480L-Digital-Reverb-and-Effects-Manual). Extract.
16. Audiokinetic, [Rooms and Portals](https://www.audiokinetic.com/en/blog/rooms-and-portals-with-wwise-spatial-audio) and [A revised aux send model](https://audiokinetic.com/en/revised-aux-send-model). Extracts.
17. Das and Abel, grouped networks for coupled rooms, 2020 and 2021; [with learned coupling](https://arxiv.org/html/2508.06686v2), 2025.
18. Valve, [Steam Audio's programmer's guide](https://valvesoftware.github.io/steam-audio/doc/capi/guide.html), and [its settings](https://valvesoftware.github.io/steam-audio/doc/unity/settings.html).
19. Kirsch and Ewert, [A universal filter approximation of edge diffraction](https://zenodo.org/records/12656189), 2023, CC BY 4.0. Extract.
20. ISO 9613-1:1993, worked out by us; it agrees with [this table](https://en.wikibooks.org/wiki/Engineering_Acoustics/Outdoor_Sound_Propagation).
21. Hunt: Showdown's developers on its [Echo System](https://devtrackers.gg/hunt-showdown/p/58a1f340-dev-insight-audio-design-recap-what-s-new-in-update-2-4), 2025. Extract.
22. Litovsky and Shinn-Cunningham, [precedence, fusion and echo thresholds](https://www.cmu.edu/dietrich/psychology/shinn/publications/pdfs/2001/2001jasa_litovsky.pdf), 2001: from 5 ms or less to some 45 ms between listeners, for noise bursts.
23. Kaneko and Gamper, [A fast forest reverberator](https://microsoft.com/en-us/research/uploads/prod/2021/10/A-fast-forest-reverberator-using-single-scattering-cylinders-MMSP-2021.pdf), 2021.
24. Crytek, [the thundershower in Hunt: Showdown](https://huntshowdown.com/news/behind-the-storm-technical-design-of-thundershower-in-hunt-showdown), 2025-08-15.
25. Brinkmann and others, [Towards encoding perceptually salient early reflections](https://microsoft.com/en-us/research/uploads/prod/2020/06/SalientEarlyReflections.pdf), AES, 2020.
26. [Perceptual evaluation of acoustic level of detail](https://arxiv.org/abs/2512.02891), 2025.
27. pyroomacoustics, [its table of materials](https://pyroomacoustics.readthedocs.io/en/pypi-release/pyroomacoustics.materials.database.html).
28. PTB, room acoustics absorption coefficient database. Extract; the page itself was not found.
29. A developer's [notes on rebuilding Bubblespace](https://fr.linkedin.com/in/loris-tessier) from Massive's talk. Extract, second-hand.
30. SAE 931340, [structure-borne sound in vehicles](https://saemobilus.sae.org/papers/using-mechanical-acoustic-reciprocity-diagnosis-structure-borne-sound-vehicles-931340), 1993. Extract.
31. University of York, [SADIE II](https://www.york.ac.uk/sadie-project/database.html), v2-2 of 2024-06-18.
32. MIT Media Lab, [KEMAR](https://sound.media.mit.edu/resources/KEMAR.html), 1994.
33. Imperial College, [the extended SONICOM data set](https://arxiv.org/abs/2507.05053), 2025.
34. [Individual and generic HRTFs with head tracking](https://arxiv.org/abs/2510.09161), 2025. Extract.
35. Wakeland and Antani, [Powering spatial audio on GPUs](https://gpuopen.com/gdc-presentations/2019/gdc-2019-s3-powering-spatial-audio.pdf), GDC 2019.
36. Microsoft, [ProjectAcoustics](https://github.com/microsoft/ProjectAcoustics).
37. [A developer's report on Unity's forum](https://discussions.unity.com/t/project-acoustics-discontinued/368686), 2024-06-26. Not confirmed by Microsoft.
38. Raghuvanshi and Snyder, [Parametric wave field coding](https://microsoft.com/en-us/research/wp-content/uploads/2016/07/ParametricWaveField.pdf), 2014, table 2.
39. Chaitanya, Raghuvanshi and others, [Directional sources and listeners](https://www.microsoft.com/en-us/research/uploads/prod/2020/05/SourceAndListenerDirectivity.pdf), 2020.
40. Valve, [Steam Audio's releases](https://github.com/ValveSoftware/steam-audio/releases).
41. Google, [Resonance Audio](https://github.com/resonance-audio/resonance-audio).
42. Meta, [Platform Technologies SDK licence](https://developers.meta.com/horizon/licenses/oculussdk/). Extract; that it covers the audio SDK is inferred.
43. Meta, [Acoustic Ray Tracing's map](https://developers.meta.com/horizon/documentation/unity/meta-xr-acoustic-ray-tracing-unity-map/).
44. AMD, [TrueAudio Next](https://github.com/GPUOpen-LibrariesAndSDKs/TAN).
45. Abel and Huang, [A simple, robust measure of reverberation echo density](https://www.aes.org/e-lib/browse.cfm?elib=13819), 2006, and their study of 2007. Extracts.
46. ITU-R, [BS.1534-3](https://www.itu.int/dms_pubrec/itu-r/rec/bs/R-REC-BS.1534-3-201510-I!!PDF-E.pdf), 2015.
47. Mróz, Zotter and others, [Experiment on externalization in binaural directional-source auralization](https://pub.dega-akustik.de/DAGA_2018/data/articles/000252.pdf), DAGA, 2018.
48. Best, Baumgartner and others, [Sound externalization: a review of recent research](https://doi.org/10.1177/2331216520948390), Trends in Hearing, 2020.
49. Romigh and Simpson, [Do you hear where I hear?](https://pmc.ncbi.nlm.nih.gov/articles/PMC4249451/), Frontiers in Neuroscience, 2014.
50. Gutierrez-Parera and others, [Interaural time difference individualization in HRTF by scaling through anthropometric parameters](https://doi.org/10.1186/s13636-022-00241-y), 2022. Extract.
