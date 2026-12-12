---
title: 'Links joined while the world runs'
description: 'For Manifest''s L09: Transit::Link and FindRoute'
date: '2026-12-12'
author: Ivan Hawkes
params:
    completionDate: '2026-12-12'
    due: null
    dependencies: null
    references: null
---

Links joined while the world runs, and an arrival through no exit, for Manifest's
[L09](../../../../../manifest/docs/kanban/01-to-do/space/p2-ft-l09-stargate-expedition-rules.md).

<!--more-->

`Transit::Link` joins two `Transit::Place`s (a frame and a name) both ways at a number of seconds, as
a component on an entity of its own, so it is saved, hashed and replayed with the world and removed
with its entity; `Join` refuses a malformed link and an end that already ends one, `Through` says
where a place leads, and `FindRoute` gives the quickest route over the links, with the game's cost
of crossing a frame, computed again from the registry at each call by `Ai::FindPath` over the
links in entity order. Decided: a link is state on an entity, not a service or a definition, and
no route is cached ([decisions](../../../decisions.md#transit)). An arrival through no exit needed
no new code: `Depart` holds an entity in no frame for as long as a game's own journey takes, and
`ComeOut` brings it out at a place the game makes. Removal beyond destroying the entity, and a
check against removing a link a trip is bound through, are not provided: Manifest's plan leaves
removing a gate to its own design.

Met: the `transit` suite, the engine's consumer, joins a ferry route and a causeway while a world
runs and routes over both the same after a load, with the same state hash; sends a car through a
portal to a link's far end, joins another link mid-trip and arrives as a loaded copy does, to the
byte; refuses each malformed link; and brings a car held out of every frame for 600 steps, across a
load, out where no exit is, clear of a car parked there ([transit](../../../transit.md#links)).
