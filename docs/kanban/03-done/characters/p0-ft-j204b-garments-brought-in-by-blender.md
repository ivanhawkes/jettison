---
title: 'Garments brought in by Blender'
description: 'Any garment, from any tool, by one operator'
date: '2026-12-30'
author: Ivan Hawkes
params:
    completionDate: '2026-12-31'
    due: null
    dependencies:
        - p0-ft-j204a-one-coat-the-whole-way
    references:
        - p0-ep-j204-cloth-on-characters
---

What the user asked for by name (2026-12-30): an import pipeline that works and is well supported.

<!--more-->

## What was built

- **The finished mesh follows the simulated one**, in the engine: bound to the nearest place on the cloth as the model is read, and the coarse mesh is not drawn ([clothes](../../../characters.md#clothes)).
- **The clothes add-on** has a panel, one operator, *Make a Garment*, and an operator for each part of it: seams, weights, the simulated mesh, looseness, rods fitted to the body, and the skin that is covered. It fills in what is missing, so a second run changes nothing; what was painted is carried over to a simulated mesh made again.
- **From files:** USD, FBX, OBJ and Alembic, by the panel and by `source/tools/blender/bring_clothes.py` with no window, many at once. A size out by a hundred or a thousand is put right.
- **What is wrong** is said in Blender, with a button that shows where, and again by the cook; what the game would refuse stops the export. [The list](../../../clothes.md#what-can-be-wrong).
- **[The guide for artists](../../../clothes.md).**

## What was found

- **Marvelous Designer's own files are untested**, as there is no licence. The stand-in is ours, made by USD's library as its files are said to be: in centimetres, in pieces that meet and are not joined, the coarse mesh beside the finished one, the pattern as texture coordinates. How its meshes and its pattern are named is a guess, held in two constants of the add-on (`MARVELOUS_SIMULATED`, `MARVELOUS_PATTERN`) for the day a real one comes.
- **A garment of two layers is made coarse as two layers.** A lined coat needs a simulated mesh of its own, given with it.
- **A body is looked over at its vertices alone**, so a box of a leg with none between knee and hip is not told of where its rod is missing.
- **The nearest skin is not always what cloth is worn on.** His hands hang inside the coat at rest, so the skirt took their weights and got a rod on each, and was torn as he ran. A vertex now follows the skin straight behind it, and a patch that follows a bone none of its neighbours lead to is filled from the cloth about it. Rods go only beneath what hangs free: six, where there were fourteen.
- **The square leg of the test's figure still shows a sliver of its corner** through the brought-in coat at a stride or two. Its coarse mesh is of uneven triangles, where the coat made by hand has even squares.
- **It takes a while for a very fine one:** 31 s for 164,000 vertices, on a machine in use, from an FBX file to a GLB.

**Done**, as each format goes there and back in a test with no window (`blender_clothes`), each error is met and told, there and in the `cook` suite, running it twice changes nothing, and the guide's coat from nothing is made by a test in its own steps.
