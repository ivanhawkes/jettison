---
title: 'RigLogic evaluates a cooked rig'
description: 'OpenRigLogic built; rigs cooked beside the model'
date: '2026-12-03'
author: Ivan Hawkes
params:
    completionDate: '2026-12-03'
    due: null
    dependencies: null
    references:
        - p6-ep-j81-riglogic-and-dna-in-the-engine
---

RigLogic evaluating a MetaHuman's cooked rig, J81a, J81's first step.

<!--more-->

**Built:** RigLogic from OpenRigLogic's checkout (`openriglogic`, `source/external`), scalar, linked
by `animation` privately and called by the dependency probe.

**Cooked:** a MetaHuman's `<name>.head.rig` and `<name>.body.rig` beside its GLB
(`Cook::MetaHumanRig`, `kCookVersion` 24): each DNA's definition, behaviour, RBF solvers, twists and
swings and joints' representations in Epic's binary DNA format, its axes converted to glTF's by the
DNA library and its translations to metres; one with machine-learned behaviour refused.

**Read and evaluated:** `Animation::ControlRig::Read` checks every index RigLogic follows and every
value it switches on, the cook running it on each rig it writes; a `ControlRigState` a character,
raw controls by name, a level, and `Evaluate` into the driven joints' local transforms (neutral plus
delta, neutral times delta), shape weights and animated maps' weights, RigLogic's types behind the
one source.

**Decided:** Epic's DNA format as the cooked form, which RigLogic reads; raw controls, not the face
board's GUI controls; a solver's input quaternion starting at the identity, as Betty's RBF poses'
`default` is. **Measured** on Betty (Debug): head 263 raw controls, 545 correctives, 840 of 870
joints driven at the finest level, 782 shapes, 82 maps, a 4.2 MB rig read in 70 ms and evaluated in
0.29 ms; body 176 quaternion controls of 72 solvers, 8 twists and 8 swings, 82 KB, 0.02 ms;
`jawOpen` moves 668 joints, up to 6 cm and 25.6 degrees, and weighs `jaw_open` and two wrinkle maps.
Exit criterion as met: the animation suite evaluates a DNA it writes (two controls, a corrective,
two levels) into the joints, shapes and maps expected, the head's neutral turned X then Y as the
cook turns it, to the same bits in either order and on two threads, and refuses bytes that are no
DNA and an index past its joints; the cook suite cooks a MetaHuman's rigs in metres and evaluates
them, the same bytes twice; Betty cooks (57 s) and evaluates outside the gate. **Left**
([J81](../../../characters.md#j81-riglogic-and-dna-in-the-engine)): J81b to J81e ([RigLogic in the
engine](../../../characters.md#riglogic-in-the-engine))
