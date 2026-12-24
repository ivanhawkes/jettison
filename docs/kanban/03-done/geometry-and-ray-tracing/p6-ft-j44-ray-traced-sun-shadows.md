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

**Touches:** [J59c](../../01-to-do/characters/p6-ft-j59c-alpha-tested-geometry-for-ray-queries.md), which takes the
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
start by the measured stray and the smooth surface; 2 km for casters and receivers.

**What Manifest sees:** the option `PathSettings::rayShadows`, the two flags and the setting;
`FrameStats::raySun`; hard-edged sun shadows on every device with ray queries; and its models cooked
again. No call it makes changes.

**What a frame with a sun now holds** on the RTX 5060 Ti, in bytes, which come out of the geometry
budget before the finer levels: the station in orbit 1.2 MB for 1,217 instances, the asteroid field 0.35
MB for 151, the station kit 0.74 MB and 0.3 MB of ray levels kept loaded, ten posed figures 0.85 MB. In
the default budget nothing gives way that did not. The shadow maps stay allocated.

**Exit criterion as met**, but for the time:

- Views with and without it: every reference there was is the same to the byte as before, by default
  and, but for the four views of the rays themselves, with `--no-ray-tracing`; nine are new.
- The packed smoke test passes on lavapipe and on the RTX 5060 Ti, where the path is on by default, with
  synchronisation validation, no ray disagreeing with the prepass.
- **Open: the frame on the 5060 Ti within the
  [budget](../../../dense-geometry-and-ray-tracing.md#performance-budgets)** (0.5 ms for the sun's
  shadows, 0.5 ms for the structures) is not measured.

**To measure**, in Release with nothing else running, as the
[benchmark](../../../build-and-gates.md#benchmark) says, each scene in turn with and without: the
`opaque` pass's difference is the rays' cost, less the `sun-shadows` pass they save, and
`acceleration-structures` the structures'; `--gpu 5070` for the RTX 5070 Ti.

```bash
cmake --preset clang-release && cmake --build --preset clang-release
scenes=build/clang-release/source/test/content/scene
python3 scripts/make-benchmark-scene.py $scenes/kit.yaml
for gpu in 5060 5070; do for scene in benchmark orbit field kit figures skin; do for shadows in --ray-shadows --no-ray-shadows; do
    echo "== $gpu $scene $shadows"
    build/clang-release/source/test/render_test --offscreen --gpu $gpu --window 1920x1080 \
        --scene $scenes/$scene.yaml $shadows --benchmark 300
done; done; done
```
