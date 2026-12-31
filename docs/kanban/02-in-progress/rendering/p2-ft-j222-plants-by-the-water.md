---
title: 'Plants by the water'
description: 'Reeds, weed, dead ground, and a shore to bathe at'
date: '2027-01-01'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: null
    references:
        - p6-ep-j136-ground-plants-and-water
---

What grows in a lake, at its shore and round a poisoned pool, and what stays out of it.

<!--more-->

## What was built

How it works is in [terrain](../../../terrain.md#water), for artists in [painting ground](../../../painting-ground.md#plants-by-water), and why in [decisions](../../../decisions.md).

- **A terrain says where its water is:** bounds, a height and a kind, fresh, brackish, salt or barren. The game draws its lake from it.
- **A plant says what water it wants,** by depth, by how far from the shore and by kind. One that says nothing keeps to dry land.
- **Dead ground round barren water,** 4 m unless it says, for every plant; and laid of a material if it names one, so that it looks dead. It takes no image, unless the material is a tile's fifth.
- **Twelve kinds of plant a terrain** for eight, since the sample needed nine. A pixel of ground reads no more than before.
- **The ground sample:** its lake is there from the start (the user's), with reeds on the west and south shore and pale weed on its bed.

**Tested** by the cook's suite: each rule fails its test when it is taken out (depth, shore, kind, dry land's default, the bounds, the ring's reach in height); two lakes at two heights, low dry ground beside one, each kind against each, a barren pool nearer than a
fresh lake, a marsh cut by the ring, 0, the ground laid, the refusals and the warning.

**The user saw** the lake before and after, and the lake as a barren pool (`build/show/2027-01-01-plants-by-the-water`). They like the reeds, and do not mind that they stand before the lake in `lake-shore`.

## What is left

In the order to do it. All of it is the user's, of 2027-01-01, unless it says otherwise.

1. **The reference views are not recorded.** Three of the ground sample's sixteen move, and the user was to see them first: `ground-lake` by the plants, `ground-bridge` by the lake and its plants (it looks into the dip), `ground-truck` by a sum of 8, not looked into; the
   lake far off is the guess. They were run before the reeds' stems were crossed and the dead ground was laid. `ground-lake` no longer needs its `lake on`. The other thirteen were the same to the byte.
2. **Floating seed heads.** A stem was one flat ribbon, so edge on it was not there: no matter of a pixel's width. The reed's are now crossed (`seeded`, `scripts/make-plant-models.py`), which was not looked at yet. `long-grass-seeds` has the same fault, and mending it moves most
   of the ground's views.
3. **Weed darker and browner,** "olive rather than green", still told from the bed at the shore. It is `water-weed.material.yaml`, now [0.21, 0.30, 0.06]; the grass's own 0.105, 0.17, 0.038 could not be made out through the water. The water itself turns it to emerald.
4. **Sizes:** "all the weeds being the same height is distracting, need some plant size vairation". Reeds, weed, and long grass where it shows.
   - Three or so models of each, of different shapes: a short young tuft, a full one, a sparse tall one, and a bent or broken reed; blades shorter at a tuft's edge. A kind takes four models.
   - Many small and few tall, from about 0.45 to 1.5. `plant_place.comp` draws a size evenly between `scale`'s two: a skew would be one more word in a plant's file, and no more than that.
   - Reeds shorter at the marsh's dry edge and its deep one, and towards an opening. The engine does the opposite: a plant is up to 0.3 taller where half of its kind grows (`kPlantEdge`, `plants.glsl`). `vary` rolls the skyline already.
   - The weed's tops not all at one level near the surface.
   - What the models cost in memory and time on the RTX 5070 Ti.
5. **The ring round the lake:** "pretty obvious, especially from the high shots since the plants aren't all rendering at that distance". It is the decal `lake-edge.material.yaml`, near black at half cover, laid 20 cm of height either way by `DrawLake`, and even since the dip slopes 14 degrees all round.
   Wanted: wide on flat ground and narrow on steep, broken by noise, fading out on the dry side; the ground's own colour darkened and smoothed, less on turf than on earth and gravel; good from high up with no plants drawn. The idea: a mask for the decal
   made by `make-ground-paint.py` from the heights, as strong under the water as at its edge, so that it has no inner line.
6. **Reeds further off.** The far bank has none because none are painted there, and not for their distance, which is 90 m; a camera 50 m off sees 0.15 of them (`PlantsLeft`). What 150 m costs on the RTX 5070 Ti is to be measured. Placing goes by the area within reach and not by what grows there, so it would be 2.8 times the work.
7. **Ways into the water:** "there should be egress points into the water where maybe a sandy shoal is and people can bathe so there are no plants there". Two or three, 5 to 10 m wide, one easily reached from the start or the road. No reeds, no weed as far out as one would wade, grass thinning into sand, reeds
   thinning and shorter towards it. Sand is a material to make (`make-ground-materials.py`), going on under the water, darker where wet; say what it costs in memory. The weed grows on the material grass, so sand clears it with no rule. The hills' tile would have seven or eight of its eight materials, with the
   pool's. 14 degrees can be walked, but a shoal goes down more gently: that changes the heights, and may move the hills' navigation and pinned hashes. Check that a walker goes in and out. A line in the artists' guide.
8. **A pool of toxic sludge** in the ground sample from the start: "a filthy muck pool of toxic sludge", not "a lovely pristine looking lake". 15 to 25 m across in a dip of its own, off the road and out of the reference cameras; the lake stays clean.
   - Opaque within some tens of centimetres, yellow-green to brown, nearly still, a dull skin with scum in patches, a stained crust at its edge. The idea: a level mesh of the `mesh` program with images of its own, since it is not seen through, and a decal for the crust over both; so the water's shader is left alone.
   - Round it bare, cracked or ashen earth, of uneven reach, with some dead stalks. The ring is even now: noise on the distance in `WatersOf` (`source/tools/cook/Water.cpp`) would serve every pool. The stalks cannot be plants, which the ring kills; they would be placed as the lake's boulders are.
   - A line in the artists' guide. Glow and bubbles could come after.
9. **Pictures** in a new folder of `build/show`: the lake from above, along the bank from the side, the pool from high up, from its edge and with the lake if both can be seen, and an opening from the bank and from the water.

**Two faults seen in the pictures are the water's,** and on [its card](../../01-to-do/rendering/p6-ft-j136e-water.md). With the ripples off, the marbling in the weed from low over the water is upright stripes: the bed there is below the picture's edge, whose last row is drawn out. And the weed's straight edges over the near rock go
when the camera moves aside: the rock hides the bed from the search on the screen. The faint lines by the rock in the barren pool were not looked into.

[A tree that smothers what grows beneath it](../../01-to-do/rendering/p2-ft-j223c-plants-that-smother-others.md) can use the ring's falling off, and [biomes](../../01-to-do/rendering/p2-ft-j223a-biomes-on-the-ground.md) make the limit of kinds a tile's.

**Done when** what is left is built, and the user has approved the shore, the pool and a way into the water from pictures.
