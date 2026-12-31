---
title: 'Cloth: layers, wind and two levels'
description: 'An outfit, the wind, and what breaks cloth'
date: '2026-12-30'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies:
        - p0-ft-j204b-garments-brought-in-by-blender
    references:
        - p0-ep-j204-cloth-on-characters
---

The rest of cloth on characters: two layers of an outfit, the wind, a level for those far off, and what breaks cloth.

<!--more-->

## What is built

**The coat no longer goes through its wearer** (2026-12-31, the user's finding). It is kept out by its triangles, by rods of the body's own shape, and hands go over it; its levels of detail are judged
bent. How, and how much of the body was outside it at each step, is in [Clothes](../../../characters.md#clothes). What is left of it:

- The fine coat went from 0.75 to 1.3 ms a frame of one core, measured beside other work. The clean time of each step is owed.
- A sleeve that is not sewn on, as the test content's are not, gapes at the shoulder of someone seated.

**A sharp turn no longer leaves dark smudges on the skirt** (2026-12-31): it crumpled at every vertex, and [folds are held by their edges](../../../characters.md#clothes) now. The feet have rods, as a hem comes
down on them when he sits. What is left of it:

- There is a small frill at the crease of the hip of someone seated. The figure of boxes is rougher there, and is left so: the measure is a body of a human shape (the user, 2026-12-31).

**Wool, canvas, leather and silk fold as their kinds do** (2026-12-31): the user found wool as stiff as leather, which it was, since the number for a fold did far more once folds were held by their edges. Each is
[set beside Blender's](../../../characters.md#clothes), and a rod fitted to a thigh goes on over the square of the hip, through which 9 mm of the round one stood. What is left of it:

- Wool is stiffer than Blender's standing, as softer is dented by a sharp turn. Seated, its front edge hangs within 3.3 mm of a smooth curve below the hip, where the stiffer wool's was within 1.2 and the crumpled one's 7.4.
- In a sharp turn a shin shows up to 5 mm through silk for a few frames, and a forearm is up to 1.8 cm in it.
- Wool 0.55 on the box figure lets its thigh's corner 1.9 mm into the lap, going from standing to sitting in one frame.

**Wind** (2026-12-31) from the scene's fields, as [the guide has it](../../../characters.md#clothes). An arm no longer lets cloth through, so the hand that was up to 4.7 cm in the skirt in a sharp turn is not in wool, canvas or leather.
What is left of it:

- Silk goes over an arm in a wind of 8 m/s, up to 5.5 cm of it, and there an edge is pulled to three times its length.

**What breaks cloth** (2026-12-31): a hop, a teleport, a snap turn, a stall, a slow frame, a pause and a clip that starts elsewhere were each tried on both round bodies, and none breaks a coat now; [how](../../../characters.md#clothes).
What is left of it: a cut to someone who has only just sat, or is made seated, shows the skirt fall for 1 to 2 s, and to dress a fine coat seated takes 13 ms, not the 8 aimed at, measured beside other work.

**Two levels** (2026-12-31), stepped close up and as the skin has them far off, [by the wearer's size in the view](../../../characters.md#clothes), and off by `render.clothes`. Seen on lavapipe, a camera going from 40 m to 5 and cutting to
someone seated 60 m further: no step, and the coat in the cut's first frame is where it stays. What each level costs is [J204d](p0-ft-j204d-cloth-what-it-costs.md)'s.

**The lining beside a path tracer** (2026-12-31): one frozen frame in the sun, the same light in Blender's Cycles. What is lit agrees within 7 %. The lining has 0.34 to 0.57 of the light it should, and so have the trousers
and the shin in shade, so it is nothing of the lining's. It is mostly light the sun throws back off the floor and the cloth, which outdoors nothing gives. A probe volume of 40 cm about him brings the open parts to 0.7 to 0.95,
and the inside of the coat only to 0.5 to 0.7, and puts half too much on the trousers in its gap: its probes stand too far apart for a coat. The sun's bounce outdoors is the renderer's to have, and not cloth's: [J217](../rendering/p4-ft-j217-shade-outdoors-with-the-suns-bounce.md). The step in the shadow under his arm is the
true outline of a hand below an open cuff, on cloth the sun grazes; Cycles has the same.

## What remains

- **Two layers of one outfit** do not pass through one another where it shows.
- **Two cloths in one garment,** as a stiff collar on a soft cloak, cannot be said yet: a mesh's mark names one cloth. Two meshes can, the collar held by the bones where it meets the cloak. A cloak
  of that kind, with wide sleeves and a red lining, is to be a test garment later.

**Done when** each of those is seen and tested, a teleport leaves the coat still, and a run with no garment is the same to the byte.
