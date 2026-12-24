---
title: 'Ray-traced ambient occlusion'
description: 'Rays in the existing ambient occlusion pass'
date: '2026-11-25'
author: Ivan Hawkes
params:
    completionDate: '2026-12-24'
    due: null
    dependencies:
        - p6-ft-j42-ray-tracing-foundation
    references: null
---

Ambient occlusion by rays, in the existing pass.

<!--more-->

## What it is

Rays in the existing ambient-occlusion pass, with its inputs and blur.

**Needs:** J42

**Touches:** —

**Design:** [dense geometry and ray tracing](../../../dense-geometry-and-ray-tracing.md#stages),
each stage's exit criterion.

## As built

Built 2026-12-24, [ambient occlusion by rays](../../../rendering-effects.md#ambient-occlusion-by-rays):

- `ssao.frag` built a second time with `RAY_QUERY` as `ssao_rays`: four rays a pixel, 2 m long, from the
  prepass's depth, normals and object IDs at sample zero, through the unchanged blur to the same image.
- The path `rayOcclusion`, its arguments, setting and off reason, the log's line, `FrameStats::rayOcclusion`, the
  Renderer panel and the benchmark's report.
- The ray instance's record carries how far off its draw a ray starts, by the draw the object ID names; a draw
  the budget left out takes the most of any.
- The render suite has the rays' floor before a wall as dark as the samples', within 6 per cent, the set of
  directions, and a wall beside a block traced with nothing else to trace, the same two frames running. The smoke
  test traces the ray-tracing bench's.

**Decided** ([decisions](../../../decisions.md#rendering)): a path and setting of its own; the rays as long as the
samples and fitted to their darkness; four, the same every frame; back faces stop them; an alpha-tested model gives
the frame back to the samples; bodies do not occlude.

**In ordinary scenes** the structures were built already wherever there is a sun or a light that casts. A scene with
neither now builds them for ambient occlusion alone, on a device that traces it: the `acceleration-structures`
pass, and megabytes like those [J44](p6-ft-j44-ray-traced-sun-shadows.md#as-built) counted (a kit of 12 instances
2.9 MB, a station's orbit of 1,217 instances 11.0 MB).

**What Manifest sees:** `PathSettings::rayOcclusion`, `--ray-occlusion` and `--no-ray-occlusion`, the setting
`render.rayOcclusion`, `FrameStats::rayOcclusion`, and the log's "Path ray-traced ambient occlusion" and "the
ambient occlusion:". No call changes, and nothing in a scene. On its cards ambient occlusion changes to rays without
being asked.

**Exit criterion as met**:

- Reference views of both kinds: `post` and `post-rays`, `kit-occlusion`, `traced-occlusion` and
  `eye-occlusion`, each with its `-rays`; and `hair-cards-occlusion-rays`, the same to the byte as without rays.
- Every reference there was is the same to the byte as the capture of the commit before, on lavapipe, where the path
  is off by default.
- Seen close up beside the samples': no acne and no light at contacts. On the hab the near-black bands beside the
  equipment boxes are the gap under each, whose flat base overhangs the round hull. Faint spokes show round a
  point of contact.
- Moving: over six frames of the kit, the camera turned a thousandth of a radian between each, the frames' second
  difference is no more by rays than by samples: 2.96 of 255 against 3.81 near, 1.06 against 0.98 from 45 m.
- The pass is within its [budget](../../../dense-geometry-and-ray-tracing.md#performance-budgets), which its measurement changed from 0.75 ms on the RTX 5060 Ti to 1.1
  ([decided](../../../decisions.md#rendering)); four rays stay.
- The packed smoke test passes on lavapipe and offscreen on the RTX 5060 Ti, where every scene has the rays, with
  validation; the kit, figures and eye on the RTX 5070 Ti look as lavapipe's.

**The pass, by the samples and by rays**, 2026-12-24, the sun's shadows by the cascades, and the frame by rays:

| Scene | Pass, 5060 Ti | Frame, 5060 Ti | Pass, 5070 Ti | Frame, 5070 Ti |
| --- | --- | --- | --- | --- |
| `orbit` | 0.02, 0.02 ms | 2.00 ms | 0.01, 0.01 ms | 1.12 ms |
| `kit` | 0.09, 0.13 ms | 0.93 ms | 0.06, 0.07 ms | 0.54 ms |
| `traced` | 0.31, 0.36 ms | 1.40 ms | 0.18, 0.18 ms | 0.79 ms |
| `eye` | 0.16, 0.93 ms | 3.80 ms | 0.08, 0.47 ms | 2.27 ms |
| `interior` | 0.58, 1.03 ms | 2.75 ms | 0.35, 0.52 ms | 1.48 ms |

Measured in Release with nothing else running, as the [benchmark](../../../build-and-gates.md#benchmark) says:
the `ambient-occlusion` pass by rays and not, and the `acceleration-structures` pass, which with the shadows' rays
off ambient occlusion alone runs.

```bash
cmake --preset clang-release && cmake --build --preset clang-release
scenes=build/clang-release/source/test/content/scene
for gpu in 5060 5070; do for scene in orbit interior kit traced eye; do for by in --ray-occlusion --no-ray-occlusion; do
    echo "== $gpu $scene $by"
    build/clang-release/source/test/render_test --offscreen --gpu $gpu --window 1920x1080 --scene $scenes/$scene.yaml \
        --no-ray-shadows --ambient-occlusion $by --benchmark 300
done; done; done
```
