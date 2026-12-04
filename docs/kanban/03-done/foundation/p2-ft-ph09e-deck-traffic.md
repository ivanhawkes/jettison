---
title: 'Deck traffic'
description: 'Phase 9e'
date: '2026-11-12'
author: Ivan Hawkes
params:
    completionDate: '2026-11-12'
    due: null
    dependencies: null
    references:
        - p2-ep-ph09-ai-and-docks
---

Phase 9e, deck traffic.

<!--more-->

## Work

Done 2026-11-12. Cargo carried across the deck in the simulation ([decided](../../../decisions.md)).
A station's roads from its layout (`dock/Roads.h`, `Dock::Roads`), made as it is defined and never
state: a road down each pier's side, in the wider strip of its top beside its pads; each pad's
apron, the middle of its aft edge, and its hatch, on its centre line where the dressing's keep-clear
box is (`Dock::HatchAft`); straight legs joining each bay and apron to every road at its nearest
point, and each bay to each apron, wherever the leg is on the deck, through nothing of the station
and across no pad; each pad routed once by A* (9a) from the bay nearest it by road, and a layout
with bays refused if a pad ships land on is not reached. A layout's deck traffic
(`Dock::DeckTraffic`): buggies a pad, crates a trip, speed, and working or parked. A trade becomes a
transfer: the shell's `Trade` settles its crates and price at once, as before, and calls
`Dock::Carry`, which gives the docked ship a `Dock::Transfer` of crates to go aboard and to come
off, a purchase and a sale of the same crates netted; the docks' step 5 (`dock/Deck.cpp`) sends a
`Dock::Buggy` out of the pad's bay while the ship has cargo for one and the pad has fewer out than
its buggies, an entity with a Transform on the station's rails and no body, driven along its route
at its speed on the right of the road, a buggy's gap behind the one ahead in its lane, holding a
node within 6 m of it while the next waits short of it, in entity order; at the hatch it hands its
crates aboard and takes a load off, at the bay it leaves its load and goes out again or in. The ship
is held until every crate for it is aboard and every one off it has been taken from its hatch
(`Dock::CargoCarried`), and `ReleasePad` refuses it until then (`Dock::ToCarry`). Parked buggies are
the dressing's, across each pad's stern, and their station's cargo moves a buggy's load each way at
each round trip of the pad's road shared among them; a station with no bays has its cargo at once.
Buggies and transfers saved and shown in snapshots. In the shell: each buggy drawn from the
snapshots, interpolated, a flatbed tug with its crates on its bed (`MakeBuggyProxy`,
`ShowBuggyLoads`); the roads' lane dividers painted; the market screen's status saying how many
crates are crossing; the console's `trade <good> <crates>`; Highport's buggies three a pad and
Corva's two, four crates a trip at 8 m/s.

## Exit criterion

Met: in the dock suite, Highport's roads (44 nodes, 44 edges, every edge at least 12 m) with each
pad's bay and its way to it, 90.6, 396.8 and 606.8 m out along each pier, and Corva's; a layout
whose pad no bay reaches refused; a shuttle's twenty crates aboard Highport's pad 1 in 45.4 s with
`undock` refused on the way, three buggies out at most, every buggy on the deck and none nearer
another than the 4 m between lanes, and its buggies back in the bay after; twenty crates off pad 2
in 160.2 s; every one of Highport's twelve pads loading or unloading forty crates at once, all done
in 537.8 s with no buggy nearer another than 4 m; parked buggies moving twenty crates in 2,925
steps, five loads at 585 steps, the round trip of the 117 m road at 8 m/s shared by three; a station
with no bays done in a step; a ship gone mid-transfer, its buggies back in; crates bought and sold
back netted; and a transfer of two ships saved part-way and replayed to the same state hash, pinned
in Debug at `0x428e1325bd13a2c9` and checked in Release and under the sanitisers. The approach's
hash re-pinned at `0x8ace2f180f55bb5c` for the new empty storages alone, 9d's without them. In the
app suite, Highport's 32 road lines among its paint, a buggy's proxy within its 4 × 2.4 m footprint
carrying the crates its snapshot has, and 36 parked buggies across the sterns of a parked Highport's
twelve pads.
