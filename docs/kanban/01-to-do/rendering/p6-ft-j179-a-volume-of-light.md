---
title: 'A volume of light round the camera'
description: 'Light in the air, for woods, fog and caves'
date: '2026-12-28'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies:
        - p4-ft-j177-a-woods-own-light
    references:
        - p4-ep-j135-bounced-light
        - p4-ep-j134-fog-and-light-shafts
---

Coarse cells round the camera that hold how much stands in them and what light arrives there, for the costly level.

<!--more-->

Tried outside the engine for the sample's wood, and weighed against probes, rays and the height term in [how a wood is lit](../../../forest-light.md#a-volume-of-light-and-the-chlorophyll-engine). For a wood alone
it is little better than [J177](../../03-done/rendering/p4-ft-j177-a-woods-own-light.md). Its worth is in what else reads it.

## What remains

- **Cells** of 2 m near and coarser further off, each with its leaf area and whether anything passes, filled from the clusters' trees and landforms as those come.
- **The light:** the sun dimmed through the cells, the sky by some ways a cell, and two or three bounces, a share of the cells a frame. By compute alone, so it needs no ray tracing.
- **Read by** surfaces, through J177's one function; by [fog](../../03-done/rendering/p4-ft-j134b-light-shafts-in-fog.md), for its light in the air; and in [caves](../../../sample-game.md#the-hills). Not in rooms, whose walls are thinner than a cell: those are
  [J135a](../../03-done/rendering/p4-ft-j135a-rooms-lit-by-probes.md)'s.
- **Trunks** came out too light, being dark things in a light cell: ambient occlusion by rays goes with it.

**Done when** the wood, a cave's mouth and fog among trees are lit from one volume, near a path-traced reference; it follows the sun with no steps to see; and its upkeep is measured, with a target of 1 ms at 2560x1440 on the RTX 5060 Ti.
