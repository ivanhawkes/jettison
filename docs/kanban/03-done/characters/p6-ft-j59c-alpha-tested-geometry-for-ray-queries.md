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
| Skin | Two through the cards. The sun's one lifted ray is not traced then |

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

The pictures are the same to the pixel on that card in `kit`, `interior-polished`, `traced`, `reflections` and `canopy`,
and in Betty's five differ in 0 to 107 pixels of two million, nearly all by one step of 255.

**Exit criterion, met:** the hair cards' and the grille's shadows by rays have their cut-outs (`cutouts`,
`hair-cards-sun-rays`), and the render suite's rays pass a hole and stop at its edge, from both faces.

**Views.** Of the 30 that trace or are beside one, those with nothing cut out are the same to the pixel. `hair-cards-sun-rays` was a copy of
the cascades': the shadow on the floor is now of strands rather than a blur, reaches their tips, and strands standing in
others' shadow are dark. `hair-cards-occlusion-rays` was a copy of the samples': it has no streaks on the floor, and
the tuft's foot is lighter, as a strand hides only what it covers. `eye-sun-rays`, `eye-window` and
`eye-window-rays`, skin a few centimetres off, have the lid's shadow on the eye soft-edged by the close map, as `eye` does.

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

  Lamps close to hair are far too dear yet.
- By a lamp and close up, the skin's shadows under strands show grain, and hair's highlights are more broken up than in the
  sun.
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
