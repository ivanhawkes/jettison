---
title: 'GPU culling and mesh-shader drawing'
description: 'Meshlets culled and drawn on the GPU'
date: '2026-11-30'
author: Ivan Hawkes
params:
    completionDate: '2026-11-30'
    due: null
    dependencies: null
    references: null
---

GPU culling and mesh-shader drawing, J40, placed by the user the same day at high priority, in five
steps.

<!--more-->

**The pair:** a model draws by meshlets only with its page file's cook key matching the GLB's and
both from one mount, through the VFS's lookup within one mount, so a mod's uncooked GLB over a
cooked base draws indexed; each meshlet's normal cone cooked into the page file (`kCookVersion` 10).

**The cut and culling:** `meshlet_cull.glsl` keeps a meshlet whose group's error is small enough on
screen and whose parent's is not, inside the view and not turned away by its cone, with
`Render::CullMeshlets` its CPU reference over the same tables.

**The task and mesh shaders:** a task workgroup culls 32 of an instance's meshlets and hands on
those it keeps in index order, the mesh stage draws one a workgroup, in the prepass, the opaque pass
and each cascade; skinned and transparent draws, and every draw on a device without mesh shaders or
with `--no-meshlets`, stay indexed.

**The meshlet check:** in the smoke test the task stage sets a bit for each meshlet it keeps,
compared after the frame's fence with the CPU's (`CheckKeptMeshlets`), the run failing where the
path is on and nothing was compared; generated test meshes of a 257,188-triangle hab, a lattice
truss and two more rocks, the station kit (`scene/kit.yaml`) and an asteroid field
(`scene/field.yaml`), reference views of each with meshlets on and forced off, and the gate's
offscreen smoke test on each card `scripts/lib/gpus.sh` finds free.

**The benchmark:** `scripts/make-benchmark-scene.py` sets the kit in a belt of 10,000 rocks; the
frame's stats count the meshlets the task stage keeps and their triangles on the device. In Release,
mean GPU time a frame, meshlets against indexed: 0.651 against 1.177 ms on the RTX 5060 Ti at 640 x
360, 3.11 against 3.43 ms at 1920 x 1080 (each run wandering by a fifth), 1.075 against 1.196 ms on
the 5070 Ti at 1920 x 1080, and 290 against 595 ms on lavapipe at 640 x 480; in view 583,822
triangles in 5,511 meshlets against 1,927,558, and in the cascades 1,308,489 against 1,980,370.
Either path's wall time is about 10 ms a frame, the CPU's over 10,012 meshes. The meshlet size, 128
vertices and 128 triangles, kept: neither 64 and 124 nor 128 and 256 was 15% faster ([the
size](../../../rendering.md#the-meshlet-page-file)). Exit criterion as met: reference views of the
station kit and the asteroid field on lavapipe, the same with meshlets forced off; the meshlet check
clean in the smoke test on lavapipe, the 5060 Ti and the 5070 Ti; the benchmark scene recorded on
the 5060 Ti against the indexed path; a fixture mod's uncooked GLB over a cooked base draws indexed
(the render suite's model tests) ([culling meshlets](../../../rendering.md#culling-meshlets),
[drawing meshlets](../../../rendering.md#drawing-meshlets))
