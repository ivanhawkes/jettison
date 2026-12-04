---
title: 'J71b''s and J71c''s cross-review'
description: 'Codex rounds over the fades: 17 findings'
date: '2026-12-02'
author: Ivan Hawkes
params:
    completionDate: '2026-12-02'
    due: null
    dependencies: null
    references:
        - p6-ep-j71-fades-for-what-loads-late
---

J71b's and J71c's cross-review, Codex rounds at the user's word
(`build/reviews/feature-base-j71bc/`), its 17 findings answered in three commits.

<!--more-->

**Meshlet cuts:** a cut's fade is timed by `MeshletResidency::FadeBegan` from the frame that first
draws it, and a settled fade's next from its own; `fade_in` retimes cut fades as draws'
(`RetimeFade`); pages held for a fade, and those a group waits on while a read it shares is under
way, are held before the pool's room is counted, and a read counts the holds it sets off on its
model's other wanted groups before it is admitted; a draw whose materials do not dither keeps no
meshlet of the old cut alone.

**Indexed levels:** `ChangeLevel` and `LevelRange` (`SceneDraws.h`) give a change going back the
pixels each level drew, run backwards from the value between them at the turn, the same to the bit
(`LevelChange::start`), and a third level waits for the change under way, both drawn levels kept
loaded, while a deformed draw, a frame shown whole, `fade_in 0` and a draw whose materials stop
dithering change to the level they would draw at once; the history is keyed by `Model::m_serial`,
not an address, and checked against the model's levels; a file not cooked whose group member's mesh
has levels of its own is refused; a meshlet draw takes no indexed cross-fade, a change split by the
instance cap draws its kept half whole, and the horizon culling takes the coarser silhouette.

**J71c:** the prefetch checks its models' bindings each time it is asked, so a scene shown again
waits for a texture changed since.

**Corrected:** `level-fade`, which raised its threshold at 0.2 s during the first refinement's fade
(so turning that fade, not catching a change), now raises it at 2 s and catches 30% of a change,
measured against both levels' frames. Each fix is tested in the render or geometry suite but for
those inside `WriteInstances` (F2, F3, F12), which the meshlet check and the reference frames cover
