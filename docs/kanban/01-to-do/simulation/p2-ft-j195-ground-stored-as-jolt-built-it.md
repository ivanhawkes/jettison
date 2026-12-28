---
title: 'Ground stored as Jolt built it'
description: 'A shape the cook builds, read in half a millisecond'
date: '2026-12-28'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies:
        - p3-ft-j162-ground-held-by-keepers
    references:
        - p2-ft-j192-placed-objects-that-cost-nothing-at-rest
---

A [piece](../../../physics.md#keepers) of ground read as the shape Jolt built from it, stored by the cook, and not built again whenever it comes.

<!--more-->

A cluster of the 8 km ground, 1,024 m a side, takes some 95 ms of a core to take in, and 87 of them are Jolt's build of its height field. Four
are held as a world is entered.

| One cluster, the mean of 20 | Warm | From the disk |
| --- | --- | --- |
| Collision file read, 4.0 MB | 0.6 ms | 4 and 26 |
| Parsed | 2.0 | 2.9 |
| **Jolt's build of the shape** | **87** | **87** |
| Navigation read | 0.1 | 0.7 and 4 |
| Navigation made | 3.5 | 3.5 to 3.6 |
| The built shape restored, from 5.5 MB in memory | 0.4 | |
| Four clusters side by side, today's way | 111 to 114 | 122 to 133 |

In Release on the 3900X on 2026-12-28, two runs, other work on the machine: the shares are to be trusted more than the figures.

**The gain** is at the start and as pieces arrive. By these figures a cluster goes from some 95 ms to under 10 with a warm disk. A keeper's
pieces are built on a thread of their own, so no step waits for that today, but it is 87 ms of a core for each, and what a keeper put
far off at once waits for (`PhysicsWorld::ExpectKeeper`).

## What remains

- **Stored by the cook:** `JPH::Shape::SaveWithChildren` beside or in place of the samples in the collision file, and `sRestoreWithChildren` as a
  piece is read. Tried in a harness alone.
- **The same world.** Not tried: that a restored shape steps to the same hashes as one built, on every sample's pins.
- **Another Jolt's file refused.** Not tried: how a file written by another version of Jolt, or with other settings, is known. It must be refused by
  name, or built from the samples, and never read as it is.
- **What else is read of a piece** has to come with it or stay: its surfaces, its outline (`FindShapeDefinition`), and the heights ground read again
  is compared by (`RereadPiece`).
- **Size:** 5.5 MB a cluster against 4.0, before packing. Both together, if the samples stay, are 9.5.

## Owed of the keepers' start

`PhysicsWorld::ReadKept` and `ExpectKeeper` (3e174cd4) are built and in physics' suite. Still open:

- **ThreadSanitizer on physics** with them: `ctest --preset clang-tsan -R '^physics$'`. The run was stopped before it ended.
- **The first frame, live.** Before, the first step took 149 to 154 ms in a frame of 161 to 165. That it is gone is expected and not measured: the ground
  sample on the 8 km ground in Release, `--run "log frames debug"`, and the frames of its first tenth of a second.

**Done when** a cluster is ready within 10 ms of its file being read, every world hash is as it was, and a file of another Jolt is refused in a test.
