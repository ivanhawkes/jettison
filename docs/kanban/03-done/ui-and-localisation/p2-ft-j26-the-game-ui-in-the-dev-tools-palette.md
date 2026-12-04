---
title: 'The game UI in the dev tools'' palette'
description: 'Every colour of the screens from the palette'
date: '2026-11-28'
author: Ivan Hawkes
params:
    completionDate: '2026-11-28'
    due: null
    dependencies: null
    references: null
---

The game UI in the dev tools' palette, J26's bullet: every colour of the engine's screens in
`ui/base.rcss`, each a Catppuccin Mocha role (text, panels, borders, buttons pressed and disabled,
`.muted`, `.faint`, `.warning`, `.danger`), the saves screen taking its colours from it by class,
and a mod's palette in `ui/base.patch.rcss`, the cascade standing in for the variables RmlUi lacks;
ThemeTests holds every hex to Mocha's table. `saves-de` re-recorded, its panel in the palette; the
other views unchanged and the smoke test passing ([UI](../../../ui.md))

<!--more-->
