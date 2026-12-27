---
title: 'Slow frames say why'
description: 'What a frame waited for, named in the log'
date: '2026-12-28'
author: Ivan Hawkes
params:
    completionDate: '2026-12-28'
    due: null
    dependencies: []
    references:
        - p1-ft-j171-pipelines-made-off-the-frame
        - p6-ft-j136g-ground-in-many-tiles
---

A frame that took too long says what it waited for, so that a freeze need not be hunted with a trace made for the day. Asked for by the user on 2026-12-28.

<!--more-->

[As built](../../../runtime.md#slow-frames).

- **`Profile::ScopedEvent`** (`profile/FrameEvents.h`): a kind and a name, timed to the end of the block in every build, and Tracy's zone where the client is compiled in. Its time is
  its own, less what the events inside it took. One that ends on another thread is said apart and not counted.
- **Where:** pipelines, textures, models, ray structures, the sky's bake, the waits for the device, the swapchain, resources finished, scenes, groups, documents, saves, console lines of a run,
  screenshots, the reads on the I/O worker, and every system the scheduler runs, so that little is left as other.
- **The line** is at debug in `frames`, for a frame over the console's `slow_frame`, 50 ms unless set.
- **The benchmark** says its three slowest frames by the same text.

**Decided** ([runtime](../../../decisions.md#runtime-core-and-platform)): an event's time is its own; a wait for a copy counts to what asked for it; the limit.

**Met.** The ground of `scripts/make-wide-ground.py` flown along its road for 16 s, a release build on an RTX 5060 Ti at 1280 x 720, from an empty driver cache, 2026-12-28:

- After the scene was shown, four frames named the pipelines they waited for:

  | At | The frame | Of it, pipelines | The longest |
  | --- | --- | --- | --- |
  | 0.84 s | 2,191 ms | 2,187 ms | `mesh_triplanar_rays`, 1,241 |
  | 1.09 s | 5,035 ms | 5,022 ms | `ground_rays`, 1,401 |
  | 1.50 s | 2,775 ms | 2,769 ms | `ground_rays/0x2`, 1,421 |
  | 2.17 s | 207 ms | 191 ms | `unlit/meshlets`, 104 |

- Placing textures and models was 62 and 131 ms in the two slowest frames without a pipeline. Reading them, on the worker, held up none.
- 6,000 timed frames after that had none over 24 ms, and the log said nothing of them.
- An event costs some 60 ns and a quiet frame has some 30: 2 us. The sample at 640 x 360, four runs of 3,000 frames each way in turn, took 0.49 to 0.73 ms a frame before and 0.51 to 0.68 after, on a machine in use:
  the difference is lost in the spread. Again on a quiet machine on 2026-12-28, an RTX 5060 Ti, six runs each way: 0.488 ms both before and after.

**Found:** the first frame of that run took 6.0 s, 5,990 ms of it in `shell.pick`, before anything is shown. It is no pipeline, so [J171](../rendering/p1-ft-j171-pipelines-made-off-the-frame.md) does not cure it. The pick under the cursor built every
cluster's height field again for itself. It casts against the physics world's own since, and that frame takes 56 ms.

**Not checked:** a window on a desktop, so the waits for an image and for the present have been seen in no line.
