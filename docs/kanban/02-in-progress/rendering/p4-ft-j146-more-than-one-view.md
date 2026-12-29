---
title: 'More than one view'
description: 'Screens, previews and split screen'
date: '2026-12-27'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: null
    references: null
---

The world drawn from a second camera: onto a screen in the scene, into a panel, or beside the first.

<!--more-->

## What exists

One active camera a scene, and one set of everything made for its view: the light clusters, the depth pyramid, the
histories, the exposure. A screen in the world shows [a document](../../../rendering.md#a-screen-in-the-world) or a
film.

**What is a view's, and what is shared** (read out of the renderer, 2026-12-29). A view's state is
`ViewState` ([views](../../../rendering.md#views)); what all share stays `Renderer`'s.

| A view's own | Why |
| --- | --- |
| Every target, the soft shadows' and the glossy reflections' histories, the last frame's depths, the pyramids | Its size, and what it keeps from frame to frame |
| Its draws, the still things and the plants chosen for it; their levels, fades and batches | From its camera, with a hysteresis of their own |
| The last frame's camera, transforms, bounds and deforms; the jitter; how much each light gave | What its history is followed by |
| The cluster grid and its lists, the lights, decals, bodies, outlines, instances, motions, the frame's constants | Positions from its camera |
| The exposure and its metering | What it sees |
| Its sets: the frame's, and the post passes' | They name the above |

| Shared | How a second view reads it |
| --- | --- |
| The scene's models, materials, textures and their streaming | A texture is wanted by the most any view asks |
| The deformed vertices | One deform pass, a draw's level the finest any view wants |
| The structures rays are traced against, the probes' volumes | In the first view's render space; another adds how far apart the two cameras are |
| The particles and their step; the order they are sorted in | Stepped once; each view sorts them before it draws them |
| The sun's shadow maps | Each view fits and draws its own cascades into the one image, one view after another |
| The environment, the leaves over each place | About the first view's camera |
| The passes' plans, the pipelines | A second view runs a plan of its own, of the same passes less the shared ones |

**The design.**

- A view that is not the first is recorded within the first's commands, once that has drawn its scene and before its
  output pass, with every memory access before it done and every one after it waiting. So the first's own plan, and its
  barriers, are what they were.
- What it shows is a picture, tonemapped by its own exposure: the image of a
  [screen](../../../rendering.md#a-screen-in-the-world). A material or a panel that shows it shows the last picture made,
  so a view of itself does not recurse.
- What it keeps goes by its own turns and not the frame's slot: one drawn every third frame still finds its last.

**Built.**

- `ViewState` holds what is a view's (step 2).
- A second view onto a screen (step 3): `Scene::ScreenCameraComponent` on a camera, the console's `camera` command, and
  the rules in [views](../../../rendering.md#views). `ViewTests.cpp` has it drawn at its rate, only while seen, cut, taken
  away with its camera or its screen in the middle, showing itself, and shadowed far from the window's camera by rays and by
  maps; and the window's picture the same to the byte beside it.
- The window in halves (step 4): `Scene::HalfCameraComponent` on a second camera, and the ground sample's `players 2`, which
  gives each player's vehicle a chase camera and a half. Tests hold each half to the same camera's picture alone in a window of
  half the width, and the window whole again after. Resized under Xvfb twice, to an odd width too, with nothing for the
  validation layer to say.
- Twenty-five views are the same to the byte on the 5070 Ti after each step, ray-traced ones among them.

## What remains

- **In a panel:** an item turning in one, by a screen the UI shows.
- **A lounge screen** in the two rooms' own scene, once its dressing is settled: it was tried on a copy.
- **Costs** on a quiet machine, on both cards.

**Done when** a screen in the lounge shows the corridor, a figure turns in a panel, two views fill halves of the
window, one view alone costs what it did, and a second's cost is measured.
