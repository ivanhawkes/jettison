---
title: 'Rig inputs from the frame'
description: 'The level drawn and quaternions from the pose'
date: '2026-12-03'
author: Ivan Hawkes
params:
    completionDate: '2026-12-03'
    due: null
    dependencies: null
    references:
        - p6-ep-j81-riglogic-and-dna-in-the-engine
---

The rig's inputs from the frame, J81f, J81's fifth step done, lip sync left to wait on J52c.

<!--more-->

**The level drawn:** after each draw the shell (`shell.levels`) sets each character's
`ControlRigComponent::level` to the finest level of its level groups the renderer drew
(`Render::FinestDrawnLevels` after `SelectAuthoredLevels`, `IRenderer::DrawnLevel`), a DNA's level N
being its meshes named `_lod<N>`; where none is drawn it keeps the last.

**Quaternions from the pose:** `ControlRig::QuaternionInputs` finds each quaternion the solvers,
twists and swings read, once, by its controls' names (`<joint>.qx` to `.qw`), with its joint's
neutral; a rig whose input's controls are named otherwise or name no joint of its DNA's is refused,
naming the control, rather than held at the identity; `DriveControlRig` sets it each frame to
`conjugate(neutral) * rotation` of the joint's node as the layers and the earlier rigs posed it.

**Fixed:** a control file's rule setting `ctrl.<control>` wrote the channel's weight but not its
cover, so the rigs, which read a channel only where it is covered, never saw it; it is now covered
as a layer covers what it moves. **Decided** ([RigLogic in the
engine](../../../characters.md#riglogic-in-the-engine)): the renderer's last choice over the same
function of distance worked out in the scene's update, which would have to copy its camera,
threshold, hysteresis and loading and could part from it, one frame late; the finest of an entity's
groups; the delta on the side RigLogic composes its outputs (`neutral * delta`, Epic's example), its
sign the pose's; the pose over a channel keying an input, a clip's or a rule's, and the game's set
value over both; the game's setting of the level withdrawn, the renderer's level threshold drawing
and evaluating finer; J77's posing of the drawn member alone left in J77, as it needs the member a
change fades from and the level before the draw that changes it. `ControlRig.h` gains
`QuaternionInput` and `QuaternionInputs`, the cook untouched; `control_rig_benchmark` drives
`ControlRigState` alone, so its cost is unchanged. Exit criterion as met: the render suite takes the
level a draw of the generated figure picks, and the finer of two groups' by entity; the app suite
hands it to a character's rigs and keeps it when none is drawn; the animation suite reads the
generated neck rig's quaternion and its neutral, drives its corrective from the neck its body rig
turned, whole at the solver's pose, half at half the turn and none at the neutral (reading the delta
from the other side of the neutral fails it), a set value over the pose, and a tag's rule moving the
body's control that turns the neck, the pose winning over a rule's channel of the quaternion
(without the cover it fails) ([RigLogic in the
engine](../../../characters.md#riglogic-in-the-engine))
