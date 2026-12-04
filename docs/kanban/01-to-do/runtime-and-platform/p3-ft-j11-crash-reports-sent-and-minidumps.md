---
title: 'Crash reports sent, and minidumps'
description: 'A report sent somewhere; a minidump if needed'
date: '2026-11-25'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: null
    references: null
---

What crash handling still lacks: a report sent somewhere, and a minidump should a report not be
enough.

<!--more-->

## What remains

- A report sent somewhere, which waits on players outside development.
- A minidump, should a report's frames and log tail not be enough.

## What exists

`Platform::InstallCrashHandler` writes a report with its backtrace and each
module's build ID, named by a symboliser when one is found, on a stack of its own on the thread that
installs it and on each holding a `Platform::ThreadCrashStack` (the I/O worker, the scripts'
watchdog, the worker pool, Jolt's pool) (`source/engine/platform/src/Crash.cpp`);
`scripts/symbolise-crash.sh` finds a stripped
release's debug files by build ID.

**Feature doc:** [runtime](../../../runtime.md).
