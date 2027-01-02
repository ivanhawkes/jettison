---
title: 'SVG icons'
description: 'One drawing, sharp at every size'
date: '2027-01-02'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: null
    references:
        - p1-is-j245-smooth-edges-for-the-ui
---

An icon drawn as an SVG is sharp at any size and on any monitor, from one small file. It is drawn to a picture of the size it is shown at, and the picture is what the UI draws. Asked for by the user, who approved the library (2027-01-02).

<!--more-->

## How

RmlUi's own SVG plugin, off until now, with [LunaSVG](https://github.com/sammycage/lunasvg) v3.5.0, MIT, and the PlutoVG it carries, MIT with a rasteriser from FreeType under that project's licence. The plugin has an `<svg>` element and an `svg()` decorator, and keeps a picture for each size and colour for as long as one is shown.

## What remains

- **The library,** pinned with the others, linked where the UI is and nowhere else, with its licences where the others' are.
- **Wherever a picture may be:** a document of the game's, the engine's or a mod's, in a round button as a PNG is, read through the VFS, drawn again as its file is saved or the UI's scale changes. Coloured by the stylesheet, as the wings are.
- **No stall:** a picture is made on the processor as it is first shown. What a screenful of icons takes is measured, and a size that changes each frame, as one that grows under the mouse does, must not make one a frame.
- **Blended rightly,** in linear light and by premultiplied alpha, held against the same shape as a PNG.
- **From a stranger:** an SVG of a mod's or of a pasted set-up is bounded in its file, its nesting, its copies of copies and the picture it makes. It reads no other file and no font of the system's, so text in one is refused or has the game's fonts, and is the same on every machine.
- **When to use which,** in [making a HUD mod](../../../hud-mods.md): SVG for signs and plain shapes, a picture for what is painted.

**Done when** one SVG stands beside the same icon as a PNG at 24, 48 and 96 pixels, at 1080p and 1440p, sharp at each; a mod shows one in a round button; hostile ones are refused with their reason; and its cost is written down.

**Feature docs:** [UI](../../../ui.md), [making a HUD mod](../../../hud-mods.md).
