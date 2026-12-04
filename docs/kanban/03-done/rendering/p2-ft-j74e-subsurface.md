---
title: 'Subsurface'
description: 'J74''s fifth step, with J58a'
date: '2026-12-01'
author: Ivan Hawkes
params:
    completionDate: '2026-12-01'
    due: null
    dependencies: null
    references:
        - p6-ep-j74-the-principled-bsdf
---

Subsurface, J74's fifth step, with J58a.

<!--more-->

**Checked:** Blender's glTF exporter (glTF-Blender-IO 5.4.23, `main` at 620515e) writes none of the
Principled BSDF's subsurface, in no extension; a material's custom properties go to its extras with
Custom Properties on.

**Read:** a material's extras' `subsurfaceWeight`, `subsurfaceRadius` and `subsurfaceScale`, the
sockets' names, each left out Blender's default (0; 1, 0.2, 0.1; 0.05), by
`Geometry::GltfFile::Subsurface` (`MaterialSubsurface`); a weight outside 0 to 1, a radius not three
numbers, or a radius or scale negative or past a float, refused naming the file.

**Cooked:** `Geometry::MaterialValues` takes it, and a weight above 0 gives the library material
`skin`, the radius times the scale by colour and the weight, beside the extensions' values
(`kCookVersion` 14).

**Decided:** custom properties over reading `KHR_materials_diffuse_transmission` and
`_volume_scatter`, which nothing the user authors writes; no exporter hook yet. Exit criterion as
met: the cook suite cooks a glTF material's subsurface into its library material's `skin`, Blender's
defaults where the extras leave a field out, none at a weight of 0, and refuses a weight past 1, a
radius of two numbers and a negative scale naming the file; the reference views are unchanged; every
suite passes ([the principled parameters](../../../rendering.md#the-principled-parameters),
[skin](../../../rendering.md#skin))
