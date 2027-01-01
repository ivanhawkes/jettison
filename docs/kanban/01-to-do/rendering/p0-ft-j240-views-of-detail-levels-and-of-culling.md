---
title: 'Views of detail levels and of culling'
description: 'What is drawn, and what for nothing'
date: '2027-01-01'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: null
    references:
        - p0-ft-j238-views-that-show-what-things-cost
---

What the engine chose to draw, and what it left out.

<!--more-->

The user's, from what was suggested with [J238](../../03-done/rendering/p0-ft-j238-views-that-show-what-things-cost.md) (2027-01-01), whose [rules for all such views](../../03-done/rendering/p0-ft-j238-views-that-show-what-things-cost.md#for-all-of-them) hold here.

- **Levels of detail** (`view levels`): each thing in its level's colour, and white where it has none to change to, so that what has no levels is plain to see.
- **The culling held still:** the camera flies on while what is drawn stays as chosen from where it was, so that what is drawn for nothing is seen. Both the processor's choice and the GPU's are held, by view and by what hides what, and the place it was chosen from is drawn.

**Done when** a thing with no levels is found by its colour in the ground sample; with the culling held, a thing behind a wall is seen to be left out and one beside the view too; letting go leaves the picture as it was to the bit; and a frame with neither on costs what it did.
