---
title: 'Garments brought in by Blender'
description: 'Any garment, from any tool, by one operator'
date: '2026-12-30'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies:
        - p0-ft-j204a-one-coat-the-whole-way
    references:
        - p0-ep-j204-cloth-on-characters
---

What the user asked for by name (2026-12-30): an import pipeline that works and is well supported.

<!--more-->

## What remains

- **The finished mesh follows the simulated one**, in the engine, as a garment's detail is far more than a solver needs.
- **One operator makes a garment of any mesh**, whichever tool cut it: it welds seams, takes weights from the body, makes the simulated mesh or takes one given, carries lengths at rest from a flat pattern where there is one, starts a looseness layer to be painted, picks a cloth, and hides the skin beneath. Each part can be run again alone and undone, and nothing painted is lost by running it twice.
- **From files:** USD, FBX, OBJ and Alembic, as Blender reads them, and the same from the command line with no window, for many at once and for the tests.
- **It says what is wrong** in words an artist can act on, in Blender before the export and again at the cook: a seam left open, no weights, a vertex free with nothing to hold it, a scale out by a hundred, a mesh too dense to simulate, layers that start inside the body, a body that stands out past its rods ([as the first coat's did](../../03-done/characters/p0-ft-j204a-one-coat-the-whole-way.md#what-was-found)). The cook refuses what would burst, naming the garment and the place.
- **Marvelous Designer:** there is no licence, so no real file. A stand-in made by Blender's USD library [as it is said to write one](../../00-epics/characters/p0-ep-j204-cloth-on-characters.md#clothes-from-marvelous-designer), called a stand-in, and what depends on it kept in one place for the day a real one comes.
- **A guide for artists**, `docs/clothes.md`, in the manner of [painting ground](../../../painting-ground.md) and [rooms and doors](../../../rooms-and-doors.md).

**Done when** each format goes there and back in a test with no window, each error is met and told, running it twice changes nothing, and the guide takes a coat from nothing to the game.
