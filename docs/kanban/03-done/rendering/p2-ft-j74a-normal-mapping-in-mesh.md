---
title: 'Normal mapping in mesh'
description: 'J74''s first step'
date: '2026-12-01'
author: Ivan Hawkes
params:
    completionDate: '2026-12-01'
    due: null
    dependencies: null
    references:
        - p6-ep-j74-the-principled-bsdf
---

Normal mapping in `mesh`, J74's first step, placed by the user the same day.

<!--more-->

**The tangent:** `Render::Vertex` holds the cook's tangent, a vec4 of xyz and the bitangent's sign,
after the skin (104 bytes, from 88), read from a glTF's `TANGENT` and zero where it has none, a
third vertex attribute; a meshlet page's stream table has it as a third stream after the position
and normal (`kMeshletTangentStream`, the cooked snorm16 stream as it is, an empty entry for a part
with none); the deform pass poses its xyz as it poses the normal and carries its w, into a deformed
vertex of ten floats (`Render::GpuDeformedVertex`, 40 bytes, from 24), which `mesh_vertex.glsl`'s
`DeformedTangent` reads. The cook's tangents are MikkTSpace's from the file's V, which runs down the
image; glTF's bitangent runs up it, as Blender's exporter writes, so their sign is turned over after
they are made (`kCookVersion` 12), which leaves the welding and so every cooked mesh as it was.

**The program:** `mesh_stage.glsl` hands the fragment stage the tangent (location 6, unit length,
its sign turned over by a transform that mirrors) for the programs that read it, not `unlit`,
`planet`, the depth passes, `mesh_triplanar` or `glass` (built with `GLASS`); `mesh` gains a
`normal` texture slot (the flat fallback) and a `normalScale` parameter, and `mesh.frag` and its
meshlet variant sample the map through `normal_map.glsl`'s `MappedNormal`, the bitangent made per
pixel from the interpolated normal and tangent as MikkTSpace has it, skipped for a slot holding the
flat fallback or a vertex without a tangent, so a model with no map draws as before.

**Decided:** a cooked model's glTF material values are not read ([the material
library](../../../rendering.md#the-material-library)), so the cook does not read `normalTexture` and
its scale: a library material names the map in its `normal` slot (read through any set its `uv`
names) and sets `normalScale`; reading glTF's into the library is J74b's. The cook makes the
tangents from `TEXCOORD_0`, so a map read through another set suits a mesh whose sets run the same
way.

**The budget:** the larger vertex and deformed vertex move the geometry budget's arithmetic, so the
`figures-budget` view's budget is 0.38 MiB, which draws the frame it drew at 0.3. Exit criterion as
met: the render suite poses tangents in the deform pass against a double-precision reference (xyz
and the sign, with every eight influences read), reads a glTF's tangents into its vertices and the
cooked asteroid's into its meshlet pages, resolves `mesh`'s normal slot and scale, and keeps a draw
the dispatch reaches but the buffer does not hold giving way; the geometry suite cooks a triangle to
glTF's sign; two new reference views, `relief` (the panel under a low sun with a normal map, by
meshlets) and `relief-indexed` (the indexed path), with the generated normal map `panels-normal.png`
made by `scripts/make-sample-textures.py`; the other 27 reference views are unchanged to the pixel
and the smoke test passes with the validation layer clean ([normal
maps](../../../rendering.md#normal-maps), [the deform pass](../../../rendering.md#the-deform-pass))
