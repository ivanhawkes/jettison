---
title: 'Fault injection under durable writes'
description: 'System calls through a private table'
date: '2026-11-28'
author: Ivan Hawkes
params:
    completionDate: '2026-11-28'
    due: null
    dependencies: null
    references: null
---

Fault injection under the durable writes, J33.

<!--more-->

`File.cpp` makes its system calls through a private, constant-initialised table
(`core/src/SystemCalls.h`) that only a test changes; the core suite fails each in turn (the
partial's open, a write, a short then failed write, the file's fsync and close, the rename, the
directory's open and fsync, mkdir) under `WriteFileDurably`, `WriteNewFileDurably` and
`CreateDirectoriesDurably`, and each throws naming the path with no partial left and the old file as
it was; a failed directory flush after the rename leaves the new file, which `File.h` now says
([persistence](../../../persistence.md))
