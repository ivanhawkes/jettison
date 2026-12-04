---
title: 'Behaviour trees'
description: 'Reactive and parallel nodes, and subtrees'
date: '2026-11-26'
author: Ivan Hawkes
params:
    completionDate: '2026-11-26'
    due: null
    dependencies: null
    references: null
---

Behaviour trees, J03: reactive and parallel nodes, a task's halt, subtrees, a blackboard, a command
giving an entity a tree, and trees ticked less often (neutral SDK)

<!--more-->

## As provisioned for Manifest

Behaviour trees, the roadmap's J03: the standard tools a game's AI expects, before a game writes the
same logic as one-off tasks. No Manifest task consumes them yet:

**Manifest task (stage):** None yet; Manifest chooses a job's next step with its own policy

**Exit criterion:** A tree could only resume its running child and never leave one, had no parallel,
subtree or memory of its own, could be given only by the game as it made the entity, and was ticked
every step. **Done** 2026-11-26: `ReactiveSequence` and `ReactiveSelector` tick from their first
child each tick and halt the branch they leave; `Parallel` ticks every child until `count` succeed
or cannot, then halts the rest, at most 32 children; a task's `TaskHalt`, called as a reactive node,
a parallel, `AssignBehaviour` or a helm taken leaves it running; `Subtree` names a tree defined
before, flattened in its place; `Ai::Blackboard`, integers and entities by key, saved and kept as
trees change; `AssignBehaviour`, refused as `no_such_entity`, `not_controller` or the new
`no_such_tree`; and a definition's `interval`, each entity ticked once in it at a step set by its
index, with quiet steps put off to the next tick. A save written before loads as it did; a world
with behaviours now also saves the blackboard's storage, empty until a task writes it, so resaved
its bytes and hash change. No pinned hash moved ([AI](../../../ai.md#behaviour-trees)).

**Met:** the `ai` suite's reactive sequence stops work once its condition fails, halting it; its
reactive selector breaks an errand off to flee and goes back to it; a parallel succeeds on one of
two and halts the other, needs every child with no count, fails at once on a failure it cannot make
up, and refuses a count past its children and a 33rd child; a trip of two subtrees runs as seven
nodes and refuses a tree not yet defined; the command assigns, replaces with a halt, refuses three
ways, takes a tree away keeping the blackboard, and the helm halts and restarts the tree, the
blackboard saved; and three entities on a six-step interval are each ticked once in six steps, on
different steps, a world fast-forwarded through 600 steps saving the same bytes as one stepped.
