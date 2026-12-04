---
title: 'Dock control a game decides'
description: 'A game''s rules admit, refuse and rank'
date: '2026-11-26'
author: Ivan Hawkes
params:
    completionDate: '2026-11-26'
    due: null
    dependencies: null
    references: null
---

Dock control a game decides, J35: a game's rules admit or refuse a request and rank a platform's
queue (neutral SDK)

<!--more-->

## As provisioned for Manifest

Dock control a game decides, the roadmap's J35, provisioned before Manifest's private ports:

**Manifest task (stage):** L04, private-port bookings

**Exit criterion:** The docks refused a request only for control, frame or fit and served the queue
first come, first served, so a game could not admit, refuse or rank arrivals. **Done** 2026-11-26:
`Dock::Control`, given by `Docks::SetControl`, holds the game's `admit`, asked after the docks' own
checks, whose reason refuses with a `BerthRefused`, and its `rank`, asked of each queued vehicle as
the queue is served and for a `BerthQueued` place, the higher first and ties in the order they
asked. Nothing new is saved: the queue keeps its asked order. With neither set the docks are as
before, and `Park` asks neither ([docks](../../../docks.md#dock-control-a-game-decides)).

**Met:** the `dock` suite's rules refuse a rival hauler with their own reason and serve a favoured
barge, which asked last, before two waiting for the one berth they fit, those two in the order they
asked, the saved queue in its asked order; every other dock case, first come, first served,
unchanged.
