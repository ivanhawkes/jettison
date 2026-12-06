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
confirms J76's reading. The two close-ups came on 2026-12-06, in
`betty/Reference`: `face-lit-quarter-profile.png`, the key light in front of her and to her left,
and `face-lit-rear.png`, the backlight, from one three-quarter camera with her ear in frame. In the
backlight her ear glows red through the stray hair: the transmission that pre-integrated skin
lacks, its known weakness ([expected issues](../../../characters.md#expected-issues)), which a transmission term may answer
more cheaply than this pass. In the key light her skin shows no scattering that pre-integrated skin
plainly cannot give. Left: for each shot, the light's kind (the floor's pool of light suggests a
spot rather than a directional), its direction, colour and intensity, the camera's field of view
and distance from the head, and the exposure, so the engine's frames match them. The lit floor
lights her face from below in the backlight shot: the shots retaken with the floor black (the user's
proposal, 2026-12-06) leave the one light alone on her, which the engine's frames can match.
