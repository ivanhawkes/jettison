---
title: 'Two copies into one buffer in order'
description: 'A race between meshlet group tables'
date: '2026-12-30'
author: Ivan Hawkes
params:
    completionDate: '2026-12-30'
    due: null
    dependencies: null
    references: null
---

A race between two writes of a meshlet group table.

<!--more-->

## Why

One smoke run of three on an RTX 5070 Ti said `SYNC-HAZARD-WRITE-AFTER-WRITE` in `field.yaml` (2026-12-30): two copies into the asteroid's meshlet buffer.

## What it was

A true race, and of the same bytes: the 89 entries of the model's [group table](../../../rendering.md#streaming-meshlets).

- **The first write** is a frame's, which marks the groups again as pages come and go (`MeshletStreamer::RecordUploads`).
- **The second** is ahead of a later frame. The scene is loaded again in a pool of 8 slots, a model's pinned pages take slots of the asteroid's, and `MeshletStreamer::Add` marks its groups again.
- **Between them** `DeviceContext::CopyBuffers` had a barrier that named no access. That is enough for a write after a read, which it was made for, and not after a write. The device could leave the older table there, by which groups
  are drawn from slots that hold another model's pages.

It takes a frame still in flight that placed a page of the model, so it comes and goes.

## What was built

The barrier names the write, as the streamer's own does. It covers every copy that goes through there, the page pool's too.

## Exit criterion, met

**A test makes it at will** (`CopyBufferTests.cpp`): two copies over the same bytes, and the validation layer's errors counted. It failed before with the same message, and passes. The render suites pass. The field itself was not made to show it again:
three runs on lavapipe without the change had none.

**Feature doc:** [streaming meshlets](../../../rendering.md#streaming-meshlets).
