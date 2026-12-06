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

## Set beside Unreal (2026-12-06)

The user's two shots in `~/projects/characters/betty/Reference`, retaken with no floor:
`face-lit-quarter-profile.png` and `face-lit-rear.png`. Betty stands at Unreal's origin, unrotated,
facing +Y. One directional light, 10 lux, white, a source angle of 0.5357°, level (pitch 0): for the key at
yaw −45° (in front of her and to the camera's left), and for the backlight at yaw 90°
(straight behind her, towards the camera). A camera of 37.5° across (35 mm, f/5.6) at
(−5, 28, 150) cm, yaw −90°. In the engine (metres, Y up, her front +Z) the key's sun is at
(−0.707, 0, 0.707) and the backlight's at (0, 0, −1), and the field of view is 21.6° vertically. The
camera, 0.28 m from her head by Unreal's Details panel, would frame one eye and her nose; the shots frame
her head and shoulders, which the engine matches with the camera about 0.8 m away, at
(−0.05, 1.50, 0.80), so its view stands back from the camera actor's position (the user's reading,
2026-12-06), and the engine places it by the shots' framing. With the sun at 8.6, which matches the key
shot's lit skin, the engine draws:

- **The key light** much as Unreal does: the same side lit, the nose's shadow and the terminator
  across the cheek alike. Her skin is more orange and saturated than Unreal's paler tone, which is the
  base colour and the tonemap, not the scattering.
- **The backlight** almost black, where Unreal lights her hair's edges red, the rims of her ears red,
  a white rim along her shoulders with an orange glow wrapping round onto their fronts, and her face
  faintly red, with no global illumination or sky light on (the user's, 2026-12-06), so the light is the
  skin's own. That is light through thin flesh and round the silhouette: a transmission term
  (thickness from the shadow map, as Unreal's Subsurface Profile has), which this pass would not give.
  A screen-space pass blurs light already on the skin, and under a backlight almost none is.

## Decided

**A transmission term first** (the user's, 2026-12-06): the shots ask for light through thin flesh,
[J105](../../02-in-progress/characters/p0-ft-j105-transmission-through-thin-skin.md), not this pass, which is built only if J105
falls short.
