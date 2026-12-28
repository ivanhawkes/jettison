---
title: 'Ground stored as Jolt built it'
description: 'A shape the cook builds, read in half a ms'
date: '2026-12-28'
author: Ivan Hawkes
params:
    completionDate: '2026-12-28'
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

## What is built

[Parts kept as Jolt built them](../../../physics.md#parts-kept-as-jolt-built-them), and why so, in
[decisions](../../../decisions.md#physics): the cook writes a cluster's height field and its meshes as Jolt's shapes in place of their
samples and triangles, and physics checks all that Jolt goes by in them before Jolt reads them.

- **The same world.** A height field and a mesh kept so step to the same hashes as ones built, in physics' suite. No pinned hash moved, in
  physics or in the ground sample. Of the sample's cooked content the four clusters' files alone changed, its navigation the same to the byte.
- **Another Jolt's** is refused by name, before the rest is looked at. Damaged, each thing Jolt goes by is refused by name too, and with
  every byte changed in turn a part is refused or is stepped on and cast at.
- **The sample's wood** stands on the heights Jolt has, up to 0.27 mm from the samples, which moved one reference view, `ground-wood`, by a
  few pixels at its trees' edges. With the trees on the samples again it is the old frame to the byte; with them on Jolt's heights over the
  old files, the new one.
- **Size:** 4.6 MB a cluster against 3.2, the 64 of the 8 km ground 295 MB against 203.

**A cluster taken in,** the largest of the 8 km ground's, in Release with the machine quiet, the middle of eight:

| | Samples | As Jolt built it |
| --- | --- | --- |
| File read, from memory | 2.0 ms | 2.7 |
| Parsed | 4.6 | 4.8 |
| Shape | 98 | 0.7 |

What is left is the parsing, on the keeper's thread.

**The first frame, live,** in the ground sample on the 8 km ground at 1440p, the machine quiet, three runs of each: 28 to 31 ms with either, no step named in it. It was 161 to 165 before the keepers'
start (`PhysicsWorld::ReadKept` and `ExpectKeeper`, 3e174cd4), so what the shapes save is before it, as the world is entered.

**Done when** a cluster is ready within 10 ms of its file being read, every world hash is as it was, and a file of another Jolt is refused in a test.

**Met on 2026-12-28:** 5.5 ms after its file is read, with no pinned hash moved, and another Jolt's refused by name in physics' suite.
