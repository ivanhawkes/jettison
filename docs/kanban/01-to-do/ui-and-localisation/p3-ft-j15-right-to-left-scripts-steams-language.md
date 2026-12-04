---
title: 'Right-to-left scripts, Steam''s language'
description: 'Shaped scripts and the language from Steam'
date: '2026-11-25'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: null
    references: null
---

What localisation still lacks: right-to-left and shaped scripts, and the player's language from
Steam's.

<!--more-->

## What remains

- Right-to-left and shaped scripts. RmlUi can lay them out with HarfBuzz; the fonts shipped cannot
  draw them.
- The player's language chosen at the first start from Steam's, once the shell has Steam; the
  environment's locale is read today.

## What exists

`Ui::StringTable` with `Format`, `Plural`, `Number`, `Decimal`, `Date` and
`Time`, plural categories per language, and attribute text translated as element text is
(`source/engine/ui/include/jettison/ui/StringTable.h`).

**Feature doc:** [UI, input and localisation](../../../ui.md).
