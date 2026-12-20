# Review: transit

Reviewed at `f6642c96`, 2026-12-20, by Sol 6.2 at high effort.

The transit suite covers ordinary arrivals, quiet steps and resumption from saves well. The first
change worth making is to settle which system owns a traveller's placement before it sets out.
A rail-bound traveller can appear to arrive and then stop the world on the next physics step.

## Findings

### 5. [bug] [high] A rail-bound traveller can stop physics after arriving

**Fixed 2026-12-20.**

- **Where:** `source/engine/transit/src/Passage.cpp:35-40,158-181` (`TakeOut`, `Passages::Begin`);
  `source/engine/transit/src/Portal.cpp:21-25,101-124` (`Depart`, `Portals::Enter`);
  `source/engine/physics/src/PhysicsWorld.cpp:1837-1858,2043-2045` (`PhysicsWorld::Step`).
- **Now:** Both entry points accept a traveller with `Physics::OnRails` and leave that component
  in place. After a passage ends, physics puts the traveller back on its departure rails. After
  a portal changes its frame, physics looks for those rails in the destination and refuses the
  next step if they are absent. The arrival has already been reported. This breaks the arrival
  placement in `docs/decisions.md:212-216`.
- **Better:** Refuse a traveller still on rails at both entry points before changing its state.
  Require games using the lower-level departure helpers to release rails through their own
  docking or vehicle rules first. Cover a kinematic traveller with a real rail assignment in
  each entry test.
- **Checked:** In `build/reviews/modules/transit/current.cpp`, a car on the ferry's rails arrived
  at x = 50 m after a passage and was back at x = 0.15 m a step later. After a portal to a
  defined building, physics refused the next step because that frame had no ferry. Manifest
  already refuses a cruise with rails at `../manifest/source/game/space/src/Cruise.cpp:1009-1015`.
- **Effort:** small, in both entry checks, their contracts and their fixtures.

### 6. [bug] [medium] A gated trip's arrival tick depends on system order

**Fixed 2026-12-20.**

- **Where:** `source/engine/transit/src/Portal.cpp:119-124,128-146` (`Portals::Enter`, `Arrive`);
  `source/engine/transit/src/Passage.cpp:175-180` (`Passages::Begin`);
  `source/engine/transit/tests/SlotTests.cpp:63-75,136-141` (post-physics booth).
- **Now:** A gate reacts to contacts after physics, when the departure pose belongs to the end
  of the step and the clock still reads its start. A one-step trip booked then is already due.
  A booth before `portals` lets the traveller out in the same step and physics never sees it
  out of frame. With the booth after `portals`, the same trip arrives past its recorded tick.
  Passages started after physics also count the step physics has just run towards their span.
- **Better:** Count the duration from the boundary the traveller departs at. Use the clock
  before physics and the end boundary after physics, for both the locator and the saved step
  counts. `PhysicsWorld::PlacedAt` exposes the distinction, and Manifest's cruise launch uses
  it at `../manifest/source/game/space/src/Cruise.cpp:1050-1055`. Exercise a one-step trip in
  both orders and check that physics removes the body for the trip.
- **Checked:** The scratch booth recorded arrival step 2 in both worlds. With the booth first,
  the traveller was already out at step 2 and physics still held one body. With portals first,
  the traveller was still in the portal at step 2 and came out at step 3. The suite's timed
  portal starts between steps at `source/engine/transit/tests/PortalTests.cpp:84-107`.
- **Effort:** small, in the two entry points and the departure and arrival tests.

### 7. [bug] [medium] Slot service can loop on a waiter that has gone

**Fixed 2026-12-20.**

- **Where:** `source/engine/transit/include/jettison/transit/Slot.h:80-93,139-150` (`GiveUp`, `Serve`).
- **Now:** `Serve` relies on the waiter's claim to remove the front of the queue. A destroyed
  waiter has no claim, so `GiveUp` does nothing and the slot keeps offering the same entity.
  The documented `DropGone` pass runs before service. A waiter can still go while the game
  handles an earlier offer, or before a game serves a queue directly.
- **Better:** Make `Serve` remove the front entry from the slot it is serving before each
  offer. Skip a gone entity and remove the matching live claim before calling the game.
  Exercise a vanished head followed by a live waiter and check that the live one is served.
- **Checked:** The scratch queue ran `DropGone` and then removed the second waiter while turning
  away the first. The same destroyed entity was offered three times with the queue unchanged,
  when the probe stopped it. The existing test removes a waiter before the next cleanup
  at `source/engine/transit/tests/SlotTests.cpp:234-248`.
- **Effort:** small, in the slot helper and its queue test.

### 8. [yagni] [medium] The SDK maintains a route planner that only its tests call

**Fixed 2026-12-20.**

- **Where:** `source/engine/transit/src/Link.cpp:66-142` (`FindRoute`);
  `../manifest/source/game/space/src/Routes.cpp:69-129` (`Plot`).
- **Now:** Both planners build a graph of same-frame crossings and connections, then turn an
  `Ai::FindPath` result back into hops. Manifest's planner includes fixed lanes and the game's
  admission rules. The engine planner has no caller outside transit's tests. It also has a
  separate edge-selection pass and promises the first joined link on a tie
  (`docs/transit.md:160-165`), though it sorts by entity identifier.
- **Better:** Remove the test-only planner and its route types. Exercise publication, persistence
  and recovery by checking the restored link endpoints and directions through `Through`.
  If another consumer needs a common planner, start from both callers' requirements for edges
  and carry the chosen edge through the search.
- **Checked:** `rg -n 'FindRoute|Transit::Route|Transit::CrossingCost' source ../manifest/source`
  found only the transit declaration, definition and tests. Manifest's L09 records why it uses
  its own planner. The scratch route chose the newer of two equal links after the older one
  reused an entity slot.
- **Effort:** small, in the SDK, its tests and feature document. A shared planner would also
  touch Manifest's routing tests.

## Looked at and sound

- The locked `clang-debug` build and the `transit` suite passed with `ctest -j 24`. The focused
  checks are in `build/reviews/modules/transit/current.cpp` and `current.log`.
- The previous fixes check exits and carriers before departure and during load, refuse either
  order of overlapping trips, preserve the clearance search's result while skipping inner
  rings, and restrict gate crossings to supplied sensors.
- The ferry test compares stepped and skipped saves and resumes a loaded trip to the same hash.
  The profile tests pin rest-to-rest results and independently integrate unequal end speeds.
  The link fixture recovers both a newly published frame and a place added to a running frame.
