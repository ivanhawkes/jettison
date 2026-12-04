---
title: 'The opaque lobes'
description: 'J74''s third step'
date: '2026-12-01'
author: Ivan Hawkes
params:
    completionDate: '2026-12-01'
    due: null
    dependencies: null
    references:
        - p6-ep-j74-the-principled-bsdf
---

The opaque lobes, J74's third step.

<!--more-->

**The BSDF:** `brdf.glsl` gains a `Lobes` struct beside `Surface` and `EvaluatePrincipled`, which
`EvaluateBrdf` now calls with none: the dielectric's reflectance from `KHR_materials_ior` and
`_specular` (`IorF0`, `DielectricF0`, F0 tinted and capped, the level its F90 too, `FresnelSchlick`
with an F90), the clear coat (a GGX lobe of its own roughness over its own normal, by its Fresnel
weight at the view, the extension's `fresnel_coat`), the sheen (`DistributionCharlie`,
`VisibilitySheen` with Estevez and Kulla's fit, the base scaled by one less the colour's peak times
the albedo at the view), anisotropic GGX (`DistributionGgxAnisotropic`,
`VisibilitySmithGgxAnisotropic`, alphaT = mix(alpha, 1, strength²)), and Turquin's
multiple-scattering compensation (`EnergyCompensation`, 1 + F0 (1 / E - 1)).

**The environment:** `EnvironmentLighting` takes the lobes: the coat's second specular sample with
its own split sum, the sheen's sample of the specular cube at its roughness by its albedo, the
anisotropic bent normal (`AnisotropicBentNormal`, the glTF Sample Viewer's), and the compensation;
the lookup table is RGBA16F, its third channel the sheen's albedo (`IntegrateSheenBrdf`, made by
`brdf_lut.frag` with the split sum).

**The variants:** a program's descriptor lists `variants` (`Render::ProgramVariant`: a name, its
parameters and slots), a material uses one where it moves a parameter of it from the default,
animates one or fills a slot of it (`ResolvedMaterial::variants`, a mask), and
`PipelineKey::variants` gives the mask to every stage as specialisation constant 0, so
`MaterialCache` binds a pipeline per program, state and mask, indexed and meshlet alike; `mesh`
lists four, specular, clearcoat, sheen and anisotropy, in `brdf.glsl`'s `kLobe*` order, and
`mesh.frag` reads each lobe's parameter and maps only under its bit; the anisotropy's direction is
the tangent's turned by its rotation, or its map's (`kWhiteTexture` tells a map from none), and a
vertex without a tangent draws isotropic.

**Decided:** a variant by specialisation constant over a define variant per lobe (one SPIR-V and
descriptor for sixteen combinations, no build rules, and the meshlet pipelines follow with no mesh
stage of their own); the compensation on every program, as Blender's multiscatter GGX does, which
moved 28 of the 30 reference views by at most two levels of 255 (five on a few pixels of `models`,
the deck's specular), seen in the differences and updated; the sheen's albedo scaling at the view
alone and its environment from the GGX cube, as the Sample Viewer has them.

**The bench:** `jettison_test_meshes` writes a UV sphere with its own normals,
`models/props/material-ball.glb`, and the test content has a material per lobe
(`materials/debug/lobe-plain`, `-coat`, `-sheen`, `-anisotropy`, `-specular-tint`, `-ior`) and
`scene/lobes.yaml`. Exit criterion as met: `BrdfTests` checks the IOR's and the specular's
reflectance, anisotropic GGX (and GGX where it is isotropic), Charlie and its visibility (and its
normalisation), the coat, the sheen, the compensation (a white metal keeps all its light) and the
bent normal against `scripts/brdf-reference.py`, extended, and the sheen's albedo against its
quadrature, and that `mesh`'s variants are the `kLobe*` bits; the render suite resolves a program's
variants from a material and refuses a variant naming what the program lacks; the new `lobes` and
`lobes-indexed` reference views draw the row of balls, checked by eye (car paint's sharp highlights
over the base's broad one, velvet's pale rim, brushed metal's highlights drawn out round the ball,
gold-tinted highlights, a brighter IOR), and the two agree but at the silhouettes, where the indexed
level is not the meshlets' cut; every suite passes ([the principled
lobes](../../../rendering.md#the-principled-lobes))
