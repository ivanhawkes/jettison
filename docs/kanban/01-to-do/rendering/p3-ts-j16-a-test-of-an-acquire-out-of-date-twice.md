---
title: 'A test of an acquire out of date twice'
description: 'The recreate loop and its failure after 8'
date: '2026-11-25'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: null
    references: null
---

A test of the renderer's recreate loop when the swapchain is out of date, and of its failure.

<!--more-->

## What remains

A test of the renderer's recreate loop when the swapchain is out of date, and of its failure after
`kMaxRecreates` (8) tries (`source/engine/render/src/vulkan/Renderer.cpp`).

## Why

That branch is not covered: it needs fault injection under the Vulkan layer, which the engine lacks.
Taken up when the branch is needed, if ever.

**Feature doc:** [rendering](../../../rendering.md).
