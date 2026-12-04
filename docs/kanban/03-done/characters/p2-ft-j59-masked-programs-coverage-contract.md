---
title: 'Masked programs'' coverage contract'
description: 'Colour and depth stages bound to one bit'
date: '2026-12-03'
author: Ivan Hawkes
params:
    completionDate: '2026-12-03'
    due: null
    dependencies: null
    references:
        - p6-ep-j59-hair-cards-and-alpha-tested-materials
---

A masked program's colour and depth stages bound to one coverage contract, the 2026-12-03 batch's
cross-review's F10, left open under
[J59](../../00-epics/characters/p6-ep-j59-hair-cards-and-alpha-tested-materials.md) that day.

<!--more-->

`mesh` is paired with the masked depth programs only where its descriptor, its vertex and fragment
stages and `depth_prepass_masked`'s and `shadow_depth_masked`'s are one mount's
(`ProgramFiles::Locate`, `Recorded`), and `mesh.frag` declares the bit it tests for its coverage,
specialisation constant 2 (`kAlphaTestVariant`, read from the SPIR-V by `UintConstant`, never set),
as the bit of the descriptor's masked variant (`MaterialCache::UnpairedCoverage`); otherwise its
masked materials are drawn opaque, whole in every pass, and a warning names the files and their
mounts ([decided](../../../decisions.md#rendering)). The files are recorded with the descriptor, so
one put in place, replaced or taken away makes the program again. Exit criterion as met: the render
suite pairs a masked mesh of one mount, then not with a mount over it holding its fragment stage
alone or its descriptor alone, the same bytes, and again once each is gone; not with the debug
lines' fragment stage in the same mount, nor where the descriptor masks another bit than the stage
tests; each fails without the fix; `mesh.frag.spv` declares bit 9, `mesh.program.yaml`'s
`alphaTest`'s; and the `hair-cards` scene still draws its cards cut out with no warning
([alpha-tested materials](../../../rendering.md#alpha-tested-materials))
