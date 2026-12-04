---
title: 'Poses, cross-fades and layers'
description: 'Animation poses blended and layered'
date: '2026-12-01'
author: Ivan Hawkes
params:
    completionDate: '2026-12-01'
    due: null
    dependencies: null
    references: null
---

Poses, cross-fades and layers, J53, the characters track's, in one lane.

<!--more-->

**Poses:** `Animation::Pose` (`animation/Pose.h`) holds a rig's local pose, each node's transform
and each mesh node's shape weights, with a cover per value, 1 where a clip moves it and 0 where the
rest holds; `RigNode` moved there from `Rig.h`. `Rig::RestPose` and `Rig::SampleClip` write one;
`Rig::MeshPoses` makes the joint matrices, shape weights and wrinkle region weights once from the
final pose, `ShapeWeightsComponent`'s names over it; `Rig::EvaluatePose` stays as one clip sampled
and posed.

**Blended:** `BlendPoses` sums each value at its pose's weight times its cover, from the heaviest
pose, an exact tie by its place in its list, rotations turned into the heaviest's hemisphere and
normalised.

**Faded:** `PosePlayer` advances a player and, when its clip changes, fades over its `fadeTime` (0.2
s by default, 0 a cut) from the pose it was in, held, a fade part-way included; its first clip does
not fade.

**Layered:** `AnimationLayersComponent`, each layer a player, a weight and the joints it moves with
their children (`Rig::JointMask`, by the node names the rig loader now keeps, `Rig::nodeNames`),
laid in order over the entity's player by `ApplyLayer`, which moves only what the layer's clip
covers and copies at full weight. `PoseRig` does a rig's frame, on the worker pool as before, each
entity's components its own; a rig with no clip, fade, layer or set shape is still posed once a
revision.

**Decided:** a cover per value rather than per path, and a fade from the player's own pose rather
than the rig's final one ([decisions](../../../decisions.md#animation-and-cinematics)); no layers in
scene files, the game's code and J52d's control setting them; a shape mask left to J52d. Exit
criterion as met: the animation suite blends three poses, two tied at the heaviest weight with
rotations in opposite hemispheres, in all six orders to the same bit, checks the sum normalised
(unit rotation, full cover, the same at three times the weights) and the tie settled by place; fades
from a clip and again part-way, each change starting at the player's pose to the bit and its values
the expected mix a quarter and half-way through; and lays a layer masked to an arm whose other
joints are the base clip's to the bit, a face layer of weight tracks moving its shape alone. The 36
reference views, `models`, `figures`, `figures-budget`, `faces` and `wrinkles` among them, are
unchanged to the pixel ([poses, cross-fades and
layers](../../../characters.md#poses-cross-fades-and-layers), [a glTF model's
rig](../../../animation.md#a-gltf-models-rig))
