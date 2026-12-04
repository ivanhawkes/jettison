---
title: 'Wrinkle maps'
description: 'J52''s second step'
date: '2026-12-01'
author: Ivan Hawkes
params:
    completionDate: '2026-12-01'
    due: null
    dependencies: null
    references:
        - p0-ep-j52-blend-shapes-in-four-steps
---

Wrinkle maps, J52b, J52's second step.

<!--more-->

**Read:** a mesh's extras' `wrinkleRegions` (at most sixteen, each a name and its drivers, a target
name and a gain) are read by `Geometry::GltfFile::WrinkleRegions` and checked against its targets: a
region unnamed or named twice, a driver naming a shape the mesh lacks, a region's channel or one
shape twice, and a `wrinkle.<region>` target naming a region the mesh lacks are refused naming the
file; an accessor with no view is taken as a morph target's (zeros), as Blender's "omit sparse
accessor if empty" writes a shape key with no deltas.

**Cooked:** the regions written back; a `wrinkle.<region>` target keeps its place, for the weights
channel, as a `POSITION` with no view, none of its deltas kept.

**Weighed:** `Animation::RigMesh::regions` (`RigRegion`: drivers by shape, in shape order, and the
channel); `Rig::EvaluatePose` writes `MeshPose::regions`, the drivers' weights by their gains, plus
the channel's, plus `ShapeWeightsComponent`'s `wrinkle.<region>`, clamped to 0 to 1, and the
channel's own weight 0.

**Drawn:** `PlanDeforms` puts a draw's region weights in the frame's skin palette, a matrix's place,
for any draw that weighs one (`DeformRange::wrinkles`, `GpuInstance::wrinkles`, 128 bytes from 112),
the palette bound to the fragment stage; deformed draws are instanced as any other
(`BatchInput::instanced` removed); `mesh` gains a sixth variant, `wrinkles` (bit 32, after J74d's
transmission), its `wrinkleMasks` parameter (the map each mask creases) and seven slots, three
wrinkle maps and four masks, so `kMaterialTextureSlots` is 32 and the block's sets two vec4s;
`wrinkles.glsl`'s `ReadWrinkles` blends the maps as slopes over the base map's, by each mask's
regions times their weights, and widens the roughness by the wrinkles' screen-space variance
(Tokuyoshi and Kaplanyan); the debug view `wrinkles` (`DebugView::Wrinkles`) shows each map's
weight.

**Decided:** a variant of `mesh` by specialisation constant, the skin program being J58's; the
channel's target kept with no view rather than dropped, since the weights channel has a value for
every target; a mask's regions crease one map, the map chosen per mask; the maps stored as the base
map is (UASTC to BC7), read as two channels; the prepass keeps the vertex's normal; the wrinkle
colour and cavity left out.

**Test content:** the generated face has five regions (forehead, squints, nose, frown), the
forehead's channel keyed in Talk after 0.75 s, clips Raise and Squint, and the material `face-skin`
(the figure's skin with the maps and masks `scripts/make-sample-textures.py` paints);
`scene/wrinkles.yaml`. Exit criterion as met: the animation suite weighs regions from shapes, a
channel's track and a set value, clamped past 1 and below 0, and the same to the bit with the
drivers listed in another order; the geometry suite cooks a mesh's regions and its channel's
view-less target and refuses ten broken files; the render suite puts two faces of one material,
posed and wrinkled differently, in one batch, each instance its own weights; two new reference
views, `wrinkles` (a brow raised and a squint, each with its wrinkles and without) and
`wrinkles-weights` (the debug view), checked by eye; the other 34 reference views, `faces` among
them, are unchanged to the pixel and the smoke test passes ([wrinkle
maps](../../../characters.md#wrinkle-maps), [the deform
pass](../../../rendering.md#the-deform-pass), [program
variants](../../../rendering.md#program-variants))
