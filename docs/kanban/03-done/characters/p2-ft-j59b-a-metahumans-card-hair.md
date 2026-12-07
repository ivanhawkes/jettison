---
title: 'A MetaHuman''s card hair'
description: 'Drawn by J76''s check'
date: '2026-12-03'
author: Ivan Hawkes
params:
    completionDate: '2026-12-07'
    due: null
    dependencies:
        - p2-ft-j59a-alpha-tested-materials
    references:
        - p6-ep-j59-hair-cards-and-alpha-tested-materials
---

A MetaHuman's card hair drawn by
[J76](p2-ft-j76-a-metahuman-through-the-pipeline.md)'s check, and masked
meshlet programs if its cost asks
([J59](../../../characters.md#j59-hair-cards-and-alpha-tested-materials)).

<!--more-->

## Decided

**Betty's lashes are the head mesh's own, not cards** (the user's choice, 2026-12-05). Her lash
groom, `Eyelashes_L_Curl`, has strands only, and generating its cards in Unreal waits; her lashes stay
the head's `eyelashes` section, cut out of `Eyelashes_Color.png` as J59a imports them. Her hair's and
brows' cards are exported (2026-12-05, `source/tools/unreal/export-grooms.py`), with their colours in
`betty.unreal.yaml`, so J59b has what it needs
([J59b](../../../characters.md#j59b-a-metahumans-card-hair)).

**Placed by the user** (2026-12-06): Betty drawn with her hair and brows.

## Built

`scripts/import-metahuman.sh` imports each groom with cards as a model of its finest card level, cut
out of its `Attribute` atlas's red and coloured by its melanin; `scripts/metahuman-check.sh` draws
them beside her, and `scripts/test-import-metahuman.sh` checks the import and its refusal of a path out
of `Unreal/Grooms` ([grooms](../../../characters.md#a-metahuman-from-its-dna)).

**Measured** on the 5060 Ti (Release, 1920 × 1080, 300 frames, 2026-12-06): the cards
cost 2.11 ms with her face filling the frame and 0.74 ms with her whole head in it, for 46,700
triangles, so the cost was the cards shaded behind one another, not the geometry: drawn by alpha to
coverage and writing depth and stencil past the fade's discard, they were tested only after shading.
**Drawn once each after the prepass:** every opaque material, the masked ones among them, now draws
where the depth prepass laid its depth, tested for equal, writing none, without its coverage and its
fade's discard; the prepass runs every frame and its option is gone (the user's, 2026-12-06;
[the depth prepass](../../../rendering.md#the-depth-prepass)). The cards cost 0.86 ms and 0.27 ms.
The reference views were unchanged to the pixel; `hair-cards-prepass`, the same view with the
prepass asked for, went with the option.

**Shaded as hair** (2026-12-06): `mesh`'s `hair` variant, Marschner et al.'s R, TT and TRT as Karis
fits them, along the strand directions of the cards' `Tangent` atlas, coloured as Unreal colours her
melanin ([hair](../../../rendering.md#hair)); the material block grew to 48 slots for its map. Her hair
is near black with highlights along the strands, as Unreal's thumbnail of her; 0.24 ms more of the
opaque pass with her face filling the frame. **Varied strand by strand** (2026-12-06): the import
bakes each strand's colour and roughness from the `Attribute` atlas's seed and `MI_Hair`'s
`MelaninVariationFine` and `RoughnessVariation`, and its occlusion from its depth, into the cards'
colour and orm maps ([grooms](../../../characters.md#a-metahuman-from-its-dna)). **Scattered through
the hair** (2026-12-06): light among the strands takes a fibre's colour from behind them, and the
sun's shadow leaves it a fibre's share ([hair](../../../rendering.md#hair)); her backlit hair glows
faintly red inside, its rim still R's white. Her hair's orm map loses the 5060 Ti about half the
time ([J106](../rendering/p2-is-j106-hairs-orm-map-loses-the-5060-ti.md)). **Shadowed by itself**
(2026-12-06): the sun's close map, a fifth layer of 0.8 mm texels over the view's first 1.5 m
([the close map](../../../rendering.md#close-map)), where the first cascade's were 14 mm: her backlit
hair is lit only at its silhouette, as Unreal's is, and her hair darkens between strands under the key;
0.05 ms more a frame on the 5070 Ti. **Light through the hair counted by fibre** (2026-12-06): in
shadow, the light among the strands is what comes through the casters, a fibre's colour a fibre
crossed, one a millimetre of the close map's depth between the point and its caster
([hair](../../../rendering.md#hair)); her backlit hair facing the camera, lit only through her head,
is now black, as in Unreal's frame, where a fibre's leak lit it faintly; 0.005 ms. **Her material as
`M_hair_v4` has it** (2026-12-06, its graph read from the asset): R at twice its mean Specular (0.6),
no light among the strands, which its Scatter leaves at 0, and its opacity curve and 0.33 clip, which
keep coverage down to about 0.05 where ours cut at 0.3: fuller hair at the hairline and ears
([grooms](../../../characters.md#a-metahuman-from-its-dna)). `RIntensity` and `TRTIntensity` are
the mobile path's alone. **R strand by strand** (2026-12-06): each strand's weight, 0.45 to 0.75 of a
fibre's by its seed as `M_hair_v4` has it, baked into the orm map's blue, which weighs the hair's R
([hair](../../../rendering.md#hair)); no reference view changes, none's hair having an orm map. A
comparison of the same views from each engine is ready
([comparing with Unreal](../../../metahuman-shading.md#comparing-with-unreal)).

**Set beside Unreal's like-for-like frames** (2026-12-07): `M_hair_v4`'s colour chain, which makes her
hair its dark red; the lobes in the sum of the sines, half as wide, which took the hair's and brows'
doubled sheen away; soft coverage, which keeps the hairline's fine strands; the brows blended, and the
lashes blended and shaded as hair; a fifth of the light among the strands. Her front hair's lit mean is
within 13% of Unreal's strands and her brows' within 6%
([hair cards](../../../metahuman-shading.md#hair-cards)). With her face in the comparison's view, the opaque
pass is 1.07 ms on the 5070 Ti at 1920 × 1080, the prepass 0.12 ms.

**Backlit as Unreal's strands** (2026-12-07): a fifth of coverage, not a half, casts the hair's shadow,
R's peak is limited and dimmed with the light behind, and the darkest colour is floored
([the backlit hair](../../../metahuman-shading.md#hair-cards)). Her rim is grey and her loose hair pink,
as Unreal's, where both were white and orange; her ear, twice as bright as Unreal's, is within 13%; her
front hair's red is now 23% under.

## Exit criterion, met

Betty's card hair and brows are drawn by J76's check, outside the gate, her lashes the head mesh's own
section, and the cards' cost on the 5060 Ti is recorded above. The meshlet path for alpha-tested materials
was not asked for: geometry was not the cost.

What Unreal's look still has over hers went to other cards: the hairs the cards lack and the average
scattering's table for the hair's sky light to
[J111](../../01-to-do/characters/p6-ft-j111-hair-strands-and-their-sky-light.md), coverage dithered under temporal AA to
[J59d](../../01-to-do/characters/p6-ft-j59d-the-alpha-dither-with-j49.md).
