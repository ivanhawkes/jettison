---
title: 'RigLogic and DNA in the engine'
description: 'Epic''s OpenRigLogic evaluating MetaHumans'
date: '2026-12-01'
author: Ivan Hawkes
params:
    completionDate: '2026-12-26'
    due: null
    dependencies: null
    references: null
---

Epic's OpenRigLogic in the engine, evaluating a MetaHuman's rigs, in steps J81a to J81g.

<!--more-->

## The plan

Epic's OpenRigLogic (MIT): a MetaHuman's head and body DNA cooked beside its glTF, its controls in
clips, evaluated a frame per character into joints, shapes and wrinkle weights. **2026-12-03:**
J81a, RigLogic built and a MetaHuman's rigs cooked beside her model in glTF's axes and metres,
evaluated by `Animation::ControlRig`
([history](../../03-done/characters/p2-ft-j81a-riglogic-evaluates-a-cooked-rig.md)); J81b, a
character driven each frame from a clip of its controls on the workers, Betty's face so in a
captured frame, which closed J76
([history](../../03-done/characters/p2-ft-j81b-a-character-driven-by-its-controls.md)); J81c, the
deform pass reading only the weighed shapes' deltas, 0.053 ms a head for forty shapes where every
delta cost 0.83 ms
([history](../../03-done/characters/p2-ft-j81c-deform-pass-reads-weighed-shapes-only.md)); J81g, her
wrinkle and blood-flow maps and ten masks imported and weighed by RigLogic's 82 animated maps, a
mask read by several maps, up to 48 regions, the maps faded in whole
([history](../../03-done/characters/p2-ft-j81g-a-metahumans-animated-maps.md)); J81f, the rigs
evaluated at the level the renderer last drew, the solvers' quaternions from the pose and a tag's
rule moving a control ([history](../../03-done/characters/p2-ft-j81f-rig-inputs-from-the-frame.md)).
J81e, a Blender-edited model's joint, shape and wrinkle-region names checked against its DNA and a
mismatch refused by name, through the source's new `model` key
([history](../../03-done/characters/p2-ft-j81e-blender-model-checked-against-its-dna.md)).
**2026-12-24:** J81f's lip sync, with J52c
([history](../../03-done/characters/p6-ft-j81f-riglogics-lip-sync.md)). **2026-12-26:** J81d, her rig's joints
and animated maps as Unreal evaluates them, to 0.0007 mm
([history](../../03-done/characters/p6-ft-j81d-riglogic-checked-against-unreal.md)), and with it J81.

**Needs:** [J76](../../03-done/characters/p2-ft-j76-a-metahuman-through-the-pipeline.md),
[J52b](../../03-done/characters/p2-ft-j52b-wrinkle-maps.md)

**Touches:** Feeds [J52](p0-ep-j52-blend-shapes-in-four-steps.md)'s shapes and wrinkles; takes J78's
MetaHuman share

## Cards

- [x] [RigLogic's lip sync](../../03-done/characters/p6-ft-j81f-riglogics-lip-sync.md)
- [x] [RigLogic evaluates a cooked rig](../../03-done/characters/p2-ft-j81a-riglogic-evaluates-a-cooked-rig.md)
- [x] [A character driven by its controls](../../03-done/characters/p2-ft-j81b-a-character-driven-by-its-controls.md)
- [x] [Deform pass reads weighed shapes only](../../03-done/characters/p2-ft-j81c-deform-pass-reads-weighed-shapes-only.md)
- [x] [RigLogic checked against Unreal](../../03-done/characters/p6-ft-j81d-riglogic-checked-against-unreal.md)
- [x] [Blender model checked against its DNA](../../03-done/characters/p2-ft-j81e-blender-model-checked-against-its-dna.md)
- [x] [Rig inputs from the frame](../../03-done/characters/p2-ft-j81f-rig-inputs-from-the-frame.md)
- [x] [A MetaHuman's animated maps](../../03-done/characters/p2-ft-j81g-a-metahumans-animated-maps.md)
