---
title: 'Test content in the standard''s layout'
description: 'The art standards'' layout for the test content'
date: '2026-11-29'
author: Ivan Hawkes
params:
    completionDate: '2026-11-29'
    due: null
    dependencies: null
    references: null
---

The test content in the standard's layout, J67, placed by the user the same day.

<!--more-->

The thirteen materials flat under `materials/` are in class folders as the [art
standards](../../../../../manifest/docs/art-standards.md#names) have them: `trims/` (`hull`, `deck`,
`panels`, `panel-trim`), `effects/` (`lamp`, `lamp-blinking`, `beacon`, `engine`, `glass`,
`glass-amber`), `planets/` (`gas-giant-a`, `habitable-earthlike-a`) and `debug/` (`slots`), beside
the `characters/`, `props/` and `stations/` J65 began; the panel textures are
`textures/trims/panels/`, every texture now under `textures/<class>/<asset>/`. The scenes, the docs
and `scripts/make-sample-textures.py` name the new paths. The [content-file
rule](../../../coding-standards.md#content-files) points at the art standards, keeping the engine's
exceptions (shader programs, fonts, and textures checked in as KTX 2). The render suite's check of
the shipped materials walks the class folders, so it now covers the nine already in them too, their
textures read from the cooked tree. Exit criterion as met: the nineteen reference frames are
unchanged to the pixel, and the render, geometry, cook, app and scene suites pass ([samples and test
consumers](../../../sample-game.md))
