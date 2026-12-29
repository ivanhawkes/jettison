---
title: 'Pot plants'
description: 'Leaves that light comes through, and that sway'
date: '2026-12-27'
author: Ivan Hawkes
params:
    completionDate: '2026-12-29'
    due: null
    dependencies:
        - p4-ft-j133a-two-rooms-to-light-and-dress
    references:
        - p4-ep-j133-decorated-station-interiors
        - p6-ep-j136-ground-plants-and-water
---

A few potted plants in the rooms: the first leaves the engine draws.

<!--more-->

## What was built

- **[Light through a leaf](../../../rendering.md#light-through-a-leaf)** from lamps with and without a shape, from the probes and at what a ray hits, beside the sun's that was there; `throughColor`, the colour it has; and
  glTF's `KHR_materials_diffuse_transmission` given its share.
- **[Three plants](../../../rendering.md#pot-plants)** by `scripts/make-pot-plants.py`, and the lounge's planter full of them, with crumbled earth and bark on it and a lamp over it: a peace lily, a sword fern and a weeping fig. Each sways by a rig and a clip.
- **A cut-out keeps its cover** as its texture shrinks, where its settings file gives its `cutoff`. The plants need none, being triangles to their edges.

What was settled, and why, is in the [decisions](../../../decisions.md#rendering).

## What it found

- **The plants cost by their triangles,** not by their shadows: near by, the pass that lights them takes as much more with no lamp's ray in it. The ferns were two thirds of that, and lost three triangles in ten.
- **The lounge had no light over its planter,** and a plant there was a dark shape. It has a panel of the corridor's.

## Left out

- What is behind a leaf is not lit through it: its shadow is an opaque thing's.
- A [soft shadow's](../../../rendering.md#soft-shadows-by-a-lamp) mask is of what faces the lamp, so light from behind has a hard edge.
- **A few of the fig's leaves glint and flicker** where [glossy reflections](../../../rendering.md#glossy-reflections) are on, as `--best` has them (the user's, 2026-12-29): blobs of light flash on some five leaves that
  mirror the room near its lamp, and are gone with that setting off. It is what [J203](../../01-to-do/rendering/p2-is-j203-blotches-crawl-on-shiny-metal.md) has on shiny metal, and is to be mended there.
- The extension's textures, which no exporter of ours writes.
- Wind over fields of plants is [J136b](../../01-to-do/rendering/p6-ft-j136b-plants-by-the-thousand.md)'s.

## Exit criterion, met

- **A leaf before a lamp glows and one behind it does not:** the reference view `leaves`, with twins that let nothing through, and a case of `BrdfTests` that reckons it.
- **The planter is full, its plants swaying** with no trails, looked at in frames of a film at 3840 x 2160.
- **Their cost** close up and across the room is [measured](../../../rendering.md#pot-plants), roughly: the machine was not quiet.

Manifest's art standards bar foliage that is alpha-tested, which these are not.

**Feature doc:** [pot plants](../../../rendering.md#pot-plants).
