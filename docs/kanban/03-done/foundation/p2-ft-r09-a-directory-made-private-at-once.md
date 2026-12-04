---
title: 'A directory made private at once'
description: 'Stage 5 review: its mode set as it is made'
date: '2026-11-25'
author: Ivan Hawkes
params:
    completionDate: '2026-11-25'
    due: null
    dependencies: null
    references:
        - p2-ep-j97-neutral-sdk-and-manifest-integration
---

A directory made private from the start, for Manifest's Stage 5 review.

<!--more-->

Four gaps Manifest's Stage 5 cross-review found (2026-11-25), each provisioned here.

**Exit criterion:** `CreateDirectoriesDurably` made a directory with the default mode, so a caller
changed it afterwards, and a flush that failed between the two left it as made, open to everyone,
and taken as already there on the next run. **Done** 2026-11-25: it takes the permissions to make
each directory with, under the umask, the default every permission as before.

**Met:** the `core` suite makes two directories 0700 under one left 0750, and through `new/..` makes
`new` and `made` 0700 and leaves the one named twice as it was.
