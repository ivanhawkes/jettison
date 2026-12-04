---
title: 'A document''s images decoded off-thread'
description: 'J14''s last bullet: images on the I/O worker'
date: '2026-11-28'
author: Ivan Hawkes
params:
    completionDate: '2026-11-28'
    due: null
    dependencies: null
    references: null
---

A document's images decoded on the I/O worker, J14's last bullet: an `<img>` is read and decoded
through the resource manager, by a loader the UI registers, drawing nothing and taking no size until
it is there, then drawn on the frame it arrives, an element of fixed size not moving; a missing or
undecodable image logged once and left blank; a decorator's image, whose size RmlUi reads once,
still decoded where it is asked for. Captures wait on it as on any load (`Loading()`). The ui suite
draws an image once ready, across a reload, and a missing one blank; the reference views and the
smoke test unchanged on lavapipe. J14 is done ([UI](../../../ui.md))

<!--more-->
