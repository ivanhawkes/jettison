---
title: 'Blender model checked against its DNA'
description: 'Joint, shape and region names refused by name'
date: '2026-12-03'
author: Ivan Hawkes
params:
    completionDate: '2026-12-03'
    due: null
    dependencies: null
    references:
        - p6-ep-j81-riglogic-and-dna-in-the-engine
---

A model edited in Blender checked against its DNA, J81e, J81's fifth step.

<!--more-->

**Source:** an optional `model` in a MetaHuman's `<name>.metahuman.yaml`, a glTF or glb relative to
it; the cook takes it as the MetaHuman's model in place of `MetaHumanGlb`'s, as any model (its files
beside it, its materials and animations its own), the file one of the source's references and not
cooked as a model of its own too, and still writes both rigs. **Checked**
(`Cook::CheckMetaHumanModel`, names read as the engine reads them): the joints a DNA lists for a
level whose meshes the model keeps against its skins' joints, and the skin joints neither DNA names;
on each mesh node named as a DNA's mesh, the DNA mesh's channels against the model's targets, a
target allowed if a channel, `ctrl.<a control either DNA has>` or `wrinkle.<region>`, and each
non-empty wrinkle region against the DNAs' animated maps; a mesh named as a level that neither DNA
has is refused, one the model leaves out allowed. A mismatch is refused naming the source, the model
and each name, the first twenty and a count of the rest.

**Decided:** `materials`, `wrinkleRegions` and `clips` beside `model` are refused, as the model has
its own and the source's are for the model the cook makes; a level's joints asked for only where the
model keeps one of its meshes; a mesh of a name no level has (a prop) unchecked. Exit criterion as
met: the cook suite cooks a generated MetaHuman's model exported with a control keyed and a wrinkle
region, its head mesh renamed away included, as it is, and refuses a renamed joint, shape, control
and wrinkle region, a mesh named as a copy of a level, a joint list longer than twenty, an absent
model and one beside the other keys, each by name; Betty's edited model is outside the gate ([a
MetaHuman from its DNA](../../../characters.md#a-metahuman-from-its-dna))
