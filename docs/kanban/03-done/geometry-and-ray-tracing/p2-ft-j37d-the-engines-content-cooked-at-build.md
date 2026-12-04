---
title: 'The engine''s content cooked at build'
description: 'J37''s fourth sub-phase'
date: '2026-11-28'
author: Ivan Hawkes
params:
    completionDate: '2026-11-28'
    due: null
    dependencies: null
    references:
        - p6-ep-j37-geometry-the-cook-and-levels-of-detail
---

The engine's content cooked at build time, J37's fourth sub-phase.

<!--more-->

`source/test/content` staged into the build tree, the dense test meshes generated beside it by
`jettison_test_meshes` (two displaced asteroids of 81,920 and 20,480 triangles and a station kit's
corridor, junction and panel, the same bytes in every build type), and cooked by `jettison_cook` on
every build, the record keeping a run with nothing changed to 0.44 s (1.3 s in the sanitised tree;
3.0 s and 7.9 s cold); render_test, the reference views, the smoke tests and `content.pack` read the
cooked tree, the suites their source fixtures. Two KTX-Software v4.4.2 bugs patched at fetch:
UASTC's rate-distortion pass hashed uninitialised padding, so one cook in six encoded a block
differently, and the writer leaked an entry per texture; `kCookVersion` 2. Exit criterion as met for
this part: a new reference view, `models`, draws the cooked crates and arm with their KTX 2 base
colours (3 pixels at 2% from the uncooked tree's frame), the other 13 views unchanged, no
uncooked-model warning for the engine's content, the smoke tests passing ([the
cook](../../../dense-geometry-and-ray-tracing.md#the-cook), [reference
frames](../../../build-and-gates.md#reference-frames))
