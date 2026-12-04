---
title: 'Subsurface from the shader node'
description: 'J74''s sixth step'
date: '2026-12-01'
author: Ivan Hawkes
params:
    completionDate: '2026-12-01'
    due: null
    dependencies: null
    references:
        - p6-ep-j74-the-principled-bsdf
---

Subsurface from the shader node, J74f, J74's sixth step.

<!--more-->

**Checked:** the glTF exporter (Blender 5.2.3, glTF-Blender-IO's `io_scene_gltf2`) calls an enabled
add-on's `glTF2ExportUserExtension` with `gather_material_hook(gltf2_material, blender_material,
export_settings)` for each material it gathers, before the material is written, and
`glTF2_pre_export_callback(export_settings)` once per export.

**Built:** the add-on `source/tools/blender/addons/jettison_gltf_subsurface.py`, a
`gather_material_hook` that adds the Principled BSDF's Subsurface Weight, Radius and Scale to the
material's extras as `subsurfaceWeight`, `subsurfaceRadius` and `subsurfaceScale`, the names J74e
reads, where the material has no custom property of that name; a weight of 0 or textured, or a
socket linked, writes nothing for it.

**Decided:** the material hook over the pre-export callback, which would have written custom
properties into the artist's .blend, and the extras are set whether or not the exporter's Custom
Properties option is on; a property typed by hand wins over the node.

**Fixtures:** `scripts/make-subsurface-fixtures.py` builds, in Blender 5.2.3 headless,
`subsurface-node.glb` (the subsurface set only on the node, exported with the add-on) and
`subsurface-props.glb` (typed as custom properties, add-on off) in `source/tools/cook/tests/data`.
Exit criterion as met: the cook suite cooks both to the skin (0.0625, 0.015625, 0.0078125; 0.75),
equal to the bit; every suite it touched passes ([authoring in
Blender](../../../characters.md#authoring-in-blender), [the principled
parameters](../../../rendering.md#the-principled-parameters))
