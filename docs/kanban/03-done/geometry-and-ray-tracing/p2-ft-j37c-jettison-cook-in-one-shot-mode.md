---
title: 'jettison_cook in one-shot mode'
description: 'J37''s third sub-phase'
date: '2026-11-28'
author: Ivan Hawkes
params:
    completionDate: '2026-11-28'
    due: null
    dependencies: null
    references:
        - p6-ep-j37-geometry-the-cook-and-levels-of-detail
---

`jettison_cook` in one-shot mode, J37's third sub-phase.

<!--more-->

`jettison_cook <source> <output>` (`source/tools/cook`, CPU only) mirrors a source tree, a model
(`.gltf`, `.glb`) cooked to `.glb` with its images KTX 2 named through `KHR_texture_basisu` (UASTC,
zstd, mipmapped, sRGB for base colour and emission) and its collision file baked by
`Bake::CollisionShape`, a loose image to `.ktx2`, anything else copied; settings in layers (the
engine's, `cook.yaml`, a file beside the source); the content-file name rule checked, fonts
excepted; `cook-record.yaml`, each source's key over its bytes, references, settings layers and the
cook's version; every output written durably. KTX-Software and stb fetched in every tree, `ktx`
built against the engine's zstd as `ktx_read` is; `GltfFile::Parse` reads a `.gltf`'s buffer files
from its directory, refusing one outside it; a colour outside [0, 1] kept as float, a weight outside
it clipped with a warning. Exit criterion as met for this part: the cook suite cooks a fixture tree,
layers and refuses settings, refuses names and unreadable glTF, skips what is unchanged, deletes
what lost its source, cooks a model again when only its buffer, an image or `cook.yaml` changed,
gives the same bytes twice and copies and bakes what it should ([the
cook](../../../dense-geometry-and-ray-tracing.md#the-cook))
