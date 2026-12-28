---
title: 'Far ground under coarser'
description: 'One far model for sixteen clusters'
date: '2026-12-27'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies:
        - p6-ft-j136g-ground-in-many-tiles
    references:
        - p6-ep-j136-ground-plants-and-water
---

A second level of far models, so that what is always loaded stays small as a world grows past 16 km.

<!--more-->

At 16 km the clusters' far models and the tiles near the camera take 96 MiB of the pool's 128, by estimate.

## What remains

- **A far model** for 4 by 4 clusters, cooked as theirs are, always loaded.
- **The clusters' own** loaded within 6 km and let go beyond, with the same fade and the same skirt.
- **Holes closed far off.** From past a kilometre the mouths of the sample's cave and tunnel show the sky through the ground: a cluster's
  far model leaves out the squares that are open, and what is set into them comes with the tiles. The far model should be whole there (seen in J169).

**Done when** a field 32 km square is flown over with 84 MiB of geometry always loaded at most, and no gap or jump
where one level gives way to the next.
