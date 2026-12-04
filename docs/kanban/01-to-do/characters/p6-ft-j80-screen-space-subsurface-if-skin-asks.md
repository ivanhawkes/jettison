---
title: 'Screen-space subsurface, if skin asks'
description: 'A separable pass for faces close up'
date: '2026-12-01'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies:
        - p2-ft-j58a-pre-integrated-skin
    references: null
---

A separable subsurface pass for faces close up, built only if J58's skin falls short.

<!--more-->

## What it is

A separable subsurface pass for faces close up, built only if J58's skin falls short beside
MetaHuman's.

**Needs:** [J58a](../../03-done/characters/p2-ft-j58a-pre-integrated-skin.md)

**Touches:** —

**Design:** [characters](../../../characters.md#stages), each stage's exit criterion.

## Waiting on the user

**Betty's skin in Unreal, for J80.** Her Subsurface Profile's values are in
`~/projects/characters/betty/betty.unreal.yaml` (2026-12-04; [Unreal's values beside an
export](../../../characters.md#a-metahuman-from-its-dna)), so her material can take them in place of
the test
content's radii now, and `head.srmfAlpha: fuzz` was read off her head material's graph, which
confirms J76's reading. Left: two close-ups of her in Unreal from one camera (three-quarter, an ear
in
frame), only the light moving: a key light in front of her and to her left, about 45° to the side
and a little above, then a backlight behind her head, facing the camera. One directional light,
the HDRI, sky and fog off, fixed exposure, her reference pose; recorded with each, the light's
angle, colour and intensity and the camera's field of view and distance from the head, so the
engine's frames match them, to decide whether J80 is built. The three shots in
`betty/Reference` (front, three-quarter, profile) are under the editor's default preview lighting:
a likeness and skin-tone check, not the lit comparison.
