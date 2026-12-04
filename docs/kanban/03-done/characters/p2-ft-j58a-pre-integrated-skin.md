---
title: 'Pre-integrated skin'
description: 'J58''s first step'
date: '2026-12-01'
author: Ivan Hawkes
params:
    completionDate: '2026-12-01'
    due: null
    dependencies: null
    references:
        - p6-ep-j58-skin-and-eyes
---

Pre-integrated skin, J58a, J58's first step (J58 split the same day.

<!--more-->

J58b, the eye material and its overlays, stays open).

**The BSDF:** `brdf.glsl` gains `kLobeSkin` (64, `mesh`'s seventh variant, after the wrinkles),
`Lobes`' skin fields (the share, the curvature by colour in scattering radii, the vertex normal, the
softening by colour, and each light's diffusion), d'Eon and Luebke's six Gaussians (`SkinProfile`,
each its marginal along a line) with each colour's distances in its own root-mean-square radius
(`kSkinProfileRadius`, 1.663, 0.369, 0.223 mm), and `IntegrateSkinDiffusion`, Penner's mean of the
clamped cosine round a ring by the profile, on midpoints of a cubic in the angle so 256 samples
resolve the narrowest Gaussian; `EvaluatePrincipled` takes the diffusion in place of the diffuse
lobe's n.l, past the terminator too.

**The table:** `skin_lut.frag` integrates it into a 64-square RGBA16F table when the environment is
made (`Environment::BakeLut`, which the split sum's table shares), by n.l and the square root of the
curvature over `kSkinMaxCurvature` (1), frame set binding 19; `lighting.glsl`'s `SkinDiffusion`
reads it at each colour's n.l, from the mapped normal softened towards the vertex's by the colour's
radius over the widest, and curvature, for the sun and each cluster light.

**The program:** `mesh`'s `skin` parameter (rgb the radius by colour in metres, a the share;
`kMaxMaterialParameters`' sixteenth) and variant; `mesh.frag` measures the curvature as
`length(fwidth(N)) / length(fwidth(P))` of the vertex normal and the render-space position.

**Decided:** a variant of `mesh`, not a program; the curvature from derivatives of the deformed
surface, not cooked per vertex (a rest pose's curvature, and a larger vertex, meshlet stream and
deformed vertex for one program); the table made on the device at start, as the split sum's is,
rather than at build, so one GLSL source makes it and is tested. **Measured** on the 5060 Ti
(`render_test --offscreen --gpu 5060 --benchmark 300 --window 1920x1080`, three runs each, a face
filling the frame, the sun alone): the opaque pass 0.632 ms without skin and 0.692 ms with it, 0.060
ms; the frame 1.06 ms and 1.12 ms.

**The bench:** `materials/debug/skin-plain`, `skin-near` (2 mm in red) and `skin-far` (8 mm),
`scene/skin.yaml` (a key light from the front left) and `scene/skin-backlight.yaml` (the sun
behind). Exit criterion as met: `BrdfTests` checks the profile's radii, the diffusion at five points
against `scripts/brdf-reference.py`'s midpoints along the ring (extended) within 0.002 at the
table's sample count, n.l itself at no curvature, the BSDF with skin in front of the surface and
behind it, the base at a diffusion of n.l, and that `mesh`'s seventh variant is `kLobeSkin`; the
material suite reads `skin`; two new reference views, `skin` and `skin-backlight`, checked by eye
(each terminator softer and warmer than the last; the rims wider in backlight), validation clean;
the other 36 are unchanged to the pixel; every suite passes ([skin](../../../rendering.md#skin),
[J58](../../../characters.md#j58-skin-and-eyes))
