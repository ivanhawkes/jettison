# Review: transit

Reviewed at `68f6fee3`, 2027-01-01, by Astra 6.3 at medium effort.

The earlier fixes hold, including the checks for missing shapes. The priority is to check trips
against the frames the save will restore. A valid save can fail on a fresh start, while a trip
whose arrival frame has gone can load and stop physics after arrival.

## Findings

### 16. [bug] [high] A trip on a carrier created during play can fail to load in a fresh world

**Fixed 2027-01-01:** while a save loads, physics answers by the frames the save makes.

- **Where:** `source/engine/transit/src/Passage.cpp:158-166,216-228` and
  `source/engine/transit/src/Portal.cpp:85-93,166-172` (load checks and `Missing`),
  `source/engine/sim/src/SimWorld.cpp:493-501,517-518` (`Load`) and
  `source/engine/physics/src/PhysicsWorld.cpp:2014-2020,3216-3221` (`FrameOrigin`, `Prepare`).
- **Now:** Physics has built the saved frame models when transit checks carriers and exits.
  The locator in the guide calls the live physics world, which still has the old models.
  Whether the same bytes load depends on which places the receiving world already has.
- **Better:** Give locators a read-only view of frame queries. Supply the prepared models during
  load and the current ones during play. Keep the live world untouched until all checks pass.
  Test a trip using a newly published place in a fresh world and one with a different revision.
- **Checked:** `build/reviews/modules/transit/probe.cpp` combined the publication in
  `source/engine/transit/tests/LinkTests.cpp:228-259,285` with the locator in
  `source/engine/transit/tests/PassageTests.cpp:82-84`. The original world reloaded and arrived.
  A fresh copy refused the same save because Reef's ‘mooring 1’ was undefined. Traced the same
  lookup in the portal fixture at `source/engine/transit/tests/PortalTests.cpp:53`.
- **Effort:** medium, across physics, simulation load checks, transit and both fixtures.

### 17. [resilience] [high] A missing arrival local frame stops physics after a successful load

**Fixed 2027-01-01:** such a trip is refused, as it begins and as a save loads.

- **Where:** `source/engine/transit/src/Passage.cpp:164-172,219-220,294` (`Attach`, `Missing`, `Place`),
  `source/engine/transit/src/Portal.cpp:54-58,91-100,171` (`ComeOut`, `Attach`, `Missing`) and
  `source/engine/physics/src/PhysicsWorld.cpp:951-964,2323-2329` (`UnknownFrame`, `Step`).
- **Now:** A passage can have a fixed path and arrive in a named local frame. With no carrier
  there is no lookup at all. A portal checks that its exit resolves but discards the local frame
  returned. If a definition disappears, the trip can finish and report arrival before physics
  discovers it cannot recreate the body. This breaks the arrival guarantee in `docs/decisions.md:307-311`.
- **Better:** Check the body's destination local frame independently of the carrier or exit, at
  entry and on load. Use physics' existing frame check against the models from 16. For a portal
  resolve the exit at its scheduled arrival time. Keep bodyless trips exempt from this check.
- **Checked:** The probe saved a car on a fixed path ending in the ferry's local frame. The
  original world recreated one body. A world without that frame loaded the save, removed the
  passage on arrival and threw on the next step. Test refusal with the receiving save unchanged.
- **Effort:** small after 16, in the two trip checks and their tests.

### 18. [bug] [medium] A repeated endpoint can turn an arriving vehicle away from its last leg

- **Where:** `source/engine/transit/src/Path.cpp:44-57` (`Along`) and
  `source/engine/transit/src/Passage.cpp:290-292` (`Passages::Place`).
- **Now:** Subtracting earlier lengths from the total can leave slightly more than the final
  moving leg's length. With a repeated endpoint that leg misses the last-index check. The loop
  skips the zero leg and returns the default −Z direction. This also rotates the clearance rings.
- **Better:** At share one return the endpoint with the direction of the last non-zero leg.
  Keep the fallback for a wholly stationary way. Share this endpoint rule with Manifest's
  `EndLeg` at `../manifest/source/game/space/src/Cruise.cpp:172-182`.
- **Checked:** The probe followed (0, 0), (1, 3), (2, 3), (2, 3) in the XY plane. The result
  faced −Z instead of +X. The duplicate in `source/engine/transit/tests/PassageTests.cpp:336-342`
  is internal and both leg lengths are exact integers. Add the trailing case there.
- **Effort:** small, in path sampling and its tests. Recheck cruise headings if sharing the rule.

### 19. [bug] [medium] Giving an occupied slot to a second entity leaves two held claims

- **Where:** `source/engine/transit/include/jettison/transit/Slot.h:60-80,140-152`
  (`RequireUnclaimed`, `Hold` and `Lapse`).
- **Now:** The previous fix prevents one claimant taking two slots. Two different claimants
  can still take the same slot. The second replaces the holder and expiry, leaving the first
  with a held claim that never lapses and prevents it asking again.
- **Better:** Refuse an existing holder before writing either side. Check the holder alone here,
  since `Serve` can award the slot with more waiters behind. Test that refusal preserves both
  claims and the expiry, then lapse the original hold and serve the queue.
- **Checked:** The probe called `Hold` for two cars on one bay. Both claims reported held.
  Manifest checks availability before awarding a gate in
  `../manifest/source/game/space/src/Gates.cpp:336-352,392-409`. Reproduced in the SDK only.
- **Effort:** small, in the template, its contract and the slot suite.

### 20. [speed] [medium] A route search sorts every link again for each joined crossing

- **Where:** `source/engine/transit/src/Link.cpp:40-42,50-59` (`Join`, `Through`),
  `source/engine/sim/include/jettison/sim/Order.h:19-25` (`InEntityOrder`),
  `../manifest/source/game/space/src/Routes.cpp:52-63` (`WaysOf`) and
  `../manifest/source/game/space/src/Galaxy.cpp:178-196` (`ExitThrough`).
- **Now:** Manifest already visits links in order. Each lookup that reaches transit allocates
  and sorts the entire list again to select one match. Joining a link does this twice more.
- **Better:** Scan the view once per lookup, retaining the matching entity with the lowest
  integral identifier. Construct the hop once. In Manifest, factor out conversion of an already
  selected link into an exit, preserving the priority of authored lanes. Keep routing in the game
  as decided in `docs/decisions.md:327-332` and remove the contrary promise in `docs/scope.md:125`.
- **Checked:** Traced the calls. With N joined links and no authored overlap, enumeration makes
  N + 1 sorts of N identifiers. No timing taken. Test the tie rule with directly inserted links
  in reverse identifier order and compare mixed routes in Manifest.
- **Effort:** small for the engine lookup, medium with the game change and route tests.

## Looked at and sound

- The clang-debug build at `-j 5` and transit CTest at `-j 4` passed through `scripts/heavy.sh`.
  The separate probe built and ran through the same wrapper.
- Both trip systems refuse rails and overlapping travel, count post-physics departures from the
  step's end, check saved shapes and exclude arriving sensors from later clearance checks.
- Slot service consumes vanished waiters. Gate crossings consider only supplied sensor slots.
  The old route planner is gone. Near-vertical headings use a safe up axis.
- The ferry replay pins both state hashes and compares skipped and stepped saves. Profile tests
  preserve rest-to-rest results bit for bit and integrate unequal end speeds independently.
