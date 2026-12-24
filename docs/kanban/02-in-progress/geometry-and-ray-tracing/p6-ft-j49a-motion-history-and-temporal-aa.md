---
title: 'Motion, history and temporal AA'
description: 'Motion vectors, a frame history, temporal AA'
date: '2026-12-25'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies:
        - p6-ft-j47-sharp-ray-traced-reflections
    references:
        - p6-ep-j49-temporal-foundation-glossy-reflections
---

The first step of J49: what every temporal effect stands on, and the anti-aliasing that uses it.

<!--more-->

## What remains

A motion vector for every pixel drawn (the camera's movement, moving bodies, skinned and shape-blended
meshes, instances, meshlets, planets), a frame history that is thrown away where it should be (a cut, a
teleport, a resize, something uncovered), and temporal anti-aliasing on the two, offered beside MSAA as
`render.antialiasing` and not in its place: MSAA stays the default until pictures show the temporal one is
better ([J49d](../../01-to-do/geometry-and-ray-tracing/p6-ft-j49d-temporal-aa-the-default-msaa-gone.md)).

## Why

A mirrored edge crawls and thin struts shimmer as the camera turns: MSAA shades a pixel once, so it
steadies a silhouette and nothing within one. The denoisers of J49b and J49c need the same vectors and
history.

## Exit criterion

With it off every reference view is the same to the byte. With it on: a still scene converges, a moving
thing's vector is right to a small part of a pixel, a cut leaves nothing behind, and a capture is the same
every run. What it does to the crawling edge, the struts and small text is measured over frames with the
camera turned a thousandth of a radian between each.

**Design:** [dense geometry and ray tracing](../../../dense-geometry-and-ray-tracing.md#j49-temporal-foundation-and-glossy-reflections).
