---
title: 'GPU objects owned by RAII types'
description: 'Vulkan handles freed by their types, not Destroy()'
date: '2026-12-10'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: null
    references: null
---

Vulkan handles freed by their types, not Destroy().

<!--more-->

## What remains

Each Vulkan handle and VMA allocation is owned by a move-only type that frees it in its destructor,
so declaration order is destruction order. The explicit `Destroy()` chains (fifteen classes, from
`DeviceContext` to `MaterialCache`, about ninety `vkDestroy`/`vkFree` calls) and
`Application::Shutdown`'s backstop go. The handles stay Vulkan's own: an owning type frees one, it
is not a facade over the API ([dependencies](../../../coding-standards.md#dependencies)). The fence
rule stays: what a submitted command buffer can still use is freed only after its frame's fence,
and the owning type names which fence.

Exit criterion: no `Destroy()` on a GPU type and no `vkDestroy`/`vkFree` outside an owning type's
destructor; the smoke tests and reference frames unchanged, with no validation message; the ASan
stages clean; the coding standards' ownership rule rewritten.

## Why

A handle created before its owner holds it leaks when an exception lands between the two, and the
order of teardown lives in code rather than in the types. Tech debt, to be paid soon (the user's,
2026-12-10).
