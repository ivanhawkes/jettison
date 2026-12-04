---
title: 'A cooked model''s cost in a scene'
description: 'J43''s two loose ends from its cross-review'
date: '2026-12-01'
author: Ivan Hawkes
params:
    completionDate: '2026-12-01'
    due: null
    dependencies: null
    references: null
---

A cooked model's cost within a scene, J73, J43's two loose ends from its cross-review, done in two
lanes.

<!--more-->

Models unloaded within a scene (its F10): a model, file or shape, that no draw or prefetch has asked
for in `ModelCache::kModelIdleFrames` (300 frames, five seconds at 60) is released while the scene
runs, through the retirement the cache already had, so its buffers and pinned pages wait out the
frames in flight and a new model finds room (`e61ff05`). A page file's first read by range (its
F12): the page file gives its head's length after its magic, and a model's load reads its head
(`Geometry::ReadMeshletHead`, whose checks `ReadMeshletFile` shares) and its pinned pages by range,
adjacent pages in one read; `Cook::kCookVersion` 11 cooks every page file again (`404fc4e`). Exit
criterion as met: the render suite fills a 3-slot pool with three cooked models, a fourth drawing
indexed, removes them, and after the idle frames the fourth added again draws by meshlets; and,
counted by `Vfs::FileSystem::BytesRead`, each of the 13 cooked test models' loads reads its head and
pinned pages alone (station-hab's head 301,068 bytes of 7,120,440). Revised the same day at the
user's word: an idle model is no longer released at once but stays loaded until memory needs its
room (`ModelCache::EvictIdle`, the longest unresolved first: for a new model's pinned pages, for
pages the view wants, or for the budget), and the suite's case now leaves two of the three idle for
twice the idle frames with the pool still full, and adds the fourth, which takes an idle one's slot
and draws by meshlets while the one still drawn keeps its own ([models and
textures](../../../rendering.md#models-and-textures))
