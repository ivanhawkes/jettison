---
title: 'A character driven by its controls'
description: 'A clip of a rig''s controls on the workers'
date: '2026-12-03'
author: Ivan Hawkes
params:
    completionDate: '2026-12-03'
    due: null
    dependencies: null
    references:
        - p6-ep-j81-riglogic-and-dna-in-the-engine
---

A character driven by its controls, J81b, J81's second step, which closed
[J76](p2-ft-j76-a-metahuman-through-the-pipeline.md).

<!--more-->

**Loaded:** a rigged model's rigs beside it by its name (`Animation::kBodyRigExtension`,
`kHeadRigExtension`, moved from the cook), read on the I/O worker (`Animation::ControlRigFile`,
`RegisterControlRigLoader`), those its mount has (`Resource::ResourceManager::Exists`);
`Scene::SceneUpdateSystem` binds them by name to each entity's rig once they are all in
(`Animation::BindControlRig`, `ControlRigComponent`), and again on a new revision.

**Driven:** `Animation::PoseRig` evaluates each after the layers: its controls from their channels
where the clips cover them and where they start elsewhere (`ControlRigState::ResetControls`), the
game's `ctrl.<control>` shape weights over them; the driven joints set on the pose by name, the
shapes' weights on every mesh node's of their names, the maps' weights added to the wrinkle regions
named for them; the rigs handed to the workers one at a time (`kRigsAChunk` 1, from 64).

**Channels:** a shape key named `ctrl.<control>` (`Geometry::kControlShapePrefix`) keeps no deltas
in the cook, as a wrinkle region's channel does; the console's `shape <entity> ctrl.<control>
<weight>` sets one.

**A MetaHuman's clips:** its source's `clips` key its rigs' raw controls by name, cooked as channels
on the head's finest mesh and a weights track a clip (`Cook::MetaHumanSource::clips`, `kCookVersion`
25), a control neither DNA has and times not rising refused.

**Fixed:** three `std::uint16_t` loop counters against `std::size_t` bounds in `ControlRig::Read`'s
checks (clang-tidy's `bugprone-too-small-loop-variable`).

**Split:** the level drawn, the solvers' and twists' quaternions from the pose, and tags and lip
sync, to J81f. **Measured** (Release, the 3900X, `control_rig_benchmark`): a head 0.28 ms a frame on
one thread, a body 0.022 ms; 32 heads 8.9 ms on one thread and 1.0 ms on the caller and 11 workers,
8 heads 0.51 ms, to the same bits. Exit criterion as met: the animation suite binds a generated rig
to a model by name and drives its jaw, head, shapes and wrinkle region from a clip's channel and a
control set by name, back when the control is let go, and at the coarser level; the scene suite
drives two characters from the model's clip and a set control, the same bits with the workers and
without; the cook suite cooks a MetaHuman's clip into channels that drive its rig and refuses three
bad clips; Betty, driven by a clip of six controls in `scripts/metahuman-check.sh`, captured with
her jaw open, brows raised, mouth's corners up and left eye shut; the 50 reference views unchanged
to the pixel ([RigLogic in the engine](../../../characters.md#riglogic-in-the-engine))
