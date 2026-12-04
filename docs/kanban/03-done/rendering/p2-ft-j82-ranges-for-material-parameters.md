---
title: 'Ranges for material parameters'
description: 'Hand-written materials'' parameter ranges'
date: '2026-12-02'
author: Ivan Hawkes
params:
    completionDate: '2026-12-02'
    due: null
    dependencies: null
    references: null
---

Ranges for a hand-written material's parameters, J82, left by
[J74](../../00-epics/rendering/p6-ep-j74-the-principled-bsdf.md)'s cross-review.

<!--more-->

A program's parameter (`Render::ProgramParameter`) may declare `range: [min, max]` over its first
`components` (1 to 4, default 4); `ReadProgram` refuses a range that is not finite or not ordered, a
default outside it and a component count outside 1 to 4, naming the program, and `ResolveMaterial`,
where the material meets its program, refuses a parameter's value or an animated parameter's `from`
or `to` that has a component not finite or outside the range, naming the material file and the
parameter, but for a component equal to the default (an infinite attenuation distance can be
restated). The shipped programs carry the ranges of the cook's glTF checks for the factors with an
upper bound: `baseColor`, `metallicRoughness`, `sheen`, `transmission`, `diffuseTransmission`,
`alphaBlend`, glass's `tint` and `surface`, `ior` from 1 to 1000; the unbounded ones (emission,
specular colour, thickness, the normal scale, the planet's and triplanar's tuning) have none. Exit
criterion as met: the render suite refuses an out-of-range and a non-finite value, an animated
`from` and `to` out of range and a bad range or default in a program, and reads an in-range
material; every shipped material still resolves
([rendering](../../../rendering.md#materials-and-programs))
