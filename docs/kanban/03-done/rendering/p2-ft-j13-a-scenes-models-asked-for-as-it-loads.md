---
title: 'A scene''s models asked for as it loads'
description: 'IRenderer::PrefetchScene'
date: '2026-11-27'
author: Ivan Hawkes
params:
    completionDate: '2026-11-27'
    due: null
    dependencies: null
    references: null
---

A scene's models asked for as it loads, J13.

<!--more-->

`IRenderer::PrefetchScene`, and the shell holding the scene behind a full fade until its model files
are in, 5 s at most, `Shell::SceneReady` for a game to wait on; the reference views unchanged and
the smoke test's reload passing ([rendering](../../../rendering.md#models-and-textures))
