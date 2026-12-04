---
title: 'Layout and scaffolding'
description: 'Phase 1'
date: '2026-11-10'
author: Ivan Hawkes
params:
    completionDate: '2026-11-10'
    due: null
    dependencies: null
    references:
        - p2-ep-ph00-the-first-plan-phases-0-to-13
---

Phase 1, layout and scaffolding.

<!--more-->

## Work

Done 2026-11-10. The module tree, `jettison_add_module`, the existing code moved into
`core`/`app`/`render`/`animation` (the scene parked in `render`, see
[architecture](../../../history/architecture-notes.md#from-architecture)), a stub for every in-scope
module, doctest and CTest, `Jettison::Engine` and the consumer check, EnTT at v4.0.0.

## Exit criterion

Met: the gate is green, every module has a passing suite (25 CTest tests), and
`source/test/consumer` links `Jettison::Engine` through FetchContent. The install export waits on
its dependencies ([build and gates](../../../build-and-gates.md#consuming-the-engine)).
