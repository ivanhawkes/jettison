---
title: 'The principled BSDF against Blender'
description: 'J74''s seventh step, which closes it'
date: '2026-12-01'
author: Ivan Hawkes
params:
    completionDate: '2026-12-01'
    due: null
    dependencies: null
    references:
        - p6-ep-j74-the-principled-bsdf
---

The principled BSDF, J74, closed by its seventh step, J74g, the comparison with Blender; its six
earlier steps are below ([J74a](p2-ft-j74a-normal-mapping-in-mesh.md) to
[J74f](p2-ft-j74f-subsurface-from-the-shader-node.md)).

<!--more-->

**The bench:** `scripts/make-principled-balls.py` builds eight balls in Blender 5.2.3, one
Principled BSDF lobe each as an artist sets it on the node (transmission over a Volume Absorption,
clear coat, sheen, a plain dielectric, a metal, specular tint and IOR, anisotropy, emission), before
a grey wall. It exports them with the add-on to `models/props/principled-balls.glb`, binds library
materials that set nothing (`materials/debug/principled-*`), and renders them with Cycles on the CPU
(seed 0, 1024 samples) to `source/test/frames/principled-blender.png`. Cycles is held to what the
engine draws: direct light only, the world at strength 0, the glowing ball lighting nothing else,
the glass casting no shadow, and Khronos PBR Neutral as the view transform. `scene/principled.yaml`
places one sun of intensity 3 and no sky, and the `principled` reference view (`--bloom 0`) draws
it. `scripts/compare-principled.py` compares that frame with Cycles' by each ball's mean colour
within 85% of its radius, in sRGB levels of 255. **Found and decided** (the user's, the same day,
[decisions](../../../decisions.md#rendering)): Blender and glTF mean different things by Anisotropic
and by a Volume Absorption's colour, and the exporter copies both, so the add-on, renamed
`jettison_gltf_export`, converts them (20.8 and 48.3 levels before). Blender's sheen is a microfiber
model and glTF's Charlie, accepted as a named exception of 12 levels at the 11.4 measured. The
subsurface ball is off the bench, since Cycles' random walk on a 0.5 m ball is no test of skin for
faces.

**The core's factors:** the cook gives a library material the glTF's base colour, metallic,
roughness and emissive factors where its file leaves them unset and they are not the mesh program's
defaults, as J74b gives the extensions (`Geometry::MaterialValues`, `kCookVersion` 17); the core's
textures stay the file's. The user's (the same day): the test models' own glTF colours are their
intended look, so the 18 reference views drawn from models whose library files set none were
recorded again: `models` (the crate and the arm at roughness 0.7), `figures` and `figures-budget`
(blue cloth, skin, gold visors), `faces`, `wrinkles` and `tags` (the face's skin tone), `eye` and
`eye-angle` (the eyeball's base colour factor, the lids' roughness 0.5, the occlusion's 1), the
three `asteroid-*`, `field`, `field-indexed`, `field-flight`, `field-flight-pool` and `field-budget`
(the rock's grey-brown at roughness 0.9), and `kit` and `kit-indexed` (the hull a metal of 0.6 at
roughness 0.45). The balls' library files are now bare.

**Measured:** base 0.5, metal 0.5, clear coat 0.2, specular tint and IOR 1.9, emission 0.5,
anisotropy 1.2, transmission 2.3, sheen 11.4 (excepted). The bench's frame is 1.011 ms at 1920 ×
1080 on the 5060 Ti (opaque 0.782, opaque copy 0.069, transparent 0.095, sun shadows 0.030 ms), and
1.761 ms with ambient occlusion (0.745 ms of it): `render_test --offscreen --gpu 5060 --benchmark
300 --bloom 0`, three runs each. `BrdfTests` already checked every lobe's source against
`brdf-reference.py` (the base, the split sum, specular and IOR, anisotropy and its bent normal,
sheen and its albedo, the coat, the compensation, transmission and volume, skin, the eye); no gap
was found. Exit criterion as met: the Blender-made balls, exported to glTF, draw within 6 levels of
255 of Cycles' render at the same view, ball by ball (sheen within its recorded exception), the
comparison a script anyone can rerun; `BrdfTests` checks each lobe against `brdf-reference.py`; the
cook suite checks the add-on's conversion on Blender's own export
(`scripts/make-export-fixtures.py`) and the core's factors read, a file's own standing over them;
the other 23 reference views are unchanged to the pixel and the 18 the core's factors move were
recorded again ([the comparison with Blender](../../../rendering.md#the-comparison-with-blender),
[authoring in Blender](../../../characters.md#authoring-in-blender)) **Review fixes** (render, from
J74's cross-review): the environment's diffuse lobe takes what a dielectric's compensated reflection
leaves (`EnvironmentBase`) and the layers weigh the base alike past the terminator; a variant whose
pipeline fails leaves a material's textures held; a blended material that transmits reads the opaque
copy (`Render::ReadsOpaqueCopy`), vertex alpha covers and the wrinkles view blends; the sun behind a
transmissive surface is shadowed on that side; the copy is made by the first frame that refracts;
three new reference views, `blend`, `blend-wrinkles` and `backlit` ([the principled
lobes](../../../rendering.md#the-principled-lobes),
[transparency](../../../rendering-effects.md#transparency),
[refraction](../../../rendering-effects.md#refraction))

**Review fixes, the cook's:** a glTF material's factors outside glTF's ranges, and a skin radius
past a float, refused naming the field; a library file's own clear coat normal map keeps scale 1;
filled library materials named `<model>--<name>.material.yaml`, a path no source or other model has;
tangents made on the set the normal map reads, their sign checked against Blender's and kept; the
add-on's hand-typed subsurface wins with Custom Properties off; `compare-principled.py` fails an
empty disc or manifest (`kCookVersion` 21, the 42 reference views unchanged)
