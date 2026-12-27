---
title: 'Pot plants'
description: 'Leaves that light comes through, and that sway'
date: '2026-12-27'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies:
        - p4-ft-j133a-two-rooms-to-light-and-dress
    references:
        - p4-ep-j133-decorated-station-interiors
        - p6-ep-j136-ground-plants-and-water
---

A few potted plants in the rooms: the first leaves the engine draws.

<!--more-->

## What exists

- [Alpha-tested materials](../../../rendering.md#alpha-tested-materials), double-sided, in the prepass and the
  shadows, with rays [through the cut-outs](../../../rendering.md#rays-through-cut-outs).
- glTF's `KHR_materials_diffuse_transmission` is read and given nothing.
- Skinned models, whose [deform pass](../../../rendering.md#the-deform-pass) serves the motion and the ray structures
  alike.

## What remains

- **A leaf** is thin: lit from behind it glows with its own colour. The sun's light through one is built
  ([`through`](../../../rendering.md#trees)). Left are lamps' and ray hits', and the extension already read giving a material its share.
- **Three plants**, authored in Blender: broad leaves, a fern or grass, and a small tree.
- **Sway** by a small rig and a looping clip, for the air vents: no new engine work, and right in the motion, the
  shadows and the mirrors at once. Wind over fields of plants is
  [J136b](../../01-to-do/rendering/p6-ft-j136b-plants-by-the-thousand.md)'s.
- **Their look at a distance:** cut-outs thin out as their texture shrinks, so the cook keeps each level's coverage.

**Done when** a leaf before a lamp glows and one behind it does not, against a reference in the render suite; the
lounge's planter is full, its plants swaying with no trails; and their cost is measured close up and across the room.

Manifest's art standards bar foliage; that line changes there with this card.
