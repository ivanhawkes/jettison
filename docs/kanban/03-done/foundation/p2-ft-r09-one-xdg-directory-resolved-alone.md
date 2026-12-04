---
title: 'One XDG directory resolved alone'
description: 'Stage 5 review: ResolvePaths per directory'
date: '2026-11-25'
author: Ivan Hawkes
params:
    completionDate: '2026-11-25'
    due: null
    dependencies: null
    references:
        - p2-ep-j97-neutral-sdk-and-manifest-integration
---

One XDG directory resolved alone, for Manifest's Stage 5 review.

<!--more-->

Four gaps Manifest's Stage 5 cross-review found (2026-11-25), each provisioned here.

**Exit criterion:** `ResolvePaths` resolves all four directories, so a program writing only
configuration needed HOME or every XDG variable. **Done** 2026-11-25: `ResolvePath`, one directory,
needing HOME only when its own variable is not absolute.

**Met:** the `platform` suite resolves configuration from its variable alone and refuses the cache
with neither.
