---
title: 'Scripts for mods and trees'
description: 'Snapshots read, tree tasks, reloads, fuel'
date: '2026-11-26'
author: Ivan Hawkes
params:
    completionDate: '2026-11-26'
    due: null
    dependencies: null
    references: null
---

Scripts, J04: a handler reads the snapshot, a script answers a tree's task, a rebuilt module is
loaded again, the fuel a call used is counted, and a script's reasons are its own; `wamrc` in the
devenv, AOT dropped (neutral SDK)

<!--more-->

## As provisioned for Manifest

Scripts, the roadmap's J04: what a mod's script needs to look around, to act for an NPC's tree, and
to be written quickly. No Manifest task consumes them yet:

**Manifest task (stage):** None yet; Manifest's L39, policy scripts, is the first consumer

**Exit criterion:** A script saw only the events it was given and an option's inputs, no tree could
call one, a rebuilt module needed a restart, the fuel a call used was not known (WAMR keeps it to
itself), and a script's own reasons were decided and not built. **Done** 2026-11-26:
`read:<Component>` grants a handler `jettison_read_<Component>`, an entity's copy of a component the
world shows, from the newest stepped snapshot the game gives (`ScriptHost::ReadFrom`), which an
input may not call; a definition's `tasks` answer a tree's tasks through `ScriptHost::Task` and
`HaltTask`, each tick on a fresh instance inside the step, keeping only the tree's memory, its
commands applied at once from the sender the game names; `ScriptHost::ReloadChanged` loads again a
script whose module changed, keeping its keys, the old one kept when the new does not load, called
by the shell where it hot-reloads resources; `ScriptStatus` counts the fuel of the last and the
dearest call, which the console prints, through `source/external/wamr/fuel-left.patch`; and a reason
in a script's command is keyed `reason.script.<script>.<name>` by the host. Scripts compiled ahead
of time were dropped, by the user: WAMR's compiled code counts no fuel; `wamrc` is in the devenv
(`nix/wamrc.nix`). No saved format changed ([scripts](../../../scripts.md)).

**Met:** the `script` suite, in C and in Rust, reads a ship's hold from a snapshot and not the world
after it, finds none for a ship without, and traps a read in an input; refuses a read of a component
the world does not show; ticks a task three times to success with the tree's memory and its command
applied at once as the trader, fails it at its third tick, halts it and traps it with its memory
kept; reloads a module rebuilt and keeps the one before a module that does not load; finds the fuel
a call used is the least it runs on, and all of it out of fuel; and keys a script's reason under its
name, refusing an engine's.
