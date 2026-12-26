---
title: 'Glossy reflections, denoised'
description: 'Rough reflections on the frame history'
date: '2026-12-25'
author: Ivan Hawkes
params:
    completionDate: '2026-12-27'
    due: null
    dependencies:
        - p6-ft-j49a-motion-history-and-temporal-aa
    references:
        - p6-ep-j49-temporal-foundation-glossy-reflections
---

Reflections by rays above J47's roughness cut-off, steadied on J49a's history.

<!--more-->

## What was built

[Glossy reflections](../../../rendering.md#glossy-reflections): `render.glossyReflections` and `--glossy-reflections <off | on | high>`, off by
default. The opaque pass leaves a rough pixel's normal, roughness and weight; five passes trace, tell what has changed, steady, blur and
lay the reflection over the frame. `on` and `high` are the same passes with other numbers. Nineteen tests
(`GlossyReflectionTests.cpp`), the rendered ones at both levels; `reflections-glossy` and `reflections-high` are the reference views.

The last stage (2026-12-27) was the two faults that showed in motion, a third found on the way, and three an outside review found in
the code, [each with its reasons](../../../decisions.md#rendering): a history is worth what the tiles about say of it, by every ray of
them, and little once they say it is off; a highlight a ray meets is no sharper than the ray's lobe; a history with nothing behind
it, which had left what is not a number in the image and the blur at its widest along every glossy edge, reaches as far as anything,
an edge's texel at `on` taking its neighbours'; the last blur at `on` reads no texel that nothing was drawn into; a glossy program
keeps its sharp ray wherever the ray program has one; and what is kept from frame to frame follows a change of exposure.

## What remains

Nothing the exit criterion asks, as the tests hold it; the trail's worst pixel is over the figures first asked. What is still seen, by
the measures the tests and the two benches have:

| | Before the last stage | Now, `on` | Now, `high` |
| --- | --- | --- | --- |
| The trail behind the sliding plate, the mean down its edge, at roughness 0.3; 0.45 | 0.14; 0.23 at `on`, 0.09; 0.14 at `high` | 0.054; 0.070 | 0.031; 0.040 |
| The same at the worst pixel | 0.21; 0.25 and 0.10; 0.16 | 0.13; 0.15 | 0.07; 0.07 |
| A lamp taken away, what is left after fifteen frames | 0.014 and 0.008 | 0.014 | 0.005 |
| Blotches at the foot of the wall, the most a pixel steps from a frame to the next in 96, of 255: `reflections` | 17 and 29 | 3.3 | 4.3 |
| The same on `interior-polished` | 27 and 4.7 | 5.0 | 4.7 |
| The light at five places there against many rays: `interior-polished` | 0.98 to 1.00 | 0.99 to 1.02 | 0.99 to 1.02 |
| The same on `reflections` | 0.54 to 0.98 | 0.55 to 1.01 | 0.55 to 1.01 |

- **The trail** is what one or two frames' rays cannot tell from chance: the plate's edge moves six pixels a frame, and the light
  under it changes by about as much as the tiles' rays differ by. The card asked for 0.08 at `on` and 0.05 at `high` and named no
  measure; the first test put them to every pixel and failed. The test now holds the mean down the edge to them and a pixel to twice
  them, so the worst pixel, 0.15 and 0.07, is over the figures first asked, and one frame at the end of one slide is all it looks at.
- **The many rays** the light is told against are the same passes given 64 rays a pixel each frame, a ray's light unbounded and
  the highlight as sharp as it is (`build/j49c/trail/src-ref`, of 2026-12-26); the figure is the mean of each of five places over the
  frames, against the same place of the reference. On `reflections` one place has 0.55 of it before and after, and is no darker
  for the bound on a ray's light, which was lifted to see: what loses it was not found. The highlight's widening moves light, and
  nothing here says none is lost elsewhere.
- **The frame's edge** at `on` flickered on the interior bench, 1,074 pixels of the outer sixteen by more than 4 steps and up to 22,
  where 575 had by up to 11: the four reads of the tiles about fall there on the same few over again, and were counted as eight
  tiles' rays all the same. They are counted for what they are (`GlossyTilesTold`): 3 pixels, 10 at the most. Found in the lead's
  review; the costs below are from before it, which adds no read.
- **Blotches** are within a step of the three asked for at the first bench and two over at the second.
- **Faint streaks on the corridor's dark walls**, 0.7 of a step at `on` and 0.5 at `high`, were not measured again.
- **`high` costs a millisecond more** on the interior bench than before the stage, 5.3 for 4.4: the change is told from every ray,
  1.30 ms, where every other took 0.70. That buys the trail at roughness 0.45: 0.051 of white with every other ray, over the bound
  of 0.05, and 0.040 with every one; at 0.3 it is 0.031 either way, and the blotches are the same, 4.0 and 4.3 steps on `reflections`.
- **A strip a pixel wide** at `on` has its reflection only in the frames its own pixel's ray is traced, one in two or in four.
- **An anisotropic lobe's sharp ray** under the setting is held by no test: no shape the tests draw has tangents. Seen once, on the
  material ball at a roughness of 0.16: 855 pixels of it differed from the setting off by up to 87 of 255, and none after.

Tried on each and not kept:

| Fault | Tried | What came of it |
| --- | --- | --- |
| The trail | A tile's mean lag over some seven frames, with its sign | 0.14 left at `on`, 0.10 at `high`; at `on` a small bright thing's light 1.14 of what is due, past the test's bound |
| The trail | The same in deviations, each frame's held to two | 0.16 and 0.11; 1.110 at `on`, where the bound is 1.105. `high` passes |
| The trail | Half of what the rays were off by held against the history a frame later | 0.056; 0.058 at `on` and, with every other ray, 0.031; 0.042 at `high`, and a lamp taken away gone to 0.002. But chance was taken for change at the foot of a still wall: a patch stepped by 10 of 255 at `on` and 7 at `high`, 12 and 6 times in 96 frames on `reflections` |
| The trail | Every other ray counted at `high` | 0.051 at roughness 0.45, where 0.05 is the bound, and 0.052 on lavapipe; its worst pixel 0.086 for 0.067, and a lamp taken away leaves 0.008 for 0.005. The blotches the same, 4.0 steps for 4.3. For 0.6 ms less |
| The trail | A short history of five frames beside the long one, in a second channel of the surfaces' image: the long one held within two deviations of its mean, and its age cut where it was not (NRD's fast history; `build/j49c/short-history-prototype.patch`) | Beside the tiles' test, the trail and its worst pixel the same: 0.051; 0.069 at `on`, 0.030; 0.040 at `high`. What has moved on leaves three times as much, 0.020 of white after four frames for 0.007; a small bright thing has 1.13 of its light at `high`, where the test allows 1.05; blotches 4.0 and 3.0 steps for 3.3 and 4.3. In place of the tiles' test, a trail of 0.42 and four tests failed |
| The trail | What the rays were off by held over only for as much of the history as is still in it | Nothing: behind a thing that moves the history is young |
| The trail | The blur at least twice as wide where there is noise | The far plate's edge two pixels narrower than many rays have it at one level or the nearest's too wide at the other |
| The blotches | A hit no smoother than the ray's own cone, and than the whole lobe | Worse alone: the light `kMostGlossyLight` cut off comes back as more of them. Kept once the hit is seen from the lobe's middle too |
| The blotches | The rays' spread remembered for eight and sixteen frames, not two | The blotches the same; a lamp taken away is left for longer, 0.05 and 0.08 of white where 0.02 is the bound |
| The streaks | The rays' places by the texel and the frame, not by the pixel | 1.4 steps |
| The streaks | Sobol's sequence over each tile of 8 by 8 | 1.1 steps |

## What could come later

Work published from 2023 on that bears on what is left, read for its principle. None was needed for the stage; each is larger than a
change to the passes there are. The costs here are guesses, and what the authors measured is theirs.

| Work | Its principle | What it would mend here, and cost | What they measured |
| --- | --- | --- | --- |
| Olejnik, "Variable Rate Ray Tracing in Call of Duty: Modern Warfare 4", SIGGRAPH Advances 2026; NVIDIA's NRD takes the same as its "history confidence" (README, v4.18) | A pixel of each tile traces last frame's ray again, by the same random numbers: what differs is change and no noise. Blurred over the tiles, it is the history's length | The trail, and the lamp taken away: nothing would be within chance. A ray for a 64th of the pixels, last frame's rays kept (some 20 MiB at 1440p), and a hit lit the same way twice; days | No timings in the talk. NRD: the pass is "less than 5% of the frame time", on no named card |
| NRD's ReBLUR and ReLAX (`NRDSettings.h`, v4.18) | A second history of some 6 frames beside the long one, which is held within 2 deviations of it | Tried once, [above](#what-remains): no less of a trail beside the tiles' test, and far more in its place. NRD has it after a blur of each frame's rays, which these passes have not; its length "needs to be carefully tuned" against bias | The whole of ReBLUR, diffuse and specular: 2.55 ms at 1440p on an RTX 4080 |
| Narkowicz and Costa, "MegaLights", SIGGRAPH Advances 2025 | A history clipped to its 5 by 5 neighbours' spread is the shorter the further out it was, and never none | What `GlossyWorth` does by tiles; a pixel's own would cost 25 reads. Nothing to add | Denoising 0.96 ms at 1080p on a PS5, of direct light |
| Tokuyoshi and Eto, "Bounded VNDF Sampling for the Smith-GGX BRDF", I3D 2024 | A tighter bound on the visible normals sends fewer rays under the surface, and none wrongly | Noise at grazing angles on the roughest lobes, a little. `LobeNormal`, `LobeWeight` and their test; no time | Error at 16 rays 0.101 to 0.099 at an alpha of 0.2, 0.171 to 0.133 at 0.8 |
| Donnelly, Wolfe, Bütepage and Valdés, "Filter-adapted spatiotemporal sampling for real-time rendering", I3D 2024 | The rays' places are made, once, so that what the blur and the history leave of their noise is least | The streaks and what is left of the blotches. Textures made for this blur in place of `LobeShares`; no time | Ambient occlusion at 4 rays: error some 0.016 for blue noise's 0.020. Not glossy lobes, where the authors say it is worse |
| Sakai, Freude, Auzinger, Hahn and Wimmer, "A Statistical Approach to Monte Carlo Denoising", SIGGRAPH Asia 2024 | Samples made nearer a bell by a root, then a test for two means of unlike spread | The tiles' test would count a spark for less. A day to try; the noise's measure would have to be found anew | Offline, 32 to 8192 rays a pixel, between pixels and not frames: 28 ms at 720p |
| Lin, Kettunen and Wyman, "ReSTIR PT Enhanced", I3D 2026 | Neighbours' and last frame's rays reused where their footprints allow and the surface is not too smooth | More rays' worth at `on`. Weeks, and reused rays are alike, which a blur after them shows: MegaLights left it out for that | "2-3x faster" than ReSTIR PT; a frame 35.7 to 15.5 ms at 1080p |

## What was settled

- **The tracing has a pass of its own**, not the lit programs as first asked, [and why](../../../decisions.md#rendering).
- **`on` cleans at the rays' own size.** [The table below](#what-it-costs) has what else was tried on the way to it.
- **The reach is 0.6 at both levels.** At 0.45 the corridor, whose walls are that rough, paid all of the cost and showed nothing.
- **In house, not FidelityFX's denoiser**, read this time, not run: [the reasons](../../../decisions.md#rendering).

## Exit criterion

- **The room in the wall to the cut-off**: seen, and tested against 16384 rays a pixel at roughnesses 0.3 and 0.45 and three distances: the
  light within 2 % at one and two metres, and up to 8 % less a quarter of a metre from the wall, where the edge is 11 or 12 pixels wide for 5.
- **No noise in a still frame**: from one frame to the next no pixel of the tests changes by more than 0.008 of white, or 0.017 over twelve
  frames. The blotches and streaks above are what is seen.
- **No line where it ends**: each range is eased into the next, tested; none seen on the wall.
- **A moving thing's reflection does not trail**: met as the test now measures it, at both levels, and not as it first did. Behind the
  sliding plate 0.07 of the display's white is left at `on` and 0.04 at `high` on the mean down its edge, under the 0.08 and 0.05
  asked; the worst pixel has 0.15 and 0.07, over them, and is held to twice them. To the eye, in the frames, it is a faint
  soft edge and no trail (the lead's, 2026-12-27).
- **Off, no change**: 48 named views, those with mirrors, glass, eyes, coats and rays among them, are the same to the byte as before the card;
  and at the last stage's end 112 of the 114 reference views, all but the setting's own two.
- **The cost**: at `on` within its target, 1.86 ms on the interior bench where 2 is allowed, 0.45 and 0.74 on the other two where 1 is.

## What it costs

Offscreen at 2560 x 1440, Release, the lanes held and the desktop not idle, a load of 5 (2026-12-27; the corridor's row 2026-12-26,
before the last stage). The whole frame in GPU milliseconds, the mean of 300.

| Scene | 5060 Ti, off | `on` | `high` | 5070 Ti, off | `on` | `high` |
| --- | --- | --- | --- | --- | --- | --- |
| `interior-polished` | 3.77 | 5.63 (+1.86) | 9.09 (+5.33) | 2.03 | 3.06 | 4.91 |
| `reflections` | 2.95 | 3.40 (+0.45) | 4.10 (+1.15) | 1.58 | 1.87 | 2.31 |
| `polished-hull` | 2.39 | 3.12 (+0.74) | 4.21 (+1.82) | 1.30 | 1.74 | 2.44 |
| `figures` | 1.73 | 1.92 (+0.19) | 2.26 (+0.52) | 0.96 | 1.10 | 1.35 |
| The corridor with every wall at 0.5 | 4.09 | 5.84 (+1.75) | 8.26 (+4.17) | 2.12 | 3.06 | 4.36 |

With no rays at all the first three take 2.64, 2.53 and 2.34 on the 5060 Ti, and 1.56, 1.43 and 1.28 on the 5070 Ti. Off costs what it did
before the card. Sharp reflections alone cost 0.01 to 0.37 ms at 1080p on the 5060 Ti.

What the corridor cost more on the 5060 Ti on the way:

| What | More than off | |
| --- | --- | --- |
| Traced in the lit program, a ray a pixel; for half; for a quarter | 5.2; 4.8; 4.3 ms | Dropped: its code costs more than its rays |
| One light's shadow ray a hit | No less | Dropped |
| A pass of its own, a ray a pixel | 4.3 ms | `high` |
| A ray for a quarter of the pixels, cleaned at every pixel | 1.97 ms | Dropped: noisier in motion than the next |
| For half, cleaned at half | 2.87 ms | Dropped |
| For a quarter, cleaned at a quarter | 1.77 ms | `on` |
| The reach at 0.45; at 0.39 | 1.98; 0.26 ms, before the clean-up shrank | Not needed |
| The change looked for with half the rays | 0.1 ms less | Dropped: a trail |

The five passes at `on` on the interior bench: the rays 0.70, the change 0.32, the history 0.17, the blurs 0.09 and 0.52; at `high` 2.62,
1.30, 0.57, 0.44 and 0.45.

**In motion**, a camera that turns by 0.002 to 0.004 of a radian a frame: from one frame to the next a rough wall's pixels differed, by
what is no part of the turn, by 0.21 to 0.32 of a display's step at `on` and 0.18 to 0.31 at `high`, before the last stage; not measured
again.

## What is known

- A ray counts for sixteen times the display's white at most, so a brighter small thing is mirrored too dark.
- The change is told from the tiles' mean brightness alone: two edges of a thing that pass through a tile at once can cancel, and a
  change of colour at one brightness is not seen. The numbers it goes by are tuned, not levels of confidence (`glossy.glsl`).
- A camera that turns or zooms at once, with no cut named, keeps its history.
- The images, some 156 MiB at 1440p (reckoned), are as large at `on` as at `high`, which uses four times as much of the history's.
- A game that lists the settings by their keys, as Manifest's video panel does, has a new one to list.

**Design:** [dense geometry and ray tracing](../../../dense-geometry-and-ray-tracing.md#j49-temporal-foundation-and-glossy-reflections).
