---
title: 'Cloth: layers, wind and two levels'
description: 'An outfit, the wind, and what breaks cloth'
date: '2026-12-30'
author: Ivan Hawkes
params:
    completionDate: '2026-12-31'
    due: null
    dependencies:
        - p0-ft-j204b-garments-brought-in-by-blender
    references:
        - p0-ep-j204-cloth-on-characters
---

The rest of cloth on characters: folds of their own for four cloths, the wind, a level for those far off, and what breaks cloth.

<!--more-->

## What was built

How each works, with its figures, is in [Clothes](../../../characters.md#clothes).

- **The coat no longer goes through its wearer** (the user's finding). It is kept out by its triangles, by rods of the body's own shape, feet included, and arms go over it. Its levels of detail are judged bent.
- **Folds are held by their edges,** where a sharp turn had crumpled the skirt at every vertex and left dark smudges on it.
- **Wool, canvas, leather and silk** fold as their own kinds do, set beside Blender's. The user had found the wool as stiff as leather.
- **Wind** from the scene's fields, and none from a cabin's own way: a room carries the air in it.
- **What breaks cloth:** a hop, a teleport, a snap turn, a stall, a slow frame, a pause and a clip that starts elsewhere each leave a coat hanging.
- **Two levels,** stepped close up and as the skin has them far off, by the wearer's size in the view, with half a second between. The player's setting `render.clothes` turns the stepping off.

## What was decided

In [decisions](../../../decisions.md): one kind of rod, arms over a coat, the air by triangle, fields and not the plants' breeze, a room's air, folds by their edges, levels by size in the view. And by the user:

- The measure is a body of a human shape, so the figure of boxes is left rougher where it sits.
- The coats are closed (2026-12-31): good enough for a strong wind, and to be looked at again when artists have said what is wrong with them. Two layers of an outfit, which this card had, went to [J218](../../01-to-do/characters/p8-ft-j218-clothes-what-was-left-for-later.md) with the rest.

## What was measured

All of it beside other work, so times are rough. The clean ones are [J204d](../../01-to-do/characters/p0-ft-j204d-cloth-what-it-costs.md)'s.

- The fine coat went from 0.75 to 1.3 ms a frame of one core. A wind adds about 0.4 ms. To dress one seated takes 13 ms, where 8 was aimed at.
- A snap turn had put a leg 10 cm through and pulled an edge to 25 times its length: now 0, and as long as standing still. A stall of 0.4 s at a run had thrown the hem 49 cm: now 6.
- Standing, wool is stiffer than Blender's, as softer is dented by a sharp turn. Seated, its front edge is within 3.3 mm of a smooth curve.
- **The lining beside a path tracer:** what is lit agrees within 7 %, and shade has 0.34 to 0.57 of its light, on the lining as on the trousers. It is the sun's bounce, and the renderer's: [J217](../../01-to-do/rendering/p4-ft-j217-shade-outdoors-with-the-suns-bounce.md).
  The step in the shadow under his arm is the true outline of a hand below an open cuff; Cycles has the same.

## What is known and left

- A sleeve that is not sewn on, as the test content's are not, gapes at the shoulder of someone seated, and there is a small frill at the crease of the hip.
- Going from standing to sitting in one frame, the box figure's thigh is 1.9 mm into the lap.
- A cut to someone who has only just sat shows the skirt fall for 1 to 2 s.

**Done,** but for two layers, which the user put off: the wind, the four cloths and the levels were filmed, the breaks measured in a harness, and all of them have tests in the `animation` and `scene` suites; a teleport leaves the coat as still as if there had been none; and someone with no garment has nothing
of it and is not stepped (`scene`). A whole run with no garment was not compared byte by byte; the reference views of particles that were looked at did not change.
