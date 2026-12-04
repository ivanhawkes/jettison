---
title: 'Indexed levels cross-faded'
description: 'J71b''s first half'
date: '2026-12-02'
author: Ivan Hawkes
params:
    completionDate: '2026-12-02'
    due: null
    dependencies: null
    references:
        - p6-ep-j71-fades-for-what-loads-late
---

Indexed levels cross-faded, J71b's first half.

<!--more-->

A draw on the indexed path whose level changes, by distance or as a finer level loads, draws its new
level and, as a second instance in the view, the level it drew last frame (`EntityLod::from`,
`changed`; `Renderer::m_drawFromLods`), over `fade_in`'s time: the instance carries the range of the
dither's values it draws (`GpuInstance::fadeFrom` to `fadeIn`, `fade_in.glsl`'s `FadedOut` taking
it), the new level the share it has come in and the old one the rest, so each pixel is drawn once
between them in the prepass and the opaque pass. The old level is wanted till it is done, its shadow
and outline are the new level's, and a deformed draw, one whose materials do not fade, and one with
a transparent primitive at either level change at once. Exit criterion as met: the `level-fade` view
(`scene/asteroid.yaml`, the threshold raised to 40 pixels at 0.2 s) catches the asteroid 0.3 s into
its change, both levels interleaved with no hole, the same to the byte run after run;
`fade-in-indexed` recorded again, 14 pixels on the asteroid moved as its finer levels now cross-fade
as they load; the other 47 views unchanged to the pixel; the render, scene, animation and app suites
pass. **Left**: a meshlet page's finer groups cross-faded, done in [J71b's second
half](p2-ft-j71b-meshlet-cuts-cross-faded.md)
