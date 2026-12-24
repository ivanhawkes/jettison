---
title: 'Temporal foundation, glossy reflections'
description: 'Motion vectors, history, denoisers, TAA'
date: '2026-11-25'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies:
        - p6-ft-j47-sharp-ray-traced-reflections
    references: null
---

The temporal foundation, and glossy reflections and soft shadows on it.

<!--more-->

## What it is

Motion vectors and a frame history, temporal anti-aliasing on them, and then the effects that need them to
be clean: soft sun shadows and glossy reflections, by FidelityFX v1.1.4's denoisers (MIT) first. In four
steps, each of use alone and merged alone. The anti-aliasing is a choice beside MSAA until its pictures are
agreed to be the better (J49d), so nothing changes for a game that does not ask for it.

**Design:** [dense geometry and ray tracing](../../../dense-geometry-and-ray-tracing.md#stages),
each stage's exit criterion.

## Cards

- [ ] [Motion, history and temporal AA](../../02-in-progress/geometry-and-ray-tracing/p6-ft-j49a-motion-history-and-temporal-aa.md)
- [ ] [Soft sun shadows, denoised](../../01-to-do/geometry-and-ray-tracing/p6-ft-j49b-soft-sun-shadows-denoised.md)
- [ ] [Glossy reflections, denoised](../../01-to-do/geometry-and-ray-tracing/p6-ft-j49c-glossy-reflections-denoised.md)
- [ ] [Temporal AA the default, MSAA gone](../../01-to-do/geometry-and-ray-tracing/p6-ft-j49d-temporal-aa-the-default-msaa-gone.md)
