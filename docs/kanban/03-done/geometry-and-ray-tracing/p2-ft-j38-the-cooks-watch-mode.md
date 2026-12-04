---
title: 'The cook''s watch mode'
description: 'Sources cooked again as they change'
date: '2026-11-28'
author: Ivan Hawkes
params:
    completionDate: '2026-11-28'
    due: null
    dependencies: null
    references: null
---

The cook's watch mode, J38, placed by the user the same day.

<!--more-->

`Platform::DirectoryWatcher` (inotify, a tree with its new and moved-in directories, an overflow
reported as the root and the tree watched again, behind a private implementation a Windows one can
follow); `jettison_cook <source> <output> --watch` cooks once, then the same one-shot cook again
after 250 ms quiet, so the record decides what is cooked, skipped or deleted, references included; a
source that fails is reported and its outputs kept while the watch carries on; SIGINT and SIGTERM
stop it. Sources are cooked on the tool's own threads, one per hardware thread, the report and
record in source order; libktx's first compression runs alone, since it starts its encoder behind an
unlocked flag. An output tree that is, holds or lies inside the source tree is refused in both
modes. Exit criterion as met: the cook suite edits, adds, saves through a temporary file and a
rename, renames and deletes sources in a temporary tree, adds a file in a new directory and edits a
buffer alone, each followed by the output within a bounded wait, and a half-written glTF keeps its
outputs until it is whole; render_test drawing a watched tree swapped its crates for the arm 0.7 s
after the source was replaced, with no restart ([the
cook](../../../dense-geometry-and-ray-tracing.md#the-cook), [watching a
directory](../../../runtime.md#watching-a-directory))
