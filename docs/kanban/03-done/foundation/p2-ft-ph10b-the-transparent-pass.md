---
title: 'The transparent pass'
description: 'Phase 10b'
date: '2026-11-13'
author: Ivan Hawkes
params:
    completionDate: '2026-11-13'
    due: null
    dependencies: null
    references:
        - p2-ep-ph10-presentation-polish
---

Phase 10b, the transparent pass.

<!--more-->

## Work

Done 2026-11-13. Catalogue entry 28. A program's blend in its descriptor (`ProgramBlend`): a
transparent program's draws and the particle emitters in view sorted back to front
(`BuildBackToFront`) and drawn last in the opaque pass's rendering, after the sky and the air, lit
through the clusters, tested against the surfaces' depth and writing none, and blended by what they
add and what they let through by colour (`BlendMode::Transmissive`, dual-source blending, which the
device is now required to have) ([transparency](../../../rendering-effects.md#transparency)). Glass
(`glass.frag`), a thin tinted dielectric pane, on the ships' canopies and a buggy's windscreen. GPU
particles (`ParticleEmitterComponent`, a scene file's `particles`): a pool of 2^17 slots stepped in
place by a compute pass, each emitter a ring of it whose births the CPU tells and nothing read back
(`render/Particles.h`, `particles.glsl`, which the render suite runs as C++), at rest in the frame
of the emitter or of an entity it names, drawn as sprites facing the camera, drawn out along their
motion, adding light, hiding a share of what is behind them, and lit as small Lambertian spheres
([particles](../../../rendering-effects.md#particles)). A plume at each nozzle of the simulation's
ships, from their throttle (physics shows `FlightControls` in snapshots); a jump's streaks past the
camera, and its flash. A test bench, `scene/effects.yaml`, and the console's `pilot`.

## Exit criterion

Met: the bench three seconds in (clear and amber glass over coloured stripes, a plume, lit smoke,
sparks) captured twice on lavapipe with no pixel differing, and a reference view of the gate's, the
six views together in 24 s; in the shell, the shuttle's plumes from full ahead in the chase view,
and a jump's streaks and flash from the orbit and chase cameras. On the RTX 5060 Ti at 1243 × 1338,
the bench's frame takes 0.72 ms, of which its glass 0.09 ms and its particles 0.03 ms, and the orbit
scene's 0.29 ms, its parked ships' idle plumes neither stepped nor drawn (9d: 0.32 ms). On lavapipe
at 640 × 480 the bench's frame takes 25 to 27 ms, its particles about 4 ms and its glass about 2 ms
of it, and the orbit scene's 36 ms (9d: 33 ms).
