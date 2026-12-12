---
title: 'The palette as a player setting'
description: 'On a game''s own settings screen'
date: '2026-11-25'
author: Ivan Hawkes
params:
    completionDate: '2026-12-12'
    due: null
    dependencies: null
    references: null
---

The dev tools' palette as a player setting on a game's own settings screen, on 2026-12-12.

<!--more-->

## What was built

`App::Shell` gained `SetPalette(name)` and `Palette()` (`app/Game.h`): a game sets the player's
palette by its name (`latte`, `frappe`, `macchiato` or `mocha`), the shell's theme takes it, so the
game UI's `@media (theme: ...)` blocks and the dev tools follow it on the next frame as they follow
`dev.palette`, and the settings keep it as `ui.palette`, which the shell reads as it starts. The
ground sample offers it on a screen of its own, `ui/settings.rml`: a button a palette on its
`settings` data model, the one in use disabled (`GroundGame::OpenUi`), shown by the console's
`document ui/settings.rml` ([UI](../../../ui.md#the-game-uis-palette)).

## Decisions

- **By name, on the shell.** `Game.h` names the palettes as the stylesheets' themes and the console
  do, so a game's headers take nothing of ImGui's from `devtools/Theme.h`; the shell's one theme is
  set, so the game UI and the dev tools cannot disagree, and `DrawUI` stays the one place it is
  applied.
- **A name of no palette throws and changes nothing; settings that cannot keep it are logged** and
  the run stays in it, as the first start's language is. A setting edited by hand to no palette is
  logged and the default stands.
- **`dev.palette` stays a run's own**, a developer's look for one run; the kept palette is the
  player's.

## How a game uses it

A game's settings screen binds a data model in `Game::OpenUi`, the palette in use from
`shell.Palette()`, and an event that calls `shell.SetPalette(name)` with the button's palette and
marks the value changed, as `GroundGame::OpenUi` does. Manifest's settings screen is its own work.

## Exit criterion, met

The `app` suite: a game's `SetPalette` is the shell's `Palette`, written to the settings and read
by the next start; a name of no palette throws and leaves it; a setting of no palette leaves Mocha;
settings that cannot hold it leave the file and keep the run's. The `sample-ground` suite clicks the
settings screen's Latte, then Mocha, and sees the buttons' grounds drawn in each palette, the one in
use disabled. On lavapipe the ground sample with `ui.palette: latte` in its settings opened in Latte,
its screen showing Latte chosen; no reference frame changed.
