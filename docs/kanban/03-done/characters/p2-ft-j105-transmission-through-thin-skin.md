---
title: 'Transmission through thin skin'
description: 'Backlit ears and edges glow, as in Unreal'
date: '2026-12-06'
author: Ivan Hawkes
params:
    completionDate: '2026-12-07'
    due: null
    dependencies:
        - p2-ft-j58a-pre-integrated-skin
    references:
        - p6-ft-j80-screen-space-subsurface-if-skin-asks
---

Light through thin skin, so a backlit face's ears and edges glow red as Betty's do in Unreal, where
pre-integrated skin leaves them black
([J105](../../../characters.md#j105-transmission-through-thin-skin)).

<!--more-->

## Decided

**A thickness the cook bakes, not the cascades'** (the user's, 2026-12-06). Read from the sun's
shadow maps first, the thickness was lost: with the default shadow distance the first cascade's
texels are a centimetre or so across at a face close up, wider than an ear is thick, and the hair's
cards cast into them, so only glints on the ear's folds showed. The cook now bakes the thickness
behind each vertex from the mesh at rest
([decided](../../../decisions.md#rendering)).

## Built so far

- **The bake** (`Geometry::BakeThickness`, `Thickness.cpp`): the harmonic mean of the distances along
  32 rays into the mesh within 45 degrees of the inward normal, against a bounding volume hierarchy of
  its triangles, up to 5 cm; a mesh whose library material's skin scatters has it as a colour set of
  its own, its role `thickness` (`CookMesh`, `CookTree`'s `LetsLightThrough`); the cook's
  version is 28.
- **The light through** (`brdf.glsl`'s `SkinTransmittance` and `SkinThrough`): d'Eon and Luebke's
  slab transmittance at the thickness in the widest radius times `kSkinThroughReach`, by the square
  of how far the surface faces away from the light; from the sun, shadowed by one comparison past the
  flesh, and from the local lights ([light through skin](../../../rendering.md#light-through-skin)).
- **The reach lengthened and the tint read** (the user's, 2026-12-06): the reach is 30, where 10 lit
  her ears alone and 60 her neck too red; `mesh`'s `skinTint`, written by the MetaHuman import from
  `transmissionTintColor`, is the light's hue at full strength, since Betty's, 0.1 in red, multiplied
  in drew her all but black. Weighing by how far the surface faces away, squared rather than as it is,
  took away a red band the reach had put beside her key light's terminator.
- **Tests:** the bake against a box (`geometry`), the transmittance, the tint and the falloff
  (`BrdfTests`), the set's role found and the tint's default (`MaterialTests`), and a skin library
  material's model cooked with the set (`cook`). The generated eye's lids, thin skin, let light through
  at their inner rim: its two reference views updated.
- **Measured** on the 5060 Ti with Betty's face filling 1920 × 1080 under the backlight: about 0.08 ms
  of the opaque pass.

## Beside Unreal

- **Unreal's source read** (2026-12-06, the 5.8.4 install mounted): under virtual shadow maps a skin
  profile's light through comes from the one shadow factor, so a face the head shadows gets none, and
  thin parts glow because skin's shadow ray skips its first 1.5% of the view depth
  ([skin](../../../metahuman-shading.md#skin)).
- **Her face's faint fill is Lumen's indirect light** (2026-12-07, `capture-comparison.py`'s backlit
  frames, [comparing with Unreal](../../../metahuman-shading.md#comparing-with-unreal)): with Lumen off
  her face is black, with the light's Transmission on or off, even exposed 64 times brighter, so it is
  neither light through the skin nor
  [J80](../../01-to-do/characters/p6-ft-j80-screen-space-subsurface-if-skin-asks.md)'s blur; with Lumen
  on the fill is there, and Lighting Only shows it on plain grey skin. The project had Lumen on
  by default until the user turned it off on 2026-12-07. At the comparison's exposure it is too dim to see.
- **Set again beside the new frames** (2026-12-07): with Lumen off, Unreal's backlit ears are black but for
  a faint orange rim, so the reach of 30, set against the old frame, is gone, and the light inside the
  skin is now the profile's transmission, with no cosine, its tint as given and not its hue alone, on lit
  skin too, where it is the red our key light lacked
  ([light through skin](../../../rendering.md#light-through-skin)). **No fill is needed** (the user's, 2026-12-07).
- **The rim of her shoulders** (2026-12-07): an orange band past a backlit silhouette's terminator, and
  the white highlight over it masked by the pores
  ([ours beside it](../../../metahuman-shading.md#ours-beside-it)).

Exit criterion: Betty under the backlight beside Unreal's frame, her ear rims and the edges of her
shoulders lit as Unreal lights them, and the term's cost on the 5060 Ti recorded: met. The face's fill was
dropped (the user's, 2026-12-07), and the key-light frame, which was to stay unchanged, was brought closer
to Unreal's instead.
