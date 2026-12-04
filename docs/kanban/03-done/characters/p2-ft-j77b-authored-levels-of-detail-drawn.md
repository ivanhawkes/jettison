---
title: 'Authored levels of detail drawn'
description: 'J77''s second step, which completes it'
date: '2026-12-02'
author: Ivan Hawkes
params:
    completionDate: '2026-12-02'
    due: null
    dependencies: null
    references:
        - p6-ep-j77-authored-levels-of-detail
---

Authored levels of detail drawn, J77b, which completes J77.

<!--more-->

Each member of a group carries its group's errors on its `Model` (`m_levelGroup`, `m_groupLevel`,
`m_groupLods`, set by `ModelSet::FromGltf`); `SelectAuthoredLevels` (`SceneDraws.h`), run by the
renderer straight after `CollectDraws`, leaves of each entity's draws of a group the one `SelectLod`
picks over the group's errors at its finest member's bounds, with the hysteresis of the level wanted
last frame (`Renderer::m_groupLevels`, cleared with a replaced scene), or the finest drawn below it
where that level's draw is missing, so nothing else deforms, draws or shadows the rest; the draw
left is keyed by its group (`kLevelGroupPart`), so a change of level is one draw changing model. The
frame's level selection is made before it, in `Render`. Exit criterion as met: the `figure-levels`
view (`scene/figure-levels.yaml`) draws the generated figure of authored levels at 3, 7 and 14 m,
skinned and morphed by its sway, at levels 0, 1 and 2; the render suite picks each level at the
distance its error covers a pixel, keeps level 1 inside the hysteresis band where a new group takes
0, and gives way to the finest drawn below a missing level; Betty, through
`scripts/metahuman-check.sh` outside the gate, draws one level of each of her ten groups, her face
smooth at 0.7 m; the other 45 reference views unchanged to the pixel. **Left**
([roadmap](../../00-epics/characters/p6-ep-j77-authored-levels-of-detail.md)): the rig posing only
the member drawn, a weight track moving every level, the budget shedding a group's finer levels, a
coarser member past the deform pass's cap
