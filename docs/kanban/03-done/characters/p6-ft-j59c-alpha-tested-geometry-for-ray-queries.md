---
title: 'Alpha-tested geometry for ray queries'
description: 'Non-opaque geometry for J44''s shadow rays'
date: '2026-12-03'
author: Ivan Hawkes
params:
    completionDate: '2026-12-25'
    due: null
    dependencies:
        - p2-ft-j59a-alpha-tested-materials
        - p6-ft-j42-ray-tracing-foundation
    references:
        - p6-ep-j59-hair-cards-and-alpha-tested-materials
---

Alpha-tested geometry for ray queries, as non-opaque geometry
([J59](../../../characters.md#j59-hair-cards-and-alpha-tested-materials)).

<!--more-->

Touches [J44](../geometry-and-ray-tracing/p6-ft-j44-ray-traced-sun-shadows.md)'s shadow rays.

## As built

**What a ray did before.** Nothing: one alpha-tested model within 2 km gave the whole frame back, the sun to the
cascades, the local lights to no shadow at all, ambient occlusion to the screen's samples and the reflections to
the environment's cube. Let loose without that, all four met whole cards, since every ray was forced opaque.

**Built** ([rendering](../../../rendering.md#rays-through-cut-outs), [decisions](../../../decisions.md#rendering)):

- A geometry whose material is alpha-tested is built without the opaque flag, a structure of its own beside the
  same model's whole one. The rest stay opaque, and never come to the query's loop.
- `rays.glsl` (`TraceRay`, `CutOutStops`): what is cut out stops a ray where its alpha is there, for the sun, the local
  lights, reflections, the rays view and the ray check; ambient occlusion takes a share of it without looking. `ray_scene.glsl` is folded into it, and the
  frame's fallback is gone from `Renderer::ChooseRays`.
- The sun on hair and skin by the close map where it reaches, drawn for them in a frame that traces
  ([rendering](../../../rendering.md#close-map-with-rays)). Betty's crown and brow are then the same to the pixel as
  without rays, lit from the front and from behind.
- Hair's depth by a ray and skin under strands (`ReachByRays`), for local lights, and for the sun
  past the close map's end.
- `scene/cutouts.yaml`, the grille's material and texture, and the `cutouts` view.
- One trace for the sun and the local lights (`TraceLights`, `ReachByRays` in `lighting.glsl`), one for a hit's lights
  and one for a reflection's own rays (`reflections.glsl`), and programs without reflections for what never mirrors
  (`Geometry::MayMirror`, `kMirrorsConstant`).

**The rays it adds to a pixel,** all of them only where the pixel's shadow ray was stopped by something cut out, for
each local light traced and for the sun past 1.5 m (from 1.35 m, where the map starts to give way):

| Receiver | Adds |
| :--- | :--- |
| Hair | One that only what is whole stops, which has no loop; and, where it passes, one of 3 cm through the cards |
| Skin | None, since a strand stops its share of the first (below). The sun's one lifted ray is not traced then |

The sun on hair and skin nearer than 1.35 m traces no ray at all.

**The orange along the hairline** was skin's second ray, and not between strands as this card guessed: with it off, the
shadows were black. It starts 7 mm off the skin for Betty, over hair that lies closer, so it was not stopped and
gave each strand's shadow all of its red.

**Hair brighter than by the close map** was two things. What scatters through one fibre was lit however deep, plain
only with the sun behind her; and a ray as fine as a close-up's pixel passed between strands that stop the light together,
which was the sixth of the brightness left. In linear light over Betty's crown, red, close up: 12.3 thousandths by the
map, 14.6 by rays before, 11.6 with the depth and the breadth.

**The bound on a hit's triangle** (`HitVertices`), without which lavapipe (Mesa 26.2.5) crashed, hides nothing: on the
RTX 5070 Ti and the 5060 Ti a build that marks each pixel whose rays met a triangle past its geometry's count marked none,
in the `cutouts` scene lit, its rays and occlusion views, and Betty close up; the same mark at half the count was in
a tenth to a quarter of the pixels.

**What the programs' size cost.** With the sun by the close map, Betty's hair close up on the 5070 Ti took 2.31 ms in the
opaque pass and traced almost nothing there: 0.74 with every trace cut out of the programs, 0.96 by the maps. The
driver's own count for the fragment stage (5070 Ti, 620.85.02: registers, code), as it was, with parts cut out,
and now:

| Built | Plain | Hair | Skin | Eye |
| :--- | :--- | :--- | :--- | :--- |
| By the maps | 96, 90 KB | 128, 104 KB | 168, 146 KB | 214, 145 KB |
| By rays, before | 128, 297 KB | 168, 397 KB | 255, 422 KB | 255, 425 KB |
| Before, without the reflections | 121, 69 KB | 168, 175 KB | 255, 204 KB | 255, 207 KB |
| Before, without the look into cut-outs | 128, 148 KB | 128, 207 KB | 221, 231 KB | 221, 235 KB |
| Before, with no trace | 72, 33 KB | 115, 64 KB | 158, 88 KB | 160, 91 KB |
| Now, where it may mirror | 128, 193 KB | - | - | 255, 250 KB |
| Now, where it never does | 128, 51 KB | 168, 89 KB | 255, 111 KB | - |

Timed on that card at 1920 × 1080, the whole frame in ms and the opaque pass in brackets, before and after (2026-12-25):

| Scene | Before | After |
| :--- | :--- | :--- |
| Betty's hair, 0.32 m off, in the sun (0.96 in the opaque pass by the maps) | 4.30 (2.30) | 3.01 (1.01) |
| Her portrait, 0.85 m, in the sun | 2.79 (1.33) | 2.38 (0.93) |
| 2 m off, in the sun | 3.21 (1.64) | 2.93 (1.39) |
| The portrait by a lamp | 3.14 (1.74) | 2.87 (1.47) |
| Her hair close, by a lamp | 8.12 (5.69) | 7.10 (4.66) |
| `kit` | 0.447 | 0.460 |
| `traced` | 0.672 | 0.685 |
| `interior-polished`, a mirroring floor | 1.114 (0.338) | 1.164 (0.387) |

The pictures are the same to the pixel on that card in `kit`, `interior-polished`, `traced`, `reflections` and `canopy`,
and in Betty's five differ in 0 to 107 pixels of two million, nearly all by one step of 255.

**Opacity micromaps** ([rendering](../../../rendering.md#opacity-micromaps)): the cook bakes Betty's hair and the hair cards in 2.7 s on 6
threads, where the trial took 47 s for hers alone. On the device hers is 11.8 MB. A draw partly cut out is two instances. No ray is
added to a pixel. Timed as above, off and on (`--no-opacity-micromaps`):

| Scene | 5070 Ti, off | On | 5060 Ti, off | On |
| :--- | :--- | :--- | :--- | :--- |
| Her hair close, by a lamp | 6.78 (4.36) | 5.15 (2.94) | 12.83 (8.14) | 9.93 (5.55) |
| The portrait by a lamp | 2.83 (1.42) | 2.34 (1.06) | 5.11 (2.56) | 4.35 (1.89) |
| Her hair, 0.32 m off, in the sun | 3.00 (1.00) | 2.82 (0.99) | 5.67 (1.92) | 5.54 (1.89) |
| Her portrait, in the sun | 2.40 (0.93) | 2.24 (0.91) | 4.35 (1.71) | 4.20 (1.66) |

On and off, with no ambient occlusion, they differ in about 47 pixels of the first, 5 of the second, none of the third, 1 of
the fourth and 3 of Betty 2 m off. A mirror's first trace taken out of its loop, and the sun's turn through
no flesh passed over, brought back some of what the one loop cost where surfaces mirror: `interior-polished` 1.164 to 1.143,
`kit` 0.460 to 0.455, `traced` 0.686 to 0.679, the pictures the same to the pixel.

**Ambient occlusion keeps its share of one in eight**, now only of what a micromap leaves undecided. How far each
is from looking into every card (the occlusion view on the 5070 Ti, root mean square, of 1):

| Occlusion by | Close | Close, by a lamp | In the sun |
| :--- | :--- | :--- | :--- |
| One in eight, no micromaps | 0.066 | 0.122 | 0.029 |
| One in eight of the undecided | 0.058 | 0.098 | 0.030 |
| The undecided as they lean | 0.094 | 0.195 | 0.014 |
| Looking into the undecided | under 15 pixels differ | the same | the same |

The last cost 5.51 ms against 5.15 close by the lamp and 2.98 against 2.82 close in the sun, where the finished pictures of the two are
the same to the pixel; by the lamp only the occlusion view was compared.

**A strand stops its share of a light's ray,** where each had stopped a whole ray or none, which left black and red specks along
the hairline. Skin under strands needs its one ray where it took three, rays to hair and skin are twice as broad (1.6 mm),
and a micromap answers only for what is wholly there or not: hers go from 11.8 MB to 3.4.

**Strands thinner than a pixel are blended.** Soft coverage had been dithered over 4x MSAA's quarters and cut at a half under
temporal anti-aliasing, so a loose strand was a row of dots, or dashes. What is all but whole keeps its depth, and the
fringe is drawn again over what is behind it ([alpha-tested materials](../../../rendering.md#alpha-tested-materials)). By this, and with
rays, close to her hair by a lamp cost 13.97 ms on the 5070 Ti, where it had cost 5.17 dithered.

**Two qualities of hair,** at the user's wish ([rendering](../../../rendering.md#two-qualities-of-hair)): cinematic, that look, for a
shot; and everyday, the default. The user accepted the look of both on 2026-12-25. A soft-coverage material a draw
names itself, not its model's, stopped the renderer until the `soft-hair` view found it.

## Everyday hair, step by step

The whole frame in ms on the 5070 Ti at 1920 × 1080, the opaque pass in brackets, with nothing else running, 2026-12-25.
"Dithered" is before the strands were blended; "blended" is the first look with them, whose cost was cinematic's limit.

| Scene | Dithered | Everyday | Aim, over dithered | Cinematic | Blended |
| :--- | :--- | :--- | :--- | :--- | :--- |
| Her portrait, 0.85 m, in the sun | 2.24 (0.90) | 2.20 (1.18) | 0.3 | 2.86 (1.34) | 2.82 |
| The portrait by a lamp | 2.35 (1.06) | 2.76 (1.79) | 0.6 | 4.37 (2.91) | 5.19 |
| Her hair, 0.32 m off, in the sun | 2.81 (0.98) | 3.23 (1.93) | 0.8 | 4.61 (2.44) | 4.91 |
| Her hair close, by a lamp | 5.17 (2.95) | 6.51 (5.01) | 1.5 | 9.86 (7.37) | 13.97 |
| 5 m off, in the sun | 1.12 (0.48) | 1.20 (0.66) | 0.1 | 1.85 (1.15) | - |
| 10 m off, in the sun | 0.63 (0.28) | 0.62 (0.32) | 0 | 0.69 (0.31) | 1.16 |
| Three of her, in the sun | 3.00 (1.38) | 3.35 (2.09) | - | 6.49 (4.66) | 7.46 |
| Three of her, by a lamp | 2.88 (1.40) | 3.23 (2.09) | - | 6.50 (4.80) | 7.48 |

Each step was timed on what stood at the time, so rows compare within a table. A dash was not timed.

| Rays for the strands | Close | Sun | Close, lamp | Lamp | Kept |
| :--- | :--- | :--- | :--- | :--- | :--- |
| One ray shared by a quad of pixels | 6.64 | 3.67 | 8.08 | 3.51 | No: it keeps helper pixels lighting |
| A ray each | 4.42 | 2.81 | 9.22 | 4.15 | Yes |
| The shared ray, and no early discard of empty quads | 9.91 | 4.18 | - | - | The discard, yes |
| No ray | 3.89 | 2.69 | 5.38 | 2.57 | To compare |
| The fringe drawn and all discarded | 2.97 | 2.42 | - | - | To compare |

| Occlusion's pass alone | Close | Sun | Close, lamp | Kept |
| :--- | :--- | :--- | :--- | :--- |
| Dithered | 1.29 | 0.94 | 1.65 | |
| Every ray meets the cards | 1.63 | 1.13 | 1.96 | Cinematic |
| Every other ray passes by them | 0.78 | 0.63 | 0.96 | Everyday |
| One ray in four meets them | 0.46 | - | 0.57 | No: hair is flat |
| Two rays a pixel | 0.66 | 0.47 | 0.79 | No |

| A strand's ray to a lamp, after both | Close | Sun | Close, lamp | Lamp | Kept |
| :--- | :--- | :--- | :--- | :--- | :--- |
| None | 3.11 | 2.20 | 4.53 | 2.10 | To compare |
| What a micromap leaves undecided stops it | 3.51 | 2.26 | 5.10 | 2.26 | No: dark noise |
| It passes the undecided | 3.47 | 2.27 | 5.46 | 2.49 | No: bright dots |
| Followed to a tenth of the light | 3.77 | 2.35 | 7.19 | 3.12 | No |
| Followed to 0.3 of it | 3.64 | 2.32 | 6.74 | 2.94 | Yes |
| And a program of its own | 3.77 | 2.35 | 6.84 | 2.94 | No |
| And no light from the sky | 3.46 | - | 6.87 | 2.97 | No |
| And into six cards at most | 3.63 | - | 6.59 | 2.83 | No |
| And into four | 3.64 | - | 6.48 | 2.75 | Yes |
| And four taps of the close map | 3.31 | - | 6.60 | 2.78 | Yes |

| Further off | 5 m | 10 m | Three | Three, lamp | Kept |
| :--- | :--- | :--- | :--- | :--- | :--- |
| All the above | 1.32 | 0.80 | 3.91 | 3.81 | |
| Passing the undecided past 1.5 m | 1.28 | 0.86 | 3.68 | 3.60 | No |
| Into four cards down to none, from a pixel of 0.5 to 1 mm | 1.20 | 0.73 | 3.36 | 3.23 | Yes |
| No fringe past a pixel of 5 mm, faded from 3.5 | 1.20 | 0.62 | 3.35 | 3.23 | Yes |

**Fair hair** showed what near-black hair hides: a strand taken for one fibre deep glowed beside the solid hair about it, which
counts its own, as dots in the shade close up by a lamp. At one depth for all, of 3, 6 or 12 mm, the dots stayed or the hair was too
dark. As deep as what its one ray met lies off, the dots are gone, and it costs nothing (6.51 ms either way). In pixels more than
32 of 255 from cinematic, close by the lamp: 33,036 at one fibre, 23,932 at 3 mm, 13,552 now. Nearer still the light
between locks is a little less smooth than cinematic's. Her own hair is then changed by 15 of 255 at the most under MSAA, and in the sun not at all.

**Moving.** 200 frames from 6 to 10 m in the sun and from 1 to 2 m by a lamp, under MSAA and temporal anti-aliasing: her head's
brightness leaves its trend by no more than it did dithered, and a frame differs from the last by less.

**Mist.** Strands were drawn over an emitter's mist about them and stood out dark; a fringe is now sorted behind it
(`FringeDistance`).

**Exit criterion, met:** the hair cards' and the grille's shadows by rays have their cut-outs (`cutouts`,
`hair-cards-sun-rays`), and the render suite's rays pass a hole and stop at its edge, from both faces.

**Views.** Of the 30 that trace or are beside one, those with nothing cut out are the same to the pixel. `hair-cards-sun-rays` was a copy of
the cascades': the shadow on the floor is now of strands rather than a blur, reaches their tips, and strands standing in
others' shadow are dark. `hair-cards-occlusion-rays` was a copy of the samples': it has no streaks on the floor, and
the tuft's foot is lighter, as a strand hides only what it covers. `eye-sun-rays`, `eye-window` and
`eye-window-rays`, skin a few centimetres off, have the lid's shadow on the eye soft-edged by the close map, as `eye` does.
At the end 103 of the views were the same to the byte as the commit before all this; `lamps-all-rays` and `effects-sun-rays`, with nothing cut out,
differ in one pixel and three by one step of 255. `cutouts` and `hair-cards-occlusion-rays` are now everyday's, with half of
occlusion's rays past the cards and the grille; `soft-hair` and `soft-hair-cinematic` are new.

**Left open:**

- Its cost, measured 2026-12-25 with nothing else running (Release, 1920 × 1080, the whole frame in ms and the opaque pass of
  it in brackets): by the maps, by rays before the close map took the sun, and now:

  | Scene | RTX 5060 Ti | RTX 5070 Ti |
  | :--- | :--- | :--- |
  | Betty's hair, 0.32 m off, in the sun | 3.02 (1.85), 9.81 (6.18), 7.41 (3.70) | 1.62 (0.97), 5.33 (3.37), 4.29 (2.30) |
  | Her portrait, 0.85 m, in the sun | 2.72 (1.72), 5.80 (3.25), 4.89 (2.26) | 1.51 (0.93), 3.31 (1.90), 2.80 (1.33) |
  | 2 m off, in the sun | 2.51 (1.48), 5.87 (3.25), 5.91 (3.06) | 1.38 (0.79), 3.29 (1.80), 3.23 (1.65) |
  | The portrait by a lamp, which the maps leave unshadowed | 1.48 (0.63), 5.90 (3.35), 5.67 (3.12) | 0.87 (0.37), 3.32 (1.90), 3.17 (1.74) |
  | Her hair close, by a lamp | 2.24 (1.12), 15.13 (10.47), 15.26 (10.61) | 1.18 (0.59), 8.15 (5.72), 8.12 (5.69) |
  | `kit`, nothing cut out | -, 0.76, 0.77 | -, 0.45, 0.45 |

  The tables above have what it came to since.
- A deforming cut-out through its refits is tested with micromaps only on a device that has them (run on the 5070 Ti), as the gate's
  lavapipe has none; and a draw partly cut out by a unit test, no scene having one.
- By a lamp and close up, hair's highlights are more broken up than in the sun.
- The strands' fade by distance is fitted to her hair alone (`kFringeFades`, `kFringeEnds`): to be looked at with the next
  character's. At 9 m under MSAA a few single dark pixels show at her hairline, fewer than dithered.
- Mist behind hair, of an emitter that reaches about it, veils its loose strands as if it were before them.
- Fair hair was tried as her own with its colour raised, and as the generated tuft's, not as an authored fair groom.
- Hair's ray that only what is whole stops, before the one through the cards and not after, gives the same picture and is
  slower by lamps: not taken.
- The close map is drawn for a figure somewhat past its end too, since nearness goes by doubled bounds: Betty 2 m off
  has it drawn and unread.
- What is traced in a mirror takes neither the hair's depth nor the light between strands.

## Its cost

With nothing else running. The first three scenes have nothing cut out, and are to be compared with the commit before; the
last with `--no-ray-shadows --no-ray-reflections --no-ray-occlusion`:

```bash
cmake --preset clang-release && cmake --build --preset clang-release
scenes=build/clang-release/source/test/content/scene
for gpu in 5060 5070; do for scene in orbit kit traced cutouts; do
    echo "== $gpu $scene"
    build/clang-release/source/test/render_test --offscreen --gpu $gpu --window 1920x1080 --scene $scenes/$scene.yaml \
        --ray-shadows --ray-reflections --ambient-occlusion --ray-occlusion --benchmark 300
done; done
# Betty's hair, from her base's content and the scenes beside the pictures (build/captures-cutouts), not in the repository
for gpu in 5060 5070; do for scene in close sun lamp; do for rays in ray no-ray; do
    echo "== $gpu $scene $rays"
    build/clang-release/source/test/render_test --offscreen --gpu $gpu --window 1920x1080 \
        --content build/betty/base/work/content --scene build/captures-cutouts/betty-$scene.yaml \
        --$rays-shadows --$rays-reflections --ambient-occlusion --$rays-occlusion --benchmark 300
done; done; done
```
