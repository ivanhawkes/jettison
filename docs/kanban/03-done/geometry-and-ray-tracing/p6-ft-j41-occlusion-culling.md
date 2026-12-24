---
title: 'Occlusion culling'
description: 'Two passes against a depth pyramid'
date: '2026-11-25'
author: Ivan Hawkes
params:
    completionDate: '2026-12-24'
    due: null
    dependencies:
        - p2-ft-j40-gpu-culling-and-mesh-shader-drawing
    references: null
---

Occlusion culling in two passes against a depth pyramid, J41.

<!--more-->

**The two passes:** the prepass draws the indexed draws and the meshlets the last frame's
[depth pyramid](../../../glossary.md#depth-pyramid) does not hide; `depth-pyramid` reduces that depth
to this frame's; `depth-prepass-late` draws the rest that this frame's does not hide; and the opaque
pass every meshlet it does not hide, in the batches' order. The last frame's pyramid only chooses the
pass, so no frame lacks what is visible in it, whatever moved, was cut to, resized or evicted
([occlusion culling](../../../rendering.md#occlusion-culling)).

**The pyramid** is a buffer a frame in flight, read by address in the task stage, its levels rounded up
and exact, so `samplerFilterMinmax`, which the plan named, is not used. The GLSL that indexes it is
compiled as C++ too, and the render suite checks it against rays cast at every pixel.

**The switch and the count:** the console's `occlusion_culling`, on by default;
`FrameStats::viewHiddenMeshlets`, in the Renderer panel, the benchmark's report and the meshlet
check's, the smoke test failing where the meshlet path is on and nothing was hidden. A device without
the meshlet path has neither pass and draws as before.

**The bench:** `scene/interior.yaml`, four of the kit's corridors with habs, trusses, panels and 40
rocks outside their walls and a bulkhead across them; the reference views `interior` and
`interior-opened`, the second the very frame the bulkhead goes; and `scripts/occlusion-check.sh`,
every reference view and a 64-frame flight with cuts and the bulkhead coming and going, on against off.

**Decided** ([decisions](../../../decisions.md#rendering)): no list of what was visible is kept; the
pyramid is a buffer and not an image; a hidden meshlet's pages stay wanted, so streaming draws the same
cut either way. Left out: testing whole instances first, and the shadow cascades' casters.

**Exit criterion as met**: the `interior` view draws the same image to the byte with
772 meshlets of 1,201, 84,032 triangles against 130,990 (lavapipe, 960 x 540), as does every reference
view with meshlets and each frame of the flight; with the late phase made to draw nothing, seven of the
flight's frames differ. The references there were before
stand unchanged. The validation layers, synchronisation validation included, report nothing on
lavapipe or the RTX 5060 Ti.

**Its time**, 2026-12-24, the frame at 1920 x 1080 with it on and off:

| Scene | 5060 Ti: on, off | 5070 Ti: on, off |
| --- | --- | --- |
| `benchmark` | 2.38, 2.30 ms | 1.30, 1.25 ms |
| `interior` | 2.26, 2.24 ms | 1.24, 1.20 ms |

It saves nothing there: the prepass already spares the shading and the scenes are light in triangles. What it costs
is within the [budgets](../../../dense-geometry-and-ray-tracing.md#performance-budgets) (0.5 ms). It stays on, as insurance for heavy interiors
([decided](../../../decisions.md#rendering)), and is measured again with real content, in Release with nothing else
running, alternating the runs as the [benchmark](../../../build-and-gates.md#benchmark) says:

```bash
cmake --build --preset clang-release
scenes=build/clang-release/source/test/content/scene
python3 scripts/make-benchmark-scene.py $scenes/kit.yaml
for scene in benchmark interior; do
    for switch in on off; do
        build/clang-release/source/test/render_test --offscreen --gpu 5060 \
            --window 1920x1080 --scene $scenes/$scene.yaml --no-ray-shadows --no-ray-occlusion \
            --run "occlusion_culling $switch" --benchmark 300
    done
done
```
