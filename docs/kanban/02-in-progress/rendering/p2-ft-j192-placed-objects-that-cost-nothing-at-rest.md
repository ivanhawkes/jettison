---
title: 'Placed objects that cost nothing at rest'
description: 'Tens of thousands, loaded off the main thread'
date: '2026-12-28'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies:
        - p6-ft-j136g-ground-in-many-tiles
    references:
        - p2-ft-j144-groups-placed-as-one
        - p6-ft-j136d-far-stand-ins-for-plants
        - p1-ft-j171-pipelines-made-off-the-frame
---

The crates, lamps, walls and rocks of a level: tens of thousands loaded about the camera, that hold no frame up as they come and cost
nothing while they stand.

<!--more-->

The user's, 2026-12-28: a real level has "perhaps 10s of thousands or more of them, that will add up". Today `Scene::AddGroup` reads and makes a
cluster's [group](../../../scene.md#groups) on the thread that asks, and each object is an entity that a frame walks, places, culls, batches
and uploads, moved or not.

## What remains

- **At rest, nothing:** a frame in which nothing of a still object changes costs the main thread nothing for it.
- **As now:** a broken file is logged and the far model stays; a group is read again as its file changes; who needs a group whole at once gets it
  (`LoadScene`, tests, a sequence's cut); and one let go while it is read, or asked for again, is right.
- **Whatever else a cluster's arrival does at once** on the main thread, where it is 10 microseconds a frame or more.
- **As a cluster goes,** all under it is destroyed in one frame, after a walk of every parent in the scene for each of its tiles and groups: some 14 ms of the
  main thread for 4,000 objects and 47 for 20,000 (roughly, on a machine in use).
- **A cut** to a place whose clusters are not loaded still reads and places their groups in its one frame, since whoever cuts there is to get them whole. That and the 5 ms
  below cannot both hold, so a sequence, which knows its next shot, is to have the clusters of where it cuts to loaded ahead, a share a frame as a traveller's are.

## Measured by

Levels (`scripts/make-placed-objects.py`) of 10,000, 50,000 and 100,000 objects of 100 models in the clusters loaded about the camera, 40 in a hundred of them in one cluster:
what they cost at rest, the worst frame as the dense cluster comes and as it goes, and how long it takes to come.

**Done when** 50,000 at rest take under 0.1 ms of the main thread a frame, no frame is over 1 ms longer as a cluster comes in or goes, both by those
levels, and every capture and world hash is as it was.

The crossing of the 8 km ground is held to 5 ms of CPU a frame at the worst, its start and the cut back to it included.

## Where it stands (2026-12-28)

**Step 1 is built:** a cluster's groups are read beside the frame and made a share a frame ([groups](../../../scene.md#groups),
[clusters](../../../terrain.md#clusters)). What it settled:

- **By a count and not the clock:** 256 parts a frame at most, one cluster at a time in the order asked, then its tiles. The entities, their order and their ids are what
  placing at once makes, however fast the reader is, which a test holds.
- **No hash or capture can move.** The entities are the scene's, which the simulation never sees; and where loads are settled (`--frame-step`) all is placed at once as before.
- **At once too** for a cluster first asked for when it is near enough to be drawn: a scene's first frame, a cut, a teleport. A camera that travels has 250 m before that.
- **A cluster let go** drops what was read or made of it. One asked for again is read again, not taken over from the reading under way: the 20 m of slack makes that rare.
- **A group's file may be 16 MiB,** as the dense cluster of 50,000 objects is 4: at 1 MiB it was refused, and its far model stood for it.
- **Steps 2 to 4 part a group in two** where `Scene::Read` has it whole on the reader, before it hands over the `Scene::File` that `Scene::Make` places.

Release, the 5060 Ti at 1440p, `stress-come`, everything else stopped, one run of each, 2026-12-28, in milliseconds:

| Worst frame, before and after | 10,000 objects | 50,000 objects |
| --- | --- | --- |
| Groups on the main thread, as the dense cluster comes | 220 to 0.5 | 1,169 to 0.6 |
| The whole frame, travelling in | 226 to 15 | 1,182 to 45 |
| `terrain.stream`, as a cluster goes (unchanged) | 9 | 41 to 48 |
| Groups, at the cut back | 429 to 301 | 2,234 to 1,560 |
| Groups, in a scene's first frame | 517 to 307 | 2,733 to 1,628 |

Of the 45 at 50,000, `terrain.stream` is 25 and the render 10. The 25 are not groups: something else of the arrival, or a cluster that goes in that frame, still to be looked for. Roughly, on a machine in use, the
dense cluster is whole 0.6 s after it is asked for at 10,000 objects and 3.6 s at 50,000, of which the reading is 0.4 and 2.0.

**The arrays are built,** [step 1 of the one design](#still-things-one-design): `Scene::StillThingsComponent`, drawn by the CPU, and the sample's wood is one ([still things](../../../rendering.md#still-things)). What it settled:

- **The GPU's copy** may be kept by the pointer to a model's array (`StillModel::places`), which is const: a new pointer is new things, and nothing else is.
- **A key** is the holder and the thing's place among all of its things, so what is remembered of a thing, its fade and its last place, goes by the arrays alone.
- **The order drawn is the arrays',** before every entity's. The canopy sums the trees' leaves in float by that order: the wood the other way round moved 10 of 518,400 pixels of `wood-edge` by a level at most, and nothing else did. So the sample
  puts its last tree first, as its entities were drawn. The GPU's choice must still give the canopy its trees, which now come from the draws (`Renderer::WriteCanopy`): from the arrays, as they come and go.
- **A place in float is not quite one in double:** what is worked out of it, a thing's scale and bounds, is off by the last place. It moves no reference view, and 3 of 518,400 pixels standing in the wood (`wood`, on lavapipe) by a
  level: entities whose transforms are rounded so give the new picture to the byte, and entities as they were the old one.
- **What is under an outline or a mask with its holder** is inside it, as an entity would be. The GPU's choice has either such a holder drawn by the CPU, or its bits in the batch.
- **Nothing marks a thing as out.** The arrays are const, so that is a list of its own, with step 3.

**The rest of the one design is not built.** It comes from reading the code. The trees chosen by the GPU (J136d) take the same store and the same pass.

**The crossing,** on the 5060 Ti at 1440p, three runs: CPU 2.9 to 3.2 ms at the median, 6.8 to 7.1 at the 99th of a hundred, 10 to 15 at the worst.
What its long frames are:

- The cut back to the start, 20 to 22 ms: groups 14 to 17, the rays' structures 1.9, the rest the render.
- A cluster's arrival: a tile's model placed in 4.1 ms, its ray structures 4.8, a plants texture 3.0.
- Frames of 8 to 10 ms in which nothing arrives and the render alone is long: why is not known.

### What an object costs a frame today

Each is an entity with an id, a transform, a mesh and a rig. Each frame, moved or not, all of these go over it:

- `SceneUpdateSystem::Update`: its rig, and its place in the world.
- `CollectDraws`: its mesh, stand-in, outline and mask looked up, and a draw made of it.
- `SelectLods`: its last level found and its next chosen.
- `WriteInstances`: culled for the view and each cascade, sorted into batches, written out.
- `WriteMotions` and `WriteRays`: its draw gone over again.

Much of that is on the workers, but between them are passes over every draw on the main thread, so its share grows with the number of objects too.

### Design

**1. Read off the thread.** Built, as [above](#where-it-stands-2026-12-28). `AddGroup` stays for whoever needs a group at once.

Steps 2 to 4 are [below](#still-things-one-design), one design with the trees'.

## Still things, one design

For any still thing with a model, the [trees](../../01-to-do/rendering/p6-ft-j136d-far-stand-ins-for-plants.md) among them. Settled on 2026-12-28 from the code; **its first step is built**, and nothing after it.

**What it is for.** 10,163 trees cost the CPU some 13 ms a frame and the GPU 5.5. Afterwards the CPU's cost goes by models and clusters, and not by things.

**The scene owns the arrays.** One component on a cluster's group, or on whatever else holds still things, has them by model: for each its place, turn and scale from the holder, 48 bytes, never written again. The holder's
own transform places them all, so they may ride a ship. A model's rig is posed once for all its things and not for each. The renderer keeps a copy on the GPU, sent once as the
component comes.

**What stays an entity:** what moves, is animated, outlined, transparent or a screen, has a child, or is named by anything in its group. A game or a sequence that names a still thing has it made an entity in that frame, whole and not faded
in, and its place in the array is marked as out, which is sent before that frame is drawn. It does not go back until its group is read again. A change made to a level is in the placement's `changes`, as any part's is, so saving has nothing new.
A pick is a ray of the physics' and asks the renderer nothing.

**Two ways to draw them, one the proof of the other.** The CPU can make a draw of each, as it does of an entity. That is built first, stays for devices and materials with no meshlets, and is what the GPU's choice is compared with.

**The GPU's choice,** a compute pass before the prepass:

1. A model is drawn in up to three *ways*: its mesh by meshlets, a tree's parts, its pictures. The CPU lays out a region of the frame's instances for each model and way, as long as the things it could hold, when a cluster comes or goes. So where
   a batch starts is the CPU's to know, and only its count is the GPU's.
2. Each thing is tested as `WriteInstances` tests a draw: the view, its size, the horizon. It marks the ways it is drawn in. A tree between its parts and its pictures is in both, dithered by distance (`TreePartsShare`), and a mesh's cut has no
   level of its own to change. So nothing is remembered a thing. What fades in as it loads does so by model and cluster.
3. A running sum over the marks, in the arrays' order, gives each its slot. The picture is so the same every run, with no atomics.
4. The instance and its motion are written after the CPU's in the buffers there are now, so no shader that draws changes. The last frame's place is the holder's last transform.
5. An indirect draw of mesh tasks for each run of rows `MeshletDispatches` would make of the whole region, with the rows the count leaves it, or none.

**Object IDs** go on from the CPU's draws by the running sum, since the pictures find their own pixels by them. The sixteen bits hold 65,535 in the view, as today. Ambient occlusion reads a still thing's lift from its instance.

**What textures and levels are wanted:** the pass keeps each model's nearest distance, the least of its things', which is read back as the meshlets' pages are. Until it is, the renderer says it is streaming, so captures wait.

**Left out until a measurement asks for it:** chunks of things culled together, and things hidden by the depth pyramid before their meshlets are.

**The steps,** each of use alone:

1. **The arrays,** drawn by the CPU, with the sample's wood in them. **Built.** Done when every reference view is the same to the byte.
2. **The view by the GPU.** Done when ten thousand trees take under 0.1 ms of the CPU, the GPU is no slower than now, the kept things are the CPU's own by a test that runs the pass, and any reference view that moves does so only where two depths tie.
3. **A group parted in two** by step 1's reader, and a thing taken out by its name.
4. **The cascades:** the same pass with their planes.
5. **The rays:** the pass writes the structures' instances and their records, those out of range marked inactive. Building over 10,163 is 0.17 ms; what 50,000 take is measured first, and if it goes in step (some 0.8), small things far off are left
   out by size over distance.
6. **Trees thinned out** where each is a few pixels (J136d).

### Figures still to be taken

None at 10,000, 50,000 or 100,000 counts yet. One rehearsal on lavapipe at 10,000 took 555 ms to read 12 groups in one frame, 240 of them the dense
cluster's 4,000 objects.

1. **The ground:** `scripts/make-wide-ground.py`, cooked with navigation (some 17 minutes), its content in `build/wide-ground/content`.
2. **The levels:** `python3 scripts/make-placed-objects.py <repository> build/stress 0 10000 50000 100000`, each a content directory of its own.
3. **The build:** Release with `JETTISON_PROFILE` on, and the ground sample. The machine quiet, three runs of each.
4. **Standing there:** `ground --content build/stress/stress-50000 --offscreen --gpu 5060 --window 2560x1440 --run "log frames debug" --run
   "slow_frame 0.001" --run "sequence stress-still"`, with `--run "@40s quit"`. `tracy-capture -s 38` beside it gives the zones; without `-s` the
   app does not end. Each figure less that of `stress-0` is what the objects cost.
5. **Coming and going:** the same with `stress-come`, in which the camera nears the dense cluster for 20 s and draws off for 10: the worst frame of each,
   and the time from the group's first frame to its last.
6. **Ten thousand trees,** each step of the one design against the one before: `Wood.cpp` with 90 columns and 114 rows, 2 m apart and straying 1 (`kColumns`, `kRows`, `kApart`, `kStray`), `--run "wood on" --run "sequence wood-edge"`, and
   the medians of `scene.update`, `render` and `render.collect` after ten seconds (`tracy-capture -s 22`, `tracy-csvexport -u`). The arrays have not been timed: the machine was in use.
7. **The long render frames** of the crossing (`sequence whole`, on the ground of step 1): finer zones inside the render, in a build for that alone.
