---
title: 'Far stand-ins for plants'
description: 'A far tree as voxels or pictures'
date: '2026-12-27'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies:
        - p2-ft-j173-trees-from-parts
    references:
        - p6-ep-j136-ground-plants-and-water
---

A tree far off drawn by something cheaper than its triangles, and a wood further off with no record a tree.

<!--more-->

## What was built

**Pictures, and not voxels.** The rule was the cost over ten thousand trees from 45 m up, on 2026-12-28 on the RTX 5060 Ti at 2560x1440: pictures if they were 1.5 ms cheaper than the far mesh cut twice as
coarsely. They were 6.1 cheaper as first tried, and are 4.7 as built: 5.8 ms of prepass and opaque against 10.5, and 15.1 for the mesh as it was. Voxels are an estimate, as none were built.

- The cook draws a tree from 256 sides into two textures, and the view draws one square a tree past 36 to 47 m, lit, shadowed and swayed as the tree is.
- How they work, how near they are to the whole trees and every measurement are in [rendering](../../../rendering.md#pictures-of-trees).

## The budget

2.5 ms of prepass, opaque and shadows over the same view with no trees, for a thousand trees that are all past the swap. **It is not met: they take 3.0.** They took 2.05 as first tried, from pictures of means, which
drew far trees as a flat dark band. The wood from its edge, 30 m up, is 6.7 over and not within it: the most of that is near trees, which are
[J173](../../03-done/rendering/p2-ft-j173-trees-from-parts.md)'s.

## What remains

- **The last 0.5 ms.** The sun's rays are 1.6 of the 3.0, one for each lit pixel.
- **A wood past some distance** is part of its cluster's [far model](../../../terrain.md#clusters), made by the cook: the crowns as one
  surface, coloured as the trees are, with no record a tree. Ten thousand trees take the CPU 8 ms a frame, and only this takes that away.
- **Trees chosen by the GPU,** for the middle distance (the user's, 2026-12-28): a compute pass culls a wood's trees by the view, by what hides them and by distance, picks each one's level and writes their
  instances, as [the grass's](../../../rendering.md#plants) does. Past where a tree is a few pixels some may be left out, those that stay made larger so that the wood keeps its cover, and none that would be seen to go. The 8 ms above
  are the CPU's culling, choice of level and instance for each tree, and not its draws: the trees already go in batches.
- **The wind of far trees costs nothing** (measured 2026-12-28 for the user's question). A tree past 80 m is still, and is then a picture, whose pixels work no wind out: over ten thousand of them the frame is
  the same to 10 µs with the wind left out of the shaders altogether. A tree near enough to be drawn by its parts always sways, so a way round it there is only a branch more, 0.1 ms dearer. A leaf's flutter
  now goes sooner than its limb's sway, 0.02 to 0.04 ms.
- **The place from the depth, to be looked at on a GPU:** a clear coat with a normal map and no tangents (`lobes`), and hair cards (`hair-cards-sun-rays`), before and after 389b3f1a. The faces found from it are within
  0.01 degrees of the vertices' on lavapipe; the 5060 Ti's place is off by up to 2.2 millionths of the distance, which may turn one by some tenths.
- **The furthest trees are 6% too bright,** a few hundred metres off and seen from above.
- Any far model may use pictures, not trees alone: the cook draws them for a tree only.

## The wood's triangles

**Nothing is built.** Within the sample's wood the opaque pass is 6.7 ms, and 1.6 with the trees' parts left out of it, on the 5060 Ti at 1440p on 2026-12-28 (the least of three runs). So 5.1 ms are the
trees' second drawing, after the prepass's: some 2.8 the light on the leaves, by a trial with leaves of one colour, and the rest the triangles. The view keeps 68,000 meshlets and 3.3 million triangles for
it. To be tried, by what each might give:

1. **Trees lit once a pixel,** by what the prepass leaves, and not drawn a second time. The bound is the 2 to 3 ms that are not light. The prepass would have to leave each pixel's meshlet and triangle,
   from which the texture's place and the normal are worked out again; what leaving them costs is not known.
2. **Only the meshlets that show drawn again.** A pixel marks its meshlet, and the opaque pass's task stage leaves out one with no mark. How many have no mark is not counted: the trial paints each
   meshlet's number and counts the numbers in the picture. It has less to give than the first, and is a smaller change.
3. **Coarser levels** (`kTreeCut`), by what a leaf covers and not by a tree's outline.
4. **No prepass for the trees,** or for the near ones alone. Ambient occlusion, the soft shadows and temporal anti-aliasing read what it leaves, so what is left out of it must leave that in the opaque
   pass.
5. **Smaller meshlets,** by the model's own settings (128 vertices and 128 triangles now), so that more are hidden or turned away whole.
6. **The canopy read once a pixel and not at its four sides,** 0.07 ms within and 0.19 from the edge. To be compared by eye first. `ShelterAt` stays callable from a vertex stage, for the particles.

Culling by the triangle in the mesh stage is dearer ([J173](../../03-done/rendering/p2-ft-j173-trees-from-parts.md)).

## Design: still things chosen by the GPU

**Nothing is built.** This is the renderer's side of [J192](../../02-in-progress/rendering/p2-ft-j192-placed-objects-that-cost-nothing-at-rest.md)'s steps 2 to 4, for any still thing with a model, trees
among them. The two are to be made one before either is begun.

**What it is for.** 10,163 trees cost the CPU about 13 ms a frame and the GPU 5.5. Afterwards the CPU's cost goes by models and clusters, and not by things.

**What is kept on the GPU.**

- A record a thing, some 64 bytes: its place from its cluster's corner, its turn and scale, its model and material, and flags. Written as its cluster comes, and not again.
- A row a model: its bounds, each level's error and meshlets, and its pictures.
- A row a cluster, the only thing written each frame: its corner from the camera now and in the last frame. Motion comes of the two.

**What each frame does,** in compute:

1. Chunks of 64 things, near each other in their cluster, are culled by the view, by size and by the last frame's depth pyramid. What the pyramid hides is tried again on this frame's, as meshlets are now.
2. Each thing left is culled the same way and has its level or its pictures by distance. Between two levels both are drawn, dithered by how far it is through a band of distance, so nothing is remembered a
   thing. That is J192's trouble with cross-fades answered, but a camera that stops within a band leaves both drawn, which is to be measured.
3. Things are counted by model and level, the counts added up, and the instances written to the places that gives, in the records' order. The picture is so the same every run.
4. One indirect draw a model's primitive a pass, of meshlets or of pictures.

**The shadows' cascades** are the same pass with their own view, and no pyramid.

**The rays.** The pass writes the instances of the ray structure too, and one it leaves out is marked inactive. Building it over 10,163 is 0.17 ms. If that grows in step, 50,000 would be 0.8, too much each
frame: small things far off are then left out by size over distance, or the still things have a structure of their own, built again only as clusters come and go. Which is to be measured first.

**What textures and levels are wanted** is written by the pass and read back some frames late, as the meshlets' pages are.

**What stays an entity:** whatever moves, is animated, outlined, transparent or a screen, or is named by a game or a sequence. A still thing has object ID 0, so a pick finds it by a ray on the CPU, against
its cluster's arrays.

**How it is proved.** The culling and choice of level compile as C++ too, as `meshlet_cull.glsl` does, and are tested against today's for the same things. The reference views do not change but where a fade
is caught halfway.

**The steps,** each of use alone:

1. The sample's wood by it, in the view. The bar: ten thousand trees under 0.1 ms of the CPU, and no dearer on the GPU than now.
2. Any still model.
3. The cascades.
4. The rays.
5. What textures are wanted.
6. Trees thinned out where each is a few pixels.

**Open, for the two designs together:** which side owns the arrays; how a thing leaves them to become an entity, and comes back, in one frame; how what was changed in a level is saved; and what a device
with no mesh shaders does, which would keep to the draws of today.

**Done when** a wood on a hillside changes from models to pictures with nothing a viewer would notice, within that budget, and its cost is
measured with pictures and with the far mesh.
