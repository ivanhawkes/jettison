---
title: 'Saves hold no Jolt state'
description: 'And the project checks only its own code'
date: '2026-11-29'
author: Ivan Hawkes
params:
    completionDate: '2026-11-29'
    due: null
    dependencies: null
    references: null
---

Saves hold no Jolt state, and the project checks its own code only, decided by the user after Jolt's
author answered that its saved state is for trusted data only (jrouwe/JoltPhysics discussion 2265):
a save holds the engine's own records, layout 6, and every load rebuilds its bodies, within a tenth
of a millimetre of the unbroken run ([decided](../../../decisions.md)); the Jolt patch goes, and
three pinned hashes moved for bytes, not state. Fuzzing covers the engine's own loaders, on demand
and out of the gate, seven targets kept and the seven that exercised imported libraries removed; the
sanitisers instrument the project's targets only (`JETTISON_SANITIZE`), with the patches that served
instrumented libraries removed: WAMR's stack frame, ENet's, MikkTSpace's and libktx's method types
([fuzzing](../../../build-and-gates.md#fuzzing))

<!--more-->
