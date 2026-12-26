---
title: 'Particles with pictures'
description: 'Textures, and pictures that play in turn'
date: '2026-12-27'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: null
    references:
        - p4-ep-j145-richer-particles
---

A particle drawn from a texture, or from a sheet of them played over its life.

<!--more-->

## What remains

- **A texture** from the [bindless table](../../../rendering.md#materials-and-programs), tinted and faded as the dot
  is, and turned by each particle's own share.
- **A sheet** of frames, played once over the life or round and round, each mixed into the next.
- **Light from one side:** a normal in the sheet, so a puff lit by a lamp has a dark side.
- **Colour and size over life** by a few points in place of two.

**Done when** a fire and its smoke are drawn from sheets with no step between frames, a capture is the same to the
byte every run, and the cost beside plain dots is measured.
