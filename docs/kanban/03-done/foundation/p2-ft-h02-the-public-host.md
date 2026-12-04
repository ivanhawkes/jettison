---
title: 'The public host'
description: 'The VFS, registry and one world, in order'
date: '2026-11-18'
author: Ivan Hawkes
params:
    completionDate: '2026-11-18'
    due: null
    dependencies: null
    references:
        - p2-ep-j97-neutral-sdk-and-manifest-integration
---

Public host, for Manifest's H02 (1).

<!--more-->

**Exit criterion:** A public host owns the VFS, the definition registry and one world, with ordered
start-up, cleanup after a failed start and lifetime tests; a game's composition is passed in
explicitly. **Done** 2026-11-18: `Jettison::Host` (`Session`, `Game`, `StartupError`), and the
package description and engine check moved there from the shell's mounts; the host suite starts a
session from a directory and its pack, fails each phase in turn with no later hook run, tears down
world before game, and runs two sessions side by side and one after a failure.
