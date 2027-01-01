---
title: 'A figure for a gear screen'
description: 'A character in a panel, over any background'
date: '2027-01-02'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: null
    references:
        - p4-ft-j146-more-than-one-view
        - p2-ft-j228-hud-displays-that-react
---

A gear screen shows the player's own character, turning, in what they have just put on. The same does for a small figure of a target in a HUD.

<!--more-->

## What there is

A camera of the scene draws [onto an image of a document](../../../ui.md#a-view-in-a-document), as `scene/item.yaml` and `ui/item.rml` do with a figure that turns. At 306 by 408 in every frame it costs 0.15 to 0.2 ms ([roughly](../../../rendering.md#views)). So a game can make a plain gear screen today: a second figure stood out of sight, with lamps of its own, and a camera on it.

## What remains

- **Any background.** The picture is a whole rectangle with the scene behind the figure. To stand over a panel, or the game itself, it needs to come with its background left out, with soft edges on hair and glass.
- **Light of its own,** the same wherever the game is. The figure stands in the game's scene: to be checked is what the sun, the sky and a haze do to it there.
- **The same clothes and gear as the player,** kept in step, with cloth and hair that do not fly as the figure is turned: an example in the test content, and a page on how a game does it.
- **Turned and brought nearer** by mouse and by pad, from the document.
- **A mod's screen may show one** that the game offers by name. A `screen:` image is refused in a mod's document now, which the user's [trust of mods](../../../files-and-mods.md#how-far-a-mod-may-go) does not ask for; the game still says which there are.

## Why

The user, 2027-01-02, of the live figure of the target in a HUD of theirs: not needed there, but a gear screen might want it.

**Done when** a figure in the test content changes its gear in a panel with the game seen behind it, is turned by mouse and pad, looks the same by day and by night, and costs 0.3 ms at most at 600 by 800 on the RTX 5070 Ti (a guess, to be measured).

**Feature doc:** [UI](../../../ui.md#a-view-in-a-document).
