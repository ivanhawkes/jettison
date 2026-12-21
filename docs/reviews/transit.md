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

## A second review, by Astra 6.3 at high effort

Made for the review-model evaluation without sight of the findings above: Astra 6.3 at high effort reviewed
`f6642c96` on 2026-12-21.

The suite covers motion profiles and replay well, and all four previous fixes are in place.
The first priority is to keep each slot's queue and each traveller's claim in agreement. A second
request can otherwise stop the simulation in the middle of serving a queue.

### 9. [bug] [high] A second slot claim can make Serve loop forever

**Fixed 2026-12-21.** The loop had already gone with 7's fix; the claims left tangled are refused now.

- **Where:** `source/engine/transit/include/jettison/transit/Slot.h:55-93`, `Hold`, `Wait` and
  `GiveUp`, and `:139-149`, `Serve`. The example caller is `Ask` in `docs/transit.md:394-400`.
- **Now:** A car waiting for bay A asks for free bay B. `Hold` replaces its claim but leaves it in
  A's queue. When A becomes free, `Serve` calls `GiveUp` on the front car, releasing B. If the
  offer is declined, the car is still first in A's queue and has no claim left to remove. Every
  iteration offers it A again. An accepted offer also leaves the holder in the queue.
- **Better:** Refuse a second claim in both `Hold` and `Wait` before changing either side. Require
  an explicit `GiveUp` to switch. Have `Serve` consume the front entry itself and only remove a
  matching waiting claim. Test switching bays and declining an offer with another car behind.
- **Checked:** The probe stopped the callback on its third offer to the same car. One entry remained
  and the car had no claim. Manifest guards this case in `Gates::Request` at
  `../manifest/source/game/space/src/Gates.cpp:305-308`. The SDK example checks only the bay.
- **Effort:** small, in the slot templates, example and car park tests.

### 10. [resilience] [high] A mid-trip save can load without the shape needed for arrival

**Fixed 2026-12-21.**

- **Where:** `source/engine/transit/src/Passage.cpp:144-153,267`, `Passages::Attach` and `Place`,
  and `source/engine/transit/src/Portal.cpp:85-96,38-41`, `Portals::Attach` and `ComeOut`.
  See `PhysicsWorld::Prepare` and `ShapeRadius` in
  `source/engine/physics/src/PhysicsWorld.cpp:2668-2670,1534-1540`.
- **Now:** Once physics has removed the traveller, it has no body record to check on load. Transit
  checks the carrier or exit alone. If a mod supplying the vehicle shape is gone, the load commits
  and the arrival throws after physics has run. The shell allows changed mods and a failed step
  ends the run (`docs/persistence.md:293-304`).
- **Better:** In the existing load checks, use `PhysicsWorld::HasShape` on `Passage::body` and on
  the retained `Physics::Body` of a portal traveller, if present. Name the traveller and shape in
  the refusal. Save after the departure step and check that refusal preserves the receiving world.
  Keep a successful case for a portal traveller without a body.
- **Checked:** Saved a van on each kind of trip at step 2 with zero physics bodies. Both saves
  loaded into worlds without the van definition. Both threw `Physics: shape 'van' is not defined`
  on the step from 3 to 4.
- **Effort:** small, in both load checks and their fixtures.

### 11. [bug] [medium] The departure rails can take a traveller back after arrival

**The same as 5, fixed 2026-12-20.**

- **Where:** `source/engine/transit/src/Passage.cpp:35-40,158-181`, `TakeOut` and `Passages::Begin`,
  and `source/engine/transit/src/Portal.cpp:21-25,101-125`, `Depart` and `Portals::Enter`.
  Physics places rails in `source/engine/physics/src/PhysicsWorld.cpp:1842-1858,2035-2046`.
- **Now:** Both systems accept a traveller with `Physics::OnRails`. A clamped vehicle has just
  this combination of components (`source/engine/dock/src/Docks.cpp:1078-1088`). The old rails
  still own its transform when transit returns it to physics. In another frame, the old rail
  name can instead make the next step fail.
- **Better:** Refuse both trips before departure while the traveller is on rails. Leave release to
  the system holding it. State the same precondition on `TakeOut` and `Depart`. Test that refusal
  keeps the rails and body intact, then detach and check the position one step past arrival.
- **Checked:** A kinematic car on the ferry arrived at 10 m and was back at 0 m one step later.
  Through a door to the building, the next step threw looking for the ferry there. Manifest's
  cruise already checks for rails at `../manifest/source/game/space/src/Cruise.cpp:1010-1013`.
- **Effort:** small, across the entry checks, public contracts and two traveller tests.

### 12. [bug] [medium] Facing can leave a traveller short of a nearly vertical exit

**Fixed 2026-12-21.**

- **Where:** `source/engine/transit/src/Path.cpp:12-13,26-30`, `Facing`, and
  `build/clang-debug/_deps/glm-src/glm/gtc/quaternion.inl:179-188`, `quatLookAtRH`.
  `ComeOut` uses the rotation for exit clearance in `source/engine/transit/src/Portal.cpp:41-45`.
