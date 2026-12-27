---
title: 'Exposure and light units'
description: 'Real units, and a camera that adapts'
date: '2026-12-27'
author: Ivan Hawkes
params:
    completionDate: '2026-12-27'
    due: null
    dependencies: null
    references:
        - p4-ep-j133-decorated-station-interiors
---

Lights in units an artist can look up, and an exposure that belongs to the camera and adapts.

<!--more-->

Lamps are given in lumens, the sun in lux and glows in nits, and the frame's exposure is an exposure value that is fixed, or
adapts on the graphics card. How each works is in [light units](../../../rendering.md#light-units) and
[exposure](../../../rendering.md#exposure).

## What was built

- **Units.** `LightComponent::lumens`, `SunComponent::lux`, `SkyComponent::starLux`; the fourth value of an emissive colour, a
  particle's and a sky's colours are nits. `kNitsPerWhite`, 1,000, is the one constant between those and the target's units. A spot's
  lumens are its flux over its cone with its falloff (`LightSolidAngle`).
- **Light exposed as it is shaded**, so a half float holds a sunlit frame. What goes from one frame to the next is
  scaled by the ratio of the two exposures: temporal anti-aliasing's history, the glossy reflections' light, and
  the spread their tiles keep, by the ratio squared. The copy of the frame that glass looks through is divided back.
- **Exposure as an exposure value**: a scene's `exposure` with `value`, `least` and `most`, fixed unless the least is under the most; a
  shot's own; `IRenderer::SetExposure(value, share)`; and the console's `exposure [value|auto]`, with the value shown in the renderer's panel.
- **Metering and adapting on the graphics card** (`meter.comp`, `exposure.comp`): a histogram of 256 bins, the darkest 70% and brightest
  2% left out and the middle counted more. It moves by the frame's time step. The value is read back for the panel alone.

## How old scenes were converted

By a script that is not kept, since no scene in the old units is left. White was 1 and is 1,000 nits, so:

| Was | Is |
| --- | --- |
| a lamp's `intensity` | `lumens`: × 1,000 × 4π, or for a spot × 1,000 × 2π((1 − cos inner) + (cos inner − cos outer) / 3) |
| the sun's `intensity` | `lux`: × 1,000 |
| a sky's `starFlux` | `starLux`: × 1,000 |
| a sky's colours; the fourth value of a glow, a particle's or an unlit colour | nits: × 1,000 |
| a glTF's `emissiveStrength`, 1 where there was none | × 1,000, but only where no library file gives the material's glow |

A glTF's strength multiplies the glow a library file gives, so one of the two is converted and not both. `emissiveScale` and a
light's animation are shares and stay. The baked environment cubes hold radiance and are made each run.

## Exit criterion, met

- **Every reference view is what it was, but for rounding.** Of 114, 44 had a pixel past the allowance of 2% and were written again. The
  most any pixel moved is 56 of 255 (`kit-occlusion`, three pixels past 2), then 43 (`interior-polished-rays`) and 41 (`cutouts`,
  `relief-indexed`), at edges and in traced shadows, where temporal anti-aliasing decides by thresholds. No view is brighter or
  darker over all, by 0.001 of 255. The exposure of the new build moved by one part in 100,000, the rounding of the lumens written, moves
  as many pixels as far.
- **A lamp of known lumens gives the lux it should**, a point's and a spot's, on a card in the `render` suite.
- **From a bright window to a dark passage** the exposure moves one way and settles, in a room the `render` suite makes: the lounge and
  its corridor are [J133a](../../01-to-do/rendering/p4-ft-j133a-two-rooms-to-light-and-dress.md)'s, to be looked at there.
- **A capture is the same to the byte in every run**, an adapting one too.
- **A hard change of exposure** under a still camera gives the frame that always had it, within 5 of 255; with a history's rescaling
  taken out it is 77 out, and 17 for the glossy reflections' alone.

## Limits

- A view whose only light is particles that are light alone is not metered by them.
- There is no compensation, to hold a scene brighter or darker than metered, and a cut to a brighter room adapts as a walk there would.
- Metering costs 0.16 ms at 1440p on an RTX 5060 Ti (`hall`, 2026-12-28), and a fixed exposure nothing.

**Feature doc:** [exposure](../../../rendering.md#exposure).
