# Streaming a world

How a world too large to load at once would work here
([J154](kanban/03-done/process/p2-dl-j154-streaming-a-world-designed.md)). It is a design, and of it
what a [save](#saves) needs is built
([J160](kanban/03-done/simulation/p1-ft-j160-authored-things-known-by-name.md)), and what ground does. Ground came first: its
[clusters](terrain.md#clusters) are drawn by it
([J136g](kanban/03-done/rendering/p6-ft-j136g-ground-in-many-tiles.md)), and their collision and
navigation are held by [keepers](physics.md#keepers)
([J162](kanban/03-done/simulation/p3-ft-j162-ground-held-by-keepers.md)); the rest waits for a game.
It is written now so that what is built before it does not stand in its way. Read
[simulation](simulation.md) and [physics](physics.md) first.

A world is streamed twice, by two rules that never meet. The [simulation](glossary.md#simulation)
holds the ground that the things in it need, by its own state.
[Presentation](glossary.md#presentation) loads what its camera sees. Everything below follows from
keeping the two apart.

## The answers

| Question | Recommended |
| --- | --- |
| What is a piece? | A place by name, with a box: a definition for the simulation, and a [group](scene.md#groups) to draw |
| The simulation, with nobody near | Everything with a state stays in the world. Only still ground leaves physics, and what moves on it stops |
| Collision before what stands on it | Pieces are held by saved state, settled as the step begins. A step waits for a file that is late |
| Saves | What play changed, by name. Still parts are always the content's |
| The network | A client holds the content already, and is told only what changed |
| The far view | One far model a piece, made by the cook and always loaded, but for ground past 16 km |
| Mods | A piece is files, so mods add and patch it as they do any other |

## What a piece is

**A piece is a place by name, with a box in one [frame](glossary.md#frame-coordinates).** A harbour,
a farm and a cluster of ground are each one. It has two files, because two sides read it:

- **Its definition** (`defs/pieces/harbour.yaml`), which a server reads: its frame, where it
  stands, its box, its still parts by their [collision files](physics.md#a-models-collision-shape),
  and the things in it that have a state, such as a door or a crate.
- **Its group** (`groups/harbour.yaml`), which only a client reads: models, lamps, sounds.

A [group](scene.md#groups) gives the simulation nothing by itself. Were they one
file, a mod that recolours a lamp would change the
[world content](files-and-mods.md#the-servers-world-content) a client must share with its server.

A piece stands still in its frame. A deck that moves is a vehicle, always there.

Open ground is cut into [clusters](terrain.md#a-large-world) of 4 by 4 tiles, each a piece named by
its row and column, so a grid is a way to name pieces and not a second kind. All the definitions
load at the start; they are small.

**Who wants it?** Each side asks for itself, by the box:

- The simulation, by its **keepers**: entities the game marks with a distance, such as a player's
  character or a ship in flight. Never a camera.
- Presentation, by its camera's distance and the piece's size on the screen. It may load or drop
  any piece at any time, since nothing in the simulation can tell.

*Rejected:* a grid alone, since a mod cannot patch a cell that has no file, and a building across an
edge belongs to nobody; a group alone, since a server reads no scene.

## The simulation

**Everything with a state is in the world always.** A door, a crate, a trader and a crop are
entities from the first step to the last, near a player or not. What comes and goes is:

- a piece's **still parts**: one static body for each [layer](physics.md#layers-and-groups) they are
  in, a compound of them all;
- the **motion of the things that move** in it. Each stays in physics as a static body where it is, and goes
  on as it was going once the ground is held ([keepers](physics.md#keepers)).

One rule covers both: *nothing has a moving body where the ground is not held.* A crate that would
roll into a piece not held stops at its edge and goes on when the piece is held (the
user's, 2026-12-27).

The design first had such a body taken out of physics, as a [passage](transit.md#passages) takes one out. That was
wrong at the edge, where the ground beside it is held and things still move: what lay on it would fall, what
came by would pass through it, and it would be made again inside whatever had come to stand there. A static body
costs a record in the step and the save, and none of that happens.

**With nobody near, life goes on without bodies.** A trader's journey is a passage. A crop or a
machine is counted from the clock. A guard's round is where the clock says it is. All are formulas
of the clock, as [quiet steps](simulation.md#quiet-steps-and-fast-forward) ask. The game writes such
rules; the engine has the parts. A thing that needs its body far from any player, such as a car
driven by its wheels, is marked a keeper and pays for its ground.

**What is held is state.** A piece is held once a keeper is within the near distance of its box, and
let go once all are past the far one, so that walking along an edge does not make and drop it over
and over. So whether it is held depends on what came before, and is saved and hashed, on an entity
the piece has. It has to be, for a second reason: physics gives a body the lowest free index
(`FrameWorld::Allocate`), and Jolt promises the same results only for the same identifiers. Two
machines must therefore make the same bodies in the same step.

**The first form holds every piece, always.** The far distance is then the whole world, and nothing
comes or goes. That may do for longer than it sounds. A height field takes 4.1 bytes a sample
([measured](terrain.md#measured)), and its definition, kept beside it, 2 more:

| Ground, a sample a metre | In memory |
| --- | --- |
| 4 km by 4 km | 105 MB |
| 8 km by 8 km | 420 MB |
| 16 km by 16 km | 1.7 GB |

So up to 8 km a game may stream only what it draws, and take none of the risk below. Past that it
needs [keepers](physics.md#keepers), as built, with which one group of players holds four clusters at most, 18 MB, however
large the world is.

*Rejected:* pieces by a camera, which differs by machine; stopping a piece and running it fast when
somebody comes, which hitches as they arrive and stops a farm nobody visits; a world each for far
places, since the world is one.

## Collision before what stands on it

The step does it, in this order, and physics' own order needs no change
([the physics step](physics.md#the-physics-step)):

1. A system before `flight` finds what the keepers want, and marks pieces held or let go.
2. Physics makes and removes bodies, as its second stage, before anything moves.
3. Everything moves.

So there is no step in which a body is over ground that is missing. All players are keepers in the
one world, so the server holds the ground of all of them by the same rule.

**A step never asks whether a file has arrived.** A reader fetches and builds the shapes a wider
distance out, beside the step. That distance is a setting and not state, for it changes only how
often a step waits. When a piece is wanted and its shape is not there, the step reads it and waits.
Late is slow, and never different. The player sees a hitch, even where the world steps
[beside the frame](app-shell.md#the-frame), since the next frame waits for the step; so reading
ahead has to be generous.

- **The near distance** is short: what a thing meets in a step, and as far as the game's casts and
  steering look. A cast into a piece not held finds nothing, on every machine alike.
- **The distance read ahead** is speed times the slowest read: at 50 m/s and 2 s, 100 m.
- **A portal** knows its exit as it is entered, so the far side is read during the trip.
- **Memory never refuses a piece**, since machines differ. A game bounds its keepers instead.

*Rejected:* holding a player still until the ground is in, which makes the state depend on a disk;
announcing a piece as a command some steps ahead, which still has to wait if it is later than that.

## Saves

**A save holds what play changed, and the content gives the rest.** The world's save stays whole and
in one part: the entities, their components, and which pieces are held. There is no file a piece.
Since things with a state never leave the world, a piece that is away is saved as one that is not.

Each thing made from content carries the piece and the name it has there. After a load:

| | What the world takes |
| --- | --- |
| A still part | The content's, always. A new version of a wall is simply there |
| A thing with a state | The save's, where it stands included |
| A thing new in the content | Made, as at the start |
| A thing play destroyed | Stays gone: the save lists the names of those by piece |
| A thing the content dropped | Goes, and the log names it. A game that would keep it says so |

This much [is built](persistence.md#a-save-and-a-changed-level), for a game that says what its content has.

A new wall may stand where a player left a crate. Physics pushes them apart; a player inside one is
for the game to move.

*Rejected:* the content's version of a changed piece winning whole, which loses a player's work; the
save's winning whole, as it does today, so that a mended level never reaches a save; a file a piece,
which could be half old after a crash.

## The network

**A client is never sent a piece.** It holds the same content, checked as it joins
(`Host::ContentDifference`), and loads by its own camera. The server's view for a session, which is
already [the game's](networking.md#snapshots), says what is in the pieces about that player: each
thing by its piece and name, never by an entity's number.

A client may draw a piece the server has told it nothing of. It is drawn as authored, but for what
shows from far off, such as a tower that fell. Those are few, so every session is sent them all,
reliably, as it joins and as they happen.

A client that [predicts](simulation.md#prediction) holds pieces in its own small world by the same
rule, its vehicle the only keeper. A save a step stays affordable, as a piece is a body or two.

*Rejected:* sending the pieces, which are far larger than their changes; telling every client
everything, which outgrows a view's 256 KiB and shows a cheat what is behind each door.

## The far view

**Each piece has one far model, and all of them are loaded as the world is entered,** but for ground
past 16 km. The [cook](glossary.md#cook) makes it from the group: the still models as one,
simplified to a set size, their colours in one small texture. It is drawn until every model of the
piece is in, then gives way by the fade the levels of detail have, so a piece is never seen half
there.

Lamps in a piece that is away light nothing; the far model glows where they are. Ground beyond the
near clusters is each cluster's far model, cooked from its heights, and past 16 km a coarser one for
4 by 4 of them ([terrain](terrain.md#a-large-world)). Within a piece that is in,
[geometry](rendering.md#streaming-meshlets) and [textures](rendering.md#streaming-textures) stream
as they do now.

*Rejected:* pictures of each piece, wrong as soon as one flies over it (they suit single
[plants](kanban/01-to-do/rendering/p6-ft-j136d-far-stand-ins-for-plants.md)); fog to hide the edge,
which is a look and not an answer.

## Mods

**Nothing new.** A new piece is a new file. A change is a
[patch](files-and-mods.md#layering-definitions), matched by each part's name, so two mods that
change one piece both apply. Where both set one field the later mount wins, as with any definition.
This is why the still parts are a list in the definition, put together as the piece is read, and not
one shape baked for the whole: two baked files could not be merged.

A mod that moves a wall changes both files, and should bring a far model made again. The check that
[J153](kanban/01-to-do/runtime-and-platform/p3-ft-j153-what-agents-and-editors-work-through.md)
plans is the place to say where a definition and its group disagree.

*Rejected:* refusing two mods on one piece, which would leave a popular town to one of them.

## What today's code makes hard

Paths are under `source/engine/` but for the sample's. *Now* is cheap and prevents a dead end;
*later* waits for a game, and is an addition whenever it comes.

| File | What it does today | When |
| --- | --- | --- |
| `scene/src/Scene.cpp` | `Scene::AddGroup` reads and makes the group on the caller's thread | Done in J144 but for that: later, once a piece is large enough to be felt |
| `physics/src/PhysicsWorld.cpp`, shapes | `DefineShape` is for the start, and never let go | Done in J162: a [piece's](physics.md#pieces) is read by name and let go |
| `physics/src/PhysicsWorld.cpp`, `Step` and `Save` | Walk and write every body, still ones too | Later: a body or two a piece keeps them few |
| `jobs/include/jettison/jobs/IoWorker.h` | One thread, in the order asked, so ground would queue behind textures | Done in J162: a world with keepers has a reader of its own |
| `host/src/WorldContent.cpp` | Reads every byte of the world's content to compare it | Later: a digest the packer writes |
| `sim/src/Snapshot.cpp` | Copies every entity's transform each step, however far | Later, once measured |
| `app/src/Application.cpp` | `LoadScene` holds a full fade until every model is in | Later: kept for the first pieces; the rest have far models |
| `render/src/vulkan/Renderer.cpp` | A new scene generation drops particles and fades | Nothing: a group coming in is not a new generation |

What is no trouble: positions are doubles, bodies a frame are a setting, a view is the game's, and
models nothing draws are let go when memory is short (`ModelCache::EvictIdle`).

## When a game asks

1. The definition and the group, every piece held, and presentation streaming by its camera.
2. Far models in the cook.
3. Shapes read by name, and the reader beside the step.
4. Keepers, only when the ground no longer fits. A test runs one world with the files slow and with
   them fast, to the same hash after every step.

To measure first: a step, a save and a capture with ten thousand still bodies, and the slowest read
of a piece from a cold disk.

## Cards

| Card | Priority | What |
| --- | --- | --- |
| J160 Authored things known by name | Done | So a save and a changed level can agree |
| J136g Ground in clusters | Done | The first two steps, for ground |
| J162 Ground held by keepers | Done | The last two, for ground |

[J144](kanban/03-done/content-and-mods/p2-ft-j144-groups-placed-as-one.md) (a group comes and goes as
the scene runs, and gives the simulation nothing) and
[J136a](kanban/03-done/rendering/p0-ft-j136a-terrain.md) (a cluster is a piece) are done, as is
[J156](kanban/03-done/simulation/p3-ft-j156-navigation-meshes.md) (a mesh a cluster, held with its ground since J162). Streaming other than ground's has no card: the game that needs it calls
for it.
