---
title: 'Cloth on characters'
description: 'Coats, skirts and capes that hang and swing'
date: '2026-12-29'
author: Ivan Hawkes
params:
    completionDate: '2027-01-01'
    due: null
    dependencies: null
    references:
        - p3-dl-j141-what-scope-leaves-out-revisited
        - p2-ft-j56-the-character-controller
        - p6-ft-j136b-plants-by-the-thousand
---

Coats, skirts, capes, scarves and loose sleeves that hang from a moving body, swing and come to rest. Closed by the user on 2027-01-01, in four steps.

<!--more-->

## Why

The user asked for it (2026-12-29). A person's clothes are skinned to the bones now, so a coat bends with the legs like rubber and never lags or settles.

## What exists

- **Jolt has it**, in the version the engine builds: soft bodies (`Jolt/Physics/SoftBody`), with edges, shear and bending, long-range attachments that stop a cape stretching, and `Skinned` constraints, which hold each vertex within a distance of where the bones would put it and keep it out of the body behind it. No new library.
- **The renderer** draws meshes deformed each frame, in the depth, the shadows and the ray structures ([characters](../../../characters.md)).

## Cards

- [x] [One coat the whole way](../../03-done/characters/p0-ft-j204a-one-coat-the-whole-way.md)
- [x] [Garments brought in by Blender](../../03-done/characters/p0-ft-j204b-garments-brought-in-by-blender.md)
- [x] [Cloth: layers, wind and two levels](../../03-done/characters/p0-ft-j204c-cloth-layers-wind-and-two-levels.md)
- [x] [Cloth: what it costs](../../03-done/characters/p0-ft-j204d-cloth-what-it-costs.md)

The finished mesh that follows the simulated one is the second card's and not the third's: the way in makes a simulated mesh of any garment, and with nothing to follow it, that could be neither shown nor tested.

**For the picture alone.** The simulation does not know of it, so no save, no hash and no other player's machine depends on it, and a game may leave it out. It is stepped beside the animation, on the worker pool, by a solver of our own ([the trial](#the-trial); the user's, 2026-12-30: "let's do our own simulation … we just need to ensure an import pipeline works and is well supported").

**Flags and curtains** are the same work with no body, if they come nearly free.

## The trial

2026-12-30, one coat (`models/person-coat.glb`, `scripts/make-coat.py`: 1,216 vertices, 540 of them loose) on the walker of boxes, standing, walking, running, turning about in 0.3 s, stopping and sitting, then a teleport and a frame of a quarter of a second. Jolt's soft body and a small solver of our own (position based, small steps, one pass each) had the same coat, stiffness, reach and five capsules. (The backstop behind each vertex let it go as far back as its reach did, so it never acted in either: the capsules did all of it.) *Inside* is the most of the coat's triangles, in any one of those parts, whose middle is over 5 mm inside a capsule; *stretch* is what one edge in a hundred passes in the run.

| Solver | Steps a frame | CPU a frame | Inside | Deepest | Stretch |
| --- | --- | --- | --- | --- | --- |
| Ours | 4 | 0.30 ms | 0% | 0.3 cm | 1.17 |
| Ours | 8 | 0.56 ms | 0% | 0 cm | 1.10 |
| Jolt | 8 | 0.52 ms | 1.5% | 7.4 cm | 2.08 |
| Jolt, 4 updates of 2 | 8 | 0.81 ms | 0.6% | 7.3 cm | 1.37 |
| Jolt, 8 updates of 1 | 8 | 1.2 ms | 0.6% | 7.5 cm | 1.27 |

**A solver of our own, at 4 steps.** With Jolt a running leg goes through the coat and leaves it caught behind, and it costs no less. Its source gives the likely reason: each vertex has one plane to keep to, found once an update from the body where it ends, so a fast leg is already past the cloth, and a vertex between two legs knows of one. Ours takes each capsule from where it was to where it is, step by step. It also keeps Jolt inside the physics.

- **Times are rough**, one thread's CPU time on a machine under heavy load, the solver and its skinning only. Owed: the same on a quiet one, and twenty on the worker pool.
- **A pose that is no motion of the last** (a cut to someone sitting) leaves a leg up to 7 cm inside if it is stepped as any other. 240 small steps in that one frame settle it, at 16 to 19 ms, 120 at 8 to 10 ms and not wholly (2 cm at 8 steps after, 4 cm at 4), so a cheaper way is wanted.
- **Sitting stretches it** most: one edge in a hundred by half, the worst 2.7 times.
- **Not tried:** the GPU, wind, a coat against itself, a fine mesh following a coarse one, and a body that is not of boxes.

## Clothes from Marvelous Designer

The user asked what it takes (2026-12-29). Its support pages refuse to be read by a program, so what it writes is told here from searches and Epic's guide, and is **to be checked on a real file**.

- **By Blender**, the user's choice (2026-12-29): no reader of its files in the engine or the cook. The Blender here (5.3.1) opens USD, keeping the attributes on a mesh, and its Python has USD's own library for what the importer leaves out.
- **It writes** OBJ, FBX, Alembic and USD. None of the lists found has glTF, which is what the cook reads, and Blender reads all four and is where a person is finished anyway.
- **As a garment that is skinned**, it needs nothing new in the engine: weld the seams, bring it down from its many triangles and bake them to a normal map, take the skin weights from the body, hide the skin beneath. It is the same for every garment, so a script does it: `source/tools/blender` beside the export add-on.
- **As cloth that moves**, its USD can carry what it was simulated with (*Include garment simulation data*). Unreal takes from it the simulated mesh and the flat pattern, and adds the rest itself: weights from the body, a painted map of how far each vertex may go, stiffness and weight set again by hand ([Epic's guide](https://dev.epicgames.com/documentation/en-us/uefn/create-your-clothing-asset-in-unreal-engine-in-unreal-editor-for-fortnite), read 2026-12-29). So would we:
  - its triangles are the coarse mesh, made at a wide particle distance, and the finished garment follows them;
  - **the flat pattern gives each edge its length at rest**, so that a skirt has the fullness it was cut with and not only the shape it was last draped in. Jolt takes a length for each edge;
  - its fabrics are matched by eye to ours, as no source says what its numbers are in.
- **A recorded drape** for one shot, by Alembic, has nothing to play it in the engine. Only if a cinematic asks.
- **Its avatar must be our body**, or nothing fits. It is said to open a MetaHuman's `.dna` since 2025.2, which is the body [the engine draws](../../../characters.md).

**First:** one garment from the user, a long coat on the MetaHuman's body: USD with its simulation data, thin, and the same as FBX, welded. Opened in Blender, it says what is there.

**Done when** (met: [how](../../03-done/characters/p0-ft-j204a-one-coat-the-whole-way.md#the-exit-criterion-as-met), [and the cost](../../03-done/characters/p0-ft-j204d-cloth-what-it-costs.md)) a person in a long coat walks, runs, turns sharply, sits and stops, and the coat follows with no leg through it that a viewer would notice; a teleport leaves it still; a run with no such garment is the same to the byte and costs nothing; and one close up and twenty about are measured, with a mark of 0.5 ms for the one, a best guess (0.83 accepted by the user, 2027-01-01).

**Left for later,** a card of its own and no part of this epic: [J218](../../01-to-do/characters/p8-ft-j218-clothes-what-was-left-for-later.md).
