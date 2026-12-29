---
title: 'More than one view'
description: 'Screens, previews and split screen'
date: '2026-12-27'
author: Ivan Hawkes
params:
    completionDate: '2026-12-29'
    due: null
    dependencies: null
    references: null
---

The world drawn from a second camera: onto a screen in the scene, into a panel, or beside the first.

<!--more-->

## What was found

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

## What was built

- `ViewState` holds what is a view's.
- A second view onto a screen: `Scene::ScreenCameraComponent` on a camera, the console's `camera` command, and
  the rules in [views](../../../rendering.md#views). `ViewTests.cpp` has it drawn at its rate, only while seen, cut, taken
  away with its camera or its screen in the middle, showing itself, and shadowed far from the window's camera by rays and by
  maps; and the window's picture the same to the byte beside it.
- The window in halves: `Scene::HalfCameraComponent` on a second camera, and the ground sample's `players 2`, which
  gives each player's vehicle a chase camera and a half. Tests hold each half to the same camera's picture alone in a window of
  half the width, and the window whole again after. Resized under Xvfb twice, to an odd width too, with nothing for the
  validation layer to say.
- In a panel: `<img src="screen:<name>"/>` in a document over the frame, `UiSystem::NameScreen`, and `camera - <name>` on the
  console ([a view in a document](../../../ui.md#a-view-in-a-document)). Tests in `ViewTests.cpp` and `ScreenTests.cpp`: drawn while the panel is, the colours the
  window would show, nothing once its screen is gone, and laid out again for one of another size. The reference view `panel`.
- The lounge has a screen by its door, and the corridor a camera for it.
- Twenty-five views are the same to the byte on the 5070 Ti after each step, ray-traced ones among them.

What was settled, and why, is in the [decisions](../../../decisions.md#rendering).

## Left out

- **Timings on a quiet machine.** Those there are were taken beside other work.
- Two gamepads were not tried on it by hand.
- A second view has no lines, and a recorded picture's averaged samples are the left half's alone.
- The lounge's screen is dark until the console, or a game, shows a camera on it: a scene file does not say so.

## Exit criterion, met

- **A screen in the lounge shows the corridor,** a figure turns in a panel (`scene/item.yaml`, `ui/item.rml`), and two views fill halves of the
  window in the ground sample: looked at in a film.
- **One view alone costs what it did,** within what a run differs from the next, and [a second's cost](../../../rendering.md#views) is measured on both cards, roughly.

**Feature docs:** [views](../../../rendering.md#views), [a view in a document](../../../ui.md#a-view-in-a-document).
