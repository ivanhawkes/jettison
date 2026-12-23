---
title: 'RigLogic''s lip sync'
description: 'J81f''s lip sync, after J52c'
date: '2026-12-03'
author: Ivan Hawkes
params:
    completionDate: '2026-12-24'
    due: null
    dependencies:
        - p0-ft-j52c-lip-sync-replayed-with-the-voice
    references:
        - p6-ep-j81-riglogic-and-dna-in-the-engine
---

Lip sync moving a control rig's controls, the last of J81f, done with
[J52c](p0-ft-j52c-lip-sync-replayed-with-the-voice.md)
([J81](../../../characters.md#j81-riglogic-and-dna-in-the-engine)).

<!--more-->

What [J81f](p2-ft-j81f-rig-inputs-from-the-frame.md), the rig's inputs from the frame, left to wait on lip sync. It
needed no code of its own: a control file's voice rule plays a clip of `ctrl.<control>` channels on its layer, and the
rigs read those channels as they read any clip's. The audio suite holds it: a line's clip opens `jawOpen`, and the
generated rig lowers the jaw's joint by the control's weight on every frame of the line.
