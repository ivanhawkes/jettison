---
title: 'Placed objects that cost nothing at rest'
description: 'Tens of thousands, loaded off the main thread'
date: '2026-12-28'
author: Ivan Hawkes
params:
    completionDate: '2026-12-29'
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

## What it came to

Closed on 2026-12-29 **with its bar not met**: 50,000 objects at rest take some 3 to 5 ms of the main thread, and not 0.1, where they took over 50. What they cost goes by their 100 models and no longer by the things, and [where it ended](#what-goes-by-the-models)
says why it was left there. No world hash moved. One capture did: [`ground-hill`](../../../../source/test/frames/views.txt)'s reference has its still things where their rows put them.

What is left is on other cards: a cluster's coming, its going and a cut, with the 5 ms of the crossing, on [J199](../../01-to-do/rendering/p3-ft-j199-clusters-come-and-go-in-short-frames.md), and the sixth step of the design, trees thinned out far off, on
[J136d](../../01-to-do/rendering/p6-ft-j136d-far-stand-ins-for-plants.md).

## Measured by

Levels (`scripts/make-placed-objects.py`) of 10,000, 50,000 and 100,000 objects of 100 models in the clusters loaded about the camera, 40 in a hundred of them in one cluster:
what they cost at rest, the worst frame as the dense cluster comes and as it goes, and how long it takes to come.

**It was to be done when** 50,000 at rest take under 0.1 ms of the main thread a frame, no frame is over 1 ms longer as a cluster comes in or goes, both by those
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

**The view is chosen by the GPU,** [step 2](#still-things-one-design): [how](../../../rendering.md#still-things-chosen-by-the-gpu). What it settled, besides what the design now says:

- **A holder's things of one model** are the GPU's or the CPU's whole, so a batch is never of both. An outline or a mask on the holder has them the CPU's, and so does a material still loading, by which it comes in as it did.
- **The draws of what the GPU chooses** are still made, after the view's, in a frame with cascades or rays: those take them as before, until steps 4 and 5. A frame with neither makes none.
- **No drawing shader changed,** nor what a device must have: a count of nothing is a draw of no workgroups. The mesh tasks are laid out for as many things as may be in the view by their groups.
- **An outlined holder that goes back to the GPU,** or away from it, loses one frame of its history.

By the test the kept things are the CPU's, each once and written as the CPU writes it. No reference view moves: on lavapipe `ground-wood`, `wood` and `wood-edge` are the same to the byte whichever way they are chosen, and on the 5070 Ti at 1440p the two ways differ in 5 pixels of 3.7 million of `wood` by a level and in 22 of `wood-edge` by three at the most, where two runs of one way differ in 3 and 6 by a level.

**In a recording they differ by more,** which was first put down to ties of depth and is a rounding. At 3840 x 2160 and eight samples, 174 pictures of a camera at 10 m/s in the wood on the RTX 5070 Ti: 0.03 % of the pixels differ, 3 in a million by more than 8 levels,
and by 244 at the most. All of it is a tree's place from the camera, which the pass adds in float and the CPU in double, a float's last place apart (some 0.01 mm) where the sum is all but half-way between two floats. A camera at an even speed brings every tree there in the same
sample. A ray towards the sun then clears a leaf it grazed, or meets it, and in the ground's shade too. **Shown so:** with the CPU made to add as the pass does, for what is drawn and what rays meet, 139 pixels of 1.4 thousand million differ where 408,598 did, and two runs of the CPU's way differ in 297.
So no thing is dropped, doubled, or given a wrong motion or stand-in, and neither rounding is the better one.

**Both ways place a thing alike now, to the bit** ([`still_place.glsl`](../../../../assets/shaders/include/still_place.glsl), the pass's and, compiled as C++, the CPU's), so that each is the other's proof. The pass's test holds place and last place equal, on lavapipe and
on the RTX 5070 Ti, under a holder turned, scaled and far off too. The wood again at 10 m/s, turning, and from above, 144 pictures at 3840 x 2160 and eight samples: 7,262 pixels of 1.19 thousand million differ, 96 by more than 8 levels, where two runs of the CPU's way differ in 36 of the first 48 pictures'
and two of the GPU's in none. Most are by one level, spread evenly over whole pictures from one on, as an exposure a hair apart makes them; the rest are a few pixels together, not traced further. How large a thing is and how far off is still worked out in float by the one and in double by the other. No reference view of the wood moved.

Ten thousand trees from `wood-edge` on the RTX 5070 Ti at 1440p, Release, in ms at the median of each zone. The entities' are of a quiet machine; the arrays', both ways, of one with the lanes stopped and another program running. `render.stills` is all the choosing
costs the main thread, part of it within the others, and its hundred or so draws are recorded in `render.record`:

| | Entities | Arrays, by the CPU | Arrays, by the GPU |
| --- | --- | --- | --- |
| `scene.update` | 3.89 | 0.31 | 0.09 |
| `render.collect` | 0.76 | 0.38 | 0.38 |
| `render.materials` | 2.21 | 2.22 | 1.06 |
| `render.write`, the next three in it | 4.46 | 4.30 | 1.47 |
| `render.lods` | 0.28 | 0.29 | 0.13 |
| `render.canopy` | 0.23 | 0.24 | 0.00 |
| `render.instances` | 2.63 | 2.63 | 0.18 |
| `render.record` | 0.69 | 0.52 | 0.52 |
| `render.stills` | | | 0.063 |

On the device: the prepass 6.05, 6.05 and 6.15, its late half 1.74, 1.74 and 1.73, and the choosing itself 0.025. The tenth more is accepted for the CPU's 4 ms.

**What was left for steps 4 and 5,** roughly, by the same view with the draws of the GPU's things made and not: **the rays** some 1.5 to 2 ms of the CPU (`render.collect` 0.3, `render.write` 1.2 to 1.8, which is the structures' instances, the draws' keys and levels), and **the cascades**, where
rays do not trace the sun, some 4 (`render.instances` 3.4 of them, sorting each cascade's casters).

**A cluster's group is parted in two,** [step 3](#still-things-one-design): [which parts, and what is seen of it](../../../scene.md#groups). What it settled:

- **Only a cluster's groups are parted.** A scene file's placements and a game's own `AddGroup` make an entity of every part, as before, so saving and Manifest see nothing new. In doubt it stays an entity.
- **Names go by one lookup,** `Scene::FindById`, which the console, a sequence's role and a game all use already. It now takes a registry it may change, and makes a thing that is named an entity in that call: placed, posed, hidden as its holder is, with the
  model's rig held. A cluster's things are under its [stand-in](../../../rendering.md#a-stand-in-and-what-it-stands-for), beside which nothing fades in, so it is whole in that frame.
- **Out** is a row of zeros in a new array, which the renderer takes as it takes any. The others keep their rows, and so their history; the one named begins its own anew, for a frame less smooth at its edges. To keep it would take the renderer's three kinds
  of history being asked by another key, for one frame of one thing.
- **What only the model says,** a room, a door, a skin, more than 1,024 mesh nodes, is known when its rig is in. Nothing of it is drawn or heard before, so its things are made entities then. A model with something transparent stays in the arrays, whose draws the CPU
  makes as it does an entity's.
- **Colliders:** there were none. A cluster's group is only seen, and what is run into, cast at, picked or found near is a body or an entity of the simulation's, which a game defines beside it and a camera never loads. So nothing about them changes, and 50,000 cost them what they did:
  nothing for what is only seen, and for what has a body what the physics takes for it.

No reference view moves: `ground-bridge`'s, `-tunnel`'s, `-cave`'s, `-cliff`'s and `-road`'s frames, and `vista`, are the same to the byte on lavapipe before and after. A kerb and a barrier of `bridge` named through the console 24 frames before the picture leave 30 of its 518,400 pixels
off by 2 levels at most, and 89 by 16 at most where it is named in the last frames.

**Roughly,** on the RTX 5070 Ti at 1440p with other work on the machine, one run each, in ms at the median. To be taken again:

| At rest (`stress-still`) | none | 10,000, before and after | 50,000 | 100,000 |
| --- | --- | --- | --- | --- |
| `scene.update` | 0.14 | 2.9 to 0.24 | 11.7 to 0.23 | 18.6 to 0.34 |
| `render` | 3.0 | 12.9 to 10.0 | 54 to 21.5 | 100 to 47 |
| `render.collect` | 0.18 | 1.3 to 1.0 | 5.6 to 3.0 | 9.6 to 5.0 |
| `render.materials` | 1.3 | 3.9 to 2.4 | 12.5 to 2.9 | 20.7 to 4.6 |
| `render.write` | 0.6 | 5.2 to 4.1 | 29 to 12.0 | 55 to 29 |

| Worst frame's share (`stress-come`) | 10,000, before and after | 50,000 | 100,000 |
| --- | --- | --- | --- |
| Groups, as the dense cluster comes | 0.7 to under 0.1 | 0.8 to 0.2 | 1.3 to under 0.1 |
| `terrain.stream`, as clusters go | 9.8 to under 1 | 69 to under 1 | 177 to 9.9 |
| Groups, at the cut back, which no step here is for | 384 to 304 | 1,547 to 2,494 | 4,237 to 4,129 |

**Step 5, the rays, measured first** (the RTX 5070 Ti at 1440p, roughly, the device's own time for the structures at the median, in ms): 0.13 with none, 0.20 over the 13,178 instances of the 10,000, 0.28 over the 64,838 of the 50,000. With 35,000 more that no ray may meet, 0.22 and 0.30; the 10,000 made up to
50,000 alive, 0.25. So nothing is left out by its size, and the pass writes one for every thing there is, near or not.

- **The pass does it in its first step,** which works out every thing's place already: 0.02 to 0.05 ms more. A thing's instance differs from another of its model in its transform alone, so there is no record a thing, as was designed, but one a model, which the CPU writes.
- **One no ray is to meet has a mask no ray has,** and not a null structure or a mask of 0, which the specification has for that: lavapipe (Mesa 26.2.5) crashes in a ray that comes to such among others.
- **By a test** crates before a wall look the same to the bit whichever way they are chosen, by rays and by the cascades, on lavapipe and on the RTX 5070 Ti. The number of crates is one lavapipe gets right: of 99 instances it missed one, all of them the CPU's, where the card did not. The level of 10,000 at rest is the same to the bit by both ways at 1440p on that card. That of 50,000 is not (4 % of the pixels, all in the ambient
  occlusion of the ground): by the CPU's way it has 66,267 draws, and the ground, which comes after the 65,535 that can have an object ID, starts its rays without its lift. By the GPU's way it is right.

**Step 4, the cascades:** the pass has a view more for each map a frame draws, all of them step by step together, and nothing is a draw of the CPU's any more. By the test above, which fails without them, and by the level of 10,000 at 1440p on the RTX 5070 Ti, by rays and with `--no-ray-shadows`, the two ways are the same
to the bit; in the moving wood's 144 pictures they differ in 6,888 pixels, as before the two steps. No drawing shader changed. A masked material has no meshlets, so nothing of these samples a texture for its shadow.

**What 4 and 5 took off,** roughly, on that card at 1440p with other work on the machine, one run each, in ms at the median, the empty level's in front, then step 3's and step 4's. To be taken again on a quiet one:

| At rest, by rays | none | 10,000 | 50,000 | 100,000 |
| --- | --- | --- | --- | --- |
| `render` | 3.0 | 9.9 to 6.2 | 21.6 to 7.8 | 40.0 to 12.1 |
| `render.collect` | 0.17 | 1.0 to 0.6 | 3.1 to 0.6 | 6.0 to 1.5 |
| `render.materials` | 1.3 | 2.3 to 1.9 | 3.0 to 3.0 | 3.6 to 4.3 |
| `render.write` | 0.6 | 4.0 to 2.0 | 12.1 to 2.1 | 24.7 to 2.7 |
| `still-things`, on the device | 0.00 | 0.11 to 0.11 | 0.14 to 0.15 | 0.19 to 0.24 |

By the cascades at 50,000 (`--no-ray-shadows`), `render` went from 28.4 to 12.1 by step 4 alone, on a busier machine, and `still-things` from 0.16 to 0.43, for five maps more; the maps themselves take what they took, 2.8 to 3.0.

**On a quiet machine,** the RTX 5070 Ti at 1440p, 50,000 at rest, the lanes stopped, in ms at the median:

| | Empty level | Step 3 | Steps 4 and 5 |
| --- | --- | --- | --- |
| `render` | 2.57 | 21.3 | 7.69 |
| `render.collect` | 0.17 | 3.01 | 0.61 |
| `render.materials` | 1.12 | 2.90 | 2.92 |
| `render.write` | 0.56 | 12.0 | 2.16 |
| `render.instances`, in it | 0.06 | 2.26 | 0.80 |
| `render.record` | 0.46 | 1.12 | 0.84 |
| `render.stills`, part of the others | 0 | 2.40 | 2.60 |
| Choosing, on the device | | | 0.15 |
| The rays' structures, on the device | 0.13 | 0.28 | 0.27 |
| The prepass, on the device | 0.08 | 0.37 | 0.32 |
| The opaque pass, on the device | 0.85 | 2.65 | 2.47 |

### What goes by the models

A hundred models under each of four holders, with some 3.4 mesh nodes each, are 1,346 runs of 340 meshes. **What does not change is kept** from frame to frame: the runs, their groups' bounds and their order by model, while every holder is whole and where it was. What the materials and the rays look up goes by the mesh
and not by the run, and is looked up once a frame. How many texels are wanted, which the camera changes, is worked out on the workers.

Before and after, one after the other on the RTX 5070 Ti at 1440p, in ms at the median. **Roughly:** other work was on the machine, so they compare with one another and not with the table above, and are to be taken again on a quiet one:

| At rest, by rays | none | 10,000 | 50,000, before and after | 100,000 |
| --- | --- | --- | --- | --- |
| `render` | 2.8 | 5.7 | 8.9 to 7.5 | 8.3 |
| `render.collect` | 0.17 | 0.81 | 1.0 to 1.2 | 0.72 |
| `render.materials` | 1.2 | 1.7 | 3.0 to 2.4 | 3.3 |
| `render.write` | 0.60 | 1.5 | 2.4 to 1.6 | 2.0 |
| `render.instances`, in it | 0.06 | 0.23 | 0.83 to 0.26 | 0.34 |
| `render.record` | 0.50 | 0.93 | 0.89 to 0.93 | 0.97 |
| `render.stills`, part of the others | 0.00 | 0.53 | 2.9 to 1.1 | 1.4 |

**It ends here, and 0.1 ms is not in reach of this design.** The first 10,000 cost 2.9 ms and the next 90,000 only 2.5: it is the meshes that cost. By a profile of the main thread the 50,000 add some 2.7 ms, and no part of it is large: the draws' collecting 0.6, the write 0.6 (the rays' surfaces 0.2 and which are
chosen 0.15, the views' plans 0.14), the materials 0.5 (the texels wanted 0.3), the recording 0.5 (a call a mesh, a primitive and a pass), and the rest in loading, streaming and levels by the model. That is some 8 microseconds a mesh, spread over what every
model goes through, still or not. To bring it under 0.1 each of those would have to keep its own answer and know when it no longer holds, and the recording would need one draw for all meshes, their materials read by the device: another renderer, and not a step of this one. A real
level's models would be shared by more things than these.

**Room and limits:**

- **A shadow map with more things than the instances' room** drew none of them, and never got the room: the buffer now grows for the next frame, as for the view, up to what one storage binding holds on the device and not on the least one.
- **At 100,000 some 77,000 may be in the view, past the 65,535 that object IDs tell apart,** whichever way they are chosen. Those past them have no outline, start their ambient occlusion's rays with no lift, and show through one another where they are pictures. It goes by the
  order of the models and not by distance, so it may be near ones. The ground keeps its lift, being a draw of the CPU's, which come first. The log says it once. More bits would take the outline's from the ID, so it stays.

On the RTX 5060 Ti and the RTX 5070 Ti the level of 10,000 at rest is the same to the bit at 1440p whichever way it is chosen. On the 5060 Ti at 50,000 the choosing is 0.13 on the device and the structures 0.33.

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

For any still thing with a model, the [trees](../../01-to-do/rendering/p6-ft-j136d-far-stand-ins-for-plants.md) among them. Settled on 2026-12-28 from the code; **its first five steps are built**, and not the sixth, which is [J136d](../../01-to-do/rendering/p6-ft-j136d-far-stand-ins-for-plants.md)'s. What building them changed is said where it is.

**What it is for.** 10,163 trees cost the CPU some 13 ms a frame and the GPU 5.5. Afterwards the CPU's cost goes by models and clusters, and not by things.

**The scene owns the arrays.** One component on a cluster's group, or on whatever else holds still things, has them by model: for each its place, turn and scale from the holder, 48 bytes, never written again. The holder's
own transform places them all, so they may ride a ship. A model's rig is posed once for all its things and not for each. The renderer keeps a copy on the GPU, sent once as the
component comes.

**What stays an entity:** what moves, is animated, outlined, transparent or a screen, has a child, or is named by anything in its group (step 3: what is transparent may be a row, its draws the CPU's). A game or a sequence that names a still thing has it made an entity in that frame, whole and not faded
in, and its place in the array is marked as out, which is sent before that frame is drawn. It does not go back until its group is read again. A change made to a level is in the placement's `changes`, as any part's is, so saving has nothing new.
A pick is a ray of the physics' and asks the renderer nothing.

**Two ways to draw them, one the proof of the other.** The CPU can make a draw of each, as it does of an entity. That is built first, stays for devices and materials with no meshlets, and is what the GPU's choice is compared with.

**The GPU's choice,** a compute pass before the prepass:

1. A model is drawn in up to two *ways*: a tree's parts, and the whole of it, which is its pictures if it has them and its meshlets if not (step 2: no model has both, and a tree's parts share one region). The CPU lays out a region of the frame's instances for each model and way, as long as the things it could hold, when a cluster comes or goes. So where
   a batch starts is the CPU's to know, and only its count is the GPU's.
2. Each thing is tested as `WriteInstances` tests a draw: the view, its size, the horizon. It marks the ways it is drawn in. A tree between its parts and its pictures is in both, dithered by distance (`TreePartsShare`), and a mesh's cut has no
   level of its own to change. So nothing is remembered a thing. What fades in as it loads does so by model and cluster.
3. A running sum over the marks gives each its slot, by shells of distance (step 2: not in the arrays' order, which cost the prepass 1.6 ms of 6 at ten thousand trees, since what is far is then drawn before what hides it). The picture is so the same every run, with no atomics.
4. The instance and its motion are written after the CPU's in the buffers there are now, so no shader that draws changes. The last frame's place is the holder's last transform.
5. An indirect draw of mesh tasks for each run of rows `MeshletDispatches` would make of the whole region, with the rows the count leaves it, or none.

**Object IDs** go on from the CPU's draws by the running sum, since the pictures find their own pixels by them. The sixteen bits hold 65,535 in the view, as today. Ambient occlusion reads a still thing's lift from a buffer by object ID, which the pass writes (step 2: it had no way from an ID to its instance).

**What textures and levels are wanted:** the CPU's own answer, found from the groups (step 2: not each model's nearest distance read back, which would be frames late and have captures wait). It looks into the group that may be nearest, and into another only while that might be nearer: 0.04 ms.

**Left out until a measurement asks for it:** chunks of things culled together, and things hidden by the depth pyramid before their meshlets are.

**The steps,** each of use alone:

1. **The arrays,** drawn by the CPU, with the sample's wood in them. **Built.** Done when every reference view is the same to the byte.
2. **The view by the GPU.** **Built;** [what it settled](#where-it-stands-2026-12-28). Done when ten thousand trees take under 0.1 ms of the CPU, the GPU is no slower than now, the kept things are the CPU's own by a test that runs the pass, and any reference view that moves does so only where two depths tie.
3. **A group parted in two** by step 1's reader, and a thing taken out by its name. **Built;** [what it settled](#where-it-stands-2026-12-28).
4. **The cascades:** the same pass with their planes. **Built,** after step 5; [what it settled](#where-it-stands-2026-12-28).
5. **The rays:** the pass writes the structures' instances, those out of range met by no ray. **Built,** before the cascades, as it takes more off; [what it settled](#where-it-stands-2026-12-28).
6. **Trees thinned out** where each is a few pixels (J136d).

### Figures still to be taken

Those at 10,000, 50,000 and 100,000 are [rough](#where-it-stands-2026-12-28) and to be taken on a quiet machine.

1. **The ground:** `scripts/make-wide-ground.py`, cooked with navigation (some 17 minutes), its content in `build/wide-ground/content`.
2. **The levels:** `python3 scripts/make-placed-objects.py <repository> build/stress 0 10000 50000 100000`, each a content directory of its own.
3. **The build:** Release with `JETTISON_PROFILE` on, and the ground sample. The machine quiet, three runs of each.
4. **Standing there:** `ground --content build/stress/stress-50000 --offscreen --gpu 5060 --window 2560x1440 --run "log frames debug" --run
   "slow_frame 0.001" --run "sequence stress-still"`, with `--run "@40s quit"`. `tracy-capture -s 38` beside it gives the zones; without `-s` the
   app does not end. Each figure less that of `stress-0` is what the objects cost.
5. **Coming and going:** the same with `stress-come`, in which the camera nears the dense cluster for 20 s and draws off for 10: the worst frame of each,
   and the time from the group's first frame to its last.
6. **Ten thousand trees,** each step of the one design against the one before: `Wood.cpp` with 90 columns and 114 rows, 2 m apart and straying 1 (`kColumns`, `kRows`, `kApart`, `kStray`), `--run "wood on" --run "sequence wood-edge"`, and
   the medians of the main thread's zones and the device's after ten seconds (`tracy-capture -s 22`, `tracy-csvexport -u` and `-g`), with `gpu_stills` off and on. [Taken](#where-it-stands-2026-12-28) for the first two steps.
7. **The long render frames** of the crossing (`sequence whole`, on the ground of step 1): finer zones inside the render, in a build for that alone.
