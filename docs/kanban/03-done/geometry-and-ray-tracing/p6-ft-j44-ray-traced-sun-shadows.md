---
title: 'Ray-traced sun shadows'
description: 'One ray towards the sun'
date: '2026-11-25'
author: Ivan Hawkes
params:
    completionDate: '2026-12-24'
    due: null
    dependencies:
        - p6-ft-j42-ray-tracing-foundation
    references: null
---

Sun shadows by one ray towards the sun, the cascades the fallback.

<!--more-->

## What it is

One ray towards the sun in the lit programs' ray-query variant; the cascades the fallback.

**Needs:** J42

**Touches:** [J59c](../../02-in-progress/characters/p6-ft-j59c-alpha-tested-geometry-for-ray-queries.md), which takes the
fallback for alpha-tested models away.

**Design:** [dense geometry and ray tracing](../../../dense-geometry-and-ray-tracing.md#stages),
each stage's exit criterion.

## As built

Built 2026-12-24, [sun shadows by rays](../../../rendering.md#sun-shadows-by-rays):

- The lit programs' `_rays` variants (`mesh`, `mesh_triplanar`, `planet`, `glass`, the two particle
  programs), which trace one opaque ray, ended at its first hit. The cascades and the close map are
  neither drawn nor sampled in such a frame.
- The path `rayShadows`, `--ray-shadows` and `--no-ray-shadows`, the setting `render.rayShadows`, its
  line in the log, and `FrameStats::raySun`.
- Bodies tested as spheres, from a buffer in the rays' set.
- The cook's `stray`, how far each level was measured to lie from the finest, which a ray starts off the
  surface by. A model is cooked again for it.
- The reference views `*-sun-rays` and `eclipse`, and the smoke test's second run of the ray-tracing
  bench.

**Decided** ([decisions](../../../decisions.md#rendering)): on by default but for a CPU device; an
alpha-tested model within 2 km gives the frame back to the cascades until J59c; bodies as spheres; the
start by the measured stray and, where the sun is low over a triangle, the smooth surface; 2 km for casters
and receivers; `rayTracingError` a ten-thousandth of the extent in place of a percent.

**What Manifest sees:** the option `PathSettings::rayShadows`, the two flags and the setting;
`FrameStats::raySun`; hard-edged sun shadows on every device with ray queries; and its models cooked
again. No call it makes changes.

**What a frame with a sun now holds** on the RTX 5060 Ti, in bytes, which come out of the geometry
budget before the finer levels: the station in orbit 11.0 MB of structures for 1,217 instances, the
asteroid field 3.3 MB for 151, the station kit 2.9 MB for 12, ten posed figures 0.85 MB. The levels traced
stay loaded too, about 85 bytes a triangle to the structure's 24. In the default budget nothing gives way
that did not. The shadow maps stay allocated.

**The level traced**, by `rayTracingError`, each distinct model once: triangles; its structures, compacted;
what their build holds until it is done (the structures uncompacted, and the scratch); and the models'
levels loaded, all in MB. The ships are three of Manifest's.

| `rayTracingError` | Eye | Station kit | Large asteroid | Ships |
| --- | --- | --- | --- | --- |
| 1% (J42) | 676; 0.02; 0.04 + 0.01; 0.32 | 27,968; 0.73; 1.76 + 0.41; 2.9 | 5,120; 0.12; 0.32 + 0.07; 0.36 | 103,190; 2.8; 6.4 + 5.2; 15.4 |
| 0.5% | 1,052; 0.03; 0.07 + 0.01; 0.35 | as 1% | as 1% | 142,850; 3.8; 8.9 + 7.2; 19.6 |
| 0.25% | 3,308; 0.08; 0.21 + 0.05; 0.54 | 34,952; 0.93; 2.19 + 0.51; 3.5 | as 1% | as 0.5% |
| 0.125% | 6,616; 0.15; 0.42 + 0.09; 0.81 | as 0.25% | 10,240; 0.25; 0.64 + 0.15; 0.80 | 147,484; 3.9; 9.2 + 7.5; 20.0 |
| **0.01%** | 8,416; 0.19; 0.53 + 0.12; 0.96 | 118,628; 2.8; 7.4 + 1.7; 10.2 | 81,920; 1.7; 5.1 + 1.2; 6.4 | 175,282; 4.5; 10.9 + 8.9; 22.1 |
| The finest | 10,816; 0.24; 0.68 + 0.16; 1.2 | 368,724; 8.3; 22.9 + 5.3; 29.9 | as 0.01% | 212,346; 5.2; 13.2 + 10.7; 24.9 |

The figures deform, so they are traced as drawn, whatever the setting: 0.76 MB.

**Exit criterion as met**:

- Views with and without it: every reference there was is the same to the byte as before, by default
  and, but for the four views of the rays themselves, with `--no-ray-tracing`; ten are new.
  `rays-kit` and `rays-mirror` moved with `rayTracingError`, to the finer level their rays hit.
- The packed smoke test passes on lavapipe and on the RTX 5060 Ti, where the path is on by default, with
  synchronisation validation, no ray disagreeing with the prepass.
- The frame on the RTX 5060 Ti is within the [budget](../../../dense-geometry-and-ray-tracing.md#performance-budgets): it is shorter by rays in every scene measured, structures
  included, as the `opaque` pass is shorter too and the `sun-shadows` pass is spared. On the 5070 Ti only `orbit`
  is not, by 0.016 ms.

**The frame, by the cascades and by rays**, 2026-12-24, ambient occlusion by the samples:

| Scene | 5060 Ti | 5070 Ti | Structures, 5060 Ti |
| --- | --- | --- | --- |
| `benchmark` | 2.38, 1.78 ms | 1.30, 1.06 ms | 0.146 ms |
| `orbit` | 1.88, 1.78 ms | 1.00, 1.02 ms | 0.128 ms |
| `field` | 1.15, 1.02 ms | 0.64, 0.61 ms | 0.071 ms |
| `kit` | 0.85, 0.73 ms | 0.48, 0.43 ms | 0.039 ms |
| `figures` | 0.95, 0.87 ms | 0.55, 0.53 ms | 0.065 ms |
| `skin` | 1.01, 0.75 ms | 0.58, 0.44 ms | 0.031 ms |

Measured in Release with nothing else running, as the [benchmark](../../../build-and-gates.md#benchmark) says, each
scene in turn with and without:

```bash
cmake --preset clang-release && cmake --build --preset clang-release
scenes=build/clang-release/source/test/content/scene
python3 scripts/make-benchmark-scene.py $scenes/kit.yaml
for gpu in 5060 5070; do for scene in benchmark orbit field kit figures skin; do for shadows in --ray-shadows --no-ray-shadows; do
    echo "== $gpu $scene $shadows"
    build/clang-release/source/test/render_test --offscreen --gpu $gpu --window 1920x1080 \
        --scene $scenes/$scene.yaml $shadows --no-ray-occlusion --benchmark 300
done; done; done
```
