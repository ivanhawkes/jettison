---
title: 'The game UI follows dev.palette'
description: 'And em drawn in Roboto Italic'
date: '2026-11-28'
author: Ivan Hawkes
params:
    completionDate: '2026-11-28'
    due: null
    dependencies: null
    references: null
---

The game UI following `dev.palette` and `em`'s italic, two of J26's bullets.

<!--more-->

`ui/base.rcss` ends with an `@media (theme: ...)` block for Latte, Frappé and Macchiato, each
restating every colour rule in its palette's roles, and `UiSystem::SetTheme` (RmlUi's
`ActivateTheme`, one theme at a time) takes the palette's name from the shell where it applies the
dev tools' theme; Mocha has no block, so the reference views are unchanged. ThemeTests holds each
block to its palette, UiTests sees the text switch from `#cdd6f4` to Latte's `#4c4f69`. The shell
loads Roboto Italic 3.009 (Tracy's copy, OFL beside it) so an `em` draws; with no italic RmlUi
already logged each faceless text as a problem, so no report was added ([UI](../../../ui.md))
