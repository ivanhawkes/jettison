---
title: 'The shell started through a session'
description: 'A game''s world composed once, as Host::Game'
date: '2026-11-27'
author: Ivan Hawkes
params:
    completionDate: '2026-11-27'
    due: null
    dependencies: null
    references: null
---

The shell started through a session, J30: a game's world composed once, as a `Host::Game`, and
started by its server, its tests and its client alike (neutral SDK)

<!--more-->

## As provisioned for Manifest

The shell started through a session, the roadmap's J30, so a game drawn on screen composes its world
once, as its server and tests do, before Manifest's graphical client (2026-11-27):

**Manifest task (stage):** L15, the graphical client

**Exit criterion:** The rendered shell starts its world through `Host::Session`, so one set of
start-up hooks serves a game's server, its tests and its client. **Done** 2026-11-27:
`RunRenderApplication` takes the game's `Host::Game` beside its `App::Game` and starts it in the
resources stage over the asset tree's read-only mounts, a mod under its identifier; the world is the
game's alone, the shell adding only the scripts' definitions in the content phase and the physics
components a pick reads in the snapshots. `App::Game` loses `LoadDefinitions`, `Define` and
`ShellWorld`; a failed start is a `Host::StartupError` naming its phase. With no world given the
shell's own is physics alone ([the game a program
composes](../../../app-shell.md#the-game-a-program-composes)).

**Met:** the `app` suite starts a game's world through the shell and finds its initial state, and
names the content phase of one that fails; the ground sample's `GroundWorld` starts through a
session in the `sample-ground` suite and in `ground`, and the render test's scenes on the shell's
own world, both in the smoke test.
