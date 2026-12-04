---
title: 'A shot''s depth of field'
description: 'An f-number and a focus drawn at half size'
date: '2026-12-03'
author: Ivan Hawkes
params:
    completionDate: '2026-12-03'
    due: null
    dependencies: null
    references: null
---

A shot's depth of field, J22's row.

<!--more-->

A sequence's shot may name an `aperture`, the f-number, and a `focus` in metres, one or two values
from its start to its end as `fov`, or left out the distance to what it looks at
(`SequenceShot::fNumber`, `focusFrom`, `focusTo`); refused below 0, a focus of other than one or two
distances above 0, or a focus with no aperture. `SampleSequence` carries the lens and how much of it
is shown (`SequenceView::focus`, `fNumber`, `depthOfField`), blended as the camera is, and the shell
hands it to the renderer each frame (`IRenderer::SetDepthOfField`). The lens is a full-frame
camera's, 24 mm high, its focal length from the vertical field of view; the circle of confusion is
the thin lens's from the resolved depth (`post.glsl`'s `DofInfinityRadius`, `DofRadius`, run as C++
by `Render::Post`). A `depth-of-field` pass at half size, after the outlines, gathers the HDR frame
over each pixel's circle, 32 taps on Vogel's spiral weighted by how far each tap's own circle
reaches; the output pass mixes it in by each full-size pixel's circle before bloom, leaving
unprocessed pixels sharp. With no sequence showing a lens the pass records nothing and the output
reads none of it. Exit criterion as met: the render suite holds the circle to a 50 mm lens at f/2
focused at 5 m worked by hand, none at the focus, half the infinity's at twice it, the sky's, the
near clamp, the blend's ramp, the tap weight, and the taps filling the disc; the scene suite reads a
shot's aperture and focus, refuses the four bad ones, and samples the blur in and out with the
weight, the focus pulled from 10 m to 2 m, the focus left out as the distance to the point looked
at, and a lens blended from none and to another; all 49 reference frames unchanged to the pixel on
lavapipe, and a capture of the orbit scene's pad through a 15-degree shot at f/1.4 shows the planet
and the railings blurred behind a sharp ship ([depth of
field](../../../rendering-effects.md#depth-of-field), [sequences](../../../animation.md#sequences)).
**Corrected by the J21–J23 cross-review**, 2026-12-03: only a lens a real camera has is drawn, f/0.7
to f/64, 9 mm to 1200 mm, focused from two focal lengths to 10⁹ m; the loader refuses a shot's
aperture or focus outside that, and the renderer draws a frame whose lens is outside it sharp, with
a warning (`2bc30822`), but a focus on a target past 10⁹ m as 10⁹ m, infinity's to the eye
(`b7becdd2`); the `depth-of-field` and `grade-mix` reference frames draw the depth of field and a
sequence's grade over a scene's cross-fade, and the console's `grade` takes a blend (`f616d374`)
