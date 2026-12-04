---
title: 'Texture coordinate sets by role'
description: 'Fetched by vertex pulling'
date: '2026-11-29'
author: Ivan Hawkes
params:
    completionDate: '2026-11-29'
    due: null
    dependencies: null
    references: null
---

Texture coordinate sets by role, fetched by vertex pulling, J64, placed by the user the same day: a
model's texture coordinate and colour sets, up to eight of each, are streams in a buffer of their
own behind a table of entries (`Render::GpuVertexStream`), which `mesh.vert` fetches by the draw's
pushed device address (`GL_EXT_buffer_reference`), only the sets its material's block names, while
`Render::Vertex` keeps the position, normal and skin. The cook quantises each texture coordinate set
to 16 bits over its range across the mesh and names the sets by role in the mesh's extras, from
`uvSets` and `colorSets` in a model's cook settings, refusing, naming the model and its settings
file, a mesh with more than one set and fewer roles, one with more than eight, and a glTF material
reading a set its primitive lacks; `kCookVersion` 6. A material's slot names its set's role (`uv`,
`unique` by default) and the material its colour set's (`vertexColor`, `base`); the material cache
resolves them against each model's roles (`Render::ResolveSets`) into a block of its own, a role the
model lacks falling back to the model's own material, logged. Buffer device addresses are required
of the device. The seventeen reference frames pass the gate's comparison (2% fuzz); sixteen are
unchanged to the pixel, and `models` differs at twelve pixels by one value of one channel, the
crates' texture coordinates quantised over their own range rather than over 0 to 1 (a capture with
each set within [0, 1] quantised over [0, 1] instead matches the reference exactly, as one on
`8cb44cc` does), so its reference is kept. A `trim` view draws the generated station panel through
its second set. Exit criterion as met: the cook suite names a model's sets by role and refuses the
three cases and bad settings; the geometry suite reads a tiling set back within a 16-bit step of its
range and refuses malformed sets in the extras; the render suite resolves one material's roles on
meshes whose sets differ in number and order ([texture coordinate
sets](../../../rendering.md#texture-coordinate-sets))

<!--more-->
