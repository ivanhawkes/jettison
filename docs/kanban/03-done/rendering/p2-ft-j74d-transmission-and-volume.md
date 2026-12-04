---
title: 'Transmission and volume'
description: 'J74''s fourth step'
date: '2026-12-01'
author: Ivan Hawkes
params:
    completionDate: '2026-12-01'
    due: null
    dependencies: null
    references:
        - p6-ep-j74-the-principled-bsdf
---

Transmission and volume, J74's fourth step.

<!--more-->

**The BSDF:** `brdf.glsl`'s `Lobes` gains transmission (its share, the IOR, the volume's
transmittance and the light let through), `kLobeTransmission` and four functions after the glTF
Sample Viewer: `TransmissionRoughness` (the roughness let through, none at an IOR of 1, the
surface's from 1.5), `VolumeAttenuation` (Beer's law, all of it at the default infinite distance),
`VolumeTransmissionRay` (the view refracted into the surface, the thickness long; none for a thin
surface) and `TransmissionBtdf` (GGX about the light mirrored through the surface, times the cosine
the Sample Viewer leaves out); `EvaluatePrincipled` gives the base's diffuse lobe's share to the
light let through from behind, and `EnvironmentLighting` to the opaque copy's, by what the Fresnel
term leaves, unoccluded.

**The program:** `mesh`'s fifth variant, `transmission`, reads `transmission`, `thickness` and
`volume` with their maps and samples the copy (frame set binding 18) where the refracted view leaves
the volume, at the level the Sample Viewer reads (the copy's width in levels times the roughness let
through); a variant's `blend` (`ProgramVariant::blend`, `Render::BlendOf`) makes the material
`ProgramBlend::Refractive`, which the material cache builds on a state of its own (back faces
culled, no depth write, no blending) and the renderer sorts among the transparent draws.

**The frame:** `PassList::Compile` leaves out the passes it is given, each keeping its place with no
barriers; the renderer compiles the frame without and with `opaque-copy` (the resolved colour copied
into an image of the frame's size, its mips blitted down to a texel) and `transparent` (the
transparent draws and the lines over the multisampled targets `opaque` stored, resolved again), and
a frame with a refractive draw runs the second, so one without records what it did.

**Decided:** a second plan over taking the transparent draws out of `opaque` in every frame; a copy
of the frame's size over the Sample Viewer's second drawing of the opaque surfaces at 1024²; the
refractive surface covering what is behind it rather than blending; the thickness in the material's
metres, not scaled by the model's transform, since the fragment stage has no scale, a limit
recorded. **Measured** on the 5060 Ti (`render_test --offscreen --gpu 5060 --benchmark 300`, three
runs each, P0): the copy and its mips 0.070 ms at 1920 × 1080 and 0.028 ms at 640 × 360, the
transparent pass's six refractive balls 0.226 ms and 0.047 ms; 0.000 ms for both in the `lobes`
scene, which does not refract.

**The bench:** `materials/debug/lobe-transmission-thin`, `-thick`, `-thin-rough`, `-rough`,
`-tinted` and `-tinted-rough`, and `scene/transmission.yaml`, a row of the material ball over a
plated wall of 27 stripes and two bars. Exit criterion as met: `BrdfTests` checks the four functions
and the BSDF with transmission, in front of the surface and behind it at two IORs, against
`scripts/brdf-reference.py`, extended, the BTDF's integral over the light behind against the split
sum's albedo, and that `mesh`'s fifth variant is `kLobeTransmission` and makes a material
refractive; the pass list suite leaves a pass out; the new `transmission` reference view draws the
balls, checked by eye (the thin ones show the stripes and bars where they are, sharp and blurred;
the thick ones a stripe and the bars magnified, sharp, blurred, amber and sea green), validation
clean, synchronisation included, as is the smoke sequence over the scene; the other 33 reference
views are unchanged to the pixel; the render suite passes
([refraction](../../../rendering-effects.md#refraction), [the principled
lobes](../../../rendering.md#the-principled-lobes))
