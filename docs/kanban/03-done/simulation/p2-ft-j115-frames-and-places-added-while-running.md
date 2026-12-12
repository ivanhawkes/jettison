---
title: 'Frames and places added while running'
description: 'For Manifest''s L11 and L12'
date: '2026-12-12'
author: Ivan Hawkes
params:
    completionDate: '2026-12-12'
    due: null
    dependencies: null
    references:
        - p2-ft-j114-links-joined-while-the-world-runs
---

A frame defined while the world runs, and places added to a frame already defined, saved, restored
and published within one step, for Manifest's
[L11](../../../../../manifest/docs/kanban/01-to-do/space/p2-ft-l11-rival-connections.md) and
[L12](../../../../../manifest/docs/kanban/01-to-do/space/p2-ft-l12-a-generated-frontier.md).

<!--more-->

**Built.** `PhysicsWorld::AttachRunTimeFrames(world, maker)` registers `Physics::RunTimeFrame`
(a frame and a revision) and the game's `FrameMaker`, which makes a frame's model from the entity
holding the `RunTimeFrame` and the game's own components there. Physics makes each held frame's
model in entity order as its step begins (`MakeFrames`, which a command publishing a frame or a
place may call so the systems before physics see it) and afresh as a save loads, before the bodies in
it are checked; it keeps a model while its entity and revision are unchanged, and drops one no entity
holds. A place is added by changing the game's components and raising the revision. A frame defined
at start-up answers with the made model while an entity holds it, so a place can be added to a frame
of the game's content. A frame of none, one held twice and state the maker refuses throw
`std::invalid_argument` before physics changes anything, in `MakeFrames` and in the step, and a
save holding one is refused. `HasFrame` answers for both kinds.

**Decided** ([decisions](../../../decisions.md#physics)): a frame defined while the world runs is
state on an entity, its model the game's made from it, as J114's links are state on an entity; one
mechanism serves a frame added and a place added. Rejected: a registry of places beside the model,
which could not place one as a game's model does (an orbit), and redefining a frame by call, which a
load could not repeat. Which frame, when, and how the map grows (L12's ratio) stay Manifest's. A world
that does not attach it saves and hashes as before, so no pinned hash moved.

**Met.** The `physics` suite (`RunTimeFrameTests.cpp`) raises an island while a world runs, its
boats placed at its jetties in that step, builds a jetty on it at the next revision, saves and loads
it to the same bytes and steps both to the same hash, and drops it on a load of an earlier save; it
refuses each malformed frame and a save holding one, and holds a start-up frame by a made model and
lets it go. The `transit` suite, the engine's consumer, publishes a frame with its place, a link to
the harbour and a car on rails there in one command, then a place on the harbour of its start-up with
a link to a building's door; the save between holds the first whole and none of the second, and the
world recovered from it, and from the start, with the recorded commands reaches the same state hash
and the same route ([physics](../../../physics.md#frames-and-places-defined-while-the-world-runs),
[transit](../../../transit.md#links)). Suites run: those the change reaches (`scripts/affected.py`):
`neutral_words`, `physics`, `ai`, `transit`, `dock`, `render`, `app`, `bake_collision`,
`cook`, `cook_cli`, `sample-ground`, `test_content_pack`, `devtools_alone`, `dependency_probe`.

**Not built:** a portal's exit at a place added while the world runs is located from the game's own
state, since `Portals`' load check runs before physics takes the save's models
([limits](../../../physics.md#limits-and-open-work)); Manifest uses `ComeOut` directly, which needs
none.
