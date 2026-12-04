---
title: 'Frame and save metadata seams'
description: 'Neutral frame identity and save metadata'
date: '2026-11-18'
author: Ivan Hawkes
params:
    completionDate: '2026-11-18'
    due: null
    dependencies: null
    references:
        - p2-ep-j97-neutral-sdk-and-manifest-integration
---

Frame and save metadata seams, for Manifest's A01 (3).

<!--more-->

**Exit criterion:** Neutral frame/partition identity and game save metadata sections, with
migrations that preserve the existing fixtures. **Done** 2026-11-18
([decided](../../../decisions.md)): `Sim::InFrame`, `kNoFrame` and `Sim::FrameId` in place of
`InSystem`, `kNoSystem` and `SystemId`, a frame the game's partition and none for a game of one, the
snapshot's sample carrying it as `frame`; the world's version 4 renames the component, and
`InFrame`'s own chain (version 2, which `RegisterComponent<T>()` now takes from a type's static
`Migrations()`) its field. `SaveInfo::details`, the game's key and value strings, replace `galaxy`
and `system`, the save game's version 2 moving a version 1 save's into them, and the shell writes,
lists and checks its own as `galaxy` and `system`. `replay-layout3.save` (a world of version 3 of
`Sim.InSystem`) and `save-v1.save` load unchanged, the sim suite turns this build's save back into
version 3's names and loads it as `InFrame`, and the round trip of a save's details holds keys of no
space game. The eight pinned hashes moved with the version and the names alone: with the world
written as version 3 under the old names, every one passed at its old value.
