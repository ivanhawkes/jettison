---
title: 'Space out of the shell'
description: 'G01''s second sub-phase, with G01c'
date: '2026-11-18'
author: Ivan Hawkes
params:
    completionDate: '2026-11-18'
    due: null
    dependencies: null
    references:
        - p2-ep-g01-the-generic-shell
---

Space out, a sub-phase of Manifest's G01, the generic shell.

<!--more-->

## Work and exit criterion as met

**Done** 2026-11-18, with what was G01c, since the shell's ship and stations read the system shown
wherever they act, and a split would have needed an interface to delete. The galaxy and its systems,
the system scene, jumps, lanes, transit, cruises and routes, the jump streaks and fade, the galaxy
panel and the orbits' debug lines; stations and their dressing, docking commands, the player's ship,
the traffic, the fleet and the helm, piloting, its cameras and context, the flight panel, the
thruster, buggy, pad-lamp and hum syncs and the cockpit mask; the render test's pilot and jump
stages: all moved to the sample's space layer (`Sample::SpaceLayer`), which attaches lanes, gates,
cruises, the spatial index, steering, the docks and the behaviour trees in the shell's old order, so
their systems step as they did. `App::Game` lost its space hooks (`OpenGalaxy`, `StationOpened`,
`StationsOpened`, `StarterShip`, `FitShip`, `DescribeShip`) and `ShellWorld` all but physics; it
gained the proxies' sync, the entity followed, an entity's name, where a click picks, the load
applied and the shutdown, and `App::Shell` the command line, a resync, the scripts, a game's input
context, a target framed, a sequence played, the pick cleared and whether debug lines are shown. The
shell's orbit camera frames any entity a game marks (`App::OrbitTarget`), and picking and its
outline stay the shell's; each of the shell's frame systems names the one before it, so the sample's
go where the shell's were. The save's `galaxy` and `system` details and its `Shell.State` section,
under that name, are the sample's.
