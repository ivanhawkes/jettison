---
title: 'Alpha-tested materials'
description: 'Alpha test and doubleSided in the raster passes'
date: '2026-12-03'
author: Ivan Hawkes
params:
    completionDate: '2026-12-03'
    due: null
    dependencies: null
    references:
        - p6-ep-j59-hair-cards-and-alpha-tested-materials
---

Alpha-tested materials and glTF's `doubleSided`, J59a, J59's first step (J59 planned in four the
same day.

<!--more-->

J59b a MetaHuman's card hair, J59c alpha-tested geometry for ray queries, J59d the dither with J49).

**The cook:** glTF's `MASK` gives the library material `mesh`'s `alphaTest`, its `alphaCutoff` (0.5
where none is given, none at 0, one past 1 taken as 1, a negative one refused by `GltfFile`), and
`doubleSided` gives `doubleSided` (`Geometry::MaterialValues`, `kCookVersion` 26).

**The program:** `mesh`'s tenth and eleventh variants, `alphaTest` (`blend: Masked`,
`ProgramBlend::Masked`, under Transparent and Refractive in `BlendOf`) and `doubleSided` (a
variant's, and a program's, `doubleSided`, `Render::DoubleSided`; `glass` is, so it draws as
before).

**The passes:** a masked material is drawn in the opaque pass by alpha to coverage
(`RenderState::alphaToCoverage`), its alpha sharpened to the cutoff over a pixel
(`alpha_test.glsl`'s `MaskedCoverage`, `precise`); in the depth prepass by `depth_prepass_masked`
(`mesh.vert` and `depth_prepass.frag` with `ALPHA_TEST`, pulling the sets) and in the cascades by
`shadow_depth_masked`, each primitive's own pipeline bound from its `MaterialBinding`
(`Renderer::RecordDepthBatches`, the cascades' batches now keyed on the draw's material, the texture
table bound in both); it has no meshlet variant, so it is drawn indexed. Back faces are culled for
opaque and transparent draws alike unless the material is double-sided, whose prepass draws both
faces too; `mesh.frag` turns a back face's normals over; a refractive material's stay culled;
particles keep both faces; a double-sided draw by meshlets has no cone sign, so no meshlet is culled
by its cone.

**Test content:** the generated tuft, `models/characters/hair-cards.glb` (six curved cards in a
star, `MASK` and double-sided), its strands painted by `scripts/make-sample-textures.py`
(`textures/characters/hair-cards`), `materials/characters/hair-cards`, `scene/hair-cards.yaml`.

**Betty:** `scripts/import-metahuman.sh` gives her lashes `alphaTest` 0.3 and `doubleSided` in place
of `alphaBlend`; `scripts/metahuman-check.sh` draws them cut out, strand by strand. Exit criterion
as met: three new reference views, `hair-cards` and `hair-cards-back` (checked by eye: the strands
cut out with smooth edges, the back faces lit from their side, the cut-outs' shadow on the deck) and
`hair-cards-prepass`, equal to `hair-cards` to the byte on lavapipe and on the 5060 Ti; `blend` and
`blend-wrinkles` updated, the face's inside and the amber ball's far side culled as their glTFs say;
`models` and `eye-angle` changed by one pixel each past the fuzz (the crate drawn double-sided, the
eye's overlays culled); the other 47 unchanged to the pixel, validation clean; the cook suite reads
`MASK`, a given cutoff, `doubleSided`, a cutoff of 0 as nothing and refuses a negative one; the
render suite reads the variants, the masked blend's precedence and `DoubleSided`, a program's
`doubleSided` round-tripped; the render, cook, geometry and app suites pass ([alpha-tested
materials](../../../rendering.md#alpha-tested-materials),
[J59](../../../characters.md#j59-hair-cards-and-alpha-tested-materials)). **Measured** the same day
on the 5070 Ti at 1920 x 1080, Release, medians of five alternating 300-frame benchmarks at P0: a
scene with no masked material costs what it did before J59a (`orbit` 1.203 ms a frame either side,
the meshlet `benchmark` 1.435 against 1.436); 900 hair-card tufts 0.3 m apart filling the view take
6.93 ms a frame masked against 1.77 ms with the same cards opaque (the opaque pass 5.58 ms against
1.07, the prepass 0.74 against 0.17, the cascades 0.11 against 0.06), with the same 57,000
triangles. It is not hidden layers shaded: the opaque pass drawn without alpha to coverage and at an
equal depth, the same image to 34 pixels, cost the same 5.6 ms. It is most likely the strands'
edges, each pixel shaded once by every strand that covers part of its samples, which a head of card
hair (J59b) will pay in proportion to the screen it covers **Review fixes** (the batch's
cross-review, the same day): a cutoff past 1 is kept past 1, at most 2 (`alphaTest`'s range now 0 to
2), and covers nothing (`MaskedCoverage`), where taken as 1 it drew an alpha of 1 at half its
coverage and cast it a shadow; a masked material that lets light through refracts and stays cut out
(`Render::AlphaToCoverage`); `mesh.frag` takes the coverage from the texel the depth programs read,
not the eye's refracted one; and a program that can be masked must lay out its base colour and
`alphaTest` as `mesh` does, which the depth programs read, or `ReadProgram` refuses it; the
reference views unchanged to the pixel
