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
- **A shape to cut others by** (the user's, 2027-01-02): an SVG whose alpha is the mask of any icon, a PNG or an SVG, its colours left unread, and another as its border: round, square with rounded corners, or any shape at all, each drawn at the very pixels it is shown at on this player's screen. A HUD
  of theirs had some icons round and others square with rounded corners, so the shape is a stylesheet's to choose and the icon's file does not know of it. Icon and mask are put together once, into one picture, and drawn as one: a mask by RmlUi's `mask-image` takes a layer
  as large as the screen, [0.27 ms for each](../../03-done/ui-and-localisation/p2-ft-j228-hud-displays-that-react.md#what-it-costs). The sweep of a wait is cut by the same shape.
- **Blended rightly,** in linear light and by premultiplied alpha, held against the same shape as a PNG.
- **A guard rail round what it reads** (the user's, 2027-01-02). As it comes, LunaSVG opens whatever picture an `<image href>` names, anywhere on the disk, and loads the system's fonts. Here its own file reading is taken out, and not only checked before, and a picture
  it names is asked of the VFS as any picture of the document's is: a mod's from that mod's files and the engine's and the game's, never another mod's, the player's own, or the disk. A path with `..`, a whole path, a `file:` or a web address, and a link that leads out of a mod's folder (which the VFS refuses for every file, [J247](../../03-done/content-and-mods/p2-is-j247-a-mods-links-stay-in-its-folder.md)) are refused, with the
  reason in the log and on the screen of the mods, and the rest of the icon is drawn. Text in one has the game's fonts or none, so that it is the same on every machine.
- **Bounds on one from a stranger,** a mod's or a pasted set-up's: its file, its nesting, its copies of copies, the pictures in it and the one it makes.
- **When to use which,** in [making a HUD mod](../../../hud-mods.md): SVG for signs and plain shapes, a picture for what is painted.

**Done when** one SVG stands beside the same icon as a PNG at 24, 48 and 96 pixels, at 1080p and 1440p, sharp at each; the same icons are cut round, square with rounded corners and to a shape of an artist's, with borders to match, by a change of stylesheet alone, a dozen of them costing what a dozen pictures do; a mod shows one in a round button; one that names a picture beside it shows it, and each way out of our folders is tried by a test and refused with its reason, as the ones past the bounds are; and its cost is written down.

**Feature docs:** [UI](../../../ui.md), [making a HUD mod](../../../hud-mods.md).
