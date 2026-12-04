---
title: 'The palette as a player setting'
description: 'On a game''s own settings screen'
date: '2026-11-25'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: null
    references: null
---

The dev tools' palette as a player setting on a game's own settings screen.

<!--more-->

## What remains

- The palette as a player setting on a game's own settings screen.

## What exists

The dev tools are themed on Catppuccin's four varieties, switched live by the
`dev.palette` and `dev.ui_scale` settings
(`source/engine/ui/imgui/include/jettison/devtools/Theme.h`). The game UI's base stylesheet is in
the
same palette by role, Mocha in its plain rules and the other three in `@media (theme: ...)` blocks
that `UiSystem::SetTheme` switches as `dev.palette` changes (`assets/ui/base.rcss`; [the game UI's
palette](../../../ui.md)). `em` draws in Roboto Italic.

**Feature doc:** [UI, input and localisation](../../../ui.md).
