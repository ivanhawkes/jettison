---
title: 'Ray-tracing foundation'
description: 'Acceleration structures built each frame'
date: '2026-11-25'
author: Ivan Hawkes
params:
    completionDate: '2026-12-24'
    due: null
    dependencies:
        - p2-ft-j37e-levels-of-detail-for-model-files
        - p2-ft-j51-the-deform-pass
        - p2-ft-j68-bindless-textures
    references: null
---

The ray-tracing foundation, J42: the scene as acceleration structures, for the effects from
[J44](p6-ft-j44-ray-traced-sun-shadows.md) on to trace. The
top level's build time is still to be measured, on a quiet machine, by the command below.

<!--more-->

**Built** ([ray tracing](../../../rendering.md#ray-tracing)):

- The cook marks each mesh's ray-tracing level (`rayTracingLevel`, within `rayTracingError`, 1% of its
  extent by default; a ten-thousandth since [J44](p6-ft-j44-ray-traced-sun-shadows.md)).
- A bottom-level structure a model, compacted; one a deformed draw, refitted from
  [J51](../characters/p2-ft-j51-the-deform-pass.md)'s vertices and built again as its level changes;
  and the top level each frame, in the `acceleration-structures` pass, whose barriers the pass list
  derives.
- `rays.glsl`: the trace, the hit's vertices by address and its material through
  [J68](p2-ft-j68-bindless-textures.md)'s table, for J47.
- The overflow order's ray-tracing steps, and the structures' bytes and counts in `GetFrameStats`, the
  Renderer panel and the benchmark's report.
- The proof: the ray check, the `rays` debug view, the bench `scene/traced.yaml` and four reference
  views.

**Decided** ([decisions](../../../decisions.md#rendering)): the structures are built only in a frame that
something traces in; what rays need is a descriptor set of its own; the check compares with the
raster's object IDs and depth; a refit is never replaced by a rebuild on a timer. Bodies, transparent
primitives and alpha testing are left out or opaque as the plan has them.

**The processor's cost** of it was some 2.3 ms a frame for the benchmark scene's 10,012 instances (quiet machine,
3.19 ms of wall time against 5.45 on the RTX 5060 Ti), all of it work on one thread, none a wait: 1.37 ms sorting them
by distance for a budget they all fitted, and the rest writing them and reading the draws. The sort is now done only
where some are left out, and the writing is the worker pool's ([decided](../../../decisions.md#rendering)). It is
about 0.4 ms since, a provisional figure from a busy machine: rounds between 0.24 and 0.66 ms, where the code before took
2.3 to 2.5 beside them.

**Exit criterion as met**, but for the time:

- The smoke test is clean on lavapipe with ray tracing on, synchronisation validation included, and the
  bench on the RTX 5060 Ti.
- `RayQueryTests.cpp`'s test shader hits the instance it should, from its front, mirrored and
  double-sided, and a deformed draw where its vertices are after a refit and after a change of level.
- Over the bench's camera going out and back, 287,328 rays: 14 structures built for the deformed draws
  and 186 refitted, no ray disagreeing with the prepass; the same in budgets from 1.6 to 4 MiB, where
  figures deform coarser levels, leave the structures and come to rest. With the refits left out,
  11,358 rays disagree.
- Every reference view there was before is the same to the byte.
- The top level's build time for 10,000 instances is not measured. The scene below puts 10,012 instances
  in it, 9.1 MB with its scratch on the RTX 5060 Ti.

**To measure**, in Release with nothing else running, as the
[benchmark](../../../build-and-gates.md#benchmark) says, against the plan's budget of 0.5 ms, the
`acceleration-structures` pass's time:

```bash
cmake --build --preset clang-release
scenes=build/clang-release/source/test/content/scene
python3 scripts/make-benchmark-scene.py $scenes/kit.yaml
build/clang-release/source/test/render_test --offscreen --gpu 5060 \
    --scene $scenes/benchmark.yaml --run "view rays" --benchmark 300
```
