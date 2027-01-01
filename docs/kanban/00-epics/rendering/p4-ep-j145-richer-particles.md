---
title: 'Richer particles'
description: 'Pictures, ribbons, debris, wind and walls'
date: '2026-12-27'
author: Ivan Hawkes
params:
    completionDate: '2027-01-01'
    due: null
    dependencies: null
    references:
        - p4-ep-j134-fog-and-light-shafts
---

Smoke, fire, sparks and debris that look like what they are.

<!--more-->

## What it is

A particle today is a soft round dot, or a streak ([particles](../../../rendering-effects.md#particles)). The pool,
the sorting, the lighting and the soft edges stand; these steps add to them, each of use alone, and an emitter that
asks for none of it costs what it did.

## Cards

- [x] [Particles with pictures](../../03-done/rendering/p4-ft-j145a-particles-with-pictures.md)
- [x] [Ribbons and debris](../../03-done/rendering/p4-ft-j145b-ribbons-and-debris.md)
- [x] [Sparks that bounce](../../03-done/rendering/p2-ft-j167-sparks-that-bounce.md)
- [x] [Particles in the wind](../../03-done/rendering/p3-ft-j193-particles-in-the-wind.md)
- [x] [Fire of any colour](../../03-done/rendering/p3-ft-j194-fire-of-any-colour.md)
- [x] [A flame round what it heats](../../03-done/rendering/p3-ft-j196-a-flame-round-what-it-heats.md)
- [x] [Particles pushed and stopped](../../03-done/rendering/p4-ft-j145c-particles-pushed-and-stopped.md)

## Not built

**Smoke at half size.** Twenty lit puffs over most of 2560 x 1440 take 3.63 ms of an RTX 5060 Ti with their light worked out once each, and a layer with no light at all 0.085: what is left is the
pixels. Drawn at half the size each way they are a quarter as many, less a pass to lay them over the picture, which has to keep the edges of what stands before them. For when a scene's smoke fills
the screen.
