---
title: 'Transmission through thin skin'
description: 'Backlit ears and edges glow, as in Unreal'
date: '2026-12-06'
author: Ivan Hawkes
params:
    completionDate: null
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

## Left

- **For the user: copy Unreal's shaders where Claude can read them.** Research (2026-12-06) found how
  UE4 did it: thickness from the shadow map's depth, a table of light through each thickness up to a
  limit, a transmission shadow of its own. It found nothing for 5.8 under virtual shadow maps, and
  Epic's source is not public. An installed Unreal ships its shader source, so copy
  `Engine/Shaders/Private/`'s `TransmissionCommon.ush`, `SubsurfaceProfileCommon.ush`,
  `ShadingModels.ush`, `DeferredLightingCommon.ush`, `ShadowProjectionCommon.ush` and the
  `VirtualShadowMaps/` folder from the 5.8.4 install into `~/projects/characters/unreal-shaders/`
  (for reading only: Epic's licence, not to be copied into Jettison). Also note there
  `r.SSProfiles.Transmission.UseLegacy`, `r.Shadow.Virtual.SubsurfaceShadowMode` and
  `r.Shadow.Virtual.Enable` from the console, and whether her face's fill goes when the rear light's
  Transmission is turned off.
- Her face's faint fill under Unreal's backlight: the thickness baked over a cheek is the cheek's over
  the mouth, and the head behind it shadows it, so it stays dark. A thickness along the light, or
  [J80](../../01-to-do/characters/p6-ft-j80-screen-space-subsurface-if-skin-asks.md)'s pass, would give
  it; to be decided beside her frames.

Exit criterion: Betty under the backlight beside Unreal's `face-lit-rear.png`, her ear rims, the
edges of her shoulders and her face's faint fill lit as Unreal lights them, the key-light frame
unchanged, and the term's cost on the 5060 Ti recorded: met but for the face's fill.
