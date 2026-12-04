---
title: 'System scenes and layers'
description: 'Phase 6b'
date: '2026-11-11'
author: Ivan Hawkes
params:
    completionDate: '2026-11-11'
    due: null
    dependencies: null
    references:
        - p2-ep-ph06-star-systems-and-galaxy
---

Phase 6b, system scenes and layers.

<!--more-->

## Work

Done 2026-11-11. `SystemScene` builds a star system's scene onto a `Scene`, around what a scene file
authored or from the system alone (`Scene::LoadSystem`, `--system`): each body no entity of the file
presents gets an entity looking as its kind does (a sun on the star, a sphere the body's size, a
hull for a station, a ring marker in the effects layer for a jump point), a scene with no sky one
seeded from the system's name, and one with no active camera an orbit camera on the first station.
What it builds is a `BuiltComponent`, which the writer leaves out, so a saved scene is the file that
was loaded. It places the bodies (the celestial sync moved from `app`), and makes the traffic layer
from the simulation's snapshots: a proxy from a factory the game supplies for each entity in them,
destroyed with its children when the entity leaves (`scene` now depends on `sim`, and reads its
snapshots alone). Layers are a `layer` in the scene file, inherited by children; one hidden
(`Scene::SetLayerVisible`, the dev tools' Scene panel) is neither drawn nor lit by.

## Exit criterion

Met: `halcyon.yaml` alone builds an entity for every body, each at its orbit's position at three
times, the station moving about the planet at 7.7 km/s with the camera on it; the orbit scene builds
only the gate it does not present, and both render, the orbit scene in the smoke test under
validation.
