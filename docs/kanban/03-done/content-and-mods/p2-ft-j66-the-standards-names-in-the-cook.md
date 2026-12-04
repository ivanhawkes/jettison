---
title: 'The standard''s names in the cook'
description: 'Map words and names checked by the cook'
date: '2026-11-29'
author: Ivan Hawkes
params:
    completionDate: '2026-11-29'
    due: null
    dependencies: null
    references: null
---

The standard's names in the cook, J66, placed by the user the same day.

<!--more-->

**Map words:** `Geometry::MapWord` (`geometry/TextureMap.h`) reads a texture's map word, the last
word of its name with `detail-` before it or not (`color`, `normal`, `orm`, `emissive`, `height`,
`mask`, `mask-b`, `roughness`, `metallic`), and `IsColourMap` makes `color` and `emissive` sRGB; the
cook refuses, naming it, a loose image whose name has none, and the development PNG loader takes its
colour space from the word in place of a `.linear.png` name (a name with none sRGB). A 16-bit data
source is read at 16 bits, mipmapped so and each level rounded to 8, where stb_image's 8-bit read
truncated. **`orm`:** `mesh` multiplies the ambient occlusion passes' access by its `orm` map's red;
no test material has an `orm` map, so the reference frames do not cover it and none moved. The
`mask` word is read, for a program that takes one; no program does yet.

**Material extensions:** the cook refuses, naming it, a glTF whose `extensionsUsed` names one
(`_materials_` in its name); fastgltf's parser keeps every name that list gives, enabled or not
(`parser.cpp`, read 2026-11-29).

**Role nodes:** `Geometry::kCollisionNodePrefix` and `kSocketNodePrefix` (`GltfFile.h`), the baker's
prefix now geometry's; `CookModel` keeps a `collision-` node empty and leaves out a mesh only such
nodes name, so its GLB draws none (a model that was not cooked still draws them, as its warning
says); `Animation::Rig` lists `socket-` nodes by name (`Rig::sockets`) and `Rig::SocketTransform`
gives one's transform in the model's space, at rest. `kCookVersion` 8. Exit criterion as met: the
geometry suite reads map words and cooks a model whose `collision-` nodes draw nothing, a mesh
beside them kept; the cook suite refuses an image with no map word and a model using
`KHR_materials_clearcoat`, each naming it, encodes `detail-color` and `mask-b` as data, and rounds a
16-bit height map's 0x10F0 to 17; the animation suite finds a socket by name at rest, cooked and
not; the render suite takes the development loader's colour space from the map word ([models and
textures](../../../rendering.md#models-and-textures), [the
cook](../../../dense-geometry-and-ray-tracing.md#the-cook), [a glTF model's
rig](../../../animation.md#a-gltf-models-rig))
