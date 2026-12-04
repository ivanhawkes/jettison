---
title: 'A test of the opaque copy made late'
description: 'The renderer''s late opaque copy covered'
date: '2026-12-02'
author: Ivan Hawkes
params:
    completionDate: '2026-12-02'
    due: null
    dependencies: null
    references: null
---

A test of the opaque copy made late, J83, left by
[J74](../../00-epics/rendering/p6-ep-j74-the-principled-bsdf.md)'s cross-review.

<!--more-->

The renderer's line on making the copy names the frame it is made at (`Renderer::EnsureOpaqueCopy`);
`scene/transmission.yaml`'s six balls are on the effects layer, which changes no frame; and the
smoke test makes a fifth run, `render_test` over the transmission bench with the balls hidden until
frame 30, failing unless that run alone made the copy, once, at the balls' frame or after. Exit
criterion as met: the smoke test passes on lavapipe, the copy made at the renderer's frame 30; with
`EnsureOpaqueCopy` called every frame it fails, the copy made 17 times across the runs, the
transmission run's at frame 0; the `transmission`, `blend` and `backlit` reference views unchanged
to the pixel ([the headless render test](../../../build-and-gates.md#headless-render-test),
[refraction](../../../rendering-effects.md#refraction))
