---
title: 'What loads late fades in'
description: 'J71''s first step: a late draw fades in'
date: '2026-12-02'
author: Ivan Hawkes
params:
    completionDate: '2026-12-02'
    due: null
    dependencies: null
    references:
        - p6-ep-j71-fades-for-what-loads-late
---

What loads late fades in, J71's first step, placed by the user with J77.

<!--more-->

A draw first drawn after its scene is shown fades in from nothing to whole over
`Render::kDefaultFadeInSeconds` (0.3 s), `IRenderer::SetFadeInSeconds` and the console's `fade_in`,
0 for none: `Renderer::SelectLods` keeps when each draw was first drawn beside its level
(`EntityLod::shown`), found by its key as the level is, and a draw on its scene's first frame or
under a whole screen fade is whole from it; `FadeIn` gives the share by presentation time, carried
in the instance (`GpuInstance::fadeIn`, in `wrinkles`' spare lanes). The depth prepass and the
opaque programs (`mesh`, `unlit`, `planet`) leave out the same pixels by interleaved gradient noise
(`fade_in.glsl`), demoted to helpers once the colour is made (`shaderDemoteToHelperInvocation`
enabled); the shadow pass is whole. The console's `layer` shows and hides a scene layer, as the
Scene panel does; `scripts/capture.sh` runs `fade_in 0` first. Exit criterion as met: `fade-in` and
`fade-in-indexed` (`scene/fade-in.yaml`, the indexed one with the depth prepass) catch the generated
asteroid shown at 0.2 s half faded in, 51% of its pixels drawn on both paths, the same to the byte
run after run; the render suite checks `FadeIn` and that each instance carries its own; the other 45
reference views unchanged to the pixel. **Left**
([J71](../../00-epics/rendering/p6-ep-j71-fades-for-what-loads-late.md)): finer levels and arriving
textures cross-faded ([fading in what loads late](../../../rendering.md#fading-in-what-loads-late))
