---
title: 'Sharp ray-traced reflections'
description: 'One ray a pixel below a roughness cut-off'
date: '2026-11-25'
author: Ivan Hawkes
params:
    completionDate: '2026-12-24'
    due: null
    dependencies:
        - p6-ft-j44-ray-traced-sun-shadows
    references: null
---

Sharp reflections by one ray a pixel, below a roughness cut-off.

<!--more-->

## What it is

One ray a pixel below a roughness cut-off, hits shaded by the sun, the environment and emission; the
environment cube otherwise.

**Needs:** J44

**Touches:** —

**Design:** [dense geometry and ray tracing](../../../dense-geometry-and-ray-tracing.md#stages),
each stage's exit criterion.

## As built

Built 2026-12-24, [reflections by rays](../../../rendering.md#reflections-by-rays):

- `reflections.glsl`, in the `_rays` variants of `mesh`, `mesh_triplanar` and `glass`: a ray for each lobe under the
  cut-off, the hit lit by the sun with a shadow ray, the environment and its glow, with its textures, normal map and
  their levels; the environment's cube for a miss, a body and a rougher surface.
- The path `rayReflections`, its arguments, setting and off reason, the log's line, `FrameStats::rayReflections`, the
  Renderer panel and the benchmark's report.
- `reflectionRoughness` on the three programs, and `hit` in a program's descriptor, which its materials' blocks carry
  to the hit. The ray instance's record carries the draw's scale on its glow.
- The benches `reflections`, `polished-hull` and `eye-window`. The render suite has a mirror that shows a lamp, eases
  to the environment by the roughness, dims with the lamp and shows nothing past a body.

**Decided** ([decisions](../../../decisions.md#rendering)): a switch of its own on the shadows' path; the cut-off a
material's, 0.3, eased from half of it; a ray a lobe; what stands between a surface and its ray's start is looked into;
a hit read as the program's descriptor says; an alpha-tested model near gives the frame's reflections back to the cube.

**Left out:** local lights at a hit (below); clear coat and the other lobes of what is hit; glass, particles and lines,
which are not in the structures; a sharper sky than the cube's; any filter of edges, which waits for
[J49](../../01-to-do/geometry-and-ray-tracing/p6-ft-j49-temporal-foundation-glossy-reflections.md).

**What Manifest sees:** `PathSettings::rayReflections`, `--ray-reflections` and `--no-ray-reflections`, the setting
`render.rayReflections`, `FrameStats::rayReflections`, the material parameter `reflectionRoughness`,
`Geometry::ProgramHit` with a descriptor's optional `hit`, and the log's "Path ray-traced reflections" and "the
reflections:". No call changes. On its cards every material under a roughness of 0.3 mirrors the scene without being
asked, and a scene with no sun builds the structures too. A program of its own wants a `hit`, or it is mirrored matt in
its first colour.

**Lamps in a mirror.** With the deck of `scene/lamps.yaml` polished, the wall the spot lights is not in it: the deck is
as black as without rays. In a corridor lit by lamps alone a polished floor, which had shown the sky through the walls,
goes black, and so does a mirror ball, all but the lamps' highlights. Both are wrong, and a room reads as unlit. **The
nearest few should be added**, before polished surfaces are used indoors: the hit would take the nearest two or three of
the frame's light list, unshadowed, by `KeepNearest` as the shadows' rays choose theirs. The list leaves out lights
whose reach is wholly outside the view, so those would have to be kept in it. Built, otherwise than that, in
[J128](p6-ft-j128-lamps-in-what-is-reflected.md).

**Exit criterion as met**, but for the time:

- A polished hull reflecting a station: `polished-hull-rays`. The cut-off's edge is continuous: the wall of
  `reflections` grows rougher from 0 to 0.5 across it, and what it mirrors fades out with no line.
- The references there were are unchanged: 23 views with mirrors, glass, eyes, coats or the `_rays` programs differ by no
  pixel from what they were drawn as before. The rest are the gate's that merges this.
- Seen close up beside the cube's: a mirror ball and floor, a hull, a coated ball and a glass one before a wall, a
  canopy, a cornea before a window. No acne and no gap at contacts. A normal-mapped floor shows no hole.
- Moving: over six frames, the camera turned a thousandth of a radian between each, the frames' second difference by
  rays against without, of 255: the bench 0.41 against 0.24, its ball close up 0.30 against 0.16, the hull 1.01
  against 0.90, the eye 0.06 against 0.06. It is worse, on the edges in the mirrors, which nothing smooths: the
  figure's outline in the ball, and most of all the station's truss in the hull, which breaks into dots.
- The benches drawn on the 5060 Ti too, by rays and not, with nothing from the validation layer. The smoke test's traced
  bench asks for the reflections, and fails where no frame traces them.
- **Open: within its [budget](../../../dense-geometry-and-ray-tracing.md#performance-budgets)** (1.5 ms on the 5060
  Ti) is not measured, nor what the larger `_rays` programs cost a frame whose reflections are off.

**To measure**, in Release with nothing else running, as the [benchmark](../../../build-and-gates.md#benchmark) says: the
`opaque` and `transparent` passes by rays and not.

```bash
cmake --preset clang-release && cmake --build --preset clang-release
scenes=build/clang-release/source/test/content/scene
for gpu in 5060 5070; do for scene in reflections polished-hull eye-window canopy orbit kit interior; do for by in --ray-reflections --no-ray-reflections; do
    echo "== $gpu $scene $by"
    build/clang-release/source/test/render_test --offscreen --gpu $gpu --window 1920x1080 --scene $scenes/$scene.yaml \
        --ray-shadows $by --benchmark 300
done; done; done
```
