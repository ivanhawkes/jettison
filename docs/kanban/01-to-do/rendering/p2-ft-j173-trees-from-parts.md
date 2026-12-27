---
title: 'Trees from parts'
description: 'A tree of a few branches placed many times'
date: '2026-12-28'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies:
        - p6-ft-j136i-cliffs-holes-and-caves
    references:
        - p6-ep-j136-ground-plants-and-water
        - p6-ft-j136b-plants-by-the-thousand
        - p6-ft-j136d-far-stand-ins-for-plants
---

The first tree, made in Blender, and a wood of it on the sample's hills.

<!--more-->

Asked for by the user, to follow the holes and tunnels (J136i). What others do and which tools there are is in [trees](../../../trees.md).

## What is built

**Step 1, the tree** (2026-12-28): a beech of a trunk on 12 bones and three branches placed 293 times, made by `scripts/make-tree-models.py`. Its parts, its counts
and what is wrong with it are in [trees](../../../trees.md#the-first-tree). It is drawn by what the engine had, an entity a branch, from a scene group.

## Proposed for step 2

Not agreed yet: the lead reads it first.

**The file.** The source is one glTF of a tree, `trees/<name>.glb`, as Blender's exporter writes the script's `.blend`: tried, it writes each branch's mesh
once and the 293 places as nodes under the joints that name it (some 960 KB, the finest levels alone). The cook makes of it:

- `trees/<name>/<part>.glb` and `.meshlets`: each part once, cooked as any model.
- `trees/<name>.tree`, binary, read by `Geometry::ReadTree` and checked as a model file is, with its cook key:

```yaml
# What it holds, written as text
parts: [trunk, branch, spray, twig]        # models, and the sphere round each
bones:                                     # parents first, 32 at most
  - {parent: -1, head: [0, -0.45, 0], tail: [0.2, 2.1, -0.1], stiffness: 1.0}   # by its wood's thickness
places:                                    # 32 bytes each, by part and then by bone
  - {part: 1, bone: 7, at: [1.2, 0.4, -0.8], turn: [0, 0, 0, 1], scale: 1.1}    # in the bone's frame at rest
bounds: {centre: [0, 5.4, 0], radius: 7.1} # with the sway's reach
```

**The drawing.** The CPU keeps a record a tree and none a branch.

- **`TreeRenderer`**, beside `PlantRenderer` and shaped like it, is given the trees in view: `CollectDraws` hands it what has a tree and makes no draw of it.
- **`tree-placement`**, a compute pass after `plant-placement`: a workgroup a tree poses its bones by `wind.glsl`, now and a frame ago, or leaves them at rest when it is small
  on the screen. Then it goes over the places: it leaves out those outside the view or hidden (`depth_pyramid.glsl`), picks each one's level as `SelectLod` does, and
  writes its `GpuInstance` and `GpuInstanceMotion`, packed in the places' order, and an indirect command a part and level.
- **The branches** go through the meshlet stages as they are. `RecordMeshlets` gets a twin that takes its instances from that buffer and its rows from the command, by
  `vkCmdDrawMeshTasksIndirectEXT` beside `DeviceContext::DrawMeshTasks`; `meshlet.task` and `meshlet.mesh` get a variant that reads that buffer. `RecordShadows` does the same a cascade.
- **The trunk** has no meshlets today, being skinned, and a thousand of them through `deform.comp` is nine million vertices a frame. So `CookMeshlets` keeps
  the joints and weights of a tree's trunk as streams, `mesh_stage.glsl` bends it by the tree's bones, and its spheres grow by the bones' reach.
- **Leaves far off** come first, or a wood is bare from 60 m. meshoptimizer's `clodConfig::simplify_dilate_borders`, which its header gives for foliage, is off in `CookMeshlets`; it
  was not tried. If it does not serve, a leafy part is drawn by the script's levels, each cut into meshlets and not simplified.
- **To settle:** rays. `RayScene::Gather` makes an instance a draw on the CPU, and 293,000 are too many. Near trees alone, their instances written by
  `tree-placement`, or maps for all: measured first.

## What remains

- **Its file** keeps the parts apart, each stored once, from Blender's glTF through the cook to the GPU. The engine knows parts,
  places and bones, and not what made them.
- **Drawing** with no record a branch on the CPU, each part by its own [meshlets](../../../rendering.md#drawing-meshlets), culled on the GPU.
- **Wind** by the bones, from the one field the grass bends to, with last frame's place for the motion, and still once the tree is
  small on the screen.
- **A leaf** lets light through, as [J133e](p4-ft-j133e-pot-plants.md) has it: whichever card is first builds that.
- **A trunk is solid.** How trees are placed and named, on a server too, is [J136b](p6-ft-j136b-plants-by-the-thousand.md)'s, of which this takes what a
  tree needs.
- **Shadows:** a tree casts one, by rays and by maps, at a cost measured first.

**Done when** the rover drives through a wood of a thousand such trees and is stopped by a trunk, they sway with no trails, a tree's parts are
stored once, and the wood is drawn within a budget set beforehand. Far off is J136d's, whose test tree this is.