- **Now:** GLM floors the squared length of the right vector at 0.00001 when normalising it.
  Transit still uses Y as up for some directions below that threshold. The resulting basis gives
  a non-unit quaternion. An arrival moved along its local −Z can fall short of the doorway.
- **Better:** Switch to X as up before the squared length of the cross product with Y reaches
  GLM's floor. Test both poles and both sides of the switch for unit length and for local −Z
  rotating to the requested direction. Keep ordinary headings and the exact vertical case unchanged.
- **Checked:** For the unit direction along `(0, 500, -1)`, the probe measured quaternion length
  0.903453. A metre forward advanced only 0.816595 m along the intended axis. Manifest also uses
  `Facing` for gate exits at `../manifest/source/game/space/src/StarSystem.cpp:367`.
- **Effort:** small, in `Facing` and its direction tests. Check Manifest's gate and cruise results.

### 13. [dry] [medium] The engine and Manifest build separate graphs for the same route search

**Moot: the route planner went for 8 on 2026-12-20.**

- **Where:** `source/engine/transit/src/Link.cpp:66-143`, `FindRoute`, and
  `../manifest/source/game/space/src/Routes.cpp:69-129`, `Plot`. See also the tie rule at
  `docs/transit.md:160-166` and `source/engine/transit/tests/LinkTests.cpp:172-184`.
- **Now:** Both number endpoints, connect places in each frame, call `Ai::FindPath` and infer the
  links taken from node pairs. Manifest needs authored lanes alongside links and filters them
  before the search. The engine only accepts a registry. It scans all links again per path edge
  and can ask the game to price the same crossing twice. The guide promises the first link
  joined wins a tie, although node numbering uses entity order and no join order is saved.
- **Better:** Let transit search an ordered list of pairs of places and durations, returning the
  indices and directions taken. Resolve parallel crossings and links once when building the graph.
  Feed it links in entity order in the engine fixture and the permitted lanes and links from
  Manifest's `WaysOf`. Keep tolls and access rules in Manifest. Document the search's tie order
  and test recycled identifiers, same-frame alternatives and mixed routes.
- **Checked:** `rg -F 'FindRoute(' source ../manifest/source` found callers only in `LinkTests.cpp`.
  `RouteOver` uses `PlotRoute` at `../manifest/source/game/content/src/Content.cpp:2272-2275`.
  After one entity was recycled, the probe joined equal links 1048576 then 1 and took 1.
- **Effort:** medium, across the SDK, Manifest's route adapter, both suites and the guide.

### 14. [tests] [medium] The fingerprint suite has no fixed transit state hash

**Fixed 2026-12-21.**

- **Where:** `source/engine/transit/CMakeLists.txt:7-9`, `fingerprint`,
  `source/engine/transit/tests/PassageTests.cpp:193-226`, the ferry replay, and
  `source/engine/transit/tests/LinkTests.cpp:107,373-377`, link recovery.
- **Now:** Every state hash is compared with another run of the same executable. A change in
  placement or saved fields common to both runs passes, even if Debug and Release disagree.
  `docs/build-and-gates.md:322-324,333` says these builds check the same fixed hash.
- **Better:** Pin the ferry world's hash mid-passage with its path, body and transform saved,
  and at arrival before the next solver step. Keep the stepped, skipped and loaded comparisons.
- **Checked:** Searched the module for `StateHash` and pins. `ProfileTests.cpp:180-252` pins
  individual profile results. The simulation suite shows the whole-world check at
  `source/engine/sim/tests/SimTests.cpp:410`.
- **Effort:** small, in the ferry fixture, verifying the same values across build types.

### 15. [bug] [medium] A sensor arriving in the same batch pushes a later car off its exit

**Fixed 2026-12-21.** Found by the review-model comparison, by reading the code.

- **Where:** `source/engine/transit/src/Passage.cpp`, `Passages`' arrival loop, and
  `source/engine/transit/src/Portal.cpp`, `ComeOut`.
- **Now:** `Occupants` leaves sensors out, but both arrival loops added every arrival to the occupants
  once placed, sensor or not. A sensor placed before a car in the batch took the car's exit, and the
  car came out on a ring.
- **Fixed:** `Admit` adds an arrival as `Occupants` counts it, and both loops call it. The test sends a
  sensor and a car to one exit in one batch; it failed on the old push, and the car keeps its exit now.
- **Checked:** The transit suite passes (35 cases).
- **Effort:** small.

### Looked at and sound (second review)

- The `clang-debug` build and `ctest -j 24 -R '^transit$'` passed through lane B's `heavy.sh`.
  The separate checks are in `build/reviews/modules/transit/probe.cpp` and `probe.log`.
- Missing carriers and exits are checked on entry and load. A passage and a portal exclude each
  other in either order. Only supplied sensor slots report crossings.
- The ring search agrees with the exhaustive search around the disc boundary. The profile tests
  integrate unequal end speeds and preserve the rest-to-rest results bit for bit.
