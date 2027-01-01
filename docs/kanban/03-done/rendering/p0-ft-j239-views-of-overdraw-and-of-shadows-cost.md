---
title: 'Views of overdraw and of shadows'' cost'
description: 'What is shaded and drawn over again'
date: '2027-01-01'
author: Ivan Hawkes
params:
    completionDate: '2027-01-02'
    due: null
    dependencies: null
    references:
        - p0-ft-j238-views-that-show-what-things-cost
---

Two views of work that is done more than once for a picture.

<!--more-->

The user's, from what was suggested with [J238](p0-ft-j238-views-that-show-what-things-cost.md) (2027-01-01), whose [rules for all such views](p0-ft-j238-views-that-show-what-things-cost.md#for-all-of-them) hold here.

- **Overdraw** (`view overdraw`): how many times each pixel is shaded. Leaves, smoke, glass and fire are dear by this and by little else, so cut-outs, blended surfaces and particles are told apart.
- **Shadows' cost** (`view shadow-cost`): which things are drawn again into the sun's maps this frame, and why (they moved, or the light did); and how many lamps' rays each place takes, which `shadow-rays` has in part.

## Built (2027-01-02)

- **`view overdraw`** ("Layers at each place"): one for what is seen at a pixel, and one for each layer before the nearest solid thing. The colour is how many, a pattern says which kind is the most, and the pointer has the number of each. Cards are counted with their holes, and it is the most there may be: what the device skips of them differs from frame to frame.
- **`view shadow-cost`** ("Shadows, what they cost"): red for what moved or bends, trees in the wind among it, yellow where only the sun moved, and blue for what is drawn again though nothing did; over it, dots for the lamps' rays each place takes. Nothing is kept of the sun's maps between frames, so blue is work that keeping them would save. Where rays shade the sun, the maps are drawn for this view alone.
- **What a lit program makes of a surface is shown by that program**, built a second time with `SHOWS_VIEW` ([the views of cost](../../../rendering.md#the-views-of-cost)), which [J241](p0-ft-j241-views-of-a-surfaces-own-values.md) stands on.
- `scene/layers.yaml` has ten panes, a bush of six cards and a fire of twelve flames: 11, 7 and 13 deep, as reckoned by hand, each with what is behind it as one. A leaf that sways is red beside a crate that stands, which is blue.

**Not covered**, and said on the key or in the document: solid things hidden behind others, which the depth prepass leaves no light to work out; the ground's plants, in both; how many of the maps a thing has that the GPU chose; and another view than the first.

**A frame with no view on costs what it did.** Each program that lights a frame is the same SPIR-V to the byte. Before and after both this and J241, in Release on the RTX 5070 Ti, the lanes frozen, the middle of three runs of 300 frames taken by turns, in milliseconds:

| | The GPU's frame | The CPU's render |
| --- | --- | --- |
| The station among 10,000 rocks, 480 x 270 | 0.379, 0.379 | 3.49, 3.60 |
| Two rooms, 2560 x 1440 | 7.013, 7.014 | 0.51, 0.50 |
| The ground sample's grass, 2560 x 1440 | 3.101, 3.101 | 0.98, 0.98 |

Among the rocks the CPU's goes from 3.48 to 3.62 from run to run with either, and has all day.

**Done when** a stack of ten panes, a bush and a fire each show a count that agrees with one reckoned by hand; a thing that stands still and one that moves are told apart in the shadows' view; and a frame with no view on costs what it did.
