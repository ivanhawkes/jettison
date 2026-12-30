# How a wood is lit

An investigation of 2026-12-28, asked for by the user: the dense wood looks a little dark, is that a lack of bounced light, and what does its light cost?
What came of it is [below](#what-was-built), by [J177](kanban/03-done/rendering/p4-ft-j177-a-woods-own-light.md),
[J178](kanban/03-done/rendering/p2-is-j178-merged-trees-let-too-much-light-in.md) and [J179](kanban/01-to-do/rendering/p6-ft-j179-a-volume-of-light.md) is for later. The rest is as it was found: "today" is before them.

## The answer

**No.** Nothing bounces, and in a wood's shade bounced light is a quarter to a half of what there is, but the shade drawn today is not short of light: it has some eight times too
much, by the picture's mean. Every leaf and trunk is lit by the open sky, blue and from below too, but for what stands within the 2 m that [ambient occlusion](rendering-effects.md#ambient-occlusion) reaches.
So sunlit leaves and flecks of sun, which are right, hardly stand out, and the eye reads an even, blue half-light as dark.

## What was compared

The sample's [wood](sample-game.md#the-wood) with no plants, at 1280x720, in nits: `sequence wood`, `wood-edge` and `wood-corner`, taken three ways:

- **Today's**, taken apart by a trial switch in the shaders.
- **Paths in the engine:** a trial of the lit program that followed four paths a pixel, of up to eight bounces, against [what rays meet](rendering.md#trees).
- **Cycles,** on the CPU, 256 paths a pixel and 12 bounces, within only and once at the edge: the same places, sun, sky and textures, with the beech's real leaves.

A leaf sends on 0.875 of what it sends back: a beech's sunlit leaves pass 6.0% of visible light and reflect 6.9%
([Hagemeier and Leuschner, 2019](https://www.mdpi.com/1999-4907/10/10/925/htm)). Ours reflect some 10%, by their texture and tint.

The two references are alike in the mean and not in the parts. Given the merged tree that rays meet, Cycles has 8.5 nits over the picture within and the engine's paths 8.6; but on the floor 3.1 and 5.3, and on
a trunk 3.6 and 7.6, and Cycles finds less bounced light. The engine's ground is 1.2 times as bright, with patches of bare earth; the rest is not explained. In Cycles there is no wind and no normal map, the ground is
grass all over, and every surface mirrors a flat 4%. The engine's were read from pictures of 8 bits, in which the sky between the leaves is cut off at white. None of it comes near the eightfold that is the finding.

## Why it looks as it does

Within, the mean of the picture in nits, and of three parts of it:

| | Picture | Leaves | Floor | A trunk |
| --- | --- | --- | --- | --- |
| Today, in all | 37.3 | 42.1 | 20.2 | 80.8 |
| of it the sun, with what comes through leaves | 5.3 | 5.3 | 2.6 | 5.9 |
| of it the sky | 32.5 | 37.6 | 17.5 | 74.2 |
| the sky with no occlusion | 51.4 | 48.2 | 52.3 | 80.3 |
| Paths in the engine, all but the sun's own | 4.2 | 4.5 | 3.2 | 2.4 |
| of it with no bounce | 2.1 | 2.1 | 1.9 | 0.1 |
| of it with one | 3.8 | 4.1 | 2.9 | 2.2 |
| Cycles, real leaves, all but the sun's own | 2.3 | 3.0 | 0.8 | 0.4 |
| of it with no bounce | 2.0 | 2.6 | 0.6 | 0.2 |
| Cycles, real leaves, in all | 3.7 | 4.6 | 1.3 | 1.3 |

- **The sky is not stopped.** This is nearly all of it. Rays of 2 m see a leaf's neighbours and not the crowns above. The sky's cubes have no ground in them either, so what faces down is lit as brightly as what faces up.
- **No bounce.** By the engine's paths one adds 1.7 nits and doubles the true shade, and the second and on add a tenth; by Cycles all of them add a third to the floor's. Added to today's 32.5 it would not be seen.
- **The merged tree lets in too much.** The [mesh that rays meet](trees.md#a-trees-file) has 149 m² of leaves for the tree's 219, so it is more open than the tree and not more closed.
  2.3 times the light comes in, sun and sky. Its leaves made 1.21 times as large bring Cycles to 3.73 nits for the real leaves' 3.70.
- **The sun through leaves** is about right in amount: at the corner 6.6 nits today and 7.4 by the leaf's own share and the angle it is lit at.
- **Exposure.** The meter reads today's wood at EV 8.9 and shows its mean at 6.5% of white. The right light is read at EV 5.0, under the scene's `least` of 6, so with the light mended that has to come down.
  At its own exposure a right wood's shade is darker on the screen than today's, and its sunlit leaves far brighter.
- **The tone curve** keeps these levels as they are, and the leaves' colour is within what beeches measure, so neither is at fault.

**Elsewhere:** at the corner today has 44.7 nits that are not the sun's, and paths 8.2. Looking at the wood from above there is little wrong: the nearest crowns are 68 nits, and by paths 53.

**Against real woods:** the floor under closed beeches has a median of 1.3% of the light above, 0.9 to 2.1% in old stands (the same paper). Cycles' floor has 0.9% of an open lawn's.
Today's has 12 to 15%.

## What was tried

"Not the sun's" is the picture's mean of all but the sun's own light. Aim for 2.3, or for 4.2 where rays meet the merged tree. Costs are at 2560x1440 on the RTX 5060 Ti, in milliseconds. Ambient occlusion today is
5.1 within, 3.2 at the edge and 0.8 with no wood, and what replaces it is given in its place.

| | Not the sun's | Within | Edge | No wood | Seen |
| --- | --- | --- | --- | --- | --- |
| Today | 32.5 | 5.1 | 3.2 | 0.8 | Flat and blue |
| a. Occlusion that allows for bounces, by the surface's albedo (Jimenez et al., 2016) | 33.2 | not timed, a few sums | | | No change to see: leaves are too dark for it |
| a. Leaves let the sky through | 46.6 | not timed, one read | | | Brighter, and further off |
| b. Four rays to the end, each hit lit by the sun | 4.4 | 34.9 | 20.2 | 2.5 | Right, with grain |
| b. One such ray | 3.8 | 8.9 | 4.8 | 0.9 | Right, with grain that moves: 8.7 steps of 255 from frame to frame on the still floor, where today has 0.3 |
| b. Four rays to the end, hits black | 2.7 | 11.9 | not timed | not timed | No green in the shade |
| c. Probes on a grid | not tried | 1 to 5, estimated | the same | the same | As f |
| d. The leaves above, as a height term | 2.4 | 5.1 and at most 0.9 | 3.2 and at most 1.9 | 0.8 and at most 0.4 | Right and still; trunks and floor within a factor of 2.5 |
| d. with occlusion by the screen's samples | 2.3 | 1.0 and at most 0.9 | 0.4 and at most 1.9 | not timed | As d |
| e. A stop more exposure | 32.5 | none | none | none | Lighter and as flat |
| f. A volume of 2 m cells, three bounces | 2.5 | as d, and its upkeep | | | Right and still, the light greener; trunks too light |

- **"At most"** is what reading the trial cost, not what it should. It was sixteen reads of a plain buffer for each leaf drawn, those hidden after included. A texture read once a pixel is far less, and is to be measured.
- **b, a ray for each 2 x 2 of pixels** is 2.2 ms within, by the pass at a quarter of the pixels. It would want a history as the [soft shadows](rendering.md#soft-shadows) have, and leaves that sway leave little to keep.
- **c** is from b: a lit ray here takes some 2.4 ns, so half a million a frame are 1.2 ms, and the 1 to 2 million that [DDGI's authors](https://morgan3d.github.io/articles/2019-04-01-ddgi/) give are 2.4 to 4.8.
- **d** stood in the trial as f's cells filled by a formula: the leaves above each place, as area over area and blurred over some 6 m, dim the sky and the sun by Beer-Lambert's law, a leaf that scatters
  dimming by the root of one less what it scatters. In the engine it is an image a cluster, of how much leaf stands there and between what heights.
- **f** was solved outside the engine and read in it. Cells of 4 m give 3.3 nits for 2.5.

### A volume of light, and the Chlorophyll Engine

By reports alone, that [engine](trees.md#the-technique) has light and shadow by the screen close up and voxels behind, with no hardware rays, which journalists liken to CRYENGINE's SVOGI. No write-up of its maker's is known.
Of SVOGI, CRYENGINE's own [manual](https://www.cryengine.com/docs/static/engines/cryengine-5/categories/23756816/pages/25535599) was read only as a search quotes it: static geometry and
vegetation made into voxels on the CPU a little at a time, rays through them on the GPU each frame, and 2 to 3 ms on an average PC, with a cheaper mode of occlusion alone.

A wood asks for less than that. f holds how dense the leaves are in each cell, and the light that arrives from six ways: 196,608 cells for the sample's cluster, 4.7 MB. No voxel of a surface is
needed, as a crown is a cloud and not a wall. Against the others:

| | f. Volume | c. Probes by rays | b. Lit hits | d. Height term |
| --- | --- | --- | --- | --- |
| Ten times the trees | The same | More instances to trace; not measured | The same, by the pixel | The same |
| Upkeep | About 1 ms a frame, solved whole over 32 frames, estimated | Its rays, each frame | None | None: the sun's angle is in the formula |
| The sun moves | Solved again | Follows over some frames | At once | At once |
| A cluster comes or goes | Its cells filled again | Follows | At once | Its image comes with it |
| Rooms and caves | Leaks through what is thinner than two cells | Made for them, by how far off the walls are | Right | Does nothing for them |
| With no ray tracing | Works | None | None | Works |

f's upkeep is from a trial that read the buffer at scattered places, 14.5 million a millisecond: a pass over the cells, by 32 ways of some 20 steps, is 9 ms, and it takes three or four.

**One volume for wood, fog and caves?** For the first two, yes. Fog needs the light at places in the air, which is what a cell holds, and [light shafts](kanban/01-to-do/rendering/p4-ft-j134b-light-shafts-in-fog.md) under
trees want just this for their shade. A cave can be in it as cells that nothing passes, coarsely: the sample's is some 13 m across in thick rock, and 2 m cells would darken it inwards from its mouth.
A room cannot: walls are thinner than a cell. So rooms keep [probes](kanban/03-done/rendering/p4-ft-j135a-rooms-lit-by-probes.md), and one function asks whichever holds a place.

## What the light costs now

Within, of a frame of 19.2 ms:

| What | Milliseconds | Where it may be cut |
| --- | --- | --- |
| Ambient occlusion by rays | 5.1 | Two rays 2.5, one 1.3. A shorter reach does little: 4.4 at 1 m, 4.1 at half a metre. At a quarter of the pixels 1.3. By the screen's samples 1.0 |
| The sun's rays | 1.1 of the opaque pass's 8.5 | Leave them: the sun's maps take 4.1 |
| Plants | 1.3 in all | Little |
| The structures | 0.15 | Nothing |

Micromaps would not help, as a leaf is triangles and has no cut-out. A merged tree with fewer triangles was not tried.

## Recommended

The height term, d: as near the reference as the volume, still, with nothing to keep up, and it works on any card.

1. **[J178](kanban/03-done/rendering/p2-is-j178-merged-trees-let-too-much-light-in.md), first:** the merged tree covers as much as the tree. Shadows are wrong without it, whatever else is done.
2. **[J177](kanban/03-done/rendering/p4-ft-j177-a-woods-own-light.md):** the height term, the scene's exposure, and occlusion by the screen's samples under trees.
3. **[J179](kanban/01-to-do/rendering/p6-ft-j179-a-volume-of-light.md), later,** once fog wants light in the air: the volume, which takes the height term's place where it is on.

| Level | What | Light in the wood, beside the sun's |
| --- | --- | --- |
| Today | Occlusion by four rays | 5.1 ms |
| Everyday | The height term and occlusion by the screen's samples | 1.5 ms |
| Costly | The volume and occlusion by rays at a quarter of the pixels | 3 ms |

The two levels' figures are targets, not measurements. Until then, a stop more exposure is all an artist can do, and it leaves the wood flat.

## What was built

On 2026-12-28, [as it works now](rendering.md#light-under-trees). The mean light in nits, by the pictures as above and with no plants, beside paths in the engine that meet the mended tree, and Cycles:

| Within | Picture | Leaves | Floor | A trunk |
| --- | --- | --- | --- | --- |
| Before | 37.3 | 42.1 | 20.2 | 80.8 |
| Built | 4.1 | 4.7 | 1.8 | 2.9 |
| Paths in the engine | 3.8 | 4.0 | 1.9 | 2.2 |
| Cycles, real leaves | 3.7 | 4.6 | 1.3 | 1.3 |

- **At the corner** it is 7.4 for the paths' 4.8: too light, by the leaves near the camera. The paths were taken before the hills had their colour laid over them, so the ground is a little another.
  Since occlusion leaves light where a place is not wholly shut (2026-12-31, J204) it is lighter still by 2.6%, and its darkest half by 12%;
  within the wood and at its edge the mean moves by 1.3% and 0.1%.
- **From above** it is within a tenth of the paths in every strip of the picture, from 30 m up at the edge and over the wood, hollows between crowns too, and in the mean a hundredth or two below them.
- **From outside, across the ground,** the crowns' lower halves are a fifth to a quarter darker than the paths', and greener. The trunks are alike. This is what is furthest out.
- **The formula is not the trial's.** The trial read the leaves of every 2 m cell, and this has them from five places and two heights. It took a term the trial had not: what the camera sees from the open is open to the sky
  that way.
- **Occlusion and the light together** are some 1.5 ms within for 5.1, and a whole frame there 13.2 for 16.9 ([the table](rendering.md#light-under-trees)).

## What was not checked

- Timings are single runs of 300 frames on a machine in use. Today's view, run four times, kept to 0.02 ms in occlusion and 0.4 in the opaque pass, which the trial's own code made 0.2 to 0.3 slower.
- The leaves' light in wavelengths: the paper's figures are over 350 to 720 nm, and green alone passes more.
- Woods of other trees or on steeper ground, a low sun and an overcast sky.
- Why the two references differ by up to twice on the floor and the trunks.
- Jimenez et al.'s constants, which are as public copies of the formula have them; the paper could not be opened.
