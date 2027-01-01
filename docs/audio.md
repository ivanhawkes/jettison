# Audio

The audio module plays a game's sound: music, the UI's sounds, and sounds placed in the world that
fall off with distance from the listener. It is [miniaudio](https://miniaud.io) behind an engine
interface, `Audio::AudioSystem`, that names no miniaudio type. Sounds are files read through the
virtual file system, so a [mod](glossary.md#mod) replaces a sound by shipping a file at the same
path. What a [cue](cues.md) sounds like, a simulation [event](glossary.md#event) or a footstep, is data, not code.

Audio is [presentation](glossary.md#presentation). The [simulation](glossary.md#simulation) never
sees it: it raises events, and presentation decides what the player hears
([simulation](simulation.md#the-seam-between-simulation-and-presentation)).

## Concepts

| Term | What it is |
| --- | --- |
| Bus | A mixer group (`Audio::Bus`): master, and under it music, effects, UI and voice. A bus's volume scales everything that plays on it, and master's scales everything. |
| Source | One sound playing, named by a generational `Audio::SourceHandle`. A handle to a sound that has ended names nothing. |
| Flat sound | A sound with no position, heard alike wherever the listener is: the UI's (`PlayFlat`). |
| Positioned sound | A sound at a point in the [frame](glossary.md#frame-coordinates), quieter with distance from the listener (`Play`). |
| Music | A streamed piece on the music bus, one at a time (`PlayMusic`), or a playlist's pieces in turn (`PlayPlaylist`), each fading into the next. |
| Music piece | A definition (`Audio::MusicPiece`, under `defs/music`): what tempo a piece is played at and where its first beat is, by which it can [go by a clock](#music-by-a-clock). |
| Listener | Where the player hears from: the active camera. |
| Falloff | How a positioned sound fades with distance (`Audio::Falloff`: `minDistance`, `maxDistance`, `rolloff`, in metres). |
| Event sound | A [definition](glossary.md#definition) (`Audio::EventSound`, under `defs/sounds`) that says what a [cue](cues.md) sounds like, or a tag while it is held. |
| Sound component | `Audio::SoundComponent`: a looping sound on a presentation [entity](glossary.md#entity), heard from where the entity is. |
| Driven sound | A definition (`Audio::DrivenSound`, under `defs/driven-sounds`): a loop, or a few layers of one, whose volume and pitch follow a **drive**, a value from 0 to 1 a game sets each frame ([driven sounds](#driven-sounds)). |
| Rank | A place in the order of what matters to play: the first ranks' sounds are heard as they are, the next lowered, and past the last a sound is left out ([the sounds that matter](#the-sounds-that-matter-first)). |
| Duck rule | A definition (`Audio::DuckRule`, under `defs/duck-rules`): buses that give way while another is heard ([giving way](#giving-way)). |
| Muffled | Quieter and duller, by an amount from 0 to 1: a sound's or a bus's, set by a game, or a sound's while something stands before it ([muffling and occlusion](#muffling-and-occlusion)). |
| Room | A place that rings: a box in the scene (`Scene::RoomComponent`) or a model's empty, and a definition of how it sounds (`Audio::RoomSound`, under `defs/rooms`) ([rooms](#rooms)). |
| Door | An opening a room is heard through from outside it (`Scene::DoorComponent`, or a model's empty), open by 0 to 1 as a game says ([doors](#doors)). |
| First reflection | A sound as one wall about the listener gives it back, before the room rings (`Acoustics::Reflections`) ([first reflections](#first-reflections)). |
| Structure | What carries the sounds fixed to it to whoever is in its rooms: a vehicle's frame, a building's (`Scene::StructureComponent`, and `Audio::StructureSound` under `defs/structures`) ([structures](#structures)). |
| Helmet | What the listener wears about their head: a shell that all outside it comes through, and a small space that answers their own voice (`Audio::HelmetSound`, under `defs/helmets`) ([a helmet](#a-helmet)). |
| Way | How a sound in another room comes to the listener, by the doors between or through the wall (`Audio::SoundWay`) ([the way it takes](#the-way-it-takes)). |
| Output | Where the mix goes (`Audio::Output`): the playback device, JACK, miniaudio's null backend, or none. |
| Live input | What is played on an instrument or into a microphone as the game runs (`AudioSystem::OpenLive`) ([live input](#live-input)). |

## How it works

### Buses

Every sound plays on one bus. The five buses are miniaudio sound groups, with master the parent of
the other four:

```mermaid
flowchart TD
    Master["master"] --> Music["music"]
    Master --> Effects["effects"]
    Master --> Ui["ui"]
    Master --> Voice["voice"]
```

A bus's volume is a linear gain, 1 being the sound as it was made, clamped to [0, 4] by
`SetBusVolume`. A change eases in over 50 ms (`kVolumeEaseMilliseconds`, miniaudio's volume
smoothing, on every sound as on every bus), so muting a bus or setting it back does not click. The ease runs as the bus mixes: a bus with nothing playing on it eases under
the next sound to start, and one that has never mixed, as at start-up, takes the volume at once.
`BusVolume` is the volume set, which the bus may still be easing to. The names `master`, `music`,
`effects`, `ui` and `voice` (`BusName`, `BusFromName`) are the ones the settings and the console
use. A source also has a volume of its own (`SetVolume`), under its bus's, and a pitch (`SetPitch`, 1
as it was made), which miniaudio takes down to a thousandth.

#### Giving way

A **duck rule** lowers some buses while another is heard: the music and the effects under speech. It says which bus
is listened to and which give way (`listen`, `lower`), by how many decibels, how loud the first must be to count
as heard (`thresholdDecibels`, a peak, full scale being 0), how far the [rooms'](#rooms) rings go down with them (`ring`), and how long the others take to go down, stay there
once it is quiet, and come back (`attackSeconds`, `holdSeconds`, `releaseSeconds`).

- **By what is heard.** The level is the bus's own samples in the mix, so a film's stream that is silent lowers
  nothing. It is taken after the player's volume for that bus and its muffle: a voice the player has muted lowers
  nothing, and one turned well down lowers the others only where it is still over the threshold. Master's volume is
  not in it, since it changes every bus alike.
- **No pumping.** The hold is what keeps the music down between words, so it is longer than the gaps between them. The
  level counts for 20 ms after a peak (`kPeakSeconds`), as a wave passes through nothing twice a cycle.
- **No click.** What a bus is lowered by moves a step each sample, even in decibels, and a rule quicker than 5 ms is refused.
- **Apart from the player's volumes.** `BusVolume`, and so a setting, is what was set, whatever a rule is doing.
- **The rings give way too**, tails and all, by `ring` decibels: 0 unless a rule says, and 6 in the test content's, by ear. A rule may name `ring` alone and lower no bus. What a rule
  lowers both ways is lowered once: an effect 12 dB down rings 12 dB down, not 18.
- **More than one rule.** A bus is lowered by the deepest of the rules lowering it, not by their sum, and each rule
  hears its bus as it is before any lowers it, so no rule sets off another.

The rules are given to the system as it starts (`AudioOptions::duckRules`), and stand for as long as it does. With any,
the four buses meet in one node of the engine's (`DuckNode`) before master, which hears them all over the same
samples; it allocates and locks nothing as it mixes. With none there is no such node, and the mix is to the bit what
it was before there were rules. Which rules a game wants is its own: the engine ships none, and the test content
one, `source/test/content/defs/duck-rules/speech.yaml`:

```yaml
version: 1
listen: voice
lower: [music, effects]
decibels: 12
ring: 6
thresholdDecibels: -40
attackSeconds: 0.15
holdSeconds: 0.6
releaseSeconds: 1
```

`DuckRules` reads them from a definition registry, refusing by name one that no mix could follow: a rule that listens to
master or lowers it, or lowers the bus it listens to.

### Sources

There are four ways to play a sound:

| Call | Position | Decoding | Bus |
| --- | --- | --- | --- |
| `Play(path, bus, position, loop, falloff)` | a point in the frame, `double` | whole, as it starts | the one given |
| `PlayFlat(path, bus, loop)` | none | whole, as it starts | the one given |
| `PlayMusic(path, loop, fadeSeconds)` | none | streamed, a page at a time | music |
| `PlayStream(feed, bus, position, falloff, volume)` | a point in the frame | fed as it plays, by the caller | the one given |

A short sound is decoded whole when it starts, to the mixer's format and rate, and every play of the
same file at once shares that copy until the last ends. Music is decoded a little at a time as it
plays, never whole ([music](#music)). A streamed sound is a `StreamFeed` the caller made, one or two
channels at its own rate, which the mixer reads on its own thread and which gives silence where it has
nothing yet, so it never ends of itself: a [film](video.md)'s sound, whose clock is what the mixer has
read. Stopping it lets the feed go.

A source handle is an index into a table of slots and the slot's generation. When a sound ends or is
stopped, the generation moves on, so calls on the old handle do nothing. `AudioSystem::Update`
releases the sounds that have reached their end or faded out; a looping sound otherwise never does,
and plays until `Stop`, which cuts it, or fades it out over the seconds it is given.
Index 0 is the empty handle, which `Play` returns when a sound cannot be played.

#### Sounds nobody hears

A sound that cannot be heard **rests**: it is left out of the mix and costs it nothing. `Update` finds which by the
sound's volume, its bus's and master's, its distance, and the loudest there is still to come in its file (known by the
tenth of a second, of the whole lap for a loop): where that is more than 60 dB under full scale (`kFaintestMixed`), it is eased to silence and,
100 ms later, taken out. So a sound that has decayed rests for the rest of its file, and one that swells again later does not.

- **It is back where it would have been**, eased up from silence, in the first `Update` in which it can be heard: where it is in its
  file is kept by the mixer's clock and its pitch. With a device that is to within a buffer of the device's.
- **What a game waits for comes at its time.** `PlayPosition` goes on, so a line's marks and words do, and what plays once
  ends when it would have.
- **Its ring counts as itself**: one heard by its ring alone does not rest. One at rest is asked every sixteenth `Update` (`kRingTurns`), and all of them when another room comes to be heard.
- **It rings in no room, lowers no bus** by a duck rule, and nothing is asked of what stands before it.
- **Music and what is fed** (`PlayStream`) never rest, having no place to go back to.

Each sound is judged by itself: a crowd of them just under the mark could be heard together, and is not, but where there are [ranks](#the-sounds-that-matter-first).

#### The sounds that matter, first

When more sounds at once than a mix can hold, those that matter most to play are heard as they are, the next are lowered, and the rest
[rest](#sounds-nobody-hears). How many, and how far down, is data, `Audio::SoundRanks`: each definition under `defs/sound-ranks` is a set with a name, given to the
system as it starts (`AudioOptions::soundRanks`), and none is in force until [one is asked for](#which-set-is-in-force). With none in force every sound is mixed as it is, to the bit.
The engine ships none, nor does the test content, whose hall sounds more than four at once; these two are the audio suite's, to begin from. `tight.yaml`, for a fight where what is heard decides who lives:

```yaml
version: 1
buses: [effects]
ranks:
  - {places: 4}
  - {places: 8, decibels: 4}
  - {places: 20, decibels: 10}
keepDecibels: 3
easeSeconds: 0.3
```

And `battle.yaml`, for a large one, whose chaos is the point:

```yaml
version: 1
buses: [effects]
ranks:
  - {places: 16}
  - {places: 48, decibels: 5}
keepDecibels: 3
easeSeconds: 0.6
```

Which to use is the author's to say, for clearer is not always better. In a fight of up to 57 sounds at once, the crowd's loudness and how far one enemy's words and shots stand out of it (RMS, 2026-12-28):

| Set | The crowd | The whole mix | The enemy over the crowd |
| --- | --- | --- | --- |
| none | -20.5 dB | -17.6 LUFS | -16.5 dB |
| `battle` | 1.0 dB less | 0.8 less | 1.1 dB more, and 1.4 at his best 10 ms |
| `tight` | 3.7 dB less | 3.4 less | 4.2 dB more, and 5.5 at his best 10 ms |

Nothing raises a sound, so what stands out does by what the rest goes down.
`SoundRankSetsOf` reads them, refusing by name one called `none`, one of no buses, with master among them, of no ranks or a rank of no places, or with a number no mix can follow.

**How much a sound matters** is how loud it is where the listener is, as resting works it out, and what the game says over that, in decibels. One in another room counts as [its way](#the-way-it-takes) has it heard, its dullness too. What stands before it and its ring are left out of it.

- **What it is**: `matters` in an [event sound](#event-sounds) or a [driven one](#driven-sounds), 0 unless it says.
- **What the game says now**: an `Audio::MattersComponent` on a presentation entity, which holds for all that is heard from it and from what is under it. A loop follows it each frame; a sound that is played once takes it as it starts. In code it is `AudioSystem::SetMatters`.
- All that can be heard lies within some 72 dB, so one that matters by 80 is before all of which nothing is said. It is held to 120 either way.

**Who has a place** is settled in each `Update`:

- **One with a place counts for `keepDecibels` more** than one that comes for it, in each rank, so two much alike do not take turns. Of two the same, the lower slot has it, which is the same one every run.
- **None rises more than once a second.** One that has changed, up or down, may not rise for a second. It falls as soon and as often as it is pushed, to whatever rank has a place: fall after fall is one fade, where up and down would be heard as pumping. One that the game raises, or that could not be heard before, is not held to that and has its place at once.
- **A sound's rank is eased**, over `easeSeconds` from nothing to all of it, its ring and its echoes with it. One left out is out of the mix within that time, to a frame or two, and until then is mixed besides those with places.
- **One that starts** waits for the `Update` after its `Play`, and is then heard from its first sample, uneased, so a shot keeps its attack. With no `Update` it is not heard. One refused a place ends when it would have, and comes in where it would have been if a place is free before that.
- **What cannot be heard asks for no place**, whatever the game says. But here those sounds are weighed together: where they add up to more than the mark, only the quietest that together stay under it rest, and the others ask for what places are left.
  A thousand at 61 dB under fill the 32 places, lowered as those are, some 20 dB under what they all would be: a crowd is better one loop.
- **What is not ranked**: the buses not named, music and what is fed (`PlayStream`), which cannot rest. What a sound sends to a room or an echo takes no place, and goes with it. A [duck rule](#giving-way) lowers a bus after all this, and changes no order.
  Each layer of a driven sound has its own place. Captions are as they were.

<a id="which-set-is-in-force"></a>**Which set is in force** is the level's, but while the play asks for another:

- **The level's is the default.** An entity of its [scene](scene.md#the-scene-and-its-file) names it, `soundRanks: battle`, one a scene. A level that names none has none, and a name no definition has is logged and is none.
- **A part of the play asks for another over it**, `AskForRanks("tight")`, or for none (`"none"`, `kNoRanks`). One asked for takes the place of any before: there is no stack. A name no definition has throws, and changes nothing.
- **It lets go**, `LetGoOfRanks()`, and the level's is back, whatever that is. It need not: what was asked for stays until another is, or the level ends. With nothing asked for, letting go does nothing.
- **Another level drops what was asked for** in the last, a reload of the same one too (`SetLevelRanks`, the shell's to call). A game asks again from `Game::SceneLoaded`.
- **Scripts cannot ask**: they reach the simulation and not the sound. One sends a command, or an event its game answers.

**One set gives way to another** from the next `Play` or `Update`, over the new one's `easeSeconds`, or with none to come the old one's:

- **Who has a place counts as having it**, by the rank it had, so where the new set has a place for a sound it keeps one. One that has just fallen, or been left out, may rise with the change.
- **On a bus only the new set names**, a sound comes to it as from the first rank, since it was heard in full.
- **On a bus only the old one names**, a sound is ranked no more: it comes back to all of itself, and one left out comes back where it would have been.

`ranks` in the console says which set is in force, and each sound's rank, how loud it is, how much it matters and how far off it is (`AudioSystem::Ranked`). `ranks ask tight` asks for a set, `ranks ask none` for none, and `ranks back` lets go.

The mix costs what the places do. An update's cost, with 1,000 sounds that could all be heard, is a [benchmark](build-and-gates.md#benchmark) of the suite's.

### Music

One piece is the music at a time (`Music` names it). A second `PlayMusic` fades in over
`fadeSeconds` while the first fades out over the same time, then stops and is released by the next
`Update`; 0, the default, cuts from one to the other. `StopMusic(fadeSeconds)` fades the music out
the same way, and `Music` names nothing from the call on. A piece that cannot be played leaves the
music playing as it was, unfaded. A cut (a fade of 0, and so a negative or NaN one) silences the pieces still fading out from an earlier call as well. A fade is at most 2^32 − 1 frames, about 25 hours at 48 kHz, whatever longer or infinite duration is given. The fades are miniaudio's, applied to
each sound as it mixes, so they are seconds of output, the same at any frame rate; with no device,
seconds of what `Mix` has mixed. `FadeVolume` is the volume a sound's fade is at, 0 to 1: rising as it fades in, falling as it fades out. It reads the fader the mix thread writes, so it throws `std::logic_error` with a device, as `Mix` does, and is for the tests' `Output::None`.

`PlayPlaylist(pieces, crossfadeSeconds)` plays the pieces one after another, the last followed by
the first, the first fading in from silence. Each piece plays once through; `Update` starts the next
when the one playing is within `crossfadeSeconds` of its end, as `PlayMusic` would with that fade,
so the crossfade begins within a frame of that point. A crossfade longer than half of either piece,
or than the playing piece has left (an `Update` that came late), is that much instead, so a short
piece still plays before the next begins and no more than two pieces sound at once. A piece whose length its decoder does not know
plays to its end, and the next fades in then. Each piece is opened as the one before it starts, so
its length is known by its turn ([files and formats](#files-and-formats)); one still opening then
starts when it is open. A piece that cannot be played is logged, counted (`Problems`) and dropped
from the list when the first `Update` after its opening finds it so, before the piece playing is
faded, so the two pieces that do play fade over the same crossfade. `PlayMusic` or `StopMusic` ends the playlist.

A positioned sound falls off with the inverse model. It is at full volume within `minDistance`,
then its gain is `minDistance / (minDistance + rolloff × (distance − minDistance))` as far as
`maxDistance`, and from there it goes smoothly to nothing over a quarter as far again. The defaults are 100 m, 20 000 m and 1.
One to be heard everywhere is played flat, or given a `maxDistance` past the edge of the world. A positioned sound should be mono:
miniaudio places a stereo sound's two channels about the point.

### Doppler

A positioned sound (`SetVelocity`) and the listener (`SetListener`) may each be given a velocity in the
frame, in `double`. When both have one, the sound's pitch is multiplied by `c / (c − closing)`: `c` is 343 m/s
and `closing` is how fast the two near one another along the line between them. It rests on their
relative velocity alone, so two going together at a planet's 30 km/s hear no shift. The shift is an octave at
most, up or down (`kMaxDopplerPitch`), which what closes at half the speed of sound reaches; past
that the true shift runs away. `SetDoppler` scales the closing speed for one sound and `SetDopplerFactor` for all: 1 as
it is in air, 0 for none.

No velocity is ever worked out from the positions an `Update` is given, so the origin's jump, a teleport and a
camera's cut change where a sound is heard from and nothing of its pitch; tests hold a jumping origin to the same
samples as a still one. A cut to a listener going at another speed takes that speed's shift at once.
The engine works the shift out itself and gives it to miniaudio as part of the pitch: miniaudio's own has no bound.

Velocities come from presentation, and nothing of the simulation, its snapshots or its hashes changes
for them:

- **A sound's** is that of the [proxy](glossary.md#proxy) its entity is, or is under (`Scene::CarriedBy`): what the
  last step moved the simulation entity by over the step's time (`SimProxyComponent::velocity`,
  [proxies](scene.md#proxies-of-the-simulation)). An entity under no proxy stands still, and one a
  game places (`PlacementComponent`) has none.
- **The listener's** is that of what its camera's pose names as its `carrier` (`Scene::CameraCarriedBy`): the
  vehicle an engine rig follows, or what a game's own rig says. A camera's swing about its target is not
  heard. An authored camera with no rig stands still; a pose with no carrier, and a camera a sequence has,
  have none, so nothing is shifted.

### Muffling and occlusion

A muffled sound passes a one-pole low-pass at about 700 Hz and is about 8 dB quieter at an amount of 1, and is as it was
made, to the bit, at 0; a change eases over 250 ms for the whole way. The filter is a node of the engine's own
between each positioned sound and its bus, and between each bus and master, since miniaudio's low-pass
is set by writing coefficients its mix reads unguarded; the node's one shared value is an atomic.

The amount is the greater of what a game sets (`SetMuffle`) and, while something stands between the
sound and the listener, the sound's **occlusion** (`SetOcclusion`, from 0 to 1); and, for one in another room, what [its way](#the-way-it-takes) makes it. `SetBusMuffle` muffles
everything on a bus, over that. A flat sound has no filter of its own, only its bus's.

What stands before a sound is asked of an `Audio::Obstructed` the system is given (`SetObstruction`), so audio
knows nothing of physics. An `Update` asks about four sounds at most (`kObstructionsAnUpdate`), whatever is
playing: each with an occlusion once before any is asked again, the nearest first, and a new one before all. With
n such sounds each is asked every n/4 frames, so forty are each asked six times a second at 60 frames, under
the ease. `AudioCounters::obstructionsAsked` counts them. Of a sound in another room it is asked what stands before the door it comes by, and by turns what the [wall](#through-the-wall) between is of.

The shell's answer is `App::Obstruction`: one ray from the listener to a decimetre short of the sound, against the
bodies as the frame draws them (`Physics::SnapshotPicker`, [picking](physics.md#picking)), so it reads no
simulation state. The first body it meets stands before the sound, however small, unless it is the one
the sound comes from; the body the listener's camera is carried by is passed through, and sensors are
none. It gives the [surface](physics.md#surfaces) of what it met. It casts in the frame the game picks in (`Game::PickIn`), and a game that picks in none has
no occlusion. A ray is tested against every body of the frame, so the cost of a frame is at most four times the
bodies, in ray tests.

### Rooms

A room is a box in the [scene](scene.md#the-scene-and-its-file), the one a `shape: box` is by its entity's transform, and the name of a
definition that says how it sounds. Where there is no room nothing rings, so the open air and a vacuum need nothing said. One under a
ship's [proxy](glossary.md#proxy) goes with the ship. A model may bring its own, as empties named `room-<sound>` ([the guide for artists](rooms-and-doors.md)): they are read from its
[rig](animation.md) where the model stands, so a ship's proxy has them at once and there is nothing to make or tidy up.

```yaml
- id: hangar-room
  parent: ship
  transform: {translation: [0, 3, 12], scale: [10, 3, 14]}   # a scale is a half-extent
  room: {sound: hangar, edge: 2}
```

| Field of `defs/rooms/<name>.yaml` | Meaning |
| --- | --- |
| `walls`, `floor`, `ceiling` | What each is of: a [surface](#what-a-room-is-of), by name. A floor or a ceiling left out is of what the walls are, and walls left out are an ordinary room's. |
| `seconds` | How long a sound in it takes to fall by 60 dB: 0.05 to 30. |
| `bright` | What share of that its highs take, at 5 kHz: 0.05 to 1. Cloth and people make a room dull, tiles bright. |
| `low` | What share of it its lows take, at 125 Hz: 0.1 to 4. Bare stone keeps its lows a little longer than the rest (1.2), and thin panels lose them sooner (0.6). |
| `amount` | How loud the whole ring is beside the sound that rings it, heard close to: a linear gain, 0 to 4 (default 0.4). |
| `across` | How far apart its walls are on the whole, in metres: 0.5 to 200. The first echo comes by it, which is what tells a cabin from a hangar before either has rung. |

Of `seconds`, `bright`, `low` and `across`, each that is left out is [worked out](#what-a-room-is-of), and each that is written is taken as it is.
`Audio::Rooms` refuses a definition outside those, or of a surface there is not, naming it, as the scene refuses a room with no size or an `edge` that is no
number of metres. A room whose sound no definition has is logged once and is none.

<a id="what-a-room-is-of"></a>**What a room is of.** A definition need say no more than `walls: concrete`. The rest is worked out for each room of that name, by its own boxes, so one definition does for a small store and a large one:

- **How long it rings** by Eyring's formula, from its volume, its sides and what share of a sound each takes, with what a mild day's air takes besides (`Acoustics::SoundOf`). `bright` and `low` are the same at 5 kHz and 125 Hz, beside 1 kHz.
- **How far apart its walls are** is four times its volume over its area, the mean of all the ways across it.
- **Its sides are its boxes'**, the floor and the ceiling by each box's own up. Where one box goes on into another there is no wall, and what two share counts once. A `mouths` side takes all of a sound; a door counts as shut, however far open.
- **What a surface takes** is `absorbs` in its `defs/surfaces/<name>.yaml`, beside what a wall of it [lets through](#through-the-wall): from 0 to 1 at 125 Hz, 1 kHz and 5 kHz. One that says nothing of it is an ordinary room's on the whole, 0.15, 0.15 and 0.2.
- **Once**, as a room is first met, and again only as its boxes come to another size together by a hundredth. That is some 50 µs for a room of two or three boxes, in a debug build, and 12 ms for one of a hundred. A definition that writes all four is never worked out.

The ground sample has a dozen surfaces, their numbers ours, rounded, with published tables for sense:

| | 125 Hz | 1 kHz | 5 kHz | | 125 Hz | 1 kHz | 5 kHz |
| --- | --- | --- | --- | --- | --- | --- | --- |
| `concrete` | 0.02 | 0.04 | 0.08 | `metal`, a sheet | 0.2 | 0.08 | 0.05 |
| `tiles` | 0.01 | 0.02 | 0.03 | `glass`, a large pane | 0.3 | 0.12 | 0.04 |
| `rock` | 0.04 | 0.06 | 0.1 | `plaster`, board on studs | 0.2 | 0.06 | 0.06 |
| `tarmac` | 0.04 | 0.05 | 0.15 | `wood`, boards on battens | 0.25 | 0.1 | 0.1 |
| `earth`, trodden | 0.15 | 0.25 | 0.45 | `carpet`, or hangings | 0.15 | 0.35 | 0.6 |
| `grass` | 0.1 | 0.5 | 0.8 | `gravel` | 0.25 | 0.6 | 0.8 |

**It is a first value.** When to [write the number](rooms-and-doors.md#when-to-write-a-rooms-numbers) is in the guide, and how near it comes in [environmental audio](environmental-audio.md#rooms-numbers-without-handwork). `rooms` in the console says the four of each room heard, to copy.

**Where the listener stands.** `Rooms::At` says how much of each room is heard, all together 1 at most.

- A box has all of the place within it, and less to none over `edge` metres outside (default 1).
- The smallest box has the place first, and the next has what is left. So a cabin in a hangar is a cabin, and through its door
  one gives way to the other.
- Boxes of a size share the place evenly, so the middle of a door between two is half of each, whichever is first in the scene.
- Boxes that name one sound and meet, to half a metre, are one room. A tunnel with a bend in it is two boxes; two cabins alike and apart are two rooms.

<a id="doors"></a>**From outside it**, a room is heard through its doors. A door is a box right through the wall (`door: {open: 1}`, or a model's empty named `door-<name>`), whose shortest side is the way through.
It leads between the two rooms it meets, or from one to the open, and nobody writes down which: two ships that dock open on one another by where their hatches are. A room's `mouths` (`[+z, -x]`) are the sides of
its box that stand open, as a cave's does.

- **How loud:** `√(S / (S + 8πd²))` of what it is within, S being the opening's area times how far open it is and d how far off one is. That is a room's ring going out over half a sphere, and in the doorway it is
  the whole ring, so there is no step on the way through. A tunnel's mouth of 46 m² is 17 dB down at 10 m.
- **From where:** from the door, and from all about as one comes up to it.
- **A sound outside** rings within by the same law, so a shot before a hangar's door is heard to be before a hangar.
- **A game opens a door** by its name on the model's entity (`Scene::DoorsComponent`), and a scene's own by the empty name. That is not saved: a game says it again after a load. A name the model has not is logged once.
  A door onto a [vacuum](#a-vacuum-outside) lets nothing by, however far open.
- **A room two doors off** does not ring where the listener is. What sounds in it is heard, by [the way it takes](#the-way-it-takes), and rings in the room between.

<a id="the-way-it-takes"></a>**The way it takes.** A sound in another room than the listener's is heard from the door it comes by, and not through the wall (`Rooms::WayOf`, `AudioSystem::SetSoundWays`). One in the same room, or out of doors with the listener,
comes straight, as does all of it where no room has a door: the mix is then to the bit what it is with no ways asked.

- **The shortest way** through the open doors, eight at most, is pulled tight like a string from the sound to the listener. The sound is placed in the last door, as far off as the string is long, and its air and its [falloff](#sources) go by that length.
- **It is duller the more the way turns**: by 0.6 of wholly [muffled](#muffling-and-occlusion) for each right angle, and 0.9 at most.
- **A door partly shut** lets by as much as it is open, a linear gain, and counts as a longer way. To whoever comes up to it, it is as good as open.
- **Two ways within 1.5 m of one another** are both heard, less of the longer, so that one gives over to the other as the listener walks: the sound goes across from the one door to the other in about a metre.
- **There is no step anywhere.** Which side of a door a place is on goes by the door's middle, and there the way by it is the straight line. So each of a way's numbers goes over into the next: as either goes through a door, comes into line with it, or goes from one door's
  side to another's. The suite holds them to it at every millimetre of such walks, and the mix to no rougher than the tone it plays.
- **What rings** goes by [doors](#doors) as before, and a sound's ring is not muffled by its way.

<a id="through-the-wall"></a>**Through the wall** a little is heard as well, from the sound's own side. It has the sound's place only where it is louder than what comes by the door, as with the door shut. How much is the
[surface](physics.md#surfaces)'s that the ray to the sound meets first, a definition by its name (`Audio::SurfaceSound`, under `defs/surfaces`), and 30 decibels, wholly muffled, for one with none or where no ray is cast. The ground sample has one for each of its own, `metal.yaml`:

```yaml
version: 1
wallDecibels: 25   # how much quieter a sound is behind it, 0 to 120
wallMuffle: 0.8    # and how muffled, 0 to 1
absorbs: {low: 0.2, middle: 0.08, high: 0.05}   # what a room of it takes of a sound
```

**Where a room is**, for this, is its boxes and nothing round them but a hand's breadth, 0.25 m: its `edge` is its ring's alone. The smallest box has the place. **A room with no door has no walls**: it is a place that rings, a wood or a yard, and what sounds in it comes straight.

**What it costs** (3900X, Release, 2026-12-29, rough: other work was running), for 64 sounds in a level of 30 rooms with 50 doors, by the suite's [benchmark](build-and-gates.md#benchmark): 12 µs of the main thread for a frame with all of them in the
listener's room, 57 with all in the next, and 280 with them all over the level, 4 µs each. Mixing 10 ms of them takes 190 µs, not 45, nearly all of it the muffling, which a sound behind a wall was given before. Nothing is allocated or searched on the mixer's thread, which reads one number more for each sound.

**Three rooms are heard at once** at most (`kRoomsHeard`), the loudest where the listener is, each with a reverb of its own; one is kept until another is 3 dB louder. Two that share the listener cross by equal power,
so neither dips. A reverb is a room's until it is no longer heard, and is only then set up for another: none is altered as it rings, which would
click. A room whose numbers change as it is heard, as one that is [tuned](#tuning-by-ear) does, goes over to another reverb set up for what they are now, the two crossing; drawn along by a slider, it goes on to the next as soon as one is free. That takes 50 ms whatever the listener does, so a teleport or a camera's cut carries no more than that of the old room with it, and a fourth room
begins that much late. A room cut to from another place in it goes on ringing.

**What rings.** Each positioned sound rings in one room (`Rooms::WayFrom`): the one it is loudest by where the listener is. One that goes from a room to another is eased out of the first and then into the next, so
neither clicks.

- **By distance** the ring falls by the square root of what the sound itself does over its way within the room: far off, a voice is mostly ring.
- **By its muffling**, a game's or its bus's. What stands before a sound does not muffle its ring, which comes round it.
- **By bus**, at the bus's volume and lowered by the same [rules](#giving-way), so a muted bus rings no more. What it rang before dies away.
- **Flat sounds** ring nowhere: music, the UI, a radio in the listener's own [helmet](#a-helmet). A placed one says how much of it does by its `room`, from 0 to 1
  (`SetRoomShare`): 0 for one heard by radio.
- **Only what can be heard** rings (`CanBeHeard`), faded out over the last 6 dB, so a thousand sounds with forty near are forty in the ring
  (`AudioCounters::ringing`).

<a id="first-reflections"></a>**First reflections.** The loudest eight sounds in the listener's room come back from each of its six sides by themselves, before the ring and beside it: how near a wall is, and on which side. They are
the box's the listener is in (`HeardRoom::walls`), the sound mirrored in each.

- **How late** is by how much longer the way by the wall is than the sound's own, to the sample. **From where** is the image's side. **How loud** is as much less as its way is longer, the wall's three bands of [absorption](#what-a-room-is-of), and the room's `amount`, as its ring is.
- **Not twice the same sound.** What the six have of a sound, its ring does without, at most half of the ring's energy. So a place is as loud with them as without, within 1.5 dB wherever one stands, and `amount` means what it did.
  Those that come within a millisecond of one another are weighed as the one sound they then are, so the middle of a room, where all six come at once, is no tin pipe.
- **What gives nothing back:** a `mouths` side, a side the room goes on past straight before the listener, a door as far as it is open there, and a room with [no door](#the-way-it-takes), which has no walls. A sound in another room gives none, but for its ring by the door.
- **As one walks** each goes smoothly to where it now is, between samples too, so its pitch bends as it should and wavers by under 0.5 % at 10 m/s. One that is suddenly elsewhere, by a cut or round a bend, fades and comes up there.
- **Eight, and one keeps its place** until another is 3 dB louder. One that loses it, or is over, still comes back from what it had sent, which is why there are twelve voices. The rest are heard as before, all of their ring theirs.
- **By its bus and its muffling** as the ring is, and by its `room` share. What stands before the sound does not dull them.
- **Fewer, or none:** `SetReflected`, the setting `audio.reflections`, from 0 to 8. At 0 the mix is to the bit what it was before there were any, and so it is with no room, or none with a door.

**What it costs**, roughly (3900X, Release, 2026-12-29, other work running, 40 sounds, the least of 3,000 mixes of 10 ms, by the suite's [benchmark](build-and-gates.md#benchmark)): some 41 µs for eight, stood by or walked by, 11 to 17 for two and 5 to 8 for one, and 4 µs of the main thread.
Nothing is allocated or locked on the mixer's thread.

The reverb is the engine's own, a feedback delay network of eight lines (`Acoustics::Reverb`), and one small class is all the mixer knows
of it ([why](decisions.md#audio)). Its lows, middle and highs die away each in their time, and its matrix turns slowly, so no pitch outlasts the rest and rings like metal
([measured](environmental-audio.md#where-our-reverb-stands)). It stops working once its ring has died away. The ring's two channels have nothing in common, so it is as
loud on one speaker as on two. The mix is stereo, which miniaudio turns into what the device has.

**How loud.** Every ring is as loud as its `amount` times the rooms' volume (`SetRoomsVolume`), which is the player's: 1 as the definitions have it, 0 for none, and then
nothing rings and nothing is paid for it.

**What it costs**, on the development machine (a Ryzen 9 3900X, 2026-12-28, 40 sounds, the least of 2,900 mixes of 10 ms each): 33 µs with no room, 53 with one,
62 with two and 71 with three. So a ring is 9 µs, and sending 40 sounds to them 11 once. With no room heard no part of it runs, and the mix is to the bit what it was before there were any.

**To hear one**, `cue clap` in the console sends the [cue](cues.md) `clap` from where the listener is, which the ground sample and the test content answer with a clap;
`rooms` says what is heard there, and `rooms on` draws the boxes and the doors. The sample's [tunnel and cave](sample-game.md#the-hills) are rooms:

```bash
build/clang-release/source/samples/ground/ground --run 'sequence rooms' --run '@4s cue clap' --run '@8s cue clap' --run '@36s cue clap'
```

### Outdoors

Where there is air, what is far off is duller, and what is large answers.

**The air** is a scene's `air` ([its file](scene.md#the-scene-and-its-file)): one at most, and none in a vacuum, where nothing below happens and the mix is what it was to the bit.

```yaml
- id: weather
  air: {celsius: 20, humidity: 0.5, kilopascals: 101.325}   # these are the defaults
```

- **A placed sound loses its highs by its distance**, as ISO 9613-1 has it: at 100 m on such a day 0.5 dB at 1 kHz, 3 dB at 4 and 10 at 8. Warm dry air takes the most. Within 8 m nothing is taken and nothing is paid.
- **Its ring in a room** is not dulled so: the way within a room is short.
- **A game changes it** by the component (`Scene::AirComponent`), as a storm comes or a hangar is pumped out.

**What answers.** `Audio::Echoes` sends two rays a frame from the listener, in turn to 32 sides at two heights, so it has been all round in half a second. What several rays beside one another meet at one distance, and face, is a face
that answers: a cliff, a hill's steep side, the trunks at a wood's edge. Level ground, a mast and what is within 8.5 m or past 300 do not. It keeps the two that are loudest, one until another is 3 dB louder.

- **How late:** by how much longer the way by the face is than the sound's own, at the speed of sound in that air. What comes less than 35 ms late is part of the sound and is left out, and from 50 ms it is heard whole.
- **From where:** from the face's side, as dull as twice the distance to it makes it, and as the sound's own [falloff](#sources) has it over the whole way.
- **Only loud sounds** answer: those of which the face sends back less than 50 dB under what they are close to (`AudioCounters::echoing`). A clap and a shout do, a step does not.
- **Not in a room**, nor of a sound in one. In a doorway it is by the share that is outside.
- **Twice as loud as the face sends it back**, by ear (`kEchoLevel`), and as the [rooms'](#rooms) volume has it, which is one setting for the sound of a place, and by the bus's volume and rules.
- **As one walks** an echo moves by crossing from one delay to the next over 50 ms, with no change of pitch.
- **After a cut**, or through a door that leads elsewhere, all 64 rays are sent in that one frame, and what answers there does so from then on. A listener was put there who is over a metre from where their last step would have taken them (`kLeap`). That takes 0.06 ms of the
  main thread against the ground sample's bodies, some 0.5 by what two rays take in the app, and the mix is told of it as of any frame's. What had sounded before the cut still comes back.

The rays are cast against the bodies as the frame draws them, in the frame the game picks in, as [those for occlusion](#muffling-and-occlusion) are. A game that picks in none hears no echoes, and the simulation knows nothing of it.

**What it costs**, on the development machine (2026-12-28, 40 sounds, the least of 2,900 mixes of 10 ms, others at work beside it): the air 17 µs with every sound 30 m off, 29 at 100 m and 63 at 300 m; two echoes 6 µs with four sounds loud
enough and 16 with all forty. The two rays are some 17 µs of the main thread in the ground sample.

### Structures

What is bolted to a frame is heard through it: a pump in the cellar on every floor, an engine outside in the cabin. A **structure** is an entity with the name of a definition, and what is in it is said by where it hangs:

```yaml
- id: lift
  structure: steel-frame   # defs/structures/steel-frame.yaml
- id: lift-cabin
  parent: lift             # a room at or under it, a model's too, is one of its rooms
  transform: {translation: [0, 1.2, 0], scale: [1, 1.2, 1]}
  room: {sound: cabin}
```

- **A sound is fixed to it by one number, `structure`**, from 0, its default, to 1: how much of it goes into the structure that its entity is at or under, the nearest up. An [event sound](#event-sounds), a [driven one](#driven-sounds) and a [component](#sounds-on-entities) each have it. In code it is `AudioSystem::SetFixed`.
- **Heard while the listener is in one of its rooms**, by as much as they are, beside whatever of the sound comes through the air. From outside it, or in another structure, there is nothing of it.
- **Dull, as loud on both sides, and everywhere alike:** not by how far off it is or on which side, through no wall and past no door, and with no ring of the room's on it.
- **By its bus and its muffling**, as a [ring](#rooms) is, and lowered by the same [rules](#giving-way). What it is counts for its [rank](#the-sounds-that-matter-first), its captions and its rest.

| Field of `defs/structures/<name>.yaml` | Meaning |
| --- | --- |
| `amount` | How loud it is heard beside the sound as it is close to: a linear gain, 0 to 4 (default 0.5). |
| `below` | What it carries as it is, in hertz: over that it falls by 12 dB an octave (default 250). |
| `modes` | The pitches it rings at of itself, eight at most, each `{hertz, seconds, decibels}`: how long it takes to fall by 60 dB, 0.002 to 10, and how loud a held note of that pitch is beside the note itself, -40 to 40. |

One structure is heard at once: that of most of what is about the listener. Another's comes in as the first has faded out, 50 ms. A definition with a number none can have is refused by name as the shell starts, and a structure that names no definition is logged once and is none.

<a id="a-vacuum-outside"></a>**A vacuum outside.** A scene with no [`air`](#outdoors) has a vacuum out of doors, and where it has a structure too, sound keeps to that:

- **What is out there is silent, to the bit**, to whoever is within, whatever door stands open, unless it is fixed to the structure they are in. So is all but what they [wear](#a-helmet) to a listener out there.
- **Between two structures** a sound goes by open doors alone, as when they dock. Between two rooms of one there is a [wall](#through-the-wall).
- **Every room has walls**, whether it has a door or none, since it holds the air there is, and its `edge` is 0.25 m at most.
- **Air let out of a room** is said by taking the room away. Air outside is said by giving the scene its `air`, which a level with a building and a sky over it must have.

With no structure in the scene none of this holds, and a scene with no `air` is heard as if there were some.

**What it costs**, roughly (3900X, Release, 2026-12-29, other work running, 40 sounds, the least of 3,000 mixes of 10 ms, by the suite's [benchmark](build-and-gates.md#benchmark)): a structure takes 4 µs with one sound fixed to it, and each more 0.2; a helmet that is on takes 63 µs for the 40 and what rings about them, and nothing while off. The main thread takes nothing that can be told apart.
Nothing is allocated or locked on the mixer's thread. With no structure about the listener, or nothing fixed to it, the mix is to the bit what it was.

### A helmet

`AudioSystem::SetHelmet("closed")` puts on the listener the helmet `defs/helmets/closed.yaml` says, and an empty name takes it off. Which is worn, and when, is the game's: it stays on whatever scene loads, and is not saved. `helmet closed` and `helmet off` do it in the console.

- **All that is outside it comes through its shell**: every placed sound, and the rooms' rings, the echoes, the first reflections and the [structure](#structures) with them. That takes 10 ms to go down and 250 to go dull, and the tail of what rang before goes down too.
- **What is the wearer's own**, their voice and their breath, says so by `inHelmet: true` in its definition or component (`SetInHelmet`). While one is worn it comes through no shell, rings in no room, is heard [whatever air there is](#a-vacuum-outside), and the space in there answers it. With none worn it is a sound as any other.
- **A radio is dry**, as is the UI and the music: what is played flat, and not the wearer's own, is to the bit what it is with none on.

| Field of `defs/helmets/<name>.yaml` | Meaning |
| --- | --- |
| `shellDecibels` | How much quieter all outside is, 0 to 120 (default 6). |
| `shellMuffle` | And how [muffled](#muffling-and-occlusion), 0 to 1 (default 0.8), which takes up to 8 dB more. |
| `amount` | How loud the space in it answers: a linear gain, 0 to 4 (default 0.5). |
| `modes` | The pitches it answers at, as a structure's. |

So small a space has no echoes that could be told apart, only a few pitches, half a wave of each as long as it is wide, that die in some hundredths of a second. That is why it is modes and not a small [room](#rooms), whose reverb begins at half a metre across.

### Headphones

`AudioSystem::SetHeadphones(true)` has each placed sound come to the two ears as a head has it, for whoever listens with headphones: sooner and louder in the nearer ear, and coloured by its side, so that a voice behind is heard behind and one above above. No two heads are alike, so it is [made to fit](#a-head-that-fits). On speakers that only colours the sound, so it is a player's setting, off unless chosen. Off, the mix is to the bit what it is without.

- **What goes through the ears** is a placed sound itself, last of all: after the air, its muffle and what its way lets by. So one behind a wall is dull and still has its side, one in the next room is heard [from its door](#the-way-it-takes), and one outside a [helmet](#a-helmet) comes through the shell and from where it is.
- **What does not:** what has no side, the rooms' rings and what comes by the [structure](#structures); the wearer's own within their helmet, which is in the head already; and what is flat, the music, the UI and a radio. Nor do the [echoes](#outdoors), which come from a side by loudness alone, as on speakers.
- **The [first reflections](#first-reflections) come to each ear by itself**, as late as it hears the wall's side and as loud, by lows, middle and highs, in place of the one copy for both that speakers have. So they need no filters of their own, and all eight sounds have them. It is they that put a sound outside the head, [by the studies](environmental-audio.md#hull-helmet-and-headphones), and one at the side most of all by what of them the far ear has. What they lack is the ears' colour, by which ahead is told from behind.
- **As loud from every side as the ears have it there.** The mixer's own pan has a sound at the side 1.6 dB louder than one ahead, on the mean of the two speakers, which is what the ears are given; that is taken out.
- **A sound within 10 cm of the listener's eyes has no side**, and has all of one from 40 cm on, so that nothing leaps about as one walks through it.
- **As the head or a sound turns** each ear's filter goes over to the next in 11 ms and its delay glides, so there is no step. On and off take 20 ms. At rest the nearer ear is on a whole sample, where nothing is lost, and the far one as much later as it hears, between two if need be.

#### A head that fits

`SetHead({"middle", {.size = 0.95f, .shadow = 1.1f}})`, heard at once and with no click, says whose head and how it is made to fit:

| Setting | What it is |
| --- | --- |
| `audio.head` | Whose head: `dummy`, the first and the default, `small`, `middle` or `large` (`Audio::kHeads`). |
| `audio.head_size` | How much later the far ear hears a sound than the near one, in hundredths of what was measured, 70 to 130 (default 100). It is the lows' time that is held to it, 650 Hz, from every side. |
| `audio.head_shadow` | How much quieter the far ear has it, in hundredths of the decibels measured, pitch by pitch, 50 to 150 (default 100). The nearer ear is left as it is, and so is the time between the two. |

| Head | At the side, the far ear is later by | and quieter by, at 0.5 to 1, 2 to 4 and 4 to 8 kHz |
| --- | --- | --- |
| `dummy`, a Neumann KU100, D1 | 828 µs | 6, 9 and 27 dB |
| `small`, H10 | 721 µs | 6, 12 and 23 dB |
| `middle`, H7 | 763 µs | 7, 14 and 24 dB |
| `large`, H3 | 797 µs | 7, 12 and 29 dB |

**So the dummy's is a large head.** Of the 17 people of the database whose sides we measured, every one hears the far ear sooner than it, by 2 to 12 hundredths. Whoever hears a sound go too far round, or cling to the ear, wants a smaller size or another head. The sizes that are people's are 88 to 98 on the dummy.

**Whose they are.** Each is a file of 122 KB in `assets/audio/ears`, from the University of York's SADIE II database, under the Apache License 2.0. The terms, and what was changed, are beside them in `ears-Apache-2.0.txt`. In the study made with that database most preferred the dummy to their own ears, measured, so it is the default. `scripts/make-ears.py` makes the files from the database's archives: a filter of 64 taps and a delay for each 5 degrees round and 15 up, the two sides made mirror images; the small head was measured each 10 degrees, and what is between is between. A mod with another file of one of those names has others hear by it. Where a file is missing or damaged the game goes on as it was, with a warning in the log, and the console says so.

**Against what was measured of the dummy**, on the horizon at every degree, by the file: the time between the ears, by the lows, is within 9 µs; the loudness between them within 0.2 dB under 2 kHz, 1.2 to 8 kHz and 2.2 over it. The suite holds the filter itself to the database's numbers at 30 to 120 degrees on each side.

Another's ears blur up from down, and ahead from behind. Turning the head tells them apart, as it does out of doors.

**What it costs**, roughly (3900X, Release, 2026-12-30, much other work running, 40 sounds, the least of 3,000 mixes of 10 ms, by the suite's [benchmark](build-and-gates.md#benchmark)): 229 µs in all with the listener still, where speakers take 29, and 304 to 490 over six runs while they turn at every mix, when each sound has two filters an ear. In a room, with eight sounds' first reflections, 311 and 381 to 574, where speakers take 93; coming to each ear by itself is some 20 of that. So there is one level of it and no cheaper one. A head is made in 2 ms of the main thread as it is chosen, and in 5 with another shadow. Off it costs nothing. Nothing is allocated or locked on the mixer's thread.

### Listening for a game

Beyond a [vacuum outside a structure](#a-vacuum-outside), the engine has no rule for where sound carries. A game puts what it wants unheard on a
bus of its choosing and mutes or muffles that bus (`Shell::Audio`, `SetBusMuffle`), or sets the `volume` or
`muffle` of each component it wants unheard or dulled. The buses' volumes are the player's settings.

### Listener-relative placement

Positions in a frame are `double` and can be far from its origin, while miniaudio works in `float`,
whose step a hundred million kilometres out is about eight kilometres. So audio is
listener-relative, as rendering is camera-relative ([coordinates](coordinates.md#render-space)).
miniaudio's listener stays at its origin, looking down -Z, and is never changed: the device's thread
reads its orientation as it mixes, unguarded (its world up is a plain vector), so a write from the
main thread would race the mix. Each frame, `Update` places every positioned source at its position
less the listener's, turned into the listener's axes, in `double`, and only then made `float`,
given to miniaudio as relative to the listener (`ma_positioning_relative`). A sound beside a
listener far from the origin is heard exactly as one beside a listener at the origin; a test holds
the two the same to the sample, and another moves and rolls the listener as the null device mixes,
which ThreadSanitizer (`clang-tsan`) finds clean.

`SetListener` takes the listener's position and a rotation from the listener's axes to the frame,
heard from the next `Update` or `Play`, which places the sources relative to it.
The listener looks down -Z with +Y up, as a camera does, so +X is to its right. When a source moves
or the listener turns, miniaudio eases the change of pan and distance gain over about 8 ms (its
default), so the move does not click.

### Event sounds

What a [cue](cues.md) sounds like is an `Audio::EventSound` definition under `defs/sounds`,
loaded through the [definition registry](glossary.md#definition-registry). One field says what it answers, whoever sent it: the
simulation, a clip, a sequence, a tag taken or let go, or a game's own code.

| Field | Meaning |
| --- | --- |
| `cue` | The cue answered, and every cue beneath it ([names](cues.md#names)): `clamp.closed`, `foot`, `event.AudioTests.Docked`, `tag.held.room.hangar`. |
| `loop` | `true`, in place of a cue: played round while its tags hold. |
| `all`, `any`, `none` | The tags that must be held, by the cue's entity or the world: every one of `all`, one of `any`, none of `none`. |
| `match` | The names the cue's values must be: `{surface: earth}`. |
| `sounds` | The sound files' virtual paths, one or more. One is taken each time, never the last again. |
| `bus` | `master`, `music`, `effects` (the default), `ui` or `voice`: the names the settings and the console use. |
| `at` | The cue's value holding the simulation's entity the sound is placed at: an event's field. Empty: at the cue's own place, else its entity's, else flat. |
| `volume` | The sound's own gain (default 1). |
| `swell` | `{by, least, full}`: the volume follows the value named, from `least` of it at 0 to all of it at `full` and past (defaults 0 and 1). |
| `minDistance`, `maxDistance` | The falloff, when the sound is placed (defaults 100 and 20 000). |
| `occlusion` | How muffled it is while something but the entity's own body stands before it (default 0, never asked). |
| `room` | How much of it rings in the [room](#rooms) (default 1). |
| `structure` | How much of it goes into the [structure](#structures) its entity is of (default 0). |
| `inHelmet` | Whether it is the listener's own, heard within the [helmet](#a-helmet) they wear (default false). |
| `matters` | How much it [matters to play](#the-sounds-that-matter-first), in decibels over how loud it is (default 0). |
| `caption` | Its words for whoever cannot hear it, a key of the string tables ([subtitles](ui.md#subtitles)). |
| `speaker` | Who says it, for a line on the voice bus: a key of the string tables, or a name. |

Several definitions may name one cue; each plays, in the order of their names, but for this: of those that name the same
`cue`, one that has a `match` and is met plays in place of those that have none. So a surface nobody recorded
has the common step, and one that was recorded has its own alone. A sound for every step whatever the surface
names another level of the name, as `foot.left`.

`Audio::EventSounds` is built from every loaded definition. It throws `std::runtime_error`, naming the
definition, for one of no file, of both a cue and a loop or neither, a cue or a tag that is no name, an `event.` type
Reflect does not know, an `at` that is not one of that event's fields holding an entity, and a loop with no tag to hold
or with a field only a cue answers to, so a mistake in the data is a start-up error.

The shell listens for each cue named (`CueNames`) and hands it to `EventSounds::Answer` as cues are
[delivered](cues.md#when-cues-are-delivered). A sound whose entity is null, or that presentation cannot place, plays flat rather
than not at all: the player still hears that it happened. A sequence's event is heard from the role it names, or flat: a sound of the
shot's, not of a place in it. Which file is taken comes from a generator of presentation's own with one
seed, so a run at a fixed step is heard the same each time.

A loop is played by `EventSounds::UpdateLoops`, once a frame, from each entity that holds one of the tags in its `all` or `any`
while the condition holds, following it, and flat while the world's tags alone hold it. It fades in and out over 50 ms.

The [game](glossary.md#game) chooses which simulation events the player hears. The [shell](glossary.md#shell) asks
`Game::Hears` for each event it takes, and sends it as a cue only when the game says yes: the player's own trades,
say, and not every trader's. The default answers no. Nothing else goes through `Hears`.

### The time of a note

A note played by [MIDI](ui.md#midi), a frame and a place in the music are set against each other by one clock, the
machine's steady one (`std::chrono::steady_clock`). A note has its time by it, and the mixer says where a sound was at any time of it:

```cpp
const double place = audio.PlayPositionAt(music, note.at); // seconds into the music as the key was struck
```

`PlayPosition` steps on a block at a time, some 10 ms, and is where the mixer is now. `PlayPositionAt` is to a part of a sample, for a
time gone by or to come. The device asks for its blocks in bursts and late, so the mixer's clock (`MixClock`) takes the
mean of when the last 256 of them, some seconds, came, and starts again where a device has stood still for a tenth of a second.

What it is exact to:

| What | How exact | How it was found |
| --- | --- | --- |
| A note's time | 4 µs, at worst 64 | [Measured](ui.md#midi), 2026-12-30 |
| The mixer's clock, from one note to the next | 0.08 ms, of blocks out by 5.4 | The suite: blocks as a sound server asks for them, 1024 frames at a time and up to 3 ms late, from a card 100 parts in a million fast |
| The same on miniaudio's null device, in its first second, on a busy machine | 1.9 ms | Measured, 2026-12-30: the mean is of few blocks yet |
| A real sound card's blocks | `AudioCounters::clockSpread` | Shown by the [sound lab](sample-game.md#the-sound-lab); not measured yet |
| What was mixed against what is heard | [By JACK](#by-jack), `OutputDelay`; else not known | Constant while the device runs: its buffers, some tens of milliseconds by how they are set. JACK reports them; with another output a game has its player tap along to find it |
| What came in by [live input](#live-input) | As JACK reports the card | `LiveBlock::caught`, with the input's delay taken off already |

So a note by MIDI, a note by its sound and the music are all set against each other by the one clock, whichever comes:

```cpp
// Where in the music, as they heard it, the player was: struck is a MidiMessage::at, or of a LiveBlock::caught.
const double place = audio.PlayPositionAt(music, struck - audio.OutputDelay());
```

**Tempo** is `Time::MusicClock`: where the music is in crotchets at any time, how fast it goes, and when it will be at a place,
which is what a note to be sent ahead needs. Whoever leads sets it, and whoever goes by it need not know who that is: a game playing a recording whose
tempo it knows, from `PlayPositionAt`, or [another's clock that is followed](ui.md#following-anothers-clock). A recording can also [go by it](#music-by-a-clock).

```cpp
Time::MusicClock clock;
clock.Set(now, audio.PlayPositionAt(music, now) * tempo / 60.0, tempo);
clock.SetTempo(*clock.TimeOf(64.0), 96.0); // slower from the 64th crotchet, with no jump
```

With no device the mixer begins with the clock, so a fed note's time is the seconds of output mixed since the clock's epoch,
and a suite judges the same performance the same way each run.

### Music by a clock

A recording that says its tempo goes by a `Time::MusicClock`, whoever leads that: the engine's own, or [another's that is followed](ui.md#following-anothers-clock).

```yaml
# defs/music/march.yaml
version: 1
sound: audio/music/march.flac
tempo: 96                      # crotchets a minute, as it was played
firstBeat: 0.35                # seconds into the file, 0 when left out
```

```cpp
audio.PlayMusic("audio/music/march.flac");
audio.SetMusicClock(&clock);   // once a frame: a MusicClock of the game's, or follower.Music(); null for none
```

- **The clock's crotchet 0 is the piece's first beat.** Music that loops goes round as often as it takes. Before the clock has a place, where it stands, and slower than a quarter or faster than four times the piece's own tempo, it is silent.
- **It is heard when the clock has it**, `OutputDelay` counted, so with [JACK](#by-jack) a beat leaves the card on the beat. What another output's device adds is not known, and it is that much late.
- **It is resampled, so its pitch goes with its speed**: 17 cents for 1 %, a semitone for 6. At its own tempo it is its file, to the bit. [Why so](decisions.md#audio). A game that wants its pitch kept [brings its own way](#a-games-own-stretcher).
- **Small errors are taken up slowly**, over half a second, by going at most 1 % faster or slower for it. It jumps only as the clock does, by a start, a stop, a continue or a song position, or where it is more than a tenth of a second off. What it leaves is faded out and what it comes to in, in 2.7 ms each.
- **With no clock it goes on from where it is at its own tempo**, and music that says no tempo is played as ever, to the bit, clock or none. So are the pieces of a playlist, which fade by their own lengths.
- **`SetPitch` does nothing to it**, and `PlayPositionAt` says how long it has played, not where in the file it is: the clock says that. So a clock is never set from the place of a piece that goes by it.
- **It is decoded whole**, 23 MB for each minute of stereo, since the clock may ask for any of it at any time, and is silent until it has been. So a long piece is started some time before its first beat is due.

How far its beats are from the clock's, in milliseconds, by the suite: a tick each crotchet, in 28 seconds that begin at 120 a minute, the change after four, and the clock told anew each frame (2026-12-30):

| The clock | Mostly (root mean square) | At worst | At the end |
| --- | --- | --- | --- |
| Steady, at 0.8 to 1.25 of its tempo | 0.00 | 0.01 | 0.01 |
| Each time out by 1, at random | 0.14 | 0.32 | 0.30 |
| At once to 125 | 0.05 | 0.33 | 0.00 |
| At once to 140 | 0.16 | 1.18 | 0.00 |
| At once to 100 | 0.26 | 1.63 | 0.00 |
| To 140 over 4 s | 0.72 | 2.02 | 0.00 |
| To 100 over 16 s | 1.06 | 1.56 | 0.02 |

What a followed clock is itself out by [comes on top](ui.md#following-anothers-clock). `AudioCounters::musicLate` says how late the music is by its clock now.

#### A game's own stretcher

Music at another tempo and its own pitch is the game's to make, by a `MusicStretcher` it gives `PlayMusic`:

```cpp
struct Stretcher final : Audio::MusicStretcher
{
	Delay Behind() const override;                                         // how far ahead it is given the piece, and how late it is
	void Begin(std::span<const float> before, double speed) override;      // anew, after these frames of the piece
	void Make(std::span<const float> given, std::span<float> made) override; // so many frames out of so many
};
audio.PlayMusic("audio/music/march.flac", true, 0.0f, std::make_shared<Stretcher>());
```

- **It has only to turn frames into frames.** The engine reads the piece and its laps, keeps to the clock, evens out its jitter, and gives it as many frames as the clock wants to go by; the delay it says it has is counted, so that what it makes is on the beat.
- **It is used from half of 1 % off the piece's own tempo**, till it is within a quarter. Nearer than that the engine resamples, which is not heard, and at its own tempo the piece is its file.
- **As it begins, its delay is played over** at the piece's own pitch and tempo, then crossed into it in 20 ms. So a piece that starts at another tempo is for that long off the clock, a tenth of a second at 25 % off being 25 ms. A jump begins it anew.
- **It runs on the mixing thread**, by [the rules of `LiveListener`](#live-input), 64 frames at a time at most: work that comes in lumps is its own to spread.

#### What it costs

A piece resampled costs the mixer 17 µs for each 10 ms, and 2 at its own tempo; 40 sounds beside it cost 55 (roughly, on a busy machine, 2026-12-30; [the benchmark](build-and-gates.md#benchmark)).

### Sounds at a set time

A metronome's tick, a count-in, a drum on the beat: `Play` and `PlayFlat` take an `Audio::Due`, and the sound's first sample is then the mix's at that time, to the sample, whatever the blocks and the frames are.

```cpp
audio.PlayFlat(kTick, Bus::Effects, false, 1.0f, Audio::Due{.at = 16.0});                              // on the 17th crotchet of the music's clock
audio.PlayFlat(kTick, Bus::Effects, false, 1.0f, Audio::Due{.at = now + 250ms, .dropsLate = true});  // at a time by the steady clock
```

- **It is given ahead**, by a frame and what `OutputDelay` says at least, which is counted as [music's](#music-by-a-clock) is. A second is plenty.
- **One for a place goes by the clock `SetMusicClock` is told**, whatever music plays. A tempo or a jump before it is due moves it. It waits while that clock stands, is not going there or is null.
- **It is let be in its last 50 ms**, since the mix may already be at it. What the clock does in that time does not move it.
- **One that is late**, given so or passed as the clock jumps, is played at once, or let go unheard with `dropsLate`.
- **Its handle names it from the start**: it is moved, turned up and pitched as any other, and `Stop` takes it back. `IsPlaying` is true of it, `PlayPosition` 0 and `PlayPositionAt` less than 0. It has no [rank](#the-sounds-that-matter-first), subtitle or place among the `Heard` until it begins.

How far such ticks are from the beat, in milliseconds, by the suite, over the changes of tempo [music is measured by](#music-by-a-clock), each given four crotchets ahead (2026-12-30). An even clock is met by the sample, and a changing one is off by what it does in the last 50 ms:

| The clock | Mostly (root mean square) | At worst |
| --- | --- | --- |
| Steady, and at once to 125 or 100 | 0.00 | 0.00 |
| At once to 140 | 0.01 | 0.01 |
| To 140 over 4 s | 0.03 | 0.08 |
| To 100 over 16 s | 0.01 | 0.03 |
| Each time out by 1, at random | 0.80 | 1.77 |

A clock's jitter is not evened out for it as it is for music, so a clock that is followed is evened out [by its follower](ui.md#following-anothers-clock) first. The mixer adds three frames to every sound, 0.06 ms, and two to music by a clock.

### Sounds on entities

`Audio::SoundSources` plays the presentation world's `SoundComponent`s, each a sound
heard from its entity's world transform (`Scene::WorldTransformComponent`). A source starts when
an entity has both, follows the entity each frame, and stops when the entity loses either or is
destroyed. It goes as fast as what carries the entity ([Doppler](#doppler)) and is
[muffled](#muffling-and-occlusion) from behind something, by its component's `doppler` and `occlusion`, both 1 unless
it says, and by its `muffle`, rings in the [room](#rooms) by its `room`, 1 too, and is fixed to its [structure](#structures) by its `structure`, 0. A component whose `sound` changes starts again with the
new file. A file that will not play is reported once and not tried again every frame. Presentation
is rebuilt from the simulation at will, so nothing here is saved; `Clear` stops every source as a
scene is torn down.

A sound loops unless its component's `loop` is false; one that does not is played once, and its
component is removed as it ends or if it will not play. One on the voice bus is a line of dialogue. While
it plays, `UpdateSpeech`, before the scene's update poses the faces, gives its entity an
`Animation::SpeechComponent` with the line's name and `AudioSystem::PlayPosition`, the seconds of it the
mixer has mixed: 0 until it starts, and still while the device stalls. That is what the face follows
([lip sync](characters.md#lip-sync)). It is what was mixed, not what has left the speaker, so the
mouth leads by the device's buffer. A line on the voice bus has no Doppler shift, whatever its
component says: shifted, it would play at another rate than the face.

`AudioSystem::Worded` lists the sounds with words as they play, each with how much of it has been heard and the marks in
its file: the lines on the voice bus and the sounds given a caption (`SetWords`). What is shown of them is the UI's
([subtitles](ui.md#subtitles)).

### Driven sounds

A vehicle's engine, a thruster and a door's motor are each a loop that follows how hard something works. An
`Audio::DrivenSound` is that as data, a definition under `defs/driven-sounds`:

| Field | Meaning |
| --- | --- |
| `layers` | The loops, one or more. |
| `layers[].sound` | The sound file's virtual path. |
| `layers[].restVolume`, `fullVolume` | Its volume at a drive of 0 and of 1, and in proportion between (defaults 0 and 1). |
| `layers[].midVolume`, `midDrive` | Its volume at a drive on the way (default 0.5), for what is loudest while it labours and settles once it runs. None for in proportion from rest to full. |
| `layers[].restPitch`, `fullPitch` | Its pitch, likewise (defaults 1 and 1). |
| `bus`, `minDistance`, `maxDistance` | As an event sound's. |
| `easeSeconds` | How long what is heard takes to follow the drive from 0 to 1 (default 0.25). |
| `doppler`, `occlusion`, `room` | The factor, the strength and how much of it rings in the [room](#rooms) (default 1 each). |
| `structure`, `inHelmet` | As an event sound's. |
| `matters` | As an event sound's. |

A game puts an `Audio::DrivenSoundComponent` on a presentation entity: the definition's name in `sound`,
the `drive` it sets each frame, held to 0 to 1, and a `volume` and a `muffle` of its own.
`Audio::DrivenSounds` plays them from the entity's world transform, as `SoundSources` does its own. The loops
start as the component comes, faded in over 50 ms at the drive it comes with, and fade out over the same as it goes.
A layer at no volume [rests](#sounds-nobody-hears), so an engine that is off costs nothing and starts again
without a gap. The volumes ease in the mixer and the pitch by the drive's ease, so a drive that steps does not
click.

`DrivenSounds` checks each definition as it is made and throws `std::runtime_error`, naming it, for one of
no layers, a layer of no sound, or a volume, pitch or ease that is no number one can have. A component
naming no definition is logged once and is silent.

### A light's sound

A light with a `sound` (`Scene::LightComponent`) is heard as it shines, whether its [flicker](rendering.md#lights-that-flicker) is
the scene's or [a sequence's](animation.md#lights). With `sound: tube`:

- **The [driven sound](#driven-sounds) `tube`** plays from the lamp, its drive the share of its light it gives now: a buzz that swells and chokes
  with it. A `midVolume` at a `midDrive` of 0.75, the brightest a tube flashes at as it fails (`Math::kTubeFlash`), has the buzz loud
  then and faint once it holds.
- **The [cue](cues.md) `tube.strike`** goes from the lamp each time it strikes, and `tube.crackle` as a flash drops or a contact breaks, with
  how long before the frame as `age`. An event sound for each is the zap and the spit, and [an emitter](rendering-effects.md#particles)
  that names one throws its sparks. A light of no `sound` sends `light.strike` and `light.crackle`.

`Audio::UpdateLightSounds` does both, as the frame system `light.sounds`. All of it is the flicker's one function of its seed and the time, so
light, sound and sparks have no clocks to drift apart. Where [flashing is held down](rendering.md#flashing-held-down) the drive follows the
eased light, and the arcs come when they did.

### In the frame

The diagram shows where the shell turns cues and entities into sound in one frame. Simulation
events are taken in the sync phase. Everything else runs in the presentation phase, as the systems `cues.deliver`
([when](cues.md#when-cues-are-delivered)) and `audio.update`, after the scene's update (the world transforms and
the clips' events) and after the camera's sequence, so the listener is where this frame's camera is
([scene](scene.md#the-frame)).

```mermaid
flowchart TD
    subgraph Sync["Sync phase: sim.events"]
        Take["Take the step's events"] --> Hears{"Game::Hears(event)?"}
        Hears -- yes --> Send["Scene::SendEvent: a cue"]
    end
    subgraph Deliver["Presentation phase: cues.deliver"]
        Listener["SetListener(active camera, its carrier's velocity), SetRooms(Rooms::At its place), SetStructure(Rooms::Structure), SetAir, SetEchoes(Echoes::Look)"] --> Clips["The clips' and the sequences' events sent"]
        Clips --> Answers["CueQueue::Deliver: EventSounds::Answer, among the answers"]
    end
    subgraph Presentation["Presentation phase: audio.update"]
        Loops["EventSounds::UpdateLoops"] --> Sources["SoundSources::Update, DrivenSounds::Update"]
        Sources --> Update["AudioSystem::Update: place and shift sources, ask what stands before them, release ended"]
    end
    Sync --> Deliver --> Presentation
```

An event's entity is placed where presentation shows it this frame: interpolated between the last
two steps, as the scene's proxies are ([simulation](simulation.md#snapshots-and-the-stepper)).

### Output and threads

The output is chosen when the system is made (`AudioOptions::output`):

| Output | What it does | Who uses it |
| --- | --- | --- |
| `Device` | The machine's playback device. If none will open (no sound server, no sound card), the null backend instead, with a warning in the log. | The shell, by default. |
| `Jack` | The machine's [JACK](#by-jack). Where there is none, or it runs at another rate than 48 kHz, `Device` instead, with a warning. | The shell with `--jack`, or the setting `audio.output: jack`. |
| `Null` | miniaudio's null backend: a device that plays to nowhere at a sound card's pace. Sounds start and end as they would be heard, and no sound system is touched. | The shell with `--no-sound` or `--offscreen`, and always in the [smoke test](glossary.md#smoke-test). |
| `None` | No device. Nothing is mixed until `Mix` asks, on the caller's thread, so the output is the same every run. | The audio suite, and the shell for `--no-sound`, `--offscreen` or the smoke test with `--frame-step`, which mixes each frame's time, so a voice is where the frame has it. A [recording](recording.md) writes that mix out. |

With a device, null or real, miniaudio mixes on its device's thread and decodes streamed music on a
job thread of its own. With none, the decoding jobs run inside `Mix` too, between chunks of 1024
frames, well under a page of streamed sound. `Mix` throws `std::logic_error` when there is a
device. Everything else in `AudioSystem` is for the main thread only.

A start that fails part of the way throws `std::runtime_error`, naming the stage, having released
every stage it made: the device stops before the mixer it calls is freed, and a later start is
clean. The suite fails each of miniaudio's allocations in a start in turn, through the private
allocator table `src/MiniaudioAllocator.h`, and finds nothing left allocated after any of them.

### By JACK

`Output::Jack` plays by the machine's JACK, a `jackd`'s or PipeWire's own, asked for by name and by nothing else: with little delay, in the server's own block. The engine is one client of it (`src/JackClient.h`), which has miniaudio mix
in JACK's callback and splits a block over 1024 frames into several ([why ours](decisions.md#audio)).

- **It plays to the default card's first two ports**, by name, and to one twice where it has one. A card that goes and comes back is joined again. It does not follow a change of the default card, as other programs' sound does: that takes a new start,
  or a patchbay, and what is parted or joined by hand is left so.
- **The block is the server's.** The engine never asks for another, since it is every program's. PipeWire takes a wish by the environment: `PIPEWIRE_LATENCY=128/48000` before the program's name asks for 128 frames, 2.7 ms, for as long as it runs.
- **A server that goes takes the sound with it** until the next start, said once in the log. What waits for a sound's end waits on, as it does through a stall of any device.

### Live input

What is played on an instrument or into a microphone, [by JACK](#by-jack): listened to by the game as it came, and heard through the mix in the block it came in.

```cpp
struct Judge final : Audio::LiveListener
{
	void Hear(const Audio::LiveBlock &block) override;                    // the clean signal, and when it was played
	void Treat(std::span<const std::span<float>> channels) override;      // what the player hears of it: the game's effects
};
audio.LivePorts();                                                        // "Scarlett 2i2 USB:capture_FL", ...
audio.OpenLive(std::vector<Audio::LiveChannel>{{"Scarlett 2i2 USB:capture_FL"}}, std::make_shared<Judge>());
audio.SetLiveVolume(1.0f);                                                // heard: not until this is asked for
```

- **By name.** An interface's channels are ports of their own, and those that are opened may be of several cards. One opening is all that is listened to, and the next takes its place. A port that is not there is waited for,
  and one that goes, as its cable is pulled, is silence until it is back.
- **`Hear` has the samples first, then `Treat` a copy of them** to change in place. So the game judges what was played, and the player hears it treated. Both are called for every block, heard or not.
- **They run on the mixing thread**, which waits for them: they may not allocate, lock, wait or throw, and hand what they find to the game by atomics or a ring. `CloseLive` returns once neither will be called again.
- **A bus of its own.** `SetLiveVolume` is its volume, eased as a bus's is, under master's. It is none of the [buses](#buses) that settings and options screens go through, and no duck rule listens to it or lowers it. A channel is heard in the middle, or by its `side`.
- **It starts unheard**, since a microphone heard by speakers howls. Whoever plays with headphones on asks to hear themselves.
- **Fed for a test.** With `Output::None` any name opens, and `FeedLive` gives what is to come in, a frame for each that `Mix` mixes.
- **Unused it costs nothing**, and the mix is to the bit what it is without; opened and unheard too.

**Its delay** is the server's two blocks, one to come in and one to go out, and what the card has besides. The mixer adds a single frame, by master's resampler. JACK reports both halves: `Live` says how long each input takes to come in, and `OutputDelay` how long the mix takes to go out.
On the user's Scarlett it says a block to come in, and a block and 512 frames to go out (read of the machine, 2026-12-30): 53.3 ms in all by PipeWire's 1024 frames, 16 by 128. [Not measured yet](kanban/02-in-progress/audio-and-animation/p1-ft-j207-instruments-by-jack-and-midi.md).

`AudioCounters::dropped` counts the times JACK went on without the mixer, by its own count of frames. What came in then is lost.

### Files and formats

miniaudio opens files through callbacks over `Vfs::FileSystem`, from a directory or a
[pack](glossary.md#pack) alike ([files, packs and mods](files-and-mods.md)). The callbacks read a
file a range at a time ([`ReadRangeOf`](files-and-mods.md#the-file-system)) into a read-ahead of
64 KiB, refilled when a read passes its end or a seek leaves it: music is read as it is decoded, a
page at a time, and a short sound as it is decoded whole, neither copied whole first. For streamed
music the callbacks run on miniaudio's job thread, which the file system's reads allow beside the
main thread's. Music `PlayMusic` starts is opened without asking its length
(`MA_SOUND_FLAG_UNKNOWN_LENGTH`), so it reads only its first pages before the call returns. A
playlist's piece is asked, for its crossfade: an MP3 with no frame count in its header (no Xing or
Info frame) is then read through once, every frame, on miniaudio's job thread (with no device, in
`Mix`) as the piece before it starts, not on the frame thread as its own turn comes. The list's
first piece is opened by `PlayPlaylist`, before it returns. A pack
stores sound files as they are (`PackOptions::storedSuffixes`), so a range of one is read in place rather than cut from the whole file. One a pack holds compressed, as an older
pack or one packed with other suffixes does, is read whole once as it opens (`FileInfo::compressed`),
rather than decompressed whole for every read-ahead. Every read is of the file found as the sound
opened, in its mount, never one put in its place or a mount's copy below it: a file changed since it was opened, as
[`ReadRangeOf`](files-and-mods.md#the-file-system) tells, or that is gone, fails to read, with a warning naming it. Music then ends where its read-ahead ends, rather than a decoder
reading bytes the checks never saw. A pack removed from the disk is not gone: the file system reads
the pack it holds open until a new one opens ([packs](files-and-mods.md#packs)), so its music plays
on, as every other reader of the pack still finds its files. A path that is not a valid virtual path (`../outside.wav`) is refused.

miniaudio decodes WAV, FLAC and MP3 itself, and Ogg Vorbis by stb_vorbis, a newer one than its own
sources carry, patched ([faults of others](faults-of-others.md#stb_vorbis)). A file's comments, a cover's picture among them, are passed over. Its libvorbis and libopus decoders are off, because each is a
system library found on one machine and not another ([build and gates](build-and-gates.md)). An Ogg file is the one kind
not streamed from its file: it is read whole as it opens, at most 64 MiB, about a millisecond for ten minutes of music, and held while it plays,
decoded a page at a time as the others are. So its length, which only its last page says, is known at once, and it is sought to the sample.
One cut short has the length of its whole pages. A game that decodes by the engine's miniaudio itself (`ma_decode_memory`, `ma_decoder`) has all of this but the check below. A file
is checked before miniaudio reads it ([what a loader checks](files-and-mods.md#what-a-loader-checks)),
through the same ranged reads, its size from the file system's `Find`; the WAV check asks for each
chunk's header alone, and its marks', so a long data chunk is passed over, not read. One refused is logged, naming
it, and counted as a sound that could not be played.

### Problems and counters

miniaudio's messages go to the engine's log under the `audio` category: a device's details at
debug, and one line at info saying which backend plays at what rate. `Problems` counts the
warnings and errors among them, every sound that could not be played and every sound whose file
changed or went as it streamed, once, with one warning. A problem counted inside miniaudio's
callbacks, a warning of miniaudio's or a streamed file's failed read, is counted before its line is
logged. A file refused as it opens is not: the open callback logs why, and the sound is counted as
not played when the play call that opened it returns. A log sink that throws inside miniaudio's
callbacks loses the line, never the count or the mix.
The smoke test fails
when it is not zero, since each is a sound the player would not hear.
`AudioCounters` (`Counters`) counts the sounds started on each bus, the sounds that failed, the
times what stands before a sound was asked, and how many sounds [rest](#sounds-nobody-hears) now, those left out by their [rank](#the-sounds-that-matter-first) among them.

## Using it

### Playing sounds in code

From `source/engine/audio/tests/AudioTests.cpp`, with the test content's sounds mounted and no
device:

```cpp
AudioSystem audio(scratch.Files(), {.output = Audio::Output::None});
audio.SetListener({0.0, 0.0, 0.0}, glm::dquat{1.0, 0.0, 0.0, 0.0});
const Audio::Falloff falloff{.minDistance = 10.0f, .maxDistance = 100000.0f, .rolloff = 1.0f};

// A UI sound, flat; a positioned one to the listener's right; streamed music.
const Audio::SourceHandle chime = audio.PlayFlat("ui/trade-filled.wav", Bus::Ui);
audio.Play("effects/docked.wav", Bus::Effects, {10.0, 0.0, 0.0}, false, falloff);
const Audio::SourceHandle music = audio.PlayMusic("music/drift.flac");

audio.SetBusVolume(Bus::Ui, 0.5f);
std::vector<float> buffer(2 * 4800);
audio.Mix(buffer);  // interleaved stereo, only with no device
audio.Update();     // once a frame: place sources, release the ones that ended
```

### Mapping an event to sounds

Two definitions on one event, from the same test: the docking sound placed at the event's
`station` entity, and a chime on the UI bus, flat, at half volume. `defs/sounds/docked.yaml`:

```yaml
version: 1
event: AudioTests.Docked
sound: effects/docked.wav
bus: effects
at: station
minDistance: 10
```

`defs/sounds/docked-chime.yaml`:

```yaml
version: 1
cue: event.AudioTests.Docked
sounds: [ui/trade-filled.wav]
bus: ui
volume: 0.5
```

The event type must be registered with Reflect, with `station` a field holding an entity. The
definitions are loaded, then played:

```cpp
Audio::RegisterTypes();
Sim::DefinitionRegistry definitions(scratch.Files());
definitions.Load<Audio::EventSound>(Audio::kEventSoundDirectory, {Audio::kEventSoundVersion});
Audio::EventSounds sounds(definitions);  // throws on a definition that names nothing

// Where presentation shows an entity; none plays the sound flat.
const Audio::PositionOf positionOf = [&](entt::entity entity) -> std::optional<glm::dvec3>
{
    if (entity == station)
        return glm::dvec3{10.0, 0.0, 0.0};
    return std::nullopt;
};
// The shell's part: what answers the cues, and an event sent as one.
for (const std::string &name : sounds.CueNames())
    cues.Listen(name, [&, name](const Cues::Cue &cue) { sounds.Answer(name, cue, {audio, scene, positionOf}); });
Scene::SendEvent(cues, Sim::SimEvent{1, entt::meta_any{TestDocked{ship, station, 1}}});
cues.Deliver();
```

A clip's event is a cue of its own name, heard from the entity that plays the clip:

```yaml
version: 1
cue: clamp.closed
sounds: [effects/docked.wav]
bus: effects
minDistance: 10
```

The ground sample's walker's step on earth, louder the faster it goes, in place of the common `step.yaml`
(`source/samples/ground/assets/defs/sounds/step-earth.yaml`):

```yaml
version: 1
cue: foot
match: {surface: earth}
sounds:
  - audio/effects/step-earth-1.wav
  - audio/effects/step-earth-2.wav
  - audio/effects/step-earth-3.wav
volume: 0.8
swell: {by: speed, least: 0.4, full: 3.5}
minDistance: 2
maxDistance: 60
```

A room's hum, heard while the world holds the tag, but not with the power out:

```yaml
version: 1
loop: true
all: [room.hangar]
none: [ship.power.low]
sounds: [effects/hum.wav]
```

In the shell, a game says which events the player hears by overriding this `App::Game` member
(`source/engine/app/include/jettison/app/Game.h`); the shell loads the definitions and answers the
cues:

```cpp
virtual bool Hears(const Sim::SimEvent &event) const;
```

### A mod that changes a sound

Event sounds are definitions, so a mod [patches](glossary.md#patch) one like any other. From
`source/engine/app/tests/MountsTests.cpp`, the content ships `defs/sounds/closed.yaml` with a
volume of 0.5, and a mod in the user's directory raises it with
`user/mods/louder/defs/sounds/closed.patch.yaml`:

```yaml
version: 1
volume: 0.9
```

A mod replaces a sound file itself by shipping a file at the same virtual path
([layering](files-and-mods.md#layering-definitions)).

### A sound on an entity

From the same audio suite: a looping sound on an entity, which starts once the entity has a world
transform and stops when the component is removed.

```cpp
Audio::SoundSources sources;
registry.emplace<Audio::SoundComponent>(
    station, Audio::SoundComponent{"effects/docked.wav", Bus::Effects, 1.0f, {.minDistance = 10.0f}});
auto &world = registry.emplace<Scene::WorldTransformComponent>(station);
world.matrix[3] = glm::dvec4{10.0, 0.0, 0.0, 1.0};
sources.Update(registry, audio);  // after the world transforms, before AudioSystem::Update
audio.Update();
```

### A vehicle's engine

The ground sample's rover (`source/samples/ground/assets/defs/driven-sounds/rover.yaml`): an idle that gives way
to the drive as it gathers speed.

```yaml
version: 1
minDistance: 5
maxDistance: 800
easeSeconds: 0.4
layers:
  - {sound: audio/effects/rover-idle.wav, restVolume: 0.5, fullVolume: 0.1, fullPitch: 1.5}
  - {sound: audio/effects/rover-drive.wav, fullVolume: 0.7, restPitch: 0.7, fullPitch: 1.4}
```

The game puts it on the proxy of the vehicle driven as the scene loads, or as the player gets into one, and sets its
drive in a frame system before `audio.update` (`GroundGame::DriveEngine`):

```cpp
scene.emplace<Audio::DrivenSoundComponent>(proxy).sound = "rover"; // as defs/vehicles/rover.yaml names it
// Each frame: the sample's own rule is its speed, a share of the most it is driven at.
scene.get<Audio::DrivenSoundComponent>(proxy).drive = speed / topSpeed;
```

A vehicle [on wheels](physics.md#vehicles-on-wheels) shows its speed and its engine's effort in the snapshot
(`Physics::WheelsShown`), for a sound that tells a climb from a coast.

Its own camera rig names the proxy as what carries it, so the player hears their own engine unshifted and
through no body of their own:

```cpp
scene.emplace_or_replace<Scene::CameraPoseComponent>(
    camera, pose.position, pose.orientation, 0.0f, proxy);
```

### Tuning by ear

For a tool that changes the sound of a level as it is heard, as the [sound lab](sample-game.md#the-sound-lab)'s panel does:

```cpp
Audio::RoomDefinition room = *shell.Rooms()->Definition("hall");
room.floor = "carpet";
room.seconds.reset();                          // worked out again, from what it is of
shell.Rooms()->Define("hall", room);           // heard within a tenth of a second, with no step
shell.Rooms()->WorkedOut("hall");              // what its numbers would be were none written
shell.Audio()->SetSurface("plaster", surface); // what a wall of it lets by
shell.Rooms()->DefineStructure("cabin", frame); // a structure's numbers, and a helmet's, worn or not
shell.Audio()->DefineHelmet("closed", helmet);
for (const Audio::HeardSound &sound : shell.Audio()->Heard())
	...                                        // each placed sound: by which way, how far, how loud, and its ring
```

`Define`, `DefineStructure` and `DefineHelmet` refuse, by a throw, what a file could not hold. A structure or a helmet whose pitches change fades out and comes back with the new ones, 50 ms, so it is quiet while a slider for them is drawn along. Nothing here is written to a file, and a surface's `absorbs` is the definition's alone: a room is made of another surface instead.

### In the shell

The shell makes the audio system at start-up with the content's duck rules, music pieces, sound ranks and surfaces, sets each bus and the rooms from the settings (`audio.master`,
`audio.music`, ..., `audio.rooms` in the config's user layer, 1 when unset) and how many sounds the walls give back (`audio.reflections`, 8 when unset), puts on the [headphones](#headphones) if `audio.headphones` is `true`, by the [head](#a-head-that-fits) the settings have, and plays `audio/music/drift.flac`
if the content has it, as the test content does. These console commands drive it:

```text
volume                 # prints every bus's volume
volume music 0.25      # sets the music bus, 0 to 4, and saves it in the settings
volume rooms 0.5       # sets how loud rooms ring, the same way
rooms reflections 2    # sets how many sounds the walls give back, 0 to 8, the same way
headphones on          # has sounds heard by the ears, for headphones, or "off", and saves it in the settings
headphones head small  # by another head: dummy, small, middle or large; it is saved too
headphones size 95     # how late its far ear hears, 70 to 130 in 100 of what was measured
headphones shadow 110  # and how much quieter, 50 to 150
helmet closed          # puts a helmet on the listener, by its definition's name; "helmet off" takes it off
music off              # fades the music out over a second; "music on" fades it in, "music" toggles
say guide audio/voice/hail.wav   # the scene's entity of that id says a line, its face moved by its clip
```

`--jack`, or `audio.output: jack` in the settings, plays [by JACK](#by-jack). `--no-sound` plays to the null backend, or with `--frame-step` to none; `--offscreen` implies it, and
`scripts/capture.sh` passes it ([app shell](app-shell.md)).

## Limits and open work

- An event's sound placed by `at` has what its definition says it [matters](#the-sounds-that-matter-first) and nothing of its entity's: it names the simulation's, and what matters is said of presentation's.
- One ray decides whether a sound is occluded, by any body: a crate as a wall, and within a room no sound bends
  round a corner; the ease alone softens it. The layers of a driven sound are asked about apart.
- A sound that comes from inside a body it is not known to be part of (an authored entity in a building) is
  always behind it: such a one says `occlusion: 0`. So is every sound for a listener inside a convex body
  not its own, as a [pick](physics.md#picking) from there hits it at once.
- A sound an event starts keeps the place it started from and has no velocity, so no Doppler. A turning body's
  parts have its centre's velocity, and a camera a sequence has hears no shift.
- The cost of the rays is not measured, only bounded and counted. Muffling costs some 2 µs a sound for 10 ms of mix.
- What a wall lets by is of the first body the ray meets, once, however many walls there are, and whatever stands before the first.
- A way is straight from door to door: round a bend within one room, and round the outside of a building, it goes through the corner. What stands before the last door still muffles it.
- A way's Doppler shift is that of the straight line.
- Past eight doors a sound comes through the wall alone. A street of many open doors is one room to the search, which holds each of them against every other.
- A sound at rest is asked its way every sixteenth `Update`, as its ring is, so one behind a door thrown open can come a quarter of a second late.
- A sound rings in one room, so one in a doorway rings in the louder of the two and not in both.
- Every box of a scene is held against every other of its sound each frame, and every door against every box: some 5 µs of the main thread for twenty of each and 50 for a hundred. Hundreds want a grid.
- A model that comes into a scene of thousands is looked at within some frames (512 a frame), and its rooms are heard from then on.
- What stands in a room is not counted in what is [worked out](#what-a-room-is-of), nor a door that is open.
- A room's walls are not looked for: a box is where it is put. A box that sticks out through a wall is heard out there, and [first reflections](#first-reflections) come as late as the box is large, a metre too wide being 3 ms.
- First reflections are of the listener's box alone, once each, off flat sides: not off what stands in the room, and off a side it is judged by the place straight before the listener whether there is a wall. In a room of several boxes they fade and come up again from one box to the next.
- A sound that begins between two `Update`s, and is mixed before the second, has the first 10 ms or so of its first reflections eased in.
- What a moving sound's Doppler shift does is in its first reflections too, over what their own ways' change does.
- What would better the rooms, in order, is in [environmental audio](environmental-audio.md#in-what-order).
- A structure is all of a piece: what is bolted to one end of it is as loud at the other, so a very large one is better several. The room it is heard in does not ring with it.
- One structure is heard at once, and by whoever is in its rooms alone, not by one who stands on it or holds on to it. Two that touch, as docked ones do, pass nothing from the one to the other.
- Sound crosses from air to a vacuum by all or nothing: air that thins as a hatch is opened is the game's to turn down.
- A helmet changes how sounds come to the listener and not where the listener is: a camera behind its wearer hears as they do. The structure is heard through its shell as all else is, though feet and hands would bring it past that.
- Headphones are one of four heads', made to fit by two numbers and not measured of the wearer, and nothing follows the wearer's own head but the camera.
- With headphones on, echoes are to a side by loudness alone, so they are heard within the head; and a first reflection from behind is not told from one ahead by its colour.
- An echo is looked for round the listener and not round the sound, so a cliff that a far shot stands under answers only by where the listener is.
- An echo is not muffled by what stands before it, nor by its sound's own muffling, and a sound that moves fast has no Doppler in it.
- Two echoes at most, and one bounce: a valley does not roll.
- What the air takes is worked out anew whenever the air changes, so a game that moves its weather does so by steps and not each frame.
- A duck rule is fixed as the system starts, and hears a peak, so a pop on the bus it listens to counts as speech for
  the length of its hold.
- A playlist is a list given in code: there is no playlist definition, and no shuffle (a game
  shuffles the list it passes). The shell plays its one piece, not a playlist.
- WAV, FLAC, MP3 and Ogg Vorbis only. An Ogg file is of one stream: one of several, end to end or beside each other, is refused, and so is one of Opus, `.opus` files with it.
- A sound at a set time is one played by code: an event's or an entity's has no `Due`. It is decoded as it is given, so a long one is not for the frame of a beat.
- Music by a clock has one tempo from end to end: a recording that wanders is as far off the clock as it wandered. A piece of more than two channels cannot go by one.
- By JACK the mixer runs in real time, where miniaudio's own locks, held for some instructions as a sound starts or stops, could have it wait for the game's thread. Not met yet.
- Live input is JACK's alone, at 48 kHz, and nothing keeps a microphone from howling but that it starts unheard. The [sound lab](sample-game.md#the-sound-lab) cuts a howl by its level and its pitch, which a game may copy.
- A loop held by several entities is one sound an entity, with no bound but the mixer's.
- A light's sound is as loud as the share of its light, not as its lumens: how loud a lamp is, is its definition's.

## Decisions

The settled decisions on audio are in [decisions](decisions.md#audio).

## Source

- `source/engine/audio`: the module. Its dependencies are `acoustics`, `core`, `math`, `reflect`, `vfs`, `cues`, `sim` (it
  reads definitions, and nothing in `sim` sees it), `scene` (world transforms) and
  `animation` (`SpeechComponent`).
  miniaudio is a private library.
- `source/engine/audio/include/jettison/audio/AudioSystem.h`: buses, sources, music and
  playlists, falloff, the listener, output, `Mix`, counters.
- `source/engine/audio/include/jettison/audio/EventSounds.h`: `EventSound` and `EventSounds`.
- `source/engine/audio/include/jettison/audio/SoundSources.h`: `SoundComponent`, `MattersComponent` and
  `SoundSources`.
- `source/engine/audio/include/jettison/audio/DrivenSounds.h`: `DrivenSound`,
  `DrivenSoundComponent` and `DrivenSounds`.
- `source/engine/audio/include/jettison/audio/LightSounds.h`: `UpdateLightSounds`.
- `source/engine/audio/include/jettison/audio/DuckRules.h`: the duck rules' definitions; `src/DuckNode.h`, what
  lowers the buses in the mix.
- `source/engine/audio/include/jettison/audio/SoundRanks.h`: the ranks' definition; `tests/RankTests.cpp`, their suite.
- `source/engine/audio/include/jettison/audio/LiveInput.h`: what a game listens to and treats of [live input](#live-input); `src/LiveInputNode.h`, that in the mix; `src/JackClient.h`, the machine's JACK.
  `tests/FakeJack.cpp` is the suite's own JACK.
- `source/engine/audio/src/MixClock.h`: the frame the mixer is at by the steady clock; `source/engine/time/include/jettison/time/MusicClock.h`, tempo and place in the music.
- `source/engine/audio/include/jettison/audio/MusicPieces.h`: the pieces' definitions; `src/ClockedMusic.h`, a piece as it goes by the clock, resampled or by a game's `MusicStretcher` (`AudioSystem.h`); `tests/MusicTests.cpp`, how far that and a sound at a set time (`Due`, `AudioSystem.h`) are off.
- `source/engine/audio/src/PitchResampler.h`: what the mixer pitches a sound with, miniaudio's own sums in less time.
- `source/engine/audio/include/jettison/audio/Rooms.h`: the rooms' definitions, their doors, and what is heard of them where the listener is;
  `src/RoomNode.h`, the three heard in the mix.
- `source/engine/audio/src/SoundWays.cpp`: the way a sound takes through the doors, `Rooms::WayOf`. `source/engine/audio/include/jettison/audio/SurfaceSounds.h`: what a wall of a surface lets by.
- `source/engine/acoustics/include/jettison/acoustics/Reflections.h`: what six walls give back of a sound, with no mixer in it; `source/engine/audio/src/ReflectionNode.h`, the voices of the sounds given back.
- `source/engine/audio/include/jettison/audio/Structures.h`: the structures' and the helmets' definitions; `src/ModesNode.h`, the one of each that is heard in the mix; `src/MuffleFilter.h`, how a sound is muffled, and the shell.
- `source/engine/acoustics/include/jettison/acoustics/Modes.h`: what a thing with a few pitches of its own makes of a sound, with no mixer in it.
- `source/engine/audio/include/jettison/audio/Echoes.h`: what answers round the listener; `src/EchoNode.h`, the two heard in the mix.
- `source/engine/acoustics/include/jettison/acoustics/Ears.h`: what a head makes of a sound from each side, and the filter that gives it to the two ears; `source/engine/audio/tests/HeadphoneTests.cpp`, which sounds go by it; `source/engine/app/include/jettison/app/HeadSettings.h`, whose head the settings keep.
- `source/engine/acoustics/include/jettison/acoustics/Air.h`: what air takes from a sound, and the filter that takes it.
- `source/engine/acoustics/include/jettison/acoustics/Reverb.h`: how a room rings, with no mixer in it, and
  `tests/ReverbTests.cpp`, its measures.
- `source/engine/scene/include/jettison/scene/SimProxies.h`: `CarriedBy` and `CameraCarriedBy`.
- `source/engine/app/include/jettison/app/Obstruction.h`: what stands before a sound, by a ray.
- `source/engine/audio/tests/AudioTests.cpp`, `ClockTests.cpp`, `RoomTests.cpp`, `EchoTests.cpp`, `JackTests.cpp` and `LiveInputTests.cpp`: the suite, mixed with no device.
- `source/engine/app/src/Application.cpp`: the shell's use (`InitAudio`, `DeliverCues`,
  `UpdateAudio`, the `volume` and `music` commands).
- `source/external/CMakeLists.txt`: miniaudio's version and build options.
- `source/test/content/audio`: the test content's sounds, synthesised by
  `scripts/make-sample-sounds.py` (which also writes ones the test content no longer keeps).
