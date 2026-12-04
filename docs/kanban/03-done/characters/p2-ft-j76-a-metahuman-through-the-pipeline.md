---
title: 'A MetaHuman through the pipeline'
description: 'Unreal''s export through Blender to the engine'
date: '2026-12-03'
author: Ivan Hawkes
params:
    completionDate: '2026-12-03'
    due: null
    dependencies: null
    references: null
---

A MetaHuman through the pipeline, J76, closed by
[J81b](p2-ft-j81b-a-character-driven-by-its-controls.md)'s clip.

<!--more-->

**2026-12-02:** one MetaHuman from Unreal, Betty, cooked from its DNA directly (Epic's DNA library
in `source/external`, `<name>.metahuman.yaml`, `Cook::MetaHumanGlb`), cooked morph targets sparse,
drawn skinned and morphed by `scripts/metahuman-check.sh` outside the gate, and her numbers
recorded, her deform cost on the 5060 Ti among them: 0.04 ms a head skinned, 0.72 ms with any shape
weighed, as the pass reads every delta. **2026-12-03:** her textures imported from Unreal's export
(`scripts/import-metahuman.sh`) and drawn on J58's skin and eyes, and her face driven by a clip of
her rig's controls under RigLogic.

**Revised from her numbers:** J77, her authored levels, built; J79's streaming and J80's subsurface
sized; J81c planned from the deform cost. Exit criterion as met: her head and body draw skinned and
morphed through a clip, a frame captured; the numbers recorded ([a MetaHuman from its
DNA](../../../characters.md#a-metahuman-from-its-dna)); J77 to J80 revised from them
