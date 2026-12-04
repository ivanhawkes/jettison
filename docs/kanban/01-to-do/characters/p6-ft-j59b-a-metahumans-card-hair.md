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

## Waiting on the user

**Betty's brows and lashes as cards, for J59b.** Her hair's cards are exported (2026-12-04),
so J59b starts on the hair. Its exit criterion wants brows and lashes too: her brows are assigned
but
were not exported, and her lash groom, `Eyelashes_L_SlightCurl`, has no cards. Since 2026-12-05
`source/tools/unreal/export-grooms.py` also exports the grooms her Blueprints use from outside her
folder; it is to be run again, after the lashes' cards are generated in Unreal, or the criterion
narrowed to the hair, with the lashes the head mesh's own section (`Eyelashes_Color.png`); the
user's choice ([J59b](../../../characters.md#j59b-a-metahumans-card-hair)).
