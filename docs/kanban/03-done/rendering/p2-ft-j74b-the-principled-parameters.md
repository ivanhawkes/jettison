---
title: 'The principled parameters'
description: 'J74''s second step: the cook reads them'
date: '2026-12-01'
author: Ivan Hawkes
params:
    completionDate: '2026-12-01'
    due: null
    dependencies: null
    references:
        - p6-ep-j74-the-principled-bsdf
---

The parameters, J74's second step.

<!--more-->

**The cook:** a glTF material's `normalTexture` and scale and `KHR_materials_emissive_strength`,
`_ior`, `_specular`, `_clearcoat`, `_sheen`, `_anisotropy`, `_transmission`, `_volume` and
`_diffuse_transmission` are read (`Geometry::MaterialValues` and `MaterialTextures`,
`geometry/MaterialValues.h`; the reader enables the extensions, and `CheckIndices` and the
texture-set check cover their textures) and given to the library material the material's name binds,
where its file sets nothing of that name: each parameter the file does not name, each slot it does
not fill (the glTF's image, a file beside the model, as the KTX 2 the cook makes of it loose, its
`texCoord` the `uv` role `uvSets` names), the normal scale only with the glTF's normal map. The
result is a copy of the file beside the model's GLB, `<model>.<name>.material.yaml`, which the GLB's
extras name, so a shared file is never changed by one model, and a material with none of it, or
whose file names another program than `mesh`, binds its file as it was (the model's record names the
copies and the images they take, `kCookVersion` 13). Colour spaces: sheen, specular and
diffuse-transmission colours sRGB, the rest data. Other `KHR_materials_*` extensions are still
refused.

**The block:** `mesh` gains ten parameters (`emissiveStrength`, `ior`, `specular`, `clearcoat`,
`sheen`, `anisotropy`, `transmission`, `thickness`, `volume`, `diffuseTransmission`, defaults the
specification's) and twelve slots (all sixteen a block has), and `kMaxMaterialParameters` is 16,
from 8; no layout moved, since a block is its slots, its sets and its parameters as vec4s.
`mesh.frag` multiplies the emissive's intensity by `emissiveStrength` (not in `mesh_triplanar`);
nothing reads the rest until J74c and J74d.

**Decided:** the copy beside the model, over writing into the shared library file (two models would
disagree about one file) or reading the glTF in the loader (a second path to a material); the file
wins over the glTF where it sets a name. Exit criterion as met: the cook suite cooks a glTF with a
normal map and every listed extension, each with its textures, into a library material whose
thirteen textures and eleven parameters it checks, with the file's own values standing over the
glTF's, a glTF set by role, an embedded image refused, and the copy deleted when the glTF stops
using them; the render suite reads a material file setting the same names against
`mesh.program.yaml`; the 30 reference views are unchanged to the pixel, no test glTF having a normal
map; the geometry, scene and app suites pass ([the principled
parameters](../../../rendering.md#the-principled-parameters))
