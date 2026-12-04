---
title: 'jettison_use_shared_assets when fetched'
description: 'The assets directory from jettison_assets'
date: '2026-11-27'
author: Ivan Hawkes
params:
    completionDate: '2026-11-27'
    due: null
    dependencies: null
    references: null
---

`jettison_use_shared_assets` from a fetching game: the assets directory read from the
`jettison_assets` target's `JETTISON_ASSET_DIRECTORY` in place of a variable of the engine's own
scope, which Manifest worked around; the consumer project, with `CONSUMER_ASSETS=ON`, calls it and
checks the staged assets ([build and gates](../../../build-and-gates.md#the-consumer-check))

<!--more-->
