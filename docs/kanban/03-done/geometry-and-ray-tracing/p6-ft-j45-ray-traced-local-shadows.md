---
title: 'Ray-traced local shadows'
description: 'Point and spot lights that opt in'
date: '2026-11-25'
author: Ivan Hawkes
params:
    completionDate: '2026-12-24'
    due: null
    dependencies:
        - p6-ft-j44-ray-traced-sun-shadows
    references: null
---

Ray-traced shadows for the point and spot lights that opt in.

<!--more-->

## What it is

`castsShadows` opts a point or spot light in; a bounded number per pixel, nearest first.

**Needs:** J44

**Touches:** The ray-traced half of [J27](../../01-to-do/rendering/p4-ft-j27-rendering-not-yet-placed.md)'s spot
and point shadows

**Design:** [dense geometry and ray tracing](../../../dense-geometry-and-ray-tracing.md#stages),
each stage's exit criterion.

## As built

Built 2026-12-24, [local shadows by rays](../../../rendering.md#local-shadows-by-rays):

- `castsShadows` on `Scene::LightComponent` and in a scene file's `light`, false by default. No glTF light is
  read, and no console command or panel edits a light, so there was nowhere else for it.
- One ray to each of the four nearest lights that cast and reach the fragment, in the lit programs' `_rays`
  variants: surfaces, skin, hair, glass, blended surfaces, planets and particles, all of which share the choice
  (`KeepNearest` in `clusters.glsl`, tested as C++).
- The structures built for the lights alone where there is no sun.
- The debug view `shadow-rays`, `FrameStats::castingLights` and `rayLights`, the log's line, and
  `make-light-budget-scene.py --casting`.
- The scenes `lamps` and `lamps-all` and their four reference views; the ray-tracing bench's lamp casts, so the
  smoke test traces it beside the sun.

**Decided** ([decisions](../../../decisions.md#rendering)): four a fragment, a best guess, and the rest
unshadowed; the choice by distance and the vertices' normal, with a margin; the ray ended 0.25 m short of
the light, and larger housings by a rule of scenes; no local shadows in a frame an alpha-tested model gives
back to the cascades; the sun's path and setting; one ray for all of a light on skin.

**What Manifest sees:** `LightComponent::castsShadows` and the scene key `castsShadows`, which a saved scene now
writes; `DebugView::ShadowRays`, the ninth of `kDebugViews`; `FrameStats::castingLights` and `rayLights`; and
the log's "Path ray-traced shadows", which was "ray-traced sun shadows". Its lights are as they were until
they ask. Its floodlights stand at the middle of their poles' heads: one that asks wants its light outside the
head if that is wider than 0.25 m from the middle.

**Exit criterion as met**:

- The reference view of a shadowed spot is `lamps-rays`, the spot at the middle of its lamp's box.
- Of a scene that asks every light to cast, twelve lights, `lamps-all-count` shows each pixel's rays: four over
  the deck, and nowhere more. The render suite has the choice never keep more than four of up to fifteen, and
  the four nearest.
- Every reference there was is the same to the byte as the capture of the commit before.
- The packed smoke test passes on lavapipe and on the RTX 5060 Ti, with synchronisation validation.
- The time on the RTX 5060 Ti is within the [budget](../../../dense-geometry-and-ray-tracing.md#performance-budgets) (0.75 ms for eight shadowed lights in view): the twelve of
  `lamps-all` cost 0.28 ms in the `opaque` pass and 0.05 for the structures, 0.14 and 0.05 on the 5070 Ti, and
  the station's 254 no more casting than not (2026-12-24). So four a pixel stays.

**Measured** in Release with nothing else running, as the
[benchmark](../../../build-and-gates.md#benchmark) says. The lamps' scenes have no sun, so with and without
differ by the local shadows alone, in the `opaque` pass, and by the structures, in `acceleration-structures`; the
station's 254 further lights are timed casting and not, the sun traced in both.

```bash
cmake --preset clang-release && cmake --build --preset clang-release
scenes=build/clang-release/source/test/content/scene
python3 scripts/make-light-budget-scene.py $scenes/orbit.yaml
python3 scripts/make-light-budget-scene.py $scenes/orbit.yaml --casting
bench() { build/clang-release/source/test/render_test --offscreen --gpu 5060 --window 1920x1080 \
    --scene $scenes/$1.yaml $2 --no-ray-occlusion --benchmark 300; }
for scene in lamps lamps-all; do for shadows in --ray-shadows --no-ray-shadows; do
    echo "== $scene $shadows"; bench $scene $shadows
done; done
for scene in light-budget light-budget-casting; do echo "== $scene"; bench $scene --ray-shadows; done
```
