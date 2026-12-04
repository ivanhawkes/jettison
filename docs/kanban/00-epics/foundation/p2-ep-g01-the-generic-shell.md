---
title: 'The generic shell'
description: 'G01: the shell made generic'
date: '2026-11-15'
author: Ivan Hawkes
params:
    completionDate: '2026-11-18'
    due: null
    dependencies: null
    references:
        - p2-ep-j97-neutral-sdk-and-manifest-integration
---

The shell made generic, G01, in five sub-phases.

<!--more-->

**Exit criterion:** **Done** 2026-11-18, in the five sub-phases below. The shell is generic and the
gameplay a game's ([decided](../../../decisions.md)). `app` and `dock` come off
`jettison_check_optional`'s users, so no engine module but `celestial`, `space` and `spacescene`
links one of them, held at every configure. The shell's galaxy and star systems, stations, docking
commands, piloting, cruise and jump, traffic, chase and cockpit cameras and flight panel move to the
space sample, composed through `App::Game` on the shell's seams (scene loading, the controlled
entity, a camera rig, console commands, panels); a hull's cruise drive is the game's component, not
`Dock::HullDefinition`'s. Physics' and the AI's `ship` fields and `Thrusters` take neutral names,
their saved names kept or migrated so no save breaks. A non-space game composed into the shell, with
its own scene, input and camera, runs in the smoke test; the space sample's smoke test, reference
frames and pinned hashes are unchanged. Its
[cross-review](../../../build-and-gates.md#cross-review), one over G01 from `f3fbbbb` (the user's,
2026-11-18), found three: a ground save loaded with a key held kept its rover driving, a sequence's
fade stayed on in a game with no jump to clear it, and the shell heard only an event whose field was
`ship`. Each was fixed with a test that failed first: the ground game takes the loaded controls as
those last sent, the shell clears a sequence's fade the frame it ends, and a game says which events
the player hears (`Game::Hears`, in place of `Followed`). Its second round, which the user extended
to a third, found two: the rover's proxy was the scene file's own entity, whose transform the sync
moved and a saved scene kept, and the smoke test's speed and turn still hung on the frame rate. The
game now builds its proxy as built (not authored) runtime state, and a piloting stage waits until
the game says what it flew has moved (`SmokeActions::piloting`). Met: each sub-phase's criterion,
below, G01f's the last.

G01 was worked in five sub-phases (what was G01c is in G01b), each a commit that left the gate green
and the space sample's run, frames and pinned hashes as they were. The code that moves goes to the
space sample (`source/samples/space`), the game app that extends the shell; what is reusable across
space games stays in or goes to `space` and `spacescene`.

## Cards

- [x] [The shell's seams](../../03-done/foundation/p2-ft-g01a-the-shells-seams.md)
- [x] [Space out of the shell](../../03-done/foundation/p2-ft-g01b-space-out-of-the-shell.md)
- [x] [Docks without space](../../03-done/foundation/p2-ft-g01d-docks-without-space.md)
- [x] [Neutral names](../../03-done/foundation/p2-ft-g01e-neutral-names.md)
- [x] [A non-space game](../../03-done/foundation/p2-ft-g01f-a-non-space-game.md)
