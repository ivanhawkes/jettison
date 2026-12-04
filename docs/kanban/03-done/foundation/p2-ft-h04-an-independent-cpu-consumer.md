---
title: 'An independent CPU consumer'
description: 'A non-space consumer through the host'
date: '2026-11-18'
author: Ivan Hawkes
params:
    completionDate: '2026-11-18'
    due: null
    dependencies: null
    references:
        - p2-ep-j97-neutral-sdk-and-manifest-integration
---

Independent CPU consumer, for Manifest's H04 (1).

<!--more-->

**Exit criterion:** A non-space CPU consumer defines, steps, saves, loads and tears down through the
public host, with no galaxy, transform or star system. **Done** 2026-11-18: `source/test/consumer`
fetches the engine with `JETTISON_PRESENTATION` off and Vulkan refused, and runs a race (a `Piece`
definition read from its own content directory, a `Token` component, a `Place` command, a stepped
system that rolls the world's generator) through `Host::Session`: a second session from the same
seed and commands reaches the same state hash, a third loads the save and reaches it too, and
teardown runs world before game. Its link line names no presentation library and no sample content;
it needs an explicit `JETTISON_SOURCE_DIR` or `JETTISON_GIT_TAG`, the `main` fallback gone. It is a
manual check, not a gate stage (a second fetch of the dependency set).
