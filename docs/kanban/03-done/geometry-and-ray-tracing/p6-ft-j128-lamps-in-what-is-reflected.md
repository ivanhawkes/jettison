---
title: 'Lamps in what is reflected'
description: 'The local lights at a reflection''s hit'
date: '2026-12-24'
author: Ivan Hawkes
params:
    completionDate: '2026-12-25'
    due: null
    dependencies: null
    references:
        - p6-ft-j47-sharp-ray-traced-reflections
---

A mirror in a room lit by lamps shows the room nearly black, as a reflection's hit is lit by the sun, the environment and its
own glow alone.

<!--more-->

Left out by [J47](p6-ft-j47-sharp-ray-traced-reflections.md), whose pictures of an
interior show it: the lists of local lights are of what the view sees, and what is reflected is often behind the camera.

- Add the two or three lights that matter most at the hit, chosen from the frame's lights by their strength there, with
  no shadow ray, or one for the strongest if the budget has room for it.
- The choice must not jump as the camera moves: a light fades in and out of it.
- Measured with J47's budget of 1.5 ms, which has not been measured yet.

**Done when** the polished interior's floor and globe show the room lit as it is seen directly, near enough to pass by eye,
a scene without local lights costs what it did, and the views without reflections are unchanged.

**Feature doc:** [dense geometry and ray tracing](../../../dense-geometry-and-ray-tracing.md).

## As built

Built 2026-12-25, [reflections by rays](../../../rendering.md#reflections-by-rays):

- `HitLocalLighting` (`reflections.glsl`): a hit is lit by `LocalLighting` and `ShadowedLocalLighting`, a directly
  seen surface's own functions, in the `_rays` variants of `mesh`, `mesh_triplanar` and `glass`. What a ray leaves
  is one struct now, `RaySurface`, so the hit's stands in for the pixel's while its rays are traced.
- The light list has, after the view's lights, every light whose reach comes within 2 km of the camera, where the path
  is on (`Renderer::WriteLights`); `effects.w` of the frame's constants counts them. The clusters, their check and
  `FrameStats::listedLights` are of the view's alone, as before.
- The bench `interior-polished`: a corridor with a polished floor and a mirror ball, a lamp, a lamp behind the camera
  whose reach is outside the view, and a spot that casts over a crate. The render suite has a lamp outside the view,
  as bright in the mirror as a like one seen directly, a spot turned to and from what it lights, and a shadow.

**Settled** ([decisions](../../../decisions.md#rendering)):

- **How they are found:** the whole list is walked. Our fullest scene, `orbit`, has 128 lights, and 382 with the
  light-budget script's. A walk costs a hit a distance test a light, so 1920 x 1080 all of mirror and 128 lights
  is some 265 million a frame; a grid over the world costs a build each frame and a lookup, and is worth it only at many
  hundreds.
- **How many are lit:** all that reach the hit, not the strongest two or three. So nothing needs fading in and out of
  a choice: a light fades by its own falloff, to nothing at its range and its cone's edge. The strongest three would
  cost the same walk, and fading them against the fourth would darken a hit under a row of like lamps.
- **Shadows:** of the lights that cast, the nearest four by a ray each, as on the surface itself, or the mirror would
  show other shadows than the room has. Only a light with `castsShadows` costs any.
- **Order:** the hits' lights include the view's again, in the registry's order, so of two as near the same is taken
  whichever way the camera turns.
- **Counted once:** the cube holds the sky and the bodies, no lamp, and the ray's answer takes the cube's place.

**Left as it was:** a mirror seen in a mirror has the cube, so the floor is black in the ball and the ball in the floor
where the room has no sky. A light that does not cast shines through walls in the mirror as it does in the room. Where
more than four that cast reach a point, a shadow can end along a line, and moves with the lamps, in the mirror
as on the surface (J45).

**What Manifest sees:** no call changes. Its polished surfaces show rooms lit by their lamps.

**Exit criterion as met**, but for the time:

- The polished interior's floor and ball show the room lit as it is seen directly, by eye, and in the render suite to
  6 of 255: `interior-polished-rays` and `interior-polished-ball-rays`.
- Without local lights a hit skips the walk. What the larger programs cost is not measured.
- Every program but the `_rays` ones compiles to the same SPIR-V as before. The 19 older views that ask for rays,
  and seven that do not, are to the byte what the gate drew before this. The rest are the gate's that merges it.
- 253 more lamps out of reach of everything seen leave the frame the same to the byte.
- Moving, on lavapipe at 960 x 540, the mean over the frame of eight frames' second difference, of 255: the camera
  turned a thousandth of a radian a frame, 0.49 against 0.44 without reflections; the lamp and the spot carried round,
  0.39 against 0.37. No light jumps in or out. What crawls is the edges in the mirror, the crate's in the floor most
  of all, which nothing smooths, as J47 found: they were there before, too dark to see in this room.
- **Open: the cost**, with [J47](p6-ft-j47-sharp-ray-traced-reflections.md)'s budget of 1.5 ms.

**To measure**, in Release with nothing else running, as the [benchmark](../../../build-and-gates.md#benchmark) says, and
as J47's card has its own: the `opaque` pass, by rays and not. The first scene is the lamps' cost, the second the
walk's, past 253 more lamps that light nothing seen; the same at 64c5e29f, before this, is what J47 cost there (copy the scene
into its tree).

```bash
cmake --preset clang-release && cmake --build --preset clang-release
scenes=build/clang-release/source/test/content/scene
python3 - $scenes <<'END'
import sys
folder = sys.argv[1]
text = open(f'{folder}/interior-polished.yaml').read()
lamps = ''.join(f'''  - id: far-{i}
    transform:
      translation: [{i % 16 * 20 + 40}, 0, {i // 16 * 20}]
    light: {{type: point, color: [1, 1, 1], intensity: 1, range: 10, active: true}}
''' for i in range(253))
open(f'{folder}/interior-polished-256.yaml', 'w').write(text + lamps)
END
for gpu in 5060 5070; do for scene in interior-polished interior-polished-256 interior lamps-all; do for by in --ray-reflections --no-ray-reflections; do
    echo "== $gpu $scene $by"
    build/clang-release/source/test/render_test --offscreen --gpu $gpu --window 1920x1080 --scene $scenes/$scene.yaml \
        --ray-shadows $by --benchmark 300
done; done; done
```
