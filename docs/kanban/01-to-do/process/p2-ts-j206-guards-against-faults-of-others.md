---
title: 'Guards against the faults of others'
description: 'Drivers and libraries, checked on real cards'
date: '2026-12-29'
author: Ivan Hawkes
params:
    completionDate: null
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

## What to build

- **Every pair of ray hit and lamp,** six by five, in every program that lights a hit, on each real card, in the smoke test. Built with the hang's mend
  ([every kind of hit](../../../build-and-gates.md#every-kind-of-hit)): it fails with `e6212e5c`'s programs, and the card that drives the monitor is tried last, for these runs only after the other passed.
- **Every scene of the test content on each real card,** a few frames each, with validation on: a lost device, a message or a hang fails, naming the scene and the settings. In the gate if it takes under two minutes a card, else in the
  weekly run and whenever a shader or the driver changed.
- **A driver or a library that changed is tried whole.** The gate runs only what a change reaches; a new driver, Mesa or pinned library reaches everything it draws. It keeps the versions of the last gate that passed, and one that
  differs runs those stages in full and says why.
- **One list of the faults met,** each with the version, what we do about it (a patch, or a way round), and the test that fails without that. A patch with no such test gets one. When a pin moves, each is tried without its patch, and the
  patch goes if the fault has.
- **No waiting for ever:** a run on a real card has a time limit, and the card that drives the monitor is tried last, only once the other has passed.

## What it cannot do

A driver a player has, and we do not, is not tried by any of this: that is for [crash reports](../runtime-and-platform/p3-ft-j11-crash-reports-sent-and-minidumps.md).

**Done when** the tree that hung (`e6212e5c`) fails the gate, a changed driver version makes the next gate try both cards in full, every patch in the list has a test shown to fail without it, and the time it adds is written down.
