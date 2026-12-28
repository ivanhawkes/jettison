---
title: 'Particles with pictures'
description: 'Textures, and pictures that play in turn'
date: '2026-12-27'
author: Ivan Hawkes
params:
    completionDate: '2026-12-28'
    due: null
    dependencies: null
    references:
        - p4-ep-j145-richer-particles
---

A particle drawn from a texture, or from a sheet of them played over its life.

<!--more-->

Built on 2026-12-28.

## What was built

- **[Particles with pictures](../../../rendering-effects.md#particles-with-pictures)**: an emitter's `material` names one of a new program, `particle`, whose sheet plays once over the life or round and
  round, each frame mixed into the next. A sheet of one frame is a plain picture.
- **Light from one side:** a mask holds the way the puff's surface faces. Everyday its light is worked out once a puff; `--fine-smoke`, `render.fineSmoke` and `--best` work it out at
  each pixel.
- **`overLife`**, two to six points of size, colour and opacity, for any emitter.
- **[The colour of fire](../../../rendering-effects.md#the-colour-of-fire):** a flame's sheet holds heat, and its material what each heat looks like, in kelvin or a colour, at a
  particle's beginning and at its end. Asked for by the user, for a torch, a wok's burner and a chemical's green flame.
- **`glowsWith`**, for an emitter as for a mesh: its light goes with a lamp's flicker, so flames and walls swell as one.
- **A camp fire and its smoke**, `scene/fire.yaml`, their sheets made by `scripts/make-particle-sheets.py` in Blender 5.3.1: 64 frames of 256 texels each, 5.2 MB of PNG in all. The fire
  rises by its own heat alone from a low bed of seven places that burn by turns, in air that tears its tongues off, and swells twice a second. Two reference views, `fire` and
  `fire-fine-rays`.
- **[How an artist writes one](../../../rendering-effects.md#a-particle-with-a-picture)**: one material and one line in the emitter.
- What light reaches a place has an include of its own, `light_reach.glsl`, for a vertex stage to light by; the lights, the shadow maps, the ray structures and the
  textures are opened to that stage.

## What was decided

In [decisions](../../../decisions.md#transparency-particles-and-post-processing). A sheet that cannot be played is refused with its file named: no frames, more than it holds, a part of one, or
a rate that is no number.

Nothing in the simulation changed: no save, snapshot or hash. No Linux-only code was added, and Manifest is not touched. Its settings page lists what display settings the engine has, so
`render.fineSmoke` will be on it.

The user judged the first fire to look like a jet's: thrown up by a source with a speed, in upright stripes that Blender's flame vorticity draws. It was made again without either. What
is left of it is with [fire of any colour](../../01-to-do/rendering/p3-ft-j194-fire-of-any-colour.md), which has the jet, the torch, the burner and the green fire.

## Exit criterion, as met

| Asked | Held to |
| --- | --- |
| A fire and its smoke from sheets | `scene/fire.yaml`, on lavapipe and an RTX 5060 Ti |
| No step between frames | In the render suite: the mix at a frame's end is the next one's beginning, the last frame of a sheet that goes round leads into its first, and no frame shows its neighbour at any level |
| A capture the same every run | `fire` and `fire-fine-rays` to the byte on lavapipe, drawn three times |
| The cost beside plain dots | Below |
| An emitter without a picture is as it was | Its programs, its cost, and all 130 other reference views, to the pixel as the base before it draws them |

An RTX 5060 Ti at 2560 x 1440, offscreen, in Release, the machine quiet: the median of five runs, in ms, of the pass that draws them. No run was further than 0.002 from its median.
"Before" is the engine at 4e61365e.

| Drawn | Dots, before | Dots, now | Pictures | Pictures, each pixel lit |
| --- | --- | --- | --- | --- |
| 10,000 sparks, lit by nothing | 0.040 | 0.040 | | |
| 10,000 small puffs, one lamp casting shadows by rays, and the sun | 0.893 | 0.894 | 0.576 | 1.330 |
| Twenty puffs of 9 m, most of the screen, the same lights | 7.28 | 7.26 | 3.63 | 8.39 |
| `scene/fire.yaml` as it opens | | | 0.430 | 0.785 |
| The same from 1.1 m, the flames over the whole screen | | | 0.879 | |
| The same without its flames | | | 0.271 | |

So the flames close up cost **0.61 ms**, and less in the scene as it opens. Giving them a second ramp, of eight stops, for a particle's end adds nothing that can be measured: 0.879. Stepping takes 0.003 ms, and 0.039 with the
small puffs' sorting, as before. The aim was 2.5 ms for twenty layers over the whole screen, everyday: it is 3.63 for these.

## What it does not do

Smoke [at half size](../../00-epics/rendering/p4-ep-j145-richer-particles.md#not-built), motion vectors between frames, smoke that casts a shadow, and an order between emitters. The rest is with the
[limits](../../../rendering-effects.md#limits-and-open-work).
