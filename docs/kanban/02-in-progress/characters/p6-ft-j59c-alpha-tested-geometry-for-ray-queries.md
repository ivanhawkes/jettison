---
title: 'Alpha-tested geometry for ray queries'
description: 'Non-opaque geometry for J44''s shadow rays'
date: '2026-12-03'
author: Ivan Hawkes
params:
    completionDate: null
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

Touches [J44](../../03-done/geometry-and-ray-tracing/p6-ft-j44-ray-traced-sun-shadows.md)'s shadow rays.

## Where it stands, 2026-12-25

On the branch `j59c-alpha-tested-rays`, not to be merged yet. Rays look into what is cut out, but hair in the sun is
not finished, and the documents and reference views still describe the fallback.

**What a ray did before.** Nothing: one alpha-tested model within 2 km gave the whole frame back, the sun to the
cascades, the local lights to no shadow at all, ambient occlusion to the screen's samples and the reflections to
the environment's cube. Let loose without that, all four met whole cards, since every ray was forced opaque: a grille's and
the hair's shadows solid slabs, and both solid in a mirror.

**Built:**

- A geometry whose material is alpha-tested is built without the opaque flag, a structure of its own beside the
  same model's whole one. The rest stay opaque, and never come to the query's loop.
- `rays.glsl` (`TraceRay`, `CutOutStops`): what is cut out stops a ray where its alpha is there, for the sun, the local
  lights, ambient occlusion, reflections, the rays view and the ray check. Deformed cards by their own vertices, and both sides.
  `ray_scene.glsl` is folded into it, and the frame's fallback is gone from `Renderer::ChooseRays`.
- The render suite's hole, edge, both facings, whole and cut out of one model, cutoff, soft coverage, deformed, and 64 and 65 holes.
- `scene/cutouts.yaml` and the grille's material and texture, not yet a reference view.

**Best guesses, for [decisions](../../../decisions.md#rendering) when it is done:**

- Ambient occlusion tests the cut-out: nothing holds a card's average coverage, and a coarser level is near it.
- The level is the one whose texels are as broad as a pixel where the ray starts, and broader with the way it goes but for a
  shadow's, never finer than what is loaded or faded in. The cutoff is a cascade's texel's: half, or a fifth of soft coverage without
  its dither.
- A ray looks into 64 cut-out triangles; the next stops it, whatever its alpha.
- A texture not loaded draws, and is traced, as its slot's fallback; a material not ready as its model's own.

**Checked:** the `render` suite; `hair-cards`, `kit-sun-rays`, `lamps-rays`, `traced-occlusion-rays`, `canopy-rays`,
`rays-mirror`, `interior-polished-rays` and `effects-sun-rays` the same to the byte. Of the other shaders' SPIR-V only
the ray programs' and the two masked depth programs' changed.

**Remains, the first the next step:**

1. Hair's depth by a ray in `SunDepthPastCasters`, which returns "unknown" there, so that hair behind hair is lit as through one
   fibre, brighter than by the close map. A ray back from the sun's side finds the outermost caster; only for hair already shadowed.
2. The orange fringe along Betty's hairline in `build/captures-cutouts/hair-sun-wip.png`: likely skin's second, spread ray passing
   between strands. Not looked into.
3. `HitVertices` holds a triangle to its geometry's count, since lavapipe (Mesa 26.2.5) crashed without it, in the rays view and ambient
   occlusion. That it fetches for lanes out of the loop is inferred: no pixel shown had a bad index. Check on a GPU that nothing is hidden by it.
4. The other ray views compared; `hair-cards-sun-rays`, `hair-cards-occlusion-rays` and a `cutouts` view looked at and recorded.
5. The documents: rendering (its "Rays through cut-outs" section, which the scene names, and the fallback's four mentions), rendering-effects, dense
   geometry, characters, decisions.
6. Pictures and live commands of hair in the sun, hair by a lamp and the grille for the owner; rebase over feature-base.
7. The cost, with nothing else running. The first three scenes have nothing cut out, and are to be compared with the commit before; the last with `--no-ray-shadows --no-ray-reflections --no-ray-occlusion`:

```bash
cmake --preset clang-release && cmake --build --preset clang-release
scenes=build/clang-release/source/test/content/scene
for gpu in 5060 5070; do for scene in orbit kit traced cutouts; do
    echo "== $gpu $scene"
    build/clang-release/source/test/render_test --offscreen --gpu $gpu --window 1920x1080 --scene $scenes/$scene.yaml \
        --ray-shadows --ray-reflections --ambient-occlusion --ray-occlusion --benchmark 300
done; done
```
