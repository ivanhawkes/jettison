---
title: 'Hair''s orm map loses the 5060 Ti'
description: 'Xid 109, a context switch timed out'
date: '2026-12-06'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: null
    references: null
---

Drawing Betty with her hair's per-strand maps (J59b's variation, commit ca15c644) loses the RTX 5060 Ti's
device about half the time: `VK_ERROR_DEVICE_LOST`, found at shutdown, and the kernel's
`NVRM: Xid 109 ... CTX SWITCH TIMEOUT` (driver 615.78.08), so some of the frame's work ran too long for
the card driving the monitor to switch away from it.

<!--more-->

## Found so far (2026-12-06)

- **The reproduction:** `render_test --offscreen --gpu 5060 --window 1280x720` on the J59b work tree's
  `betty-m-back` scene (`scripts/metahuman-check.sh`'s import, then `jettison_cook`), 30 frames and a
  screenshot: three runs in four fail; `betty-m-key` fails less often.
- **Not the shaders' change:** the first Xid came with J59b's first hair shading and the variation's
  content (18:12), before the scattering's shaders; the same SPIR-V draws cleanly on the 5070 Ti (no
  monitor) and with `VK_INSTANCE_LAYERS=VK_LAYER_KHRONOS_validation`, which reports nothing.
- **The hair's `orm` map:** without the slot, 0 of 3 fail; with the head's `orm` map in it, 0 of 4;
  with its own, at full roughness, 3 of 4. Its red, the occlusion by depth (0.5 to 1, where the head's
  is 1), only scales the ambient light, so values alone should not lengthen any work: timing is not
  ruled out.

## Left

Find the work that runs long: per-pass GPU timestamps on a failing run, the frame's submissions and
their waits, and whether a single dispatch or draw (streaming the map's levels, a pass reading it)
stalls. Exit criterion: Betty's back view drawn 20 times on the 5060 Ti with no Xid, the cause named
and fixed at it.
