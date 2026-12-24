---
title: 'Lamps in what is reflected'
description: 'The nearest local lights at a reflection''s hit'
date: '2026-12-24'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: null
    references:
        - p6-ft-j47-sharp-ray-traced-reflections
---

A mirror in a room lit by lamps shows the room nearly black, as a reflection's hit is lit by the sun, the environment and its
own glow alone.

<!--more-->

Left out by [J47](../../03-done/geometry-and-ray-tracing/p6-ft-j47-sharp-ray-traced-reflections.md), whose pictures of an
interior show it: the lists of local lights are of what the view sees, and what is reflected is often behind the camera.

- Add the two or three lights that matter most at the hit, chosen from the frame's lights by their strength there, with
  no shadow ray, or one for the strongest if the budget has room for it.
- The choice must not jump as the camera moves: a light fades in and out of it.
- Measured with J47's budget of 1.5 ms, which has not been measured yet.

**Done when** the polished interior's floor and globe show the room lit as it is seen directly, near enough to pass by eye,
a scene without local lights costs what it did, and the views without reflections are unchanged.

**Feature doc:** [dense geometry and ray tracing](../../../dense-geometry-and-ray-tracing.md).
