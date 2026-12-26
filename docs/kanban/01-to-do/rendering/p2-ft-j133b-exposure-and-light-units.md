---
title: 'Exposure and light units'
description: 'Real units, and a camera that adapts'
date: '2026-12-27'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: null
    references:
        - p4-ep-j133-decorated-station-interiors
---

Lights in units an artist can look up, and an exposure that belongs to the camera and adapts.

<!--more-->

## What exists

- A light's intensity is its irradiance at one metre, the sun's its irradiance and a glow its radiance, all in the HDR
  target's own linear units, which stand for no real amount ([lights](../../../rendering.md#lights)).
- One exposure, 1 unless a game calls `IRenderer::SetExposure`. Nothing measures the frame.

## Why early

Every scene is lit by eye against that one exposure, so each scene made before this is one to light again after it. It
is the dearest of the lighting work to put off.

## What remains

- **Units:** lamps in lumens, the sun in lux, glows in nits, by one constant between those and the target's units.
  Recommended; settle it before building.
- **Range:** a sunlit surface in real units is near the most a half float holds, so light is scaled by the exposure as
  it is shaded, not in the output pass alone. Bloom, temporal anti-aliasing's compression and the glossy rays' bound
  read the exposure already, or would.
- **Exposure:** a scene gives it as an exposure value, with a least and a most to adapt between; the frame's
  brightness is measured on the GPU, and the exposure moves towards it over time. A shot in a sequence may hold its
  own.
- **What it must not be led by:** a view of black space with one bright hull in it, and a dark cabin round a bright
  windscreen.
- **Old scenes** in both repositories converted by a script, to look as they do.

**Done when** every reference view is what it was, but for rounding, with adapting off; a lamp of a known output
lights a card at a known distance to the lux it should, in the render suite; walking from the lounge's window to the
corridor adapts with no pumping; and a capture is the same to the byte every run.
