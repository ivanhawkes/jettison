---
title: 'A texture''s finer levels faded in'
description: 'J79''s last step, and J71''s mips'
date: '2026-12-03'
author: Ivan Hawkes
params:
    completionDate: '2026-12-03'
    due: null
    dependencies: null
    references:
        - p6-ep-j79-texture-streaming
        - p6-ep-j71-fades-for-what-loads-late
---

A texture's finer levels faded in, J79c, J79's last step, and with it J71's last item, its mips.

<!--more-->

J79 and J71 are done. A streamed texture whose finer levels land sharpens over `fade_in`'s time
rather than snapping: its draws sample it no finer than its old image's finest level, as a level of
the new image, eased to the new image's finest from the first frame that draws it, by presentation
time (`TextureStream::lodFrom`, `lodClamp`, `fadeBegan`; `MaterialCache::SetFadeClock`, which
`Renderer::WriteMaterials` sets, a frame shown whole beginning it whole; `RetimeFades` for a change
of `fade_in`). A read landing during a fade starts it again from where the clamp stands; one giving
levels up takes them at once. The clamp rides in the slot's word of the material's block above its
element, in 256ths of a level (`MaterialCache::SlotWord`; `material_block.glsl`'s
`MaterialTextureMinLod`, `MaterialTextureIndex` masking it off), and `material.glsl`'s
`MaterialTexture` raises the device's level to it by a bias from `textureQueryLod`,
`MaterialTextureGrad` stretching its derivatives; a slot with no clamp samples as before. A fade is
not streaming, so a fixed-step run's clock runs through it.

**Decided:** a clamp on one image, not a cross-fade of the old image and the new, which would hold
both and sample each slot twice for the fade; carried in the slot's word, not a binding or block
layout of its own, as the table's 4,096 elements take 12 of its bits; the device's level raised by a
bias rather than `textureLod`, which would lose anisotropic filtering, and rather than SPIR-V's
`MinLod` operand, which needs `shaderResourceMinLod`.

**Found:** a draw wants one level finer than it samples (`kStreamedLevelMargin`), so most pixels
finish sharpening before the clamp reaches 0, in the fade's earlier part. Exit criterion as met: the
`texture-fade` view (`scene/texture-fade.yaml`, `materials/debug/floor-grid.material.yaml`: a box of
one level with the floor grid, seen from 100 m, then from 2 m at 0.2 s) catches the grid 0.55 s into
a fade of 1 s, 2,245 pixels from the sharp frame and 2,243 from the coarse of the 4,353 they differ
by, the same to the byte run after run, and the same frame with `fade_in 0` or past the fade is the
sharp one; the render suite's streaming test finds the slot's word clamped at level 4 on the first
frame drawn, 2 at a quarter of a second into a fade of half a second, 1 at three-eighths, then the
element alone and the fade settled, never counted as streaming; the other 50 reference views
unchanged to the pixel ([the texture fade](../../../rendering.md#the-texture-fade)). **Left** of J79
([roadmap](../../00-epics/characters/p6-ep-j79-texture-streaming.md)): two of J79a's costs
unmeasured **Review fixes** (the batch's cross-review, the same day): a texture with a read in
flight, or whose read failed, is fixed in a plan (`LevelUse::fixed`), so no other grows into the
bytes it holds; a streamed run of one RGBA8 level decodes as that level, not given a chain of its
own; a draw's want is by its transform's largest scale and the texture's shorter side, and for a
masked material outside the view by its distance, for its shadow (`Render::TexelPixelsOf`); a fade
holds its level by stretched derivatives, not a bias, which `maxSamplerLodBias` limits; the
reference views unchanged to the pixel.

**Review fixes, round 2:** a texture given finer levels is read only once the budget holds them
beside the levels the textures hold now, so a coarser read that fails leaves no other grown into the
room it was to make (the render suite fails one and finds the other held at its coarsest); a masked
material's shadow wants the levels of the finest cascade its draw casts into, by that cascade's
texels a metre (`Render::CascadeTexelPixels`), not by the camera's distance, which for a card 10 km
sunwards wanted level 4 where the first cascade samples level 1.29; only `mesh` can be masked
(`Render::kMaskedProgram`), since the masked depth programs compute its fragment stage's coverage
and no other's, and the material cache refuses a masked program of another name; a masked refractive
material, drawn in the refractive pass alone, is documented so, and the render suite finds it with
neither depth program; an alpha flat across a pixel is covered whole where it reaches the cutoff, as
glTF's test is inclusive, rather than at the sharpened edge's middle, so an alpha of 1 at a cutoff
of 1 is opaque in every pass (`alpha_test.glsl`'s `MaskedCoverageOf`, which the render suite runs as
C++); a fading texture's derivatives and level are taken before any pixel's level decides anything,
its sample after them explicit, and `MaterialTextureGrad` takes the material sampler's level at the
anisotropy it filters with, none on a CPU (`DeviceContext::MaterialAnisotropy`, specialisation
constant 1), not at 16x; the 55 reference views unchanged to the pixel.

**Review fixes, round 3:** finer levels that land where the budget no longer holds them, a new
texture's coarsest levels having arrived while they were read, are let go and planned again, so what
the textures hold, the replaced images aside, never passes the budget (the render suite loads a
texture during a read); a masked material's shadow raises the want of its base colour alone, the one
map `shadow_depth_masked.frag` samples (the render suite holds a normal map at its coarsest beside a
whole base colour); the anisotropy's specialisation constant is given only to a stage that declares
it as `material.glsl` does, a float named `kMaterialAnisotropy` (`DeclaresFloatConstant`), so a
game's own constant 1 keeps its value; `mesh.frag` reads the wrinkles, the anisotropy's direction
map and the lighting before the interpolated tangent, or whether the surface only darkens, decides
whether they are used, so no derivative is taken where a quad's pixels part; the 55 reference views
unchanged to the pixel

**Review fixes, round 4:** a program takes the anisotropy's specialisation constant where its
descriptor asks for it (`materialAnisotropy: true`, `planet`'s; `PipelineKey::materialAnisotropy`),
on the stages that declare constant 1 a 32-bit float, by its id and type rather than its name, which
`glslc -O` strips (the render suite finds it in `planet.frag.spv` stripped of its debug names); the
lighting reads its single-level irradiance and lookup table at that level (`textureLod`), so it
takes no derivatives and a blended surface that only darkens skips it again, pixel by pixel (the
render suite finds no derivative under `mesh.frag.spv`'s `ShadeSurfaceSunlit`): eight overlapping
darkening layers at 320 × 240 on lavapipe drew in 10.3 to 10.7 ms rather than 16.6, to the same
bytes, and the 55 reference views unchanged to the pixel
