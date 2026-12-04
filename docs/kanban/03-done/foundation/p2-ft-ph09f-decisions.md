---
title: 'Decisions'
description: 'Phase 9f'
date: '2026-11-12'
author: Ivan Hawkes
params:
    completionDate: '2026-11-12'
    due: null
    dependencies: null
    references:
        - p2-ep-ph09-ai-and-docks
---

Phase 9f, decisions.

<!--more-->

## Work

Done 2026-11-12. Catalogue entry 26. Utility AI (`ai/UtilityAi.h`): response curves (linear, power,
logistic and a step, clamped, and inverted on asking), considerations over an input's range, an
action's score the product of its considerations made up for their number, times its weight, and
decisions as data (`defs/decisions`, `Ai::DecisionDefinition`), checked as they are defined;
`Ai::Choose` scores the game's options in order against the best so far, asking an option for no
more of its inputs once it cannot win, the earliest of equals first and none when every one scores
nothing. Behaviour trees (`ai/BehaviourTree.h`): trees as data (`defs/behaviours`,
`Ai::BehaviourDefinition`) of sequences, selectors, inverts, succeeds, repeats, loops, waits in
whole steps and the game's tasks by name with arguments, checked as they are defined against the
tasks defined (`Ai::Behaviours::DefineTask`); an entity's place in its tree (`Ai::Behaviour`), a
memory and a flag a node, saved; the system `behaviour`, first in the step, before `spatial`,
ticking every tree in entity order, its composites resuming their running child, nothing
interrupting it, and a repeat's or a loop's next run at the next tick
([decided](../../../decisions.md)). A task's commands applied at once and not recorded
(`Sim::SimWorld::Apply`, [decided](../../../decisions.md)). A ship comes out of a gate clear of
every body there and of what came out before it in the step, on rings across the gate a hull's
breadth and 20 m apart, for which `LaneTravel::Attach` takes the physics world. In the shell
(`app/src/Traders.h`): seven traders, five transports and two shuttles parked at Highport and Corva
at the start, each commanded by the AI (`App::TraderController`), following
`defs/behaviours/trader.yaml` and choosing their runs by `defs/decisions/trade.yaml`, on the margin,
the rivals after the same shelf and the credits a second over the route (`Ai::PlotRoute` by course);
their tasks lift off a pad, fly round the station to the gate, enter its lane within 150 m of its
centre, ask for a pad and wait for one held off the station in their place in the queue, trade, and
wait while the cargo crosses the deck. The console's `traders` reports them from the snapshots.

## Exit criterion

Met, and phase 9's: in the app suite, the seven traders over twenty minutes sell fourteen runs
across the lane, every trader at least one at a profit, in 28 crossings; they queue five times at
Corva's one free pad and are each served; they begin no contact but a hull's on its own pad as it is
let go (30), come no nearer each other in flight than 34.97 m between hulls, and have no trade, pad
or lane refused. Alone, a trader buys electronics at Corva for Highport, and with its rivals all
after that shelf it buys copper; with no credits it waits, and with copper in its hold it sells it.
A world saved four minutes in carries on to the same state hash, pinned in Debug at
`0xe3d0ffb25ad741ee` and checked in Release. In the AI suite, each curve at its known values, a
score made up for its considerations and cut short once beaten, the best option chosen, the earliest
of equals and none of nothing; a tree's sequences and selectors, a running child resumed, the
decorators, waits in whole steps, a world saved mid-tree carrying on to the same hash, and every
shape a tree must not have refused; two ships through a gate in one step out a hull's breadth and 20
m apart across it, and a third a second later clear of both, touching nothing. In the sim suite, a
system's own commands applied at once and not recorded, and a replay of what was fed alone reaching
the same hash.
