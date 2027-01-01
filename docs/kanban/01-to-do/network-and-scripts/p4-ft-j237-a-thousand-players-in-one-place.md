---
title: 'A thousand players in one place'
description: 'Split the work, and bear a crowd'
date: '2027-01-01'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: null
    references:
        - p3-ft-j176-network-updates-by-priority
        - p3-ft-j31-a-parallel-scheduler
        - p2-ft-ph06c-spatial-index
        - p3-ft-j236-the-frame-beside-the-simulation
---

A server whose steps and sending are shared over every core, and which a crowd in one place slows and does not kill.

<!--more-->

The user's idea (2027-01-01): an octree over the whole universe, its boxes split when too many players are in one and handed to worker threads, for thousands of players who can all meet. Their test of it: a thousand players
running about one small map, as in World of Warcraft, where the updates to everybody kill the server.

## What exists

- **The octree that splits itself** is the [spatial index](../../../decisions.md#simulation): one for each frame, a leaf split past 64 things.
- **The universe in parts that do not meet:** each [frame](../../../glossary.md#frame-coordinates), a star system say, and each local frame has a Jolt world of its own. They are stepped one after another.
- **Work over threads with one result:** `SimWorld::ComputeThenApply` leaves the same state to the bit on any number of threads ([how](../../../simulation.md#work-over-threads)).
- **A promise of bandwidth:** records go by priority within 1,200 bytes twenty times a second ([J176](../../03-done/simulation/p3-ft-j176-network-updates-by-priority.md)), so a crowd makes news older and not the line fuller.

## What the numbers say

All worked out from J176's figures, which were taken on a busy machine, and **none of it run with a thousand**:

- **The sending is the first wall.** 64 sessions that each know 1,000 things take 2.1 to 3.3 ms on one core. A thousand sessions would take 33 to 52 ms of every 50: a core, whole.
- **It shares out by player, not by place.** Each session's update is its own, so over eleven workers it would be some 3 to 5 ms. That needs no octree.
- **The line:** 24 KB/s a player is 24 MB/s for a thousand, near 190 Mbit/s.
- **What each sees:** some 560 moving things a second. The nearest twenty at ten a second leave 360 for the other 980, each every 2.7 s, carried on between by `Net::Course`.
- **The square that is left** is the choosing: a thousand sessions each going through a thousand things, a million a turn. Here the octree does help: a list a leaf, made once for all who see it.

## Where a split by place helps, and where it does not

- **Spread out,** it does: boxes far apart share nothing.
- **In one crowd** it does not. Boxes smaller than how far people see or touch still need all their neighbours, so a split makes more borders and no less work. What helps there is less to work out for each one: fewer sends, a far crowd told as a crowd, thinking done seldom.
- **A box that owns its things,** as SpatialOS had it (the user remembered it) and games spread over servers do, holds only so many things a place, and [has costs at its borders](https://gamedev.net/forums/topic/689484-spatialos-single-shard-mmo/5346906/): two cars that hit across one, a joint across one, things handed over, and things held twice. So here **a leaf is a parcel of work and owns nothing:** it reads the state as it was, writes its
  own results, and they are applied in one order. Then how the tree split cannot change the world, and saves, hashes and replays hold.
- **Physics is not split by a grid.** Jolt already shares a world out by the groups of bodies that touch. It went from 17.1 to 12.8 ms at 10,000 rocks and gained nothing past seven threads ([J72](../../03-done/runtime-and-platform/p2-ft-j72-the-cpu-frame.md)).

## What remains

In this order, each only if the one before it says so:

1. **A crowd to measure by:** bots over loopback, 100, 300 and 1,000, spread out and then all in one place, in an engine test and not a game's. It writes down the step, the sending, the bytes and how old what each sees is.
2. **The sending over the workers,** a session to a task: chosen, encoded, packed and sealed side by side, handed to ENet on the one thread it knows. A thing's record that is the same for all is encoded once.
3. **Lists shared by leaf,** for the choosing.
4. **The frames' Jolt worlds side by side,** since bodies of two frames do not meet.
5. **The game's own systems by leaf,** with `ComputeThenApply`, where a profile shows one is worth it: that a system must do much work is what J31 found.
6. **Too much all the same:** first what is far is sent less, then minds think less often, and last the world's time slows, as EVE Online's does, [down to a tenth](https://www.eveonline.com/news/view/introducing-time-dilation-tidi), so that all stay in step and nobody is thrown out.
   A game says whether it may.
7. **Over several machines,** a star system to each, handed over in a [passage](../../../glossary.md#passage) between them. Not before one machine is full.

**Limits met on the way:** `maxSessions` is 32 by default; ENet numbers 4,095 peers at most, and works on one thread; and a client that draws a thousand people is work of its own.

**Done when** a thousand bots in one frame, all in sight of each other, are each sent their twenty updates a second within the budget, the server's whole turn, step and sending, under 16 ms on the 3900X (a best guess), to the same state hash on any number of threads; and past that the server slows by the
sixth step's rules, with nobody disconnected.
