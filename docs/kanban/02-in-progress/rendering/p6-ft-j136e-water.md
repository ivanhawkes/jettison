---
title: 'Water'
description: 'Waves, shores and what is seen below'
date: '2026-12-27'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies:
        - p0-ft-j136a-terrain
    references:
        - p6-ep-j136-ground-plants-and-water
        - p4-ep-j134-fog-and-light-shafts
---

Lakes, rivers and seas: a surface with waves, a shore, and what is seen through it.

<!--more-->

## What was built

**A lake seen from above, the everyday level** (2026-12-30): waves in the normal, a soft shore, what it mirrors by the cube or by rays, and its bed bent and coloured by depth. How it works is in
[rendering](../../../rendering.md#water), and its scene is `scene/lake.yaml`. Drawn on lavapipe and on the RTX 5070 Ti, by rays and without, hazed and through a lens, with nothing from the validation layer.

**Two levels, and a mirror with no dots** (2026-12-31): everyday the rays are traced for one pixel in four, at its best for each (`--fine-water`), and what is mirrored is blurred by the waves too fine to mirror by. What it is and
costs is in [rendering](../../../rendering.md#water).

**Waves with no pattern** (2026-12-31): 384 at random, summed into three tiles once a frame, in place of 14 that crossed in diamonds, which the user saw at both levels
([how it works](../../../rendering.md#water)). Looking down, the strongest narrow peak in the picture's spectrum stands 28 times over its surroundings where it stood 1909.

**On real ground** (2026-12-31): the ground sample's dip as [a lake](../../../sample-game.md#the-lake), its shore on sloping grass, dirt and gravel with plants and boulders in it, wet at the edge by a decal.

**Ripples to tune by eye** (2026-12-31): strength and spacing, in the material and live by `render.ripples` or two sliders, and a breeze that ruffles the water in patches ([how](../../../rendering.md#water)). The user chose strength 1.5
and spacing 2, now the ground sample's; its breeze is 0.3, as the 0.6 they saw looked like mist. The lozenges they had seen again at a low sun are 5% weaker by our number, taken on water alone, 0.176 for 0.185. If they are seen again,
spacing 1.5 is the one to try: 0.164 (`waves` 2.4 for 3.2 in `lake.material.yaml`).

**Far water as bright as it is** (2026-12-31): it mirrors by the plain Fresnel term, the user's choice from films: "after is better than before". The shimmer grew with it, should it come up again: at a low sun, away from the sun's path, water in
the ground sample is 30 to 39% brighter and a pixel changes 35 to 54% more from frame to frame, 2 to 11% more for its brightness; at noon 19 to 27% and 21 to 48%. The lozenges' number went from 0.176 back to 0.187. Calmer ripples far off were
not asked for.

**A swell** (2027-01-01): long waves that lift the water, with crests that hide what is behind them, off unless a material asks and tuned by `render.swell` or two sliders ([how it works and what it costs](../../../rendering.md#water)). The user approved it from films and chose
0.4 m for the test lake. Tested: its height, slope and turn; that its rings join and are drawn from the furthest in; what is drawn and how it moves, against the waves' own sum; and four frames after each of three cuts, with a swell and without.

**A softer bed, seen low by the shore** (2027-01-01): with the eye under a metre up, flat water had shown the bed as far as a hard line, past which there was only dark water, a strip of dry sand along the edge, and posts cut in bands. The search
gave up where the nearer bed hides the place on the screen; now it looks on from both sides there ([how](../../../rendering.md#water)), as it did under a swell already. The line, the strip and a dark band seen from standing height are gone. Against the
bench's own slope, low by the shore, the depth is within 15% over 92% of the water where it was over 72%; it had mostly been too deep, so the shallows are paler. Along the shore a pixel changes unevenly by 5 to 8% less, and 16 to 46% fewer flash, at a low
sun and at noon. It costs 0.03 ms more from the shore on the RTX 5060 Ti and nothing looking down. The user chose it from the film.

**Water as a haze to a camera in it** (2027-01-01), the first step of the view from below ([how](../../../rendering.md#under-water)): all that is seen through it goes darker and bluer by how far off and how deep it is, up to where the way leaves the
water. Tested: the closed form against sums; that a wall, a board, a pane and the sky are seen through it and through the haze over it; when a camera is in it, by a swell's crests and troughs too; and the first four frames after a cut into the
water and out of it.

**The surface from beneath** (2027-01-01), the second step ([how](../../../rendering.md#under-water)): a bright window overhead with the world above in it, and past its edge what is below, mirrored, by one ray a pixel. Tested: where the window ends, how bright it is and what is mirrored, on still
water, everyday, at its best and without rays; that no wave leaves a line where its edge was; that it is whole from under a crest; and where the haze lies past a lake's edge and behind a glass. Each fails without what it tests. Found on the way and mended:

- **The rings and dots** in the window were temporal anti-aliasing's: it holds a thing thinner than a pixel for eight frames, and held each wave's edge where it had been. Water keeps four frames, and now nothing on it is held ([how](../../../rendering-effects.md#temporal-anti-aliasing)). From above it is the same mend, and hardly seen.
- **White water** in a scene with no sun, and **speckle** over all of the surface from an eye under a crest.

## The view from below, and its mark

The mark was 0.25 ms on the RTX 5060 Ti at 1440p for haze and surface together, and is now 0.65 (the user's, 2027-01-01: "rays are good"). It takes 0.41 looking level and 0.60 looking up on quiet cards (2027-01-01, [the table](../../../rendering.md#under-water)), from 0.49 and 0.76 for the same picture taken with other work beside it. What was saved: the haze is not laid where the surface is drawn over it, 0.04 and 0.09; and a
way that stays in the water no longer looks up the sky, 0.03 and 0.04.

What is left is the rays, 0.20 and 0.29, and the surface, 0.13 and 0.29, of which the waves take 0.06 and 0.11 and a plain sheet 0.04 and 0.07. So what could still be had costs something that is seen. The user was shown these and kept the first:

| Everyday | Level | Up | What is lost |
| --- | --- | --- | --- |
| A ray for one pixel in four, as it is | 0.41 | 0.61 | Nothing beside a ray a pixel but a little sharpness in the far mirrored posts |
| Mirrored from the screen, a trial | about 0.33 | about 0.36 | The mirror goes dark towards the frame's sides and by the far edge; looking up, mirrored posts break off and the banks past the frame are gone |
| No rays, as a card without them has it | 0.23 | 0.34 | No mirrored bed or posts: a dark ceiling, and posts that end at it |

At its best, a ray a pixel, it is 0.73 and 1.13. Everyday's rays there too would save 0.32 and 0.52 for next to nothing seen. The pictures were left in `build/show/2027-01-01-water-from-below`.

## The budget

At 1440p on the RTX 5060 Ti, with water over the whole view: 0.5 ms for the everyday level and 1.5 ms for the full one; and from the shore, 0.6 and 1.2. **Neither level meets them:** 1.07 and 1.70 over the whole view, and 0.77 and
1.44 from the shore (2026-12-31, with the ripples). So from the shore everyday is over by 0.17 and the full one by 0.24.

Since then the tent that everyday's rays are averaged by is taken at half size, across and then down, and not at each pixel: on the RTX 5070 Ti 0.037 ms less from the shore, of 0.404, and 0.077 looking down, of 0.560, for the same picture.
What is left of everyday's there: the mirror's ray 0.10, two of the waves' three tiles 0.073, the sun's ray 0.02, and the breeze and the search for the bed next to nothing. The rest could come only from fewer rays. Reading the waves once in
the traced pass would save 0.007, and light lamps' glitter by coarser waves, so it was left.

On the RTX 5060 Ti with that (2026-12-31): everyday 0.68 from the shore and 0.91 looking down; the full one as it was, 1.43 and 1.71. So from the shore everyday is still over, by 0.08.

## What remains

- **At its best, a grain** under the far bank, plainest at a low sun: one ray a pixel for the waves too fine to draw, averaged over two by two. Everyday's is gone. Reading everyday's mean where many waves are lost was tried
  (2026-12-31) and left: everyday's rays are then traced besides, for 0.19 ms more from the shore on the RTX 5070 Ti and 0.23 looking down.
- **The farthest row** mirrors 11% too much by the plain Fresnel term, against 32 rays a pixel, where the shore's view is 1% out in all (2026-12-31, by the waves as they were before the ripples).
- **What the swell does not do:** steepen, break or run up a shore; wet the ground it reaches, where the decal lies still. And low by the shore, with 1.5 m of it, the bed seen through a wave has patches with ragged edges that flit, for the bed is found on the screen; at 0.5 m
  they are mild.
- **A river's flow.**
- **The view into the water by a ray,** at its best. Now what is seen there is found by the depth on the screen, which has no bed where something nearer hides it and none past the frame's edge. What that leaves: thin streaks in the middle
  distance, and ragged edges on stones, posts and shadows under water.
- **Seen from close to the surface** the edges of what is bent leave fine lines for a few frames, since temporal anti-aliasing does not know how they moved.
- **A lake in pieces,** or bounds closer than a ball: beside one, with none in view, its passes still take 0.06 ms, most of it the waves' tiles.
- **The shore:** foam. The wet ground is a decal the game lays, not the water's own. Its edge goes in steps where the bank is a low slope: flat water cuts the ground's triangles, a metre a square in the ground sample. It would be mended by water that thins
  and fades out over its last centimetres of depth, or by heights at half a metre.
- **In what else sees it:** no ray hits the water, so a mirror shows the bed without it.
- **Where the bed is not on the screen,** weed on it shows what plain ground hid (found by J222, 2027-01-01): below the frame's edge the picture's last row is drawn out in upright stripes, which the ripples bend to marbling, and behind a near rock the weed ends in a straight upright edge ([J222](../../03-done/rendering/p2-ft-j222-plants-by-the-water.md)).
- **From below:**
  1. **The waterline** across the lens as the eye goes in; until then the picture changes at once. For some half a second in a slow dive, while the eye is within centimetres of the surface, the near plane cuts it: the sky shows in a band along the top, and for a frame dry sand along the
     bottom. And from under a crest, with the eye over the water's own level, what stands between that level and the crest shows without haze, as a bright piece of a post.
  2. **The sun's moving pattern** on the bed.
  3. **Without rays** a post ends at the surface and the mirror is dark. The trial above, from the screen, would mend most of that looking level.
- **Dry places lower than a lake.** What is under a lake's box is dry; a cellar, a tunnel or a boat's hold inside the box and under its level is not. The terrain's relief is no help: its squares are 16 m. The mesh's own triangles would say it, but a model's are freed once
  they are on the GPU. A box that says "no water here" would do for all three, and could cut the surface too.
- **Nothing shades the light in the water,** so a lake in a cave glows; the grid of [light shafts](../../../rendering.md#light-shafts) would mend that, with beams, at its own cost.
- **Floating** is the simulation's, which is the same on every machine: it needs waves worked out there, not read back
  from the GPU. [Scope](../../../scope.md#physics) has water and wind out as forces, and the game that floats a boat
  settles that.

**Done when** the first game's water is drawn within its budget, and seen from above, from below and across the line
between.
