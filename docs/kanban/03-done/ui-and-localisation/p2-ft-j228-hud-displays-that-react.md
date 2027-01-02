---
title: 'HUD displays that react'
description: 'Rules for when a display shows, and how'
date: '2027-01-01'
author: Ivan Hawkes
params:
    completionDate: '2027-01-02'
    due: null
    dependencies: null
    references:
        - p0-ft-j224-screens-of-a-mods-own
---

A [HUD mod with no code](p0-ft-j224-screens-of-a-mods-own.md) shows a value. With rules it shows when it matters: a bar that lights up as it runs low, an icon that wakes as its ability is ready.

<!--more-->

## The measure

The user's own set-up in World of Warcraft, made in WeakAuras (2027-01-01). What is built has to be able to make it, by a document and rules alone:

- **Wings** either side of the player's figure: two large curved bars, one of health and one of mana, each lit up when it is close to critical.
- **Curves of five or six icons** round the wings, the abilities that count most, each with its wait running down and a sign as it is ready.
- **Frames for a group and for a raid,** a row or a cell a player: name, health, what ails them, who is out of reach; another layout as the group grows.
- **Chat and meters** dragged to where they are wanted.

The user's words on it since (2027-01-01 and 02): they want no addons written, but the engine able to have them written; and of the two forms of their set-up, wings and plain arcs, they like the wings.

## What was built

- **What a game publishes:** `Ui::Amount` and `Ui::Wait`, whose share and time left are fields a document reads, and lists whose rows are read by their `id`. A wait moves by itself with nothing sent ([UI](../../../ui.md#the-forms-of-what-is-published)).
- **Rules in the document:** `data-rule-low="health.share < 0.25; until: health.share > 0.3; least: 0.5; sound: low.ogg"`, and `data-rule-shown`, over RmlUi's own expressions ([UI](../../../ui.md#rules-in-a-document)). One that is wrong is left out by its line and why, in the log and on the screen of the mods.
- **Pieces, by what is drawn already:** the functions `arc`, `sweep` and `along`, and `ui/hud.rcss`. A picture fills by its alpha, in four directions, by RmlUi's `progress`. No pass was added ([making a HUD mod](../../../hud-mods.md#bars-sweeps-and-arcs)).
- **A set-up as text,** out and in on the screen of the mods and the console, shown with what it asks for first ([files and mods](../../../files-and-mods.md#a-set-up-as-text)).
- **A guide for an author,** [making a HUD mod](../../../hud-mods.md), with what it cannot do.
- **The measure in plain shapes,** `source/test/mods/wings`, over the ground sample's [drill](../../../sample-game.md#the-drill).

## What was decided

In [decisions](../../../decisions.md#ui-input-and-localisation): a rule is an attribute of its element and gives it a class; how it stands is its row's, by the `id`; it stays on while either mark says so, and its least time holds both ways; an arc and a sweep are functions and not elements; 500 rules a document.
And [there](../../../decisions.md#files-packs-and-mods): a set-up is a mod's pack in base64, and a mod of its own.

## What it costs

On a busy machine, 2027-01-02, so near: to be timed again on a quiet one.

- **A hundred rules** at rest cost nothing that could be measured, and 40 µs in a frame that tells all of them of a change (Debug). A group that is hidden is not laid out or drawn, and its rules cost the same when told.
- **The whole of the test mod** with a raid of 25, at 2560x1440 on a 5070 Ti: 0.09 ms of the graphics card's, and 0.9 ms of the main thread's in Debug while every value moves each frame.
- **An arc's mask** is 0.27 ms there, as a layer is the screen's size whatever it holds. A picture that fills needs none.

## Done when, and how it is met

- **The set-up stands in the test content with no script:** `source/test/mods/wings`, looked at in 1920x1080 and 2560x1440.
- **Its wings light and go out at their marks without flickering:** `DrillTests.cpp`, over two bouts whose values shake over each mark: a wing turns once at each mark each way, where one mark alone would have turned more often.
- **It goes out as text and back in to the same thing:** `SetupTextTests.cpp`, file by file and byte by byte, and the same text from what came in. Broken, cut and hostile text is refused there.

Not tried: a sound heard aloud, the desktop's own clipboard (the UI's own was used), and a gamepad.

## What a real set-up still lacks

Read off the user's own in World of Warcraft, each to become a card or not:

- **Additive blending:** light that adds to the game behind it. The overlay blends premultiplied alpha, so what is drawn with an alpha of 0 adds; it wants a filter of our own, `add()`, which keeps the colour and writes that alpha: a step in `overlay_filter.frag`, one in `OverlayRenderer.cpp` and its name in `RmlInterfaces.cpp`. `brightness()` does not stand in, as its colour is held to its alpha.
- **Another page of buttons while Alt is held:** a mod hears a key of its own pressed, and not held or let go; a document reads no key at all.
- **A list sorted by a value:** a document has the rows in the game's order. A script may sort rows of its own.
- **Names and health bars over things in the world,** and numbers that rise from what was hit: no mod is told where on the screen a thing is, and a row that goes gives its element to the next, so none fades out as it leaves.
- **Buttons on a panel,** pressed by the mouse: a panel takes no input, and only a script's window does.
- **A map:** a mod is refused a `screen:` picture, so it cannot show one that the game draws.
- **A set-up for each character:** the list of mods and the places of panels are the player's.
- **One font and size over everything:** a mod's looks reach the game's screens and not another mod's panels.
- **A part written once and used twice,** as a wing for the player and for the target: RmlUi's templates are refused to mods, having one table of names.
- **A set-up pasted is there at the next start,** as a mount is made at a start alone.
- **A mask of its element's size** and not the screen's, for arcs by the dozen.

A maker in the game, where the player adds a display, sets its rules and sees it at once, is apart from this and by far the largest part. It writes the same files.

**Feature docs:** [making a HUD mod](../../../hud-mods.md), [UI](../../../ui.md), [files, packs and mods](../../../files-and-mods.md).
