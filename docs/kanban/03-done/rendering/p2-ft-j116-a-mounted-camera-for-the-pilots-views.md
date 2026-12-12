---
title: 'A mounted camera for the pilot''s views'
description: 'A fixed view on a ship, panning at a set speed'
date: '2026-12-13'
author: Ivan Hawkes
params:
    completionDate: '2026-12-13'
    due: null
    dependencies: null
    references: null
---

A view of a piloted vehicle from outside, fixed in its frame, for a game's side, long and cinematic
views; asked for by Manifest's helm (the user's request, 2026-12-13).

<!--more-->

**Built.** `Scene::MountedCamera` (`CameraRigs.h`): an eye and a focus in the target's frame, its
rotation followed with the chase camera's lag, and an optional pan about the target's up through the
focus, all the way round or swinging over an arc, at a rate that can change as it runs.
`PilotCameraComponent` holds one beside its chase and cockpit rigs, shown by `PilotView::Mounted`
([scene](../../../scene.md)).

**Decided.** One mounted rig whose settings a game replaces, rather than a list of named views in the
engine: which views a ship has, their names and which a button reaches are the game's content.

**Met.** The `scene` suite places the rig, turns its target, pans it round and over an arc, and eases a
pilot camera to it and back. Manifest's helm is its consumer (its L95).
