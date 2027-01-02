---
title: 'A team of five to play'
description: 'One player, five characters, a fight in a hall'
date: '2027-01-02'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: null
    references:
        - p2-ft-j228-hud-displays-that-react
        - p6-ft-j229-aimed-actions-and-macros
---

A small scene to play, where one player has a team of five and one key has each of them do their own part. It shows [displays that react](../../03-done/ui-and-localisation/p2-ft-j228-hud-displays-that-react.md) and [aimed actions and macros](p6-ft-j229-aimed-actions-and-macros.md) at work together.

<!--more-->

## The measure

The user's, from World of Warcraft (2027-01-02): five characters at once through every dungeon, one key sent to all five and each answering in its own way. The tank holds the enemies with two abilities and a patch of ground that hurts them, and heals a
friend to draw those out of its reach. The ranged ones each work through a rotation, and a healer heals. Or a pull by line of sight: the team stands behind a pillar, and the casters must come round it to see them.

## What remains

- **One program, one player, five characters.** The player steers one, the others follow and keep their places, and the player may step into another. No window or key has to be sent on by anything outside.
- **The same key, five answers,** each character's own list for it ([J229](p6-ft-j229-aimed-actions-and-macros.md)), some sent to all and some to one. What the mouse is over, in the hall or
  in the five's frames, is who it is for: each character's list or script is told whether to help, hurt or ignore them.
- **Enemies worth it,** in one hall with a pillar: some that strike close by and some that cast. Each goes for whoever has drawn it most, and a caster that cannot see its target walks until it can.
- **The HUD, by rules alone:** the five's frames with health, resource and waits; who is next to need help; who each enemy is on.
- **Its rules of play are the scene's own,** in the sample or the test content: threat, healing and abilities are no part of the engine. Plain shapes and the figures there are will do.

## If it is ever wanted

**Five programs side by side,** each with one character, joined to one world, and a program outside that lays out their windows and sends each key to all five. The user did it so, with software made for it. A stretch at best (theirs): on Wayland no program
may send keys to another's window, so each game would have to take them by a door of its own, as `--listen` is for [commands](../../../app-shell.md#what-every-game-can-tell).

## Why

Each piece has its tests, and none of them says whether it is good to play. This does, and it makes a film for the devlog.

**Done when** one player clears the hall with the five by a handful of keys, once by standing and fighting and once by the pillar, with the HUD a mod of documents and rules alone.

**Feature doc:** [UI](../../../ui.md#actions-contexts-and-bindings).
