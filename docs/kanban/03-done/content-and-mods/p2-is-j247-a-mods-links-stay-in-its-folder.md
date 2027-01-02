---
title: 'A mod''s links stay in its folder'
description: 'A link in a mod could open any file of a player''s'
date: '2027-01-02'
author: Ivan Hawkes
params:
    completionDate: '2027-01-02'
    due: null
    dependencies: null
    references: null
---

A link inside a mod's folder was followed wherever it led, so a mod from a stranger could have the game
open any file the player can read.

<!--more-->

The user's, 2 January 2027: "all file access should be through our virtual file system. Yes, block the links."

## What was built

- `Vfs::Mount::confined`: a directory whose links are followed only as long as they stay in it. A lookup, a read and a listing each refuse one that leads out, naming it. What a mod mounts is confined in a Release build (`Host::kModsConfined`), and such a mod is left out with the reason told. A development build leaves it off.
- A set-up as text never takes a file in from outside, in any build: it would have sent the file to others.
- The rule that content is read through the virtual file system alone is in the [coding standards](../../../coding-standards.md#errors). The opens in the engine's and the samples' code were looked through: a model's buffer files were held to the model's folder already, and the rest that go round it read no content: devices, `/proc`, settings, caches, recordings and crash reports.

**What it costs:** some 16 microseconds more for each lookup in an unpacked mod's folder, on the 3900X. A pack has no links, and pays nothing.

**Met by** tests of each way out: a whole path, a way up, a linked directory, a folder whose name begins as the mod's does, and a link to a link; and of what must still work: a link within the mod, and a mod's folder that is itself a link. The suites `vfs`, `app`, `host`, `script` and `ui` pass in Debug and in Release, where the block is on.

**Left:** the path is worked out and then opened, so a program that swaps a file for a link between the two could get past it. A mod cannot make a link, so that takes another program already running as the player, which can read the files itself.
