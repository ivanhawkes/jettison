---
title: 'Durable directories and a world lock'
description: 'One directory, written by one process'
date: '2026-11-24'
author: Ivan Hawkes
params:
    completionDate: '2026-11-24'
    due: null
    dependencies: null
    references:
        - p2-ep-j97-neutral-sdk-and-manifest-integration
---

Durable directories and a world lock, for Manifest's R02 (5).

<!--more-->

Durable directories and a file lock, provisioned for Manifest's R02 (2026-11-24), and with them the
message longer than a packet that its Stage 4 review booked for the next engine change.

**Exit criterion:** Manifest's recovery writes a world's snapshots, journal and catalogue under one
directory, by one process. `Core::WriteFileDurably` made a missing directory and flushed only the
file's own, so a new hierarchy's entries could be lost in a power cut with the file in them; and
nothing held a directory to one writer. **Done** 2026-11-24: `Core::CreateDirectoriesDurably` makes
each missing directory outermost first and flushes its parent, and `WriteFileDurably` makes its
directory with it, so every save, setting and mod list is covered; `Core::FileLock`, a file locked
with `flock`, refuses a second holder in the same process or another, and is the kernel's to let go,
so a crash leaves nothing stale. Not provisioned, since nothing asked: a write that refuses to
replace a file (a world's one writer checks first), fault injection under the system calls (Manifest
injects at its own seam), and a lock's holder named in its file.

**Met:** the `core` suite makes a hierarchy three deep once and refuses one through a file; holds a
lock against a second holder in its process and across a move, and against another process, and
takes it once that process is killed. Under `strace` each `mkdir` is followed by its parent's
`fsync`, and a write's order is the partial file's `fsync`, the `rename`, the directory's `fsync`.
