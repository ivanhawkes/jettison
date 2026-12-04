---
title: 'Authored levels of detail cooked'
description: 'J77''s first step: levels cooked and read'
date: '2026-12-02'
author: Ivan Hawkes
params:
    completionDate: '2026-12-02'
    due: null
    dependencies: null
    references:
        - p6-ep-j77-authored-levels-of-detail
---

Authored levels of detail cooked and read, J77a, J77's first step, placed by the user with J71 and
built by a Sonnet subagent to a plan.

<!--more-->

`Geometry::FindLevelGroups` groups nodes named `_lod<N>` among one parent's, each level once, of one
local transform and a mesh of its own; the cook cooks each member's mesh as one level and measures
its error two-sided against the finest by a uniform grid (`LevelError.cpp`), raised to the finer
level's, and writes `levelGroups` into the default scene's extras; `GltfFile::LevelGroups` reads and
checks them, and gives a file not cooked its groups from the names, every coarser error the largest
float. The MetaHuman cook reads every level of each DNA, a node, mesh and skin to each, a level's
skin its listed joints and those its meshes weigh that the list lacks; Betty cooks to ten groups,
her head's errors 4.4 to 29 mm, in 56 s. The collision bake takes a group's finest level alone; a
cooked error equal to the one before no longer reads as falling (a decimal read as a double can lie
below its float). Test content: `models/characters/figure-levels.glb`, the figure's body at three
levels of 3, 2 and 1 joints and 2, 1 and 0 shapes. The geometry suite finds groups by name and
refuses each broken one and each malformed `levelGroups` rule, measures a 1% larger cube's error at
0.005√3; the cook suite cooks a two-level MetaHuman fixture to per-level skins ([the cooked
model](../../../rendering.md#the-cooked-model))
