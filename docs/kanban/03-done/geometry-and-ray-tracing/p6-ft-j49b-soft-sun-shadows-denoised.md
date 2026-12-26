---
title: 'Soft sun shadows, denoised'
description: 'A cone of rays on the frame history'
date: '2026-12-25'
author: Ivan Hawkes
params:
    completionDate: '2026-12-26'
    due: null
    dependencies:
        - p6-ft-j49a-motion-history-and-temporal-aa
    references:
        - p6-ep-j49-temporal-foundation-glossy-reflections
---

The sun's shadows by rays with the width the sun's disc gives them, steadied on J49a's history.

<!--more-->

## What was built

[Soft shadows](../../../rendering.md#soft-shadows): five passes from one ray a pixel to a mask the lit programs read; the
setting `render.softShadows`, off by default, with its words in four languages, `--soft-shadows`, and
`view sun-shadow`. Twelve tests (`SoftShadowTests.cpp`), four of them rendered; the bench `soft-shadows.yaml` and its
reference view.

## What was settled

- **In house, not FidelityFX's denoiser**: [the reasons](../../../decisions.md#rendering), and which of them were read
  and which reckoned.
- **Hard after a cut**, and with the clock held: one ray a pixel with no history is noise.
- **Each texel of the history says how deep its surface was**, and is read for no other: beside an edge the
  jitter puts one surface's light in the other's history, and it trailed as a dark fringe.
- **The blur is across and then down, its taps dense.** Twelve scattered taps left noise a pixel wide, which temporal
  anti-aliasing holds as thin things.
- **A tile has changed at one to two deviations**, as few as that because its rays are spread over the disc and not
  random. At three to five a walking figure's shadow trailed by six pixels and more.
- **The rays start where the hard ones do**, by the unit normals the lit programs interpolate. Worked out from the
  prepass's own, a patch of light on the station's hab was 13 pixels too long.

## What it does

The camera turned 0.001 radians a frame over 40 frames, 1920x1080 on lavapipe: how much each pixel's brightness jumps
from frame to frame (the second difference, of 255: its mean, and the mean of the worst hundredth), and how sharp the
picture is (its mean gradient).

| Where | Hard: mean, worst, gradient | Soft |
| --- | --- | --- |
| The kit's struts | 0.737, 23.4, 8.71 | 0.702, 21.8, 8.64 |
| The hab, close | 1.501, 46.7, 5.99 | 1.490, 46.5, 5.95 |
| A crate before a shadowed ground | 0.300, 12.9, 2.97 | 0.227, 5.3, 2.95 |
| The bench's rails, their shadows wide | 0.344, 20.8, 2.31 | 0.164, 2.3, 2.27 |
| A swaying figure's shadow, the camera still | 0.475, 42.9, 2.15 | 0.303, 20.2, 2.10 |

Here and there it is the worse: the figure's 99th hundredth is 9.1 to the hard one's 3.1, its shadow's edge being
pixels wide and moving; and a few tiles of the hab are up by a sixth.

## Exit criterion

- **Sharp at its caster and as wide as the sun's size says**: tested on a wall at three distances, to two pixels.
- **Still in a still scene**: tested, no pixel of the wall beside the casters changing by a fiftieth of the light from one frame to the next.
- **Nothing trails a moving caster past a few frames**: tested, gone by the ninth.
- **Off, nothing changes**: the 36 `*-rays` and `*-temporal` views are the same to the byte as before it.

Ten scenes with a sun were drawn with it on both cards, offscreen, with nothing from the validation layer.

## What it costs

GPU milliseconds a frame at 2560 x 1440 under temporal anti-aliasing, the mean of 300 frames, Release, effects by rays, the
lanes' work stopped (2026-12-26). "As first built" is before `shadow-rays` left each pixel's history beside its ray, when
`shadow-change` found it again a tile at a time and was half of the cost; it takes 7 MiB more at 1440p, and the pictures
measure the same:

| Scene | 5060 Ti, hard | Soft | As first built | 5070 Ti, hard | Soft | As first built |
| --- | --- | --- | --- | --- | --- | --- |
| `kit` | 1.51 | 1.79 | 2.02 | 0.81 | 0.97 | 1.13 |
| `figures` | 1.80 | 2.14 | 2.46 | 0.96 | 1.14 | 1.35 |
| `interior` | 4.10 | 4.66 | 5.44 | 2.22 | 2.46 | 3.02 |
| `soft-shadows` | 2.73 | 3.38 | 4.17 | 1.38 | 1.68 | 2.27 |
| `soft-hair` | 7.13 | 7.97 | 8.64 | 3.54 | 3.99 | 4.55 |

## What is left

- **It stays off by default**, for what it costs.
- **After a level of detail fades out**, up to a dozen single pixels on the hab stay lit for some six frames,
  where the hard shadow changes at once.
- **No test holds where the rays start** on a coarse level: a sphere's does not differ enough to show it. The hab
  from `orbit 2.2 0.5 14 hab`, a second and more into the run, does.
- Hair and skin are traced from though they take the sun by the close map (`shortcut:` in `shadow_rays.frag`).

**Design:** [dense geometry and ray tracing](../../../dense-geometry-and-ray-tracing.md#j49-temporal-foundation-and-glossy-reflections).
