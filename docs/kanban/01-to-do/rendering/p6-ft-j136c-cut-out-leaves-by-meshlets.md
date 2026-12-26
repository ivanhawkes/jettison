---
title: 'Cut-out leaves by meshlets'
description: 'Masked materials on the fast geometry path'
date: '2026-12-27'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: null
    references:
        - p6-ep-j136-ground-plants-and-water
        - p6-ep-j59-hair-cards-and-alpha-tested-materials
---

Alpha-tested materials drawn by mesh shaders, as opaque ones are.

<!--more-->

## What exists

A masked material is drawn by the indexed path, off the meshlets, "until foliage or the cost of a groom asks for
masked meshlet programs" ([decisions](../../../decisions.md#transparency-particles-and-post-processing)).

## What remains

- The masked variants of the meshlet programs: prepass, shadows and opaque.
- **A hierarchy for leaves.** Simplifying separate cards makes them vanish. The cook has to thin them out and widen
  those left, or keep the authored levels.
- Culling by cones is off for double-sided draws, as now; occlusion by a cut-out counts only its solid part.

**Done when** a tree draws the same image by both paths, and is faster by meshlets close up and far off. Hair's cards
are measured by it too.
