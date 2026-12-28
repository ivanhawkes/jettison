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

- **Off the main thread:** the group's file read, parsed and checked on a reader, with all that is worked out from it. The registry is the
  main thread's, so only what it must hold is made there, a share a frame, and the group is shown once it is whole.
- **At rest, nothing:** a frame in which nothing of a still object changes costs the main thread nothing for it.
- **As now:** a broken file is logged and the far model stays; a group is read again as its file changes; who needs a group whole at once gets it
  (`LoadScene`, tests, a sequence's cut); and one let go while it is read, or asked for again, is right.
- **Whatever else a cluster's arrival does at once** on the main thread, where it is 10 microseconds a frame or more.

## Measured by

Levels (`scripts/make-placed-objects.py`) of 10,000, 50,000 and 100,000 objects of 100 models in the clusters loaded about the camera, 40 in a hundred of them in one cluster:
what they cost at rest, the worst frame as the dense cluster comes and as it goes, and how long it takes to come.

**Done when** 50,000 at rest take under 0.1 ms of the main thread a frame, no frame is over 1 ms longer as a cluster comes in or goes, both by those
levels, and every capture and world hash is as it was.

The crossing of the 8 km ground is held to 5 ms of CPU a frame at the worst, its start and the cut back to it included.

## Where it stands (2026-12-28)

**Nothing is built.** The design below comes from reading the code. The trees chosen by the GPU (J136d) want the same store and the same pass, so
the two are put together before either is built.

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

**1. Read off the thread.** A reader thread reads, patches, parses, completes and checks a cluster's group, and hands over what is ready to be
placed. It keeps group files of its own, taken over with the group, as `Scene`'s are the main thread's. A cluster let go meanwhile drops
the result; one wanted again takes the read under way. `AddGroup` stays for whoever needs a group at once.

**2. Still objects are not entities.** The reader parts a group in two. An object with an id, a transform, a model and a parent that stands still,
and nothing else, which nothing in the group names, is a still one. Still ones go in arrays by model, placed against their cluster's corner, held
by one component. The rest are made entities as now, a share a frame, in the file's order, and the group is shown once all are. A still object that a
game or a sequence names is made an entity then, and its place in the arrays put out.

**3. Chosen on the GPU.** The renderer uploads a cluster's arrays once. A compute pass culls for the view and each cascade, picks levels, and writes
the instances and the indirect draws by model and level. The main thread records by model and level, however many objects there are, and gives
each cluster's corner against the camera.

**4. Rays.** The same pass writes the still objects' instances for the rays. What building the structure over 50,000 each frame costs the GPU is
measured first: it may have to hold near ones only.

What is hard:

- **The same picture every run:** instances in slots counted out in a fixed order, and not as the GPU's threads finish.
- **Cross-fades** need each object's last level and when it changed: an entry an object, on the GPU.
- **The levels a model wants loaded** are the main thread's to ask for: read back some frames late.
- **Picks and outlines** know a draw by its entity: a still object is known by its cluster and its place there.

Each step stands alone: the reader; the arrays, drawn the way draws are today; the view on the GPU; the shadows; the rays.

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
6. **The long render frames** of the crossing (`sequence whole`, on the ground of step 1): finer zones inside the render, in a build for that alone.
