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
  lights, ambient occlusion, reflections, the rays view and the ray check. `ray_scene.glsl` is folded into it, and the
  frame's fallback is gone from `Renderer::ChooseRays`.
- Hair's depth by a ray (`HairDepth`), for the sun and local lights.
- Skin under strands (`LitBetweenStrands`), for the sun and local lights.
- `scene/cutouts.yaml`, the grille's material and texture, and the `cutouts` view.

**The rays it adds to a pixel,** all of them only where the pixel's shadow ray was stopped by something cut out, for the
sun and for each local light traced:

| Receiver | Adds |
| :--- | :--- |
| Hair | One that only what is whole stops, which has no loop; and, where it passes, one of 10 cm through the cards |
| Skin | The first of those; and, where it passes, four through the cards. The sun's one lifted ray is not traced then |

**The orange along the hairline** was skin's second ray, and not between strands as this card guessed: with it off, the
shadows were black. It starts 7 mm off the skin for Betty, over hair that lies closer, so it was not stopped and
gave each strand's shadow all of its red.

**Hair brighter than by the close map** was two things. What scatters through one fibre was lit however deep, plain
only with the sun behind her; and a ray as fine as a close-up's pixel passed between strands that stop the light together,
which was the sixth of the brightness left. In linear light over Betty's crown, red, close up: 12.3 thousandths by the
map, 14.6 by rays before, 11.6 now.

**The bound on a hit's triangle** (`HitVertices`), without which lavapipe (Mesa 26.2.5) crashed, hides nothing: on the
RTX 5070 Ti and the 5060 Ti a build that marks each pixel whose rays met a triangle past its geometry's count marked none,
in the `cutouts` scene lit, its rays and occlusion views, and Betty close up; the same mark at half the count was in
a tenth to a quarter of the pixels.

**Exit criterion, met:** the hair cards' and the grille's shadows by rays have their cut-outs (`cutouts`,
`hair-cards-sun-rays`), and the render suite's rays pass a hole and stop at its edge, from both faces.

**Views.** Of the 30 that trace or are beside one, those with nothing cut out are the same to the pixel. `hair-cards-sun-rays` was a copy of
the cascades': the shadow on the floor is now of strands rather than a blur, reaches their tips, and strands standing in
others' shadow are dark. `hair-cards-occlusion-rays` was a copy of the samples': it has no streaks on the floor, and
the tuft's foot is lighter, as a strand hides only what it covers.

**Left open:**

- Its cost with the rays above is not measured. Measured before them (Release, 1920 × 1080, Betty 0.32 m off, the whole frame):
  5060 Ti 3.00 ms by the maps, 4.51 with the sun by rays, 8.78 with everything, of which ambient occlusion 4.5; 5070 Ti
  1.60, 2.47 and 4.87.
- Close up, the skin's shadows under strands show grain, and hair's highlights are more broken up than by the map.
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
