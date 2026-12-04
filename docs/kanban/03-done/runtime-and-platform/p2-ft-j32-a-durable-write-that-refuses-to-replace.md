---
title: 'A durable write that refuses to replace'
description: 'renameat2 with RENAME_NOREPLACE'
date: '2026-11-27'
author: Ivan Hawkes
params:
    completionDate: '2026-11-27'
    due: null
    dependencies: null
    references: null
---

A durable write that refuses to replace a file, J32.

<!--more-->

`WriteNewFileDurably` decides it in the rename itself (`renameat2`, `RENAME_NOREPLACE`) and throws
`FileExistsError` naming the path
([persistence](../../../persistence.md#a-write-that-refuses-to-replace))
