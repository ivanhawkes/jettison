---
title: 'Post-processing and screen-space effects'
description: 'Phase 10c'
date: '2026-11-13'
author: Ivan Hawkes
params:
    completionDate: '2026-11-13'
    due: null
    dependencies: null
    references:
        - p2-ep-ph10-presentation-polish
---

Phase 10c, post-processing and screen-space effects.

<!--more-->

## Work

Done 2026-11-13. Catalogue entry 28. A chain of full-screen post passes in the pass list on the
resolved targets, over one GLM-compatible file (`post.glsl`, which the render suite runs as C++,
`render/PostProcess.h`) ([post-processing](../../../rendering-effects.md#post-processing)). Bloom,
Jimenez's chain of five levels down from the frame and back up, the first weighing its boxes by
brightness, mixed into the frame by its strength in the output pass. Ambient occlusion, Scalable
Ambient Obscurance from the depth prepass's depth and view-space normals at sample zero, blurred
over its 4 × 4 pattern, before the opaque pass shades, dimming the image-based light alone, the
specular by Lagarde's fit; F6 shows it. The depth prepass gains a fragment stage for the normals and
object IDs, and runs when asked for, with ambient occlusion, or with an outline in view. A stencil
on the depth target (`D32_SFLOAT_S8_UINT`, its depth and stencil resources of their own in their own
layouts, `separateDepthStencilLayouts` now required), written by every opaque draw as its batch's
reference and resolved to sample zero with the depth: bits 0 to 2 the cockpit, the outlined and what
post-processing leaves alone (`MaskComponent`), 3 to 7 the game's
([masks](../../../rendering-effects.md#masks)). An object ID buffer from the prepass, a whole number
in a float, since lavapipe has no multisampled integer targets. Outlines (`OutlineComponent`), the
selected's line a pixel wide by the stencil and the targeted's glow by a jump flood from the IDs, in
one stencil-tested pass ([outlines](../../../rendering-effects.md#outlines)); the shell outlines
what is picked and marks the hull flown from its seat as the cockpit. A light's intensity driven by
time (`LightAnimation`), by the wave a material's parameters move by (`Scene::Wave`, moved from
render); a reserved pad's lamps blink. A test bench, `scene/post.yaml`, `--[no-]ambient-occlusion`,
`--bloom` and the console's `view`. Screen-space reflections stay out (see
[decided](../../../decisions.md)).

## Exit criterion

Met: the post bench two seconds in (occlusion under the crates, the selected crate's line, the
targeted pod's glow about it and its fin as one shape, the panels' bloom, the beacon bright and
lighting the wall) a seventh reference view, the seven captured twice on lavapipe with no pixel
differing, in 29 s; the smoke test's synchronization validation clean over the new passes. On the
RTX 5060 Ti at 1243 × 1338 the orbit scene's frame takes 0.64 ms with occlusion and bloom (0.42 ms
without), the transparent pass's bench 1.32 ms and the post bench 1.58 ms, occlusion the most of
each. On lavapipe at 640 × 480 the orbit scene takes 44.2 ms with bloom and without occlusion, a CPU
device's default (10b's commit, measured the same day: 35 to 36.5 ms), and 53 ms with it.
