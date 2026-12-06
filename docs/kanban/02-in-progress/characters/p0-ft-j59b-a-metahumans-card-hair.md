---
title: 'A MetaHuman''s card hair'
description: 'Drawn by J76''s check'
date: '2026-12-03'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies:
        - p2-ft-j59a-alpha-tested-materials
    references:
        - p6-ep-j59-hair-cards-and-alpha-tested-materials
---

A MetaHuman's card hair drawn by
[J76](../../03-done/characters/p2-ft-j76-a-metahuman-through-the-pipeline.md)'s check, and masked
meshlet programs if its cost asks
([J59](../../../characters.md#j59-hair-cards-and-alpha-tested-materials)).

<!--more-->

## Decided

**Betty's lashes are the head mesh's own, not cards** (the user's choice, 2026-12-05). Her lash
groom, `Eyelashes_L_Curl`, has strands only, and generating its cards in Unreal waits; her lashes stay
the head's `eyelashes` section, cut out of `Eyelashes_Color.png` as J59a imports them. Her hair's and
brows' cards are exported (2026-12-05, `source/tools/unreal/export-grooms.py`), with their colours in
`betty.unreal.yaml`, so J59b has what it needs
([J59b](../../../characters.md#j59b-a-metahumans-card-hair)).

**Placed by the user** (2026-12-06): Betty drawn with her hair and brows.

## Built so far

`scripts/import-metahuman.sh` imports each groom with cards as a model of its finest card level, cut
out of its `Attribute` atlas's red and coloured by its melanin; `scripts/metahuman-check.sh` draws
them beside her, and `scripts/test-import-metahuman.sh` checks the import and its refusal of a path out
of `Grooms` ([grooms](../../../characters.md#a-metahuman-from-its-dna)).

## Left

The cards' cost on the 5060 Ti, and the meshlet path for alpha-tested materials if it asks.
