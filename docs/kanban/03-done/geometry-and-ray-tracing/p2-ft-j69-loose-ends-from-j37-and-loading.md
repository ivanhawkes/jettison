---
title: 'Loose ends from J37 and loading'
description: 'J37''s loose ends and the loading hardening'
date: '2026-11-29'
author: Ivan Hawkes
params:
    completionDate: '2026-11-29'
    due: null
    dependencies: null
    references: null
---

Loose ends from J37 and the loading hardening, J69, placed by the user the same day: a step refuses
what the game wrote that Jolt would assert on, as the load refuses a save's (a body's place past
Jolt's broad phase, a turn that is no rotation, a velocity whose square a float cannot hold; new
bodies too), throwing `std::invalid_argument` before anything changes
([physics](../../../physics.md)); `InstallCrashHandler` makes its directory before it returns under
the address sanitiser, and the platform suite joins the gate's sanitised run; `cook-record.yaml` is
kept out of `content.pack` by naming the test content's directories (the `test_content_pack` test);
`jettison_cook`'s exit codes are tested (`cook_cli`). The asteroid views' bright fragments and
banded crater rim are not shadow acne: captured with shadows forced on and off, the fragments are
sun-facing bumps of the rock's underside that the main lobe's shadow reaches only in part, and the
rim's teeth are the generated mesh's, the same with shadows off, so nothing changed. And the load
refuses a local frame's world more than a millimetre from where its rails put it at the save's time,
which `Sim::WorldService::Load` is now given (decided by the user), so the first step cannot carry
its bodies the whole way at once ([physics](../../../physics.md#determinism-and-saves)). Exit
criterion as met: the physics suite refuses each value a step or a load would hand Jolt to assert
on, the moved lift's world among them, and the platform suite passes under the sanitisers

<!--more-->
