---
title: 'A lock''s holder named'
description: 'FileLock records its process and program'
date: '2026-11-27'
author: Ivan Hawkes
params:
    completionDate: '2026-11-27'
    due: null
    dependencies: null
    references: null
---

A lock's holder named, J34.

<!--more-->

`FileLock` writes its process ID and program name into its file, and `FileLock::HolderOf` reads them
for a refused caller's message ([persistence](../../../persistence.md#a-locks-holder))
