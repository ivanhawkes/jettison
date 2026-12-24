---
title: 'Soft sun shadows, denoised'
description: 'A cone of rays on the frame history'
date: '2026-12-25'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies:
        - p6-ft-j49a-motion-history-and-temporal-aa
    references:
        - p6-ep-j49-temporal-foundation-glossy-reflections
---

The sun's shadows by rays with the width the sun's disc gives them, steadied on J49a's history.

<!--more-->

## What remains

A ray a pixel within the sun's disc, turned by the frame's number, in place of the one to its middle; and a
filter over the history and the neighbours that takes the noise out. FidelityFX v1.1.4's shadow denoiser
(MIT, GLSL) is the first candidate, vendored as shader sources and pinned; an in-house filter only where it
does not fit, the reason recorded. A player's choice, off by default until it is measured. The hard shadow
stays for a frame with no history.

## Exit criterion

A shadow is sharp at its caster and widens away from it as the sun's angular size says, and is still in a
still scene; nothing trails a moving caster past a few frames; off, nothing changes.

**Design:** [dense geometry and ray tracing](../../../dense-geometry-and-ray-tracing.md#j49-temporal-foundation-and-glossy-reflections).
