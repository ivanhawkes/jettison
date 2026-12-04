---
title: 'Failed mid-stream reads counted'
description: 'A sound read failing mid-stream is counted'
date: '2026-12-03'
author: Ivan Hawkes
params:
    completionDate: '2026-12-03'
    due: null
    dependencies: null
    references: null
---

A sound file's read that fails mid-stream counted, J21's row.

<!--more-->

The read callback (`OnRead`, `AudioSystem.cpp`) adds one to `AudioSystem::Problems()` the first time
a file's read fails (changed or gone as it streams), on miniaudio's job thread through the atomic
`m_problems`, so `Application`'s count reaches the smoke test; the decoder asking again after a
failure is not counted again. Exit criterion as met: the audio suite counts exactly one problem when
streamed music's file is cut short and one when it is removed, both 0 before and failing without the
count ([problems and counters](../../../audio.md#problems-and-counters))
