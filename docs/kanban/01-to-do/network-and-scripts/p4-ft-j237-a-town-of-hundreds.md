---
title: 'A town of hundreds'
description: 'Boroughs of 64, quick to all about them'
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

A town of five boroughs with 64 people in each: hundreds on one server, each with good word of those about them and quick to act on them, and no border to be felt between the boroughs.

<!--more-->

The user's (2027-01-01): an octree over the universe, its boxes split when too full and handed to worker threads. What they want of it is the town above. A thousand in one spot, as in World of Warcraft, was their extreme example and **is not a goal**. What they have thought about most is the
border: who answers for someone that crosses it, handed back and forth, and at worst a shot across it.

## What exists

- **The octree that splits itself** is the [spatial index](../../../decisions.md#simulation): one for each frame, a leaf split past 64 things.
- **The universe in parts that do not meet:** each [frame](../../../glossary.md#frame-coordinates), a star system say, and each local frame has a Jolt world of its own. They are stepped one after another.
- **Work over threads with one result:** `SimWorld::ComputeThenApply` leaves the same state to the bit on any number of threads ([how](../../../simulation.md#work-over-threads)).
- **A promise of bandwidth:** records go by priority within 1,200 bytes twenty times a second ([J176](../../03-done/simulation/p3-ft-j176-network-updates-by-priority.md)).

## What the numbers say

Worked out from J176's figures, which were taken on a busy machine. **None of it has been run with hundreds.**

- **The sending fits on one core.** 64 sessions that each know 1,000 things take 2.1 to 3.3 ms, so 320 such sessions some 10 to 17 ms of every 50. Each session's update is its own, so over the workers it would be 1 to 2.
- **The line is the tighter one.** 63 neighbours at ten a second, with their facing, are 630 records of 70 bytes: 44 KB/s, where the default budget is 24. An update every 25 ms and not 50 gives 48, near 125 Mbit/s for the whole town. Or records as differences, which are not built.
- **The other boroughs** go seldom, and each thing is carried on between by `Net::Course`.

## Borders

**On one machine there need be none.** All threads read one state, so nobody has to own a borough and nothing is handed over. A leaf of the octree is **a parcel of work and owns nothing:** it reads the state as the step began, writes its own results, and they are applied in one order on one thread.

| | With a worker that owns its box | With a parcel of work |
| --- | --- | --- |
| Someone crosses | Handed over, and back if they turn about | In another parcel at the next step; nothing is handed |
| A shot across | Asked of another worker, a step late or more | Looked up in the one state, as any shot |
| Two who shoot each other | Two workers must agree | Both found in one step, applied in one order |
| Two cars that hit | One half of a contact in each | One Jolt world, which shares itself out by what touches |
| The boxes split anew | May change what happens | Cannot: saves, hashes and replays hold |

Physics is not split by a grid at all: Jolt went from 17.1 to 12.8 ms at 10,000 rocks over its own threads, with nothing gained past seven ([J72](../../03-done/runtime-and-platform/p2-ft-j72-the-cpu-frame.md)).

**What a client sees at a borough's edge** has a border too, unless it is by what one can notice and not by the borough: nearness, sight and who shot at whom set the rate, so a neighbour across the street is a neighbour. Being shot at raises the one who shot, at once, from wherever it was.

**Between machines there is a border,** and SpatialOS (the user remembered it) and others like it [pay for it](https://gamedev.net/forums/topic/689484-spatialos-single-shard-mmo/5346906/). Should one machine ever be too small:

1. **Cut where little is done across:** between star systems, handed over in a [passage](../../../glossary.md#passage), and never through a town.
2. If a town must be cut, each side holds a copy of what is near the border, as deep as the longest thing done across it.
3. One side changes hands only well past the border, so that somebody walking along it is not passed to and fro; both agree the step at which it is done.
4. **A shot is settled by whoever owns the one hit,** given the shot, its step and where it came from. It is late by the way between the machines, and is never lost in a change of hands, for the old owner sends it on.

## What remains

**First, the octree to be seen,** the user's wish (2027-01-01), for whoever works on this: a console command `octree`, as `navigation` is one, and an option to start with it.

- `octree [off | lines | filled] [metres]`: the leaves within so far of the camera, as edges or as boxes one sees through. The lines are there to use (`Render::DebugDraw`); a box filled in is not, and is to be added.
- The colour says how full a leaf is, from empty to about to split, and another view which worker had it last, once there are parcels. A leaf that has just split or been gathered back flashes, so that one that does so to and fro is seen. Empty ones are left out unless asked for.
- The leaf looked at says its size, how deep it lies, and how many things it holds; the whole tree, how many leaves and the fullest.
- It is drawn from a copy left at the step's end and never from the tree itself, which a step may be changing ([J236](../runtime-and-platform/p3-ft-j236-the-frame-beside-the-simulation.md)): a frame late, which does not matter. Off, it costs nothing and waits for nothing.
- A leaf is 32 m at its smallest (the user's, 2027-01-01; it was 256), so that a tester sees several at once from above. A spell's usual 30 m (the user's) then reaches from one only into those beside it, nine on the flat. Most are larger, since one is split only past 64 things; to test with few things about, the command may set that number lower for the run.

Then, in this order, each only if the one before it says so:

1. **A town to measure by:** bots over loopback, 64, then five boroughs of 64, walking, crossing and shooting, in an engine test and not a game's. It writes down the step, the sending, the bytes, and how old what each sees is, near and far.
2. **The sending over the workers,** a session to a task, handed to ENet on the one thread it knows. A record that is the same for all is encoded once.
3. **The line:** the shorter interval, or records as differences.
4. **Lists shared by leaf** for who may notice what.
5. **The frames' Jolt worlds side by side,** since bodies of two frames do not meet.
6. **The game's own systems by leaf,** with `ComputeThenApply`, where a profile shows one is worth it: J31 found that a system must do much work.
7. **Too much all the same:** what is far is sent less, then minds think less often, and last the world's time slows, [as EVE Online's does](https://www.eveonline.com/news/view/introducing-time-dilation-tidi), if the game says it may. Nobody is thrown out.

**Limits met on the way:** `maxSessions` is 32 by default; ENet numbers 4,095 peers at most, and works on one thread; and a client that draws hundreds of people is work of its own.

**Done when,** with 320 bots in five boroughs, by a line of 40 ms with 5 % lost: each has word of its 63 neighbours ten times a second; a walk back and forth over an edge, and a shot across it, are as quick and as right as in the middle; the server's turn, step and sending, is under 16 ms on the
3900X (a best guess); and the state hash is the same on any number of threads and however the tree split.
