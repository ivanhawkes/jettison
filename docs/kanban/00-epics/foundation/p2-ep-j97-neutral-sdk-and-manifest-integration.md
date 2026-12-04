---
title: 'Neutral SDK and Manifest integration'
description: 'The engine made a neutral SDK for Manifest'
date: '2026-11-15'
author: Ivan Hawkes
params:
    completionDate: '2026-11-26'
    due: null
    dependencies: null
    references: null
---

The rows of work that made Jettison a neutral SDK and provisioned each gap Manifest found, from
2026-11-15 to 2026-11-26.

<!--more-->

The rows of work that made Jettison a neutral SDK and provisioned each gap Manifest found, as each
row was closed. The priority was approved 2026-11-15, and its rows closed from 2026-11-18 to
2026-11-25. They include the public host, the generic shell (G01) and the space extraction, done
2026-11-23 ([space extraction](../../../history/space-extraction.md)). Each row names the Manifest
task that needed it, from Manifest's [delivery
order](../../../../../manifest/docs/delivery-order.md). Open work is in the
[roadmap](../../README.md).

The current priority's rows as they were closed (approved 2026-11-15), each the Manifest task it is
([delivery order](../../../../../manifest/docs/delivery-order.md)) and the stage it unblocks.

The roadmap's status of this priority, as it was logged while the rows were worked:

