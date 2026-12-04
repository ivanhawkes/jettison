---
title: 'The fleet and the helm'
description: 'Phase 13d'
date: '2026-11-14'
author: Ivan Hawkes
params:
    completionDate: '2026-11-14'
    due: null
    dependencies: null
    references:
        - p2-ep-ph13-crossing-a-system-gates-and-the-fleet
---

Phase 13d, the fleet and the helm.

<!--more-->

## Work

Done 2026-11-14. The sample's fleet ([decided](../../../decisions.md): a player has a fleet), and
the first tier's commands that carry their senders (9c). Before it, on 2026-11-14, a ship undocked
by its pilot, which seemed never to be let go: the docks flew every ship released out to the point
above its pad, beyond the station's sphere, 755 m over Highport's pad 1 at the lift's 20 m/s, 39 s
with steering writing over the pilot's controls, so the pad was given up only after the run that saw
it had stopped watching. `Dock::ReleasePad` gained `fly`, as `RequestPad` has it: a ship the docks
fly out (the traders', which cruise on) is flown as before; one its pilot flies (the shell's) is
lifted straight off the pad by its thrusters, 40 m (`Dock::kLiftHeight`), and held for the pilot, in
the dock suite 2.7 s after the clamps open, answering its controls after; no pin moved. The helm:
`Sim::Helm` on a ship, saved and in the snapshots, taken and left by `Ai::TakeHelm` and `LeaveHelm`
(`ai/BehaviourTree.h`) from one that commands the ship, a player or an AI, each at one helm at a
time, refused with a reason for another's helm, no one in particular, or a helm the sender is not
at. While it is held the ship's tree stands down; taking it takes away the ship's destination and
lets its controls go, what the game's rules fly it by (the docks, a cruise, a lane) going on, and
leaving it starts the tree again from the top. Senders: `Physics::SetFlightControls` is taken only
from the one at the helm or no one in particular (`Sim::MayFly`), else refused
(`FlightControlsRefused`, physics' first reason, `reason.physics.not_at_helm`);
`Ai::SetDestination`, `ClearDestination` (`DestinationRefused`) and `EnterLane` are refused from one
that does not command the ship, a gate sending a ship it cleared as no one in particular;
`Physics::Pick` carries its sender, which `Picked` hands back. The fleet (`app/src/Fleet.h`): the
ships a player commands, each fitted as a trader is (`FitForTrade`: a hold, a `Trader` and the
trader's tree), the shell's first among them at the player's helm. `App::BuyShip` sells a hull of
`defs/shipyard` (`ShipForSale`: a shuttle at 120,000 credits, a transport at 900,000) at a station
where a ship of the buyer's fleet is docked, parked on its lowest free pad the hull fits, the price
drawn from the owner's purse, and takes its helm, which hands the ship flown before to its
behaviour; refused (`reason.shell.*`, English and German) for no station, a hull not for sale, a
buyer who owns nothing, none of the fleet docked there, no free pad, a short purse. The trader's
`dock` gives up a pad its pilot was to land on and asks again for the docks to fly it. The shell
attaches to a ship of the fleet (`attach <n>`, ] and [, and a ship bought): its camera follows it,
the station it is docked at is bound for the market screen, and the scene shows its system, jumping
there or along its lane; `fleet` lists the fleet, `buy <hull>` buys, `helm` and H take and leave the
attached ship's helm, and P flies it only at its helm, following it otherwise; the flight panel
names the ship and who flies it. Every ship with a hull is drawn as its hull from the snapshots, the
proxies' map gone. The reference frame `docked` is updated for the panel's new lines. A save from
before the helm gives the player the helm of its ship (`GiveOldShipItsHelm`); the steered ships no
behaviour flies are the traffic, which a load had taken the traders for. The traders' pinned hash
moved with `Sim::Helm` registered, its old value passing with the registration taken out. A shipyard
screen is held over ([carried forward](../../README.md#stages)).

## Exit criterion

Met: in the app suite, a player at the helm of a shuttle docked at Highport buys a second for
120,000 credits, leaving 130,000; it is parked docked on Highport's next free pad, theirs, at their
helm, and the first's helm is left; five crates are bought from it at its helm; their controls fly
it, while those for the first, which its behaviour flies, and another player's for the second are
refused; two minutes on the first has chosen a run and left its pad more than 300 m behind, while
the second stands docked and its tree stood down. A transport the purse cannot pay for, a liner not
for sale, a buyer who owns nothing, a station where none of the fleet is docked and one with no
station are refused with their reasons, the purse untouched; bought until Highport has no free pad a
shuttle fits, each on the next, the last refused for no free pad, with one helm, the last ship's; a
world saved before the helm gives its ship the player's helm and fits it to trade, once. In the AI
suite, a ship's tree stands down at its helm while another counts on, its destination taken and its
controls let go, and taking a second helm leaves the first, whose tree starts at the top; the
refusals each by its reason; the helm saved and the tree stood down in a world loaded from it. In
the physics suite, flight controls from another player and from the owner of a ship no one is at the
helm of are refused, and the helm's and no one's taken; a pick's answer carries its sender. In the
sim, steering and lane suites, `MayFly`, and a destination and a lane refused from one that does not
command the ship. Under Xvfb, `buy shuttle` at Highport bought Ship 2 for 120,000 credits and took
its helm, Ship 1 left to its behaviour; Ship 2 bought two crates of wheat seeds from its pad at the
helm, while Ship 1 bought twenty crates of iron, lifted off and made for Ostra Anchorage, which ]
followed it to from behind, its panel saying its behaviour flies it; H took its helm and left it,
`attach 2` and `helm` went back, and a transport was refused with none of the fleet docked and a
liner as not for sale.
