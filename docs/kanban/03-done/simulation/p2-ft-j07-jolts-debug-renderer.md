---
title: 'Jolt''s debug renderer'
description: 'Each body drawn through debug draw'
date: '2026-11-28'
author: Ivan Hawkes
params:
    completionDate: '2026-11-28'
    due: null
    dependencies: null
    references: null
---

Jolt's debug renderer through debug draw, J07's row.

<!--more-->

`SnapshotPicker::DrawBodies` draws each body of a frame by Jolt's own `Shape::Draw`, in wireframe,
compound parts and offsets where Jolt has them, placed between the two newest snapshots as a pick
is, so presentation reads no simulation state; the dev tools' *Physics bodies* checkbox (the Scene
panel) or the console's `bodies [on|off]` turns on the `shell.bodies` frame system, coloured by
motion type, and nothing is drawn or made while it is off; `scripts/capture.sh --ground` captures
the ground sample. The physics suite counts a box's, a mesh's and an offset compound's segments; the
reference views and the smoke test unchanged on lavapipe ([physics](../../../physics.md), [the app
shell](../../../app-shell.md))
