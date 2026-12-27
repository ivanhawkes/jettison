---
title: 'Pipelines made off the frame'
description: 'No frame waits for a shader'
date: '2026-12-28'
author: Ivan Hawkes
params:
    completionDate: '2026-12-28'
    due: null
    dependencies: []
    references:
        - p2-ft-j170-slow-frames-say-why
        - p6-ft-j136g-ground-in-many-tiles
---

A program's variant is compiled by the driver when it is first drawn, on the thread that draws. That took 0.5 to 2.1 s each on an RTX 5070 Ti, at the
start and in the middle of a flight over [clusters](../../../terrain.md#clusters). Asked for by the user on 2026-12-28.

<!--more-->

[As built](../../../rendering.md#pipelines-made-off-the-frame).

- **`PipelineCache`** reads and checks a program's SPIR-V where it is asked for and makes its pipelines on threads of its own. The main thread takes what is made once a frame,
  before anything reads one.
- **A material** is ready once its textures and every one of its pipelines are. Until then its draws are in no pass, and then they fade in. A stand-in stays. A scene, a group and a
  cluster ask as they load, a mesh's own material among them.
- **The driver's work is kept** in the user's cache directory (`Platform::Paths::cache`, new), a file a device, whole and checked.
- **Hot reload** builds a changed program's pipelines on the same threads, and swaps them together or not at all.
- **A game** does nothing for its own programs: they go the same way.
- **Only the default program** has pipelines made for no material. Every program had them before, and nothing drew with them.

**Decided** ([rendering](../../../decisions.md#rendering)): the threads are the cache's own; the driver's work goes in the cache directory; a material whose pipeline cannot be made
falls back to its model's own, and not to nothing.

**Met.** A release build on an RTX 5060 Ti at 2560 x 1440, the ground of `scripts/make-wide-ground.py`, the driver's own cache an empty directory, 2026-12-28:

| | Before | After |
| --- | --- | --- |
| "sequence cross", cold: frames late for a pipeline | 3, of 1,384, 4,874 and 2,752 ms | None |
| "sequence along", cold | 3, of 1,616, 5,525 and 2,310 ms | None |
| A cold start: the scene is whole after it loaded | Some 12 s, shown after 8.4 with more to come | 4 to 5 s |
| A second start, the driver's own cache emptied again | | 97 pipelines, all 97 from ours; whole after 2.9 s |
| The GPU's frame | 3.69 ms | 3.67 to 3.80 ms |

What the first frame shown has: all of the scene, where its models, textures and pipelines are in within the 5 s the shell waits. What is not in by then fades in. One cold run of four was shown so, on a machine
under load.

The before, and "sequence along", were flown on f5c52956 and its ground. "sequence cross" and the second start were flown again on ed797aea, whose ground has bridges, kerbs and posts.

The render suites pass under ThreadSanitizer, and every reference view is the same to the byte.

**Costs.** A program that ends while the driver is compiling waits for that pipeline, up to some 2 s. The file is 4.4 MB for this ground.

**Not checked:** a window on a desktop, and any other card or driver. The figures are from a machine that other builds were using.

**Found, and not explained:** with nothing else running, some 340 textures were placed in one frame at 1.5 ms each, 0.45 to 0.55 s: at the flight's end, where the camera jumps 4 km, in both of the last two flights, and once at a start,
under the shell's hold. No pipeline is in those frames. Two starts each of this and of the commit before it, in turn on a busier machine, had none. The commit before was not tried on a quiet one.
