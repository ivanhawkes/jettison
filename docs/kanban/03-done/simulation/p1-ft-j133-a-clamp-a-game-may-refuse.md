---
title: 'A clamp a game may refuse'
description: 'A rule for which vehicles a berth will hold'
date: '2026-12-25'
author: Ivan Hawkes
params:
    completionDate: '2026-12-25'
    due: null
    dependencies: null
    references: null
---

A game's own rule for whether a vehicle within a berth's clamp reach is clamped.

<!--more-->

Provisioned for Manifest's L130, landing gear on its ships: the docks clamp any vehicle in reach, so a game cannot keep
one off its clamps because its [gear](../../../physics.md#a-vehicles-moving-parts) is not out.

**Done when** `Dock::Control` holds a `clamp` rule beside `admit` and `rank`; a vehicle it says no to keeps its berth
and is clamped once it says yes; and with none set every other dock case is unchanged.

## Built

**Done 2026-12-25** as above. The rule is asked each step of a vehicle in reach, one the docks fly or its pilot does, and
answers yes or no with no reason: nothing was asked for that could be refused, and the vehicle's game knows why. `Park`
does not ask it. Nothing new is saved, and no pinned hash moved.

Manifest's landing gear, the first game to have both the docks and a vehicle's moving parts, needed two things more:

- **The order of `parts`** ([physics](../../../physics.md#a-vehicles-moving-parts)). It runs after `spatial` and before
  `steering`, which reads the body shapes it changes; with the docks and the parts both attached the two were left to
  registration order. The edges hold only where a world has those systems (`afterIfRegistered`).
- **`App::PoseParts` for the parts themselves** ([animation](../../../animation.md#a-vehicles-gear-and-hatch)), for a vehicle a
  server streams, which is in no snapshot.

**Met:** the `dock` suite sets a destroyer down on its berth with the rule saying no, finds it still `Inbound` with the
berth its own and no `Landed`, and finds it docked the step after the rule says yes; every other dock case is unchanged.

**Feature doc:** [docks](../../../docks.md#dock-control-a-game-decides).
