---
title: 'Blend shapes'
description: 'J52''s first step'
date: '2026-12-01'
author: Ivan Hawkes
params:
    completionDate: '2026-12-01'
    due: null
    dependencies: null
    references:
        - p0-ep-j52-blend-shapes-in-four-steps
---

Blend shapes, J52a, the characters track's J52's first step, in three commits in one lane.

<!--more-->

**Read:** `Geometry::GltfFile` takes a primitive's morph targets where it refused them: a sparse
accessor only as a target's, as Blender writes shape keys by default, its indices and values held
within their views and its indices rising within its count, since fastgltf's accessor tools read as
many as it claims and match each index in turn (checked in `tools.hpp`); an accessor with no view
only as a sparse one's base; a target's `POSITION`, `NORMAL` and `TANGENT` held to
`KHR_mesh_quantization`'s types and to one delta a vertex, a mesh's primitives to one number of
targets, mesh and node weights to one a target, and its targets' attributes counted against the
vertices the readers may make; target names from the mesh's extras' `targetNames`, Blender's
convention, or by number with a warning (`GltfFile::TargetNames`).

**Cooked:** the targets remapped with the vertices through MikkTSpace's splits and the fetch order,
on every level, read whole where sparse; tangent deltas made for a target with none, as MikkTSpace's
tangents of its shape less the base's over the same vertices; positions float (16 bits would need a
scale only a node carries, which a skinned mesh ignores), normal and tangent deltas 16-bit within
[-1, 1] and float past it; weights and names kept.

**Morphed:** a model holds its targets by vertex (`Render::MorphTargets`), each vertex's run of the
targets that move it, after its sets in its stream buffer; a draw whose pose weighs any target is
deformed, skinned or not, its weights in the frame's skin palette after its joints, sixteen to a
matrix's place, and `deform.comp` adds each delta at its weight to the position, normal and tangent
before the joints; a morph-only draw is culled by its model's bounds widened by each target's
longest position delta times its weight's magnitude (`MorphedRadius`), measured from the deltas
rather than the file's min and max.

**Driven:** a weights channel is a track a shape (`TrackPath::Weight`); each mesh node's rest
weights are its node's or its mesh's; `Animation::ShapeWeightsComponent` sets weights by name over
the clip's, and the console's `shape <entity> <name> <weight> | off` sets one.

**Decided:** the doc's bounds from the glTF min and max became bounds from the deltas read, and the
deltas' own storage buffer became a run in the stream buffer and the weights the palette's, so the
pass binds nothing new; a target of a primitive whose normals the cook made has no normal deltas
(Blender exports both).

**Test content:** a generated face (`models/characters/face.glb`), an ellipsoid with ARKit's 52
shapes, jawOpen dense and most others sparse, and a clip, Talk, of their weights;
`scene/faces.yaml`. Exit criterion as met: the geometry suite cooks a face of a sparse and a dense
target whose cooked vertices morph as the source's at weights of 0.7 and -0.4 and of 1.5 and 1, and
refuses nine broken files; the render suite deforms the cooked generated face on a device, every
level loaded, at weights from -0.5 to 1.5, and a skinned model given three shapes, morphed then
posed, against a double-precision calculation from the cooked file's own deltas, and checks the
face's widened bounds hold every morphed vertex at weights below 0, past 1 and both; the animation
suite samples linear and cubic weights channels, takes a node's weights over its mesh's, and sets
weights by name over the clip's; a new reference view, `faces` (the face at rest, with jawOpen at 1
set from the console, and 0.75 s into Talk), its 52 shapes the stress model's; the other 30
reference views are unchanged to the pixel ([blend shapes](../../../characters.md#blend-shapes),
[the deform pass](../../../rendering.md#the-deform-pass), [the cooked
model](../../../rendering.md#the-cooked-model), [a glTF model's
rig](../../../animation.md#a-gltf-models-rig))
