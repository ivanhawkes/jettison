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

## Found (2026-12-06, investigated)

- **The device's own account** (`VK_EXT_device_fault`, now read on every device loss,
  `DeviceContext::ReportFault`): an instruction faulted (type 6 at `0xdeff253b30`) on an invalid
  write (type 2, `0xd107000` within a page). The 5070 Ti, drawing the same frames, never faults, so
  it is what the driver caught as it killed the context, not a write of ours past a buffer.
- **No work of ours runs long:** every pass of every frame under 20 ms (a probe of the profiler's
  timestamps), the bakes 0.2 ms at most, the one-off submissions 11 ms at most, on the 5070 Ti; the
  fault lands during loading, some 7 s in, before any benchmark frame.
- **Not a subsystem:** it faults with ray tracing, Mega Geometry, meshlets or ambient occlusion off,
  or a larger texture budget.
- **Saturation on the display's card:** offscreen, the loop draws back to back, about 500 frames a
  second while content loads; windowed on the 5060 Ti (presentation pacing it) 0 of 6 fault, and
  offscreen with a 2 ms sleep a frame 0 of 5, against 3 of 4 without. Content decides only how long
  the loading runs: Betty's body, hair and brows together, not any two of them.

So: a run that keeps the monitor's card saturated through a long load is not context-switched by
driver 615.78.08 in time for the compositor (Xid 109). Games present and are paced; the offscreen
runs (`render_test --offscreen`, the smoke test, benchmarks, `metahuman-check`'s GPU draws) are not.

## Done: offscreen loading paced (2026-12-06, the user's choice)

An offscreen frame pauses 2 ms while content loads (`Application::Tick`,
`kOffscreenLoadingPause`), not during a benchmark's timed frames. Betty's back view, offscreen on the
5060 Ti: 20 runs of 20 clean. The 1920 × 1080 face benchmark faulted twice in a row (18:49 and 18:50,
each followed by an Xid 31 MMU fault), then 0 of 28: its timed frames are unpaced by design, and how
often the compositor asks for the card varies.

## Left

The faulting instruction is the same in every report (`0xdeff253b30`), so one shader is likely the
one the driver cannot switch out of; it is not yet named. The other choices that were open: pace an offscreen run while its content loads (it draws nothing anyone sees
then), and keep its measured frames unpaced; or take offscreen runs off the monitor's card (the
5070 Ti, as `scripts/lib/gpus.sh` allows); or report it to NVIDIA with this reproduction. Exit
criterion: Betty's back view drawn offscreen 20 times on the 5060 Ti with no Xid, or the runs moved
off it, decided.
