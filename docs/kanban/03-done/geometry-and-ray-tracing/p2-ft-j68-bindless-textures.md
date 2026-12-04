---
title: 'Bindless textures'
description: 'Every material texture in one array'
date: '2026-11-27'
author: Ivan Hawkes
params:
    completionDate: '2026-11-27'
    due: null
    dependencies: null
    references: null
---

Bindless textures, J68: every material texture in one descriptor array, the texture table (set 1,
bound with the frame's; 4096 sampled images, partially bound and updated after bind), a texture
taking an element when it finishes and giving it back once no frame in flight reads it; a material's
slot indices in its block of the frame's material buffer before its parameters, `material.glsl`
sampling by slot; set 1's eight combined samplers and the descriptor pool per material gone;
`kMaterialTextureSlots` the program format's limit, at 16; device choice refusing a device without
the descriptor indexing it uses, naming the feature (`DescriptorIndexingUnsuitable`). The reference
views unchanged on lavapipe, a sixteen-slot fixture program drawn in a new one (`slots`), and the
smoke test's reload stage taking and giving back elements with synchronisation validation clean
([rendering](../../../rendering.md#the-texture-table))

<!--more-->
