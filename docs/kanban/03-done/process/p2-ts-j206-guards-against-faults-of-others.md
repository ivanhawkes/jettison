---
title: 'Guards against the faults of others'
description: 'Drivers and libraries, checked on real cards'
date: '2026-12-29'
author: Ivan Hawkes
params:
    completionDate: '2026-12-30'
    due: null
    dependencies: null
    references:
        - p3-ft-j201-a-ball-light-for-every-day
        - p3-is-j205-what-pot-plants-cost
---

Checks that catch a fault in a driver or a library we build on before a player does.

<!--more-->

## Why

On 2026-12-29 the full gate passed on a tree that hung both of the machine's graphics cards: `two-rooms.yaml`, where a ray that hits a leaf is lit by the lamps, in one program. The gate draws that scene by lavapipe alone. What
the driver's compiler does cannot be read, only tried. It is not the first: the engine carries [patches](../../../../source/external/patches) for faults found in RmlUi and KTX. The user's, the same day: build in checks like this, against what is yet to come.

## What was built

- **Every pair of ray hit and lamp,** in every program that lights a hit, on each real card, in the smoke test. Built with the hang's mend
  ([every kind of hit](../../../build-and-gates.md#every-kind-of-hit)): it fails with `e6212e5c`'s programs.
- **Every reference view is tried on a real card** (`capture.sh --references --gpu`), which is every scene of the test content and the settings it is drawn with, validation on. A lost device, a message or five minutes gone
  by fails, naming the view and its settings ([tried on the cards](../../../build-and-gates.md#tried-on-the-cards)). All 155 pass on the RTX 5070 Ti with driver 620.85.02.
- **A driver that changed has everything tried again.** NVIDIA's version and lavapipe's build are in the gate's key and kept with a pass, and the scope says from which driver to which. A pinned library reached everything already.
- **[The faults of others](../../../faults-of-others.md),** one list: nine patches and the ways round, each with its version, what is done and what shows it again. Trying each patch's test without the patch found two patches with
  a part no test reached (a glyph with no picture, a run longer than 32 bits), one whose fault only chance had shown (the encoder's bytes), and one whose test no longer reached it, since `render` came to refuse such a file first (a
  file shorter than its header). Each has a test now, and the patch for speed a benchmark that fails without it.
- **No waiting for ever:** five minutes a run of the smoke test on a card, three for every kind of hit, five a view.

## Decided

- **The views are tried where there is cause,** and beside lavapipe's reference frames, which use the cores and not the card. By another driver, with no pass to go by, or weekly, on every card; after a change of a shader, on the first alone.
- **Three views at once on a card,** and none after one that fails, so the one that lost the card is among the few named. The monitor's card is last, and left out where the other is not free.
- **A gate that could not try the views leaves them owed,** and does not take the driver as tried: it says so, and the next with the card free tries them, whatever changed.
- **The ways round with no test are open points** in the list. The mask no ray has (J192) stays, though nothing tried shows it is needed still.

## What it adds

0.1 s to read the drivers; some 10 s of the scripts' tests; 15 to 20 s a card for every kind of hit; for the views, where there is cause, two or three minutes beside the
reference frames by the processor's time they take (19 minutes a card, a seventh of what the frames do), and with every card owed some 19 more for the second.

## What it cannot do

A driver a player has, and we do not, is not tried by any of this: that is for [crash reports](../../01-to-do/runtime-and-platform/p3-ft-j11-crash-reports-sent-and-minidumps.md).
**Done when** the tree that hung (`e6212e5c`) fails the gate, a changed driver version makes the next gate try both cards in full, every patch in the list has a test shown to fail without it, and the time it adds is written down. Met on
2026-12-30: the first by the smoke test's scene on the RTX 5070 Ti, the second by a test of the gate with drivers standing in, the third patch by patch.