Approved 2026-11-15. H02, H03, H04, H05, A01, W01 and M03 are done, in
history. Their
[cross-review](../../../build-and-gates.md#cross-review) ran 2026-11-18 over `c04303c` to `96c1ace`,
two
rounds: its findings were fixed (the commit after `96c1ace` records them), with the host API's
`Game::StarterShip` added. G01, the generic shell, is done, in
history. H07 closed Manifest's Stage 1 on
2026-11-18: its pin is `e53681e`, and the acceptance matrix passed against that fetch
([Manifest's history](../../../../../manifest/docs/history.md)). Manifest's C01 schema contract,
C02 definitions and C03 content set (2026-11-18) named no engine gap; its C04 (done 2026-11-19)
named map fields, provisioned in `4d60ea0`, Manifest's pin; its C05 scenarios (done 2026-11-19)
named none. Its C09, Jettison's ship and station definitions shared (done 2026-11-19), named
the fit rule without a world (`Dock::Fits`), provisioned in `15e2561`. Its C06, the validator on
the host's options (done 2026-11-19), named the package rules without a world
(`Host::DescribePackages`), provisioned in `30ea3f3`, Manifest's pin. Its C07, the validation
build graph (done 2026-11-19), named none, and its C08 (done 2026-11-19) closed its Stage 2 with
none. Next is its A02, after the stage's cross-review; A01 is done here.

The content-pipeline row, as it was closed with Manifest's Stage 2:

- [Content pipeline gaps](../../03-done/foundation/p2-ft-c02-content-pipeline-gaps.md)

The Stage 3 authority row, as it was closed with Manifest's Stage 3 (A07, 2026-11-19):

- [Stage 3 authority gaps](../../03-done/foundation/p2-ft-a02-stage-3-authority-gaps.md)

The network row, as it was closed with Manifest's N02 (2026-11-20), the engine's provision first:

- [Low-level networking](../../03-done/foundation/p2-ft-n02-low-level-networking.md)

Manifest's half followed the same day with no engine edit, first on a local SDK override and then
on the pin `65846bb`: its `remote` module serves a hosted world on `Net::Server`, a session's actor
resolved from its token by the verifier and its snapshot the actor's own view, and `manifest
--serve` steps the world unattended on `Time::FixedStepAccumulator`; `manifest-token` issues and
revokes tokens with `GenerateToken` and `DigestToken`, and the TUI's `connect` and `disconnect` play
on the server through `Net::Client` ([Manifest's
history](../../../../../manifest/docs/history/stage-4.md#n02-the-dedicated-server-and-remote-tui--2026-11-20)).

Manifest's N03 (2026-11-20) needed no engine edit either, on the same pin: several clients at once,
an actor in up to three sessions (Manifest's D-082, its fourth closed as `ServerFull` after
admission, since a `Verifier` refuses only as `BadCredential`), a reconnect's retry under the same
sequence, `InboundOverflow` past `maxInbound` and the world stepping with no session ([Manifest's
history](../../../../../manifest/docs/history/stage-4.md#n03-several-clients-reconnects-and-bounds--2026-11-20)).
One session per actor, for a variant where two would both steer, would want a `Superseded` reason.

Manifest's W03 (2026-11-20) needed no engine edit, on the same pin: its hosted order book settles on
owner and venue accounts through `Sim::SimWorld`'s systems and Manifest's own command path, with
each venue's broker quoting each turn, and its goods are counted in totes, an eighth of an IBC
([Manifest's
history](../../../../../manifest/docs/history/stage-4.md#w03-the-hosted-book-on-owner-and-venue-accounts--2026-11-20)).

The movement order, provisioned ahead of Manifest's W05 (2026-11-20), the one gap its W02 named:

- [The movement order](../../03-done/foundation/p2-ft-w05-the-movement-order.md)

The flight out of a station's reach, provisioned in Manifest's W05 (2026-11-20), where its travel
leaves a pad for a cruise, and the cruise by acceleration for its W17 (2026-11-20):

- [Out of a station's reach](../../03-done/foundation/p2-ft-w05-out-of-a-stations-reach.md)
- [Controls let go with a
  destination](../../03-done/foundation/p2-ft-w05-controls-let-go-with-a-destination.md)
- [Cruise by acceleration](../../03-done/foundation/p2-ft-w17-cruise-by-acceleration.md)

Manifest's W16 (2026-11-20) needed no engine edit, on the pin `54fb871`: a new player's starter ship
is parked on a `Dock` pad of the scenario's neutral public spaceport, as provisioning parked it at a
home venue before, with no home region or polity ([Manifest's
history](../../../../../manifest/docs/history/stage-4.md#w16-onboarding-at-a-neutral-spaceport--2026-11-20)).

Manifest's W15 (2026-11-20), the vertical slice, needed no engine edit either, on the same pin: its
console buys furs at Ore, sends the ship to Brine through the docks, the flight out and the cruise
by acceleration, and sells them there, stepping the 4.49 days, 23,298,304 steps, in 9 min 35 s of a
release build, about 25 µs a step; a server steps it in real time. A player's view of the journey
and of the book is Manifest's, over `Host::Session` and `net`'s snapshots, which go out at most once
an interval ([Manifest's
history](../../../../../manifest/docs/history/stage-4.md#w15-the-vertical-slice-through-the-console--2026-11-20)).

Manifest's W04 (2026-11-20), the regional economy, needed no engine edit, on the same pin: each
region's employer works its batches in a Manifest system ordered between the expiry sweep and the
brokers by the scheduler's declared edges, and on each turn pays wages, sells to its broker and its
households buy and consume through the book; health, happiness, the batches and the pantries are
Manifest's components, saved and hashed by the world like any ([Manifest's
history](../../../../../manifest/docs/history/stage-4.md#w04-the-regional-economy--2026-11-20)).

Manifest's W06 (2026-11-20), station life support and resupply, needed no engine edit, on the same
pin: a Manifest system ordered after its travel system connects a ship to its venue's life support
as it docks, from the `Ship::dockedAt` travel sets on observing a `Dock` docking, and lets go as it
leaves its pad, and off it draws the ship's own oxygen and cartridges each fixed step; refills and
cartridges come from the ship's hold, Manifest's components, saved and hashed like any ([Manifest's
history](../../../../../manifest/docs/history/stage-4.md#w06-station-life-support-and-resupply--2026-11-20)).

Manifest's W07 (2026-11-20), live and stale market observations, needed no engine edit, on the same
pin: a Manifest system ordered after its travel system refreshes each player's reports of the venues
their docked ships are at as the step ends, from its own book and its record of fills, and the
reports, the fills and the starting grant are Manifest's components, saved and hashed like any. A
player's snapshot is filtered by Manifest before `net` sends it ([Manifest's
history](../../../../../manifest/docs/history/stage-4.md#w07-live-and-stale-market-observations--2026-11-20)).

Manifest's W08 (2026-11-20), company-funded cargo upgrades, needed no engine edit, on the same pin:
a ship's purchased systems are a Manifest component, saved and hashed like any, and its hold is
computed from them by Manifest's effects engine. A hull's authored mass is the `Physics::Body` mass
a ship is spawned with, which Manifest's content holds to a float above 0 and to an inertia Jolt's
float arithmetic holds ([Manifest's
history](../../../../../manifest/docs/history/stage-4.md#w08-company-funded-cargo-upgrades--2026-11-20)).

The rails placed once a body, provisioned in Manifest's L26 (2026-11-20), the console's long step:

- [Rails placed once a body](../../03-done/foundation/p2-ft-l26-rails-placed-once-a-body.md)

The fast-forward over quiet steps, provisioned for Manifest's L27 (the user's, 2026-11-20, after
L26):

- [A fast-forward over quiet
  steps](../../03-done/foundation/p2-ft-l27-a-fast-forward-over-quiet-steps.md)

Manifest's W09 (2026-11-20), the complete trading fixture, needed no engine edit, on the same pin:
one command stream from purchase to upgrade, through Jettison's departure, cruise and docking, saved
in flight and loaded, replayed from the engine's record of applied commands, from the directory and
the pack, reaches one world hash in Debug, Release, sanitised and the TUI off; a cruise the engine
refuses, for a ship with no `CruiseDrive`, fails its journey with the ship and cargo where they are
([Manifest's
history](../../../../../manifest/docs/history/stage-4.md#w09-the-complete-trading-fixture--2026-11-20)).

Manifest's W10 (2026-11-21), standing trade policies, autopilot and NPC jobs, on pin `264a933`: each
ship's job trades through the players' own commands sent from a system, its quiet passing over a
blocked job's wait. Its zero-client run found a ship that circled the point above its pad until the
pad lapsed; the docks now stop a ship out along its pad's normal first, a stopgap ([carried
forward](../../README.md#stages)). Its L28 needed no engine edit ([Manifest's
history](../../../../../manifest/docs/history/stage-4.md#w10-standing-trade-policies-autopilot-and-npc-jobs--2026-11-21)).

Durable directories and a file lock, provisioned for Manifest's R02 (2026-11-24), and with them the
message longer than a packet that its Stage 4 review booked for the next engine change:

- [Durable directories and a world
  lock](../../03-done/foundation/p2-ft-r02-durable-directories-and-a-world-lock.md)
- [A message longer than a
  packet](../../03-done/foundation/p2-ft-r02-a-message-longer-than-a-packet.md)

Manifest's R02 is done on the pin `02c61a0` (2026-11-24): its world's directory made durably and
held by one server on the two, its token file written durably, and its limit 192 KiB, a view of
69,829 bytes reaching its client ([Manifest's
history](../../../../../manifest/docs/history/stage-5.md#r02-durable-io-directories-and-the-world-lock--2026-11-24)).

Manifest's R03 and R04 (2026-11-24), its journal and snapshots, needed no engine edit, on the same
pin: its batches, snapshots and catalogue are `Core::WriteFileDurably`'s files under
`Core::Fnv1a64`, a snapshot `SimWorld::Save`'s bytes, and its recovery `SimWorld::Load` and
`FastForward` with the requests queued again. Its user settled that a crash may lose up to 30 s of
play, so the journal is written every 30 s after the steps it records and not before each
([its
journal](../../../../../manifest/docs/history/stage-5-recovery-plan.md#the-journal-and-its-snapshots-r03-r04-2026-11-24)).
Its R05 (2026-11-24), a clean stop, backups and restore, needed none either: a backup is the
snapshot's bytes beside the world's identity, written with `Core::WriteFileDurably`, and a restore
copies one into a directory holding only its `Core::FileLock` and recovers it as a start does
([its
backups](../../../../../manifest/docs/history/stage-5-recovery-plan.md#shutdown-backups-and-limits-r05-2026-11-24)).

ImGui's backends out of `Devtools`, provisioned for Manifest's R07 (2026-11-24), the gap its R06
named:

- [ImGui's backends out of
  Devtools](../../03-done/foundation/p2-ft-r07-imguis-backends-out-of-devtools.md)

Its R07 (2026-11-24), the distribution, needed no engine edit beyond that split: its release build
links its four executables to run outside the Nix toolchain on glibc 2.39 or newer, and finds its
content from `Platform::ExecutablePath` and its writable places from `Platform::ResolvePaths`, both
already the engine's ([its
distribution](../../../../../manifest/docs/history/stage-5-recovery-plan.md#the-distribution-r07-2026-11-24)).
Its R08 (2026-11-24), clients reconnecting to a server restarted from its journal and a world
recovered with none, needed none either: what it proves is its journal's and its request ledger's,
on `net` as N02 left it ([its
recovery](../../../../../manifest/docs/history/stage-5-recovery-plan.md#reconnect-and-recovery-r08-2026-11-24)).

A world's saved names, provisioned for Manifest's R09 (2026-11-25), the gap its R01 named:

- [A world lists what its save
  holds](../../03-done/foundation/p2-ft-r09-a-world-lists-what-its-save-holds.md)

Its R09, the close of its Stage 5 (2026-11-25), needed that provision alone ([its
close](../../../../../manifest/docs/history/stage-5-recovery-plan.md#stage-5-closed-r09-2026-11-25)).
Its saves are to leave the thread that steps the world (its D-115, the user's); a writer for that,
if reusable, is the engine's.

Four gaps Manifest's Stage 5 cross-review found (2026-11-25), each provisioned here:

- [A world's saved names owned](../../03-done/foundation/p2-ft-r09-a-worlds-saved-names-owned.md)
- [A server's last messages
  delivered](../../03-done/foundation/p2-ft-r09-a-servers-last-messages-delivered.md)
- [One XDG directory resolved
  alone](../../03-done/foundation/p2-ft-r09-one-xdg-directory-resolved-alone.md)
- [A directory made private at
  once](../../03-done/foundation/p2-ft-r09-a-directory-made-private-at-once.md)

- [Overlap queries and all-hit
  casts](../../03-done/simulation/p2-ft-j07-overlap-queries-and-all-hit-casts.md)

- [Encryption](../../03-done/network-and-scripts/p2-ft-j01-encryption.md)

- [Behaviour trees](../../03-done/simulation/p2-ft-j03-behaviour-trees.md)

- [Dock control a game decides](../../03-done/simulation/p2-ft-j35-dock-control-a-game-decides.md)

- [The way in to a berth](../../03-done/simulation/p2-ft-j09-the-way-in-to-a-berth.md)

- [Steering among a structure](../../03-done/simulation/p2-ft-j08-steering-among-a-structure.md)

- [Picking against the
  snapshots](../../03-done/simulation/p2-ft-j06-picking-against-the-snapshots.md)

- [Scripts for mods and
  trees](../../03-done/network-and-scripts/p2-ft-j04-scripts-for-mods-and-trees.md)

- [Packs and mods](../../03-done/content-and-mods/p2-ft-j05-packs-and-mods.md)

- [The shell started through a
  session](../../03-done/network-and-scripts/p2-ft-j30-the-shell-started-through-a-session.md)

- [A script's sender](../../03-done/network-and-scripts/p2-ft-j02-a-scripts-sender.md)

A durable file made private, provisioned for Manifest's adoption of J01 (2026-11-26), whose server
keeps its secret key in a file only its owner may read:

- [A durable file made private](../../03-done/foundation/p2-ft-l01-a-durable-file-made-private.md)

Manifest's W18, W11 and W19 needed no engine edit, and later W12, W13 and W14 (2026-11-23),
competitive
procurement, regional governance and the close of its Stage 4, on the pin `3cdf679`. Its R01
(2026-11-24), the save and compatibility contract, a planning task, needed none either and names no
gap ([its
contract](../../../../../manifest/docs/history/stage-5-recovery-plan.md#save-and-compatibility-contract-r01-2026-11-24)):
a world cannot list what it registers but through its save's first bytes, which Manifest's R04 may
ask for. Its R06 (2026-11-24), the runtime distribution contract, a planning task, selects a
standalone
bundle for glibc 2.39 or newer, its TUI in it, and names one gap
([its
contract](../../../../../manifest/docs/history/stage-5-recovery-plan.md#the-runtime-distribution-contract-r06-2026-11-24)):
`imgui` carries ImGui's GLFW and Vulkan backends, so a terminal consumer of `Devtools` links
`libvulkan.so.1`, provisioned above before its R07. The cruise coast phase, provisioned for
Manifest's
W21 (2026-11-22), fuel burn, its slow runs coasting:

- [The cruise coast phase](../../03-done/foundation/p2-ft-w21-the-cruise-coast-phase.md)

Manifest's W21 slice 4, its policy choosing the burn per hour, sent traders between the stations of
one orbit, and found one engine gap, provisioned (2026-11-22):

- [A station's reach after
  physics](../../03-done/foundation/p2-ft-w21-a-stations-reach-after-physics.md)
- [The space extraction](../../03-done/foundation/p2-ft-w12-the-space-extraction.md)

- [The public host](../../03-done/foundation/p2-ft-h02-the-public-host.md)
- [The CPU-only build](../../03-done/foundation/p2-ft-h03-the-cpu-only-build.md)
- [An independent CPU consumer](../../03-done/foundation/p2-ft-h04-an-independent-cpu-consumer.md)
- [The sample extraction](../../03-done/foundation/p2-ft-h05-the-sample-extraction.md)
- [Frame and save metadata
  seams](../../03-done/foundation/p2-ft-a01-frame-and-save-metadata-seams.md)
- [Generic module boundaries](../../03-done/foundation/p2-ft-w01-generic-module-boundaries.md)
- [Map fields](../../03-done/foundation/p2-ft-c04-map-fields.md)
- [Fit without a world](../../03-done/foundation/p2-ft-c09-fit-without-a-world.md)
- [Package rules without a
  world](../../03-done/foundation/p2-ft-c06-package-rules-without-a-world.md)
- [A shared environment](../../03-done/foundation/p2-ft-m03-a-shared-environment.md)
- [The generic shell](p2-ep-g01-the-generic-shell.md), G01

- [The shell's seams](../../03-done/foundation/p2-ft-g01a-the-shells-seams.md)
- [Space out of the shell](../../03-done/foundation/p2-ft-g01b-space-out-of-the-shell.md)
- [Docks without space](../../03-done/foundation/p2-ft-g01d-docks-without-space.md)
- [Neutral names](../../03-done/foundation/p2-ft-g01e-neutral-names.md)
- [A non-space game](../../03-done/foundation/p2-ft-g01f-a-non-space-game.md)

## Cards

- [x] [Frame and save metadata seams](../../03-done/foundation/p2-ft-a01-frame-and-save-metadata-seams.md)
- [x] [Stage 3 authority gaps](../../03-done/foundation/p2-ft-a02-stage-3-authority-gaps.md)
- [x] [Content pipeline gaps](../../03-done/foundation/p2-ft-c02-content-pipeline-gaps.md)
- [x] [Map fields](../../03-done/foundation/p2-ft-c04-map-fields.md)
- [x] [Package rules without a world](../../03-done/foundation/p2-ft-c06-package-rules-without-a-world.md)
- [x] [Fit without a world](../../03-done/foundation/p2-ft-c09-fit-without-a-world.md)
- [x] [The generic shell](p2-ep-g01-the-generic-shell.md)
- [x] [The public host](../../03-done/foundation/p2-ft-h02-the-public-host.md)
- [x] [The CPU-only build](../../03-done/foundation/p2-ft-h03-the-cpu-only-build.md)
- [x] [An independent CPU consumer](../../03-done/foundation/p2-ft-h04-an-independent-cpu-consumer.md)
- [x] [The sample extraction](../../03-done/foundation/p2-ft-h05-the-sample-extraction.md)
- [x] [A durable file made private](../../03-done/foundation/p2-ft-l01-a-durable-file-made-private.md)
- [x] [Rails placed once a body](../../03-done/foundation/p2-ft-l26-rails-placed-once-a-body.md)
- [x] [A fast-forward over quiet steps](../../03-done/foundation/p2-ft-l27-a-fast-forward-over-quiet-steps.md)
- [x] [A shared environment](../../03-done/foundation/p2-ft-m03-a-shared-environment.md)
- [x] [Low-level networking](../../03-done/foundation/p2-ft-n02-low-level-networking.md)
- [x] [Durable directories and a world lock](../../03-done/foundation/p2-ft-r02-durable-directories-and-a-world-lock.md)
- [x] [A message longer than a packet](../../03-done/foundation/p2-ft-r02-a-message-longer-than-a-packet.md)
- [x] [ImGui's backends out of Devtools](../../03-done/foundation/p2-ft-r07-imguis-backends-out-of-devtools.md)
- [x] [A server's last messages delivered](../../03-done/foundation/p2-ft-r09-a-servers-last-messages-delivered.md)
- [x] [A world's saved names owned](../../03-done/foundation/p2-ft-r09-a-worlds-saved-names-owned.md)
- [x] [One XDG directory resolved alone](../../03-done/foundation/p2-ft-r09-one-xdg-directory-resolved-alone.md)
- [x] [A directory made private at once](../../03-done/foundation/p2-ft-r09-a-directory-made-private-at-once.md)
- [x] [A world lists what its save holds](../../03-done/foundation/p2-ft-r09-a-world-lists-what-its-save-holds.md)
- [x] [Generic module boundaries](../../03-done/foundation/p2-ft-w01-generic-module-boundaries.md)
- [x] [Controls let go with a destination](../../03-done/foundation/p2-ft-w05-controls-let-go-with-a-destination.md)
- [x] [The movement order](../../03-done/foundation/p2-ft-w05-the-movement-order.md)
- [x] [Out of a station's reach](../../03-done/foundation/p2-ft-w05-out-of-a-stations-reach.md)
- [x] [The space extraction](../../03-done/foundation/p2-ft-w12-the-space-extraction.md)
- [x] [Cruise by acceleration](../../03-done/foundation/p2-ft-w17-cruise-by-acceleration.md)
- [x] [The cruise coast phase](../../03-done/foundation/p2-ft-w21-the-cruise-coast-phase.md)
- [x] [A station's reach after physics](../../03-done/foundation/p2-ft-w21-a-stations-reach-after-physics.md)
