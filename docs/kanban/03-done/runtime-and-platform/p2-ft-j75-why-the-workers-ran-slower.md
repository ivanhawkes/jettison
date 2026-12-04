---
title: 'Why the workers ran slower'
description: 'The workers'' slowdown found and fixed'
date: '2026-12-01'
author: Ivan Hawkes
params:
    completionDate: '2026-12-01'
    due: null
    dependencies: null
    references: null
---

Why the workers ran slower than the main thread, J75, found and fixed in one lane.

<!--more-->

Measured with each loop's body timed a thread at a time (the benchmark, `--window 480x270
--no-ambient-occlusion`, on the 3900X): an item took a worker as long as the main thread, within a
tenth, in 8 of the frame's 11 loops; J72's reading of a worker on the CPU a quarter as long as the
main thread was the main thread's 1.2 ms outside the loops. What cost was each item's data moving
between cores: chunks went to whichever thread came first, so an item's data was in another core's
cache each frame, mostly across the fabric to another of the four core complexes. Two workers in the
caller's complex gave the frame 1.88 ms, the same two in three complexes 2.54 ms, and eleven 1.85
ms; three loops writing vectors the main thread had just filled ran two to three times slower an
item on a worker, and the scene's transforms took 140 ns an entity with eleven workers and 38 ns
with two beside the caller. Fixed: `Jobs::WorkerPool` gives each thread a home block of a loop's
chunks, the same in every loop of the same count and grain, taken from its front by its own thread
and from its end by the others once theirs are done; a worker is woken by a semaphore of its own (a
wake flag from 2026-12-03) and pinned to a core of its own, the caller's complex first
(`Platform::CoresByCache`, from Linux's sysfs; elsewhere none is pinned); and the per-draw vectors
the loops write are sized, not filled, by the caller (`SelectLods`, `CollectDraws`,
`ModelCache::ResolveAll`, the rigs' posing). The batch lists' view list, the longest, falls in the
caller's block. Exit criterion as met: the CPU's frame, five runs of each alternated, went from a
median of 1.838 ms to 1.562 ms; the scene's transforms took 67 µs a frame with homes and pinning
against 168 µs (120 µs with homes unpinned); the jobs suite runs a chunk held up while the others
take its seat's rest, and passed 40 runs under ThreadSanitizer
([architecture](../../../architecture.md#threading)). Revised 2026-12-03 after the first round of
Codex's review (`build/reviews/feature-base-j75/round-1.md`): the caller runs each loop's first
chunk, claimed before a worker wakes; a worker's missed wakes fold into one, and it is let only into
a loop with a seat for it; a loop keeps its grain, in passes past 2^32 − 1 chunks, its counts
reckoned without overflow; a constructor whose worker cannot start stops those started and throws; a
sysfs list is read whole and must name its own processor, the last-level cache is found by its level
and type, and the workers are placed around the constructing thread's core, the caller not pinned.
Revised again after the second round (`round-2.md`): a worker's wake is a flag with a stop state of
its own, set by whoever stops its thread, so neither a starter that throws after starting a worker
nor a wrapped count loses a stop; a pass stops claiming once a chunk has thrown; an attribute is
read whole and one line, every cache entry is checked, and processors whose lists disagree, or
siblings naming different caches, pin nothing, as does a cache directory that cannot be listed to
its end; the caller's core comes first whatever its cache; and an item's data is often, not always,
in the cache that wrote it, a steal or another count or grain moving it. And after the third
(`round-3.md`): every worker is asked to stop before any is joined; the admission observer is the
tests' own (`WorkerPoolSeams`, private to the module), not the pool's interface; and a processor's
caches are compared level by level and type by type with the others', read whole before the last
level is chosen, so the directory's order changes nothing. And after the fourth (`round-4.md`):
every worker's seat is stopped before any thread is asked to stop or joined, and any worker's thread
stop stops them all; the thread-start seam is the tests' own too; a cache of level 0 is refused, the
last level is the highest eligible one before its types are compared, and siblings must describe the
same caches at every level.

**Cross-review:** Codex, four rounds on 2026-12-03, `gpt-6.2-sol` at high effort; their findings
fixed in `7732fda9`, `41d8df75`, `4a712416` and `49882837`
