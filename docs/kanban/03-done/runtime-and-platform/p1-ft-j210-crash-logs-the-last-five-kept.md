---
title: 'Crash logs: the last five kept'
description: 'Every crash reported, its whole log kept'
date: '2026-12-30'
author: Ivan Hawkes
params:
    completionDate: '2026-12-30'
    due: null
    dependencies: []
    references:
        - p2-ft-j11-a-crash-report-named-on-the-next-start
---

The sound lab lost the graphics device twice on the user's desktop on 2026-12-30. Neither run left a report, and each run's log was written over by the next. The user asked for a log system that keeps the last five crash logs.

<!--more-->

**Why there was no report.** NVIDIA's shader compiler took SIGABRT. `libnvidia-gpucomp.so` 620.85.02 calls `signal(SIGABRT, …)` once in a process, by `pthread_once`, at the first program it
compiles, with a handler that is a single `ret`. The abort's first signal went there and came back, and the second, by the default action, ended the process.

- Both cores show it. SIGABRT's frame is on the main stack, where the engine's handler would have had its own, and nothing is written below it. `signal` is resolved in the compiler's table of
  functions, which has one call of it, for SIGABRT.
- A traced run on the RTX 5070 Ti, offscreen and with no sound, took it with the driver's program cache empty, and did not with the cache full. That is why
  reports did come of runs whose programs were kept.

**Built** ([crash reports](../../../runtime.md#crash-reports), [the last five](../../../runtime.md#the-last-five-crashes)):

- **`Platform::ReportAndAbort`** writes the report by a call, with why at its head. A failed Vulkan call that ends the run and an uncaught exception end so. The report has the call and where it was made, the
  `VkResult`, the card and its driver, and the driver's account of the fault, which went to stderr alone; the log has the same at fatal.
- **`Platform::KeepAbortSignal`** takes SIGABRT back, after each pipeline and each frame, for an assertion's abort or a library's.
- **`Platform::RunLog`** gives a run its log, marks that it is on, and at the next start keeps the whole log of one that ended without being asked to, beside its report or alone. The log of one that ended as asked is
  `jettison.previous.log` for one start.
- **`Platform::TakeNewCrashReports`** names a crash by its log where it has no report, and keeps the newest five, removing none that has not been named.
- **The log's lines** go to the kernel one by one, so a killed process leaves them all.

**Decided** ([runtime](../../../decisions.md#runtime-core-and-platform)): what counts as a crash, the five, the one log before, and the report by a call.

**Met.** The suites `core`, `platform`, `app`, `input` and `render` in `clang-debug`: six crashes leave the newest five, an end is reported with SIGABRT taken, ignored or blocked, a killed run's log is kept, and a full disk or a
read-only directory is refused with the old log as it was. By hand on lavapipe, the sound lab with its device lost at the 200th wait and SIGABRT taken as the driver takes it wrote its report, and the next start
named it with the whole log beside it; so did a run killed by `kill -9` and one an error ended. A `--run` line that fails is its caller's mistake and takes none of the five places.

**Not checked:** a device really lost on an NVIDIA card with this build, so its own account of the fault has not been seen in a report; a power cut, which costs what the kernel had not yet written to the disk. No GPU pass is
named: what a lost device's timestamps give was not tried.
