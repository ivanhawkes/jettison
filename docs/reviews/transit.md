# Review: transit

Reviewed at `8f4b41d4`, 2026-12-09, by Sol at high effort.

The transit suite covers ordinary travel, slot order and replay well. The first change worth making
is to resolve portal exits and passage carriers before a failed lookup can leave a step half applied.

## Findings

### 1. [resilience] [high] A missing exit or carrier leaves the simulation part-way through a step

**Fixed 2026-12-10.**

- **Where:** `source/engine/transit/src/Portal.cpp:85-122`, `Portals::Enter` and `Arrive`;
  `source/engine/transit/src/Passage.cpp:136-176`, `Passages::Begin`, `Origin` and `Skip`;
  `source/engine/sim/src/SimWorld.cpp:222-267`, `Step` and `FastForward`.
- **Now:** A trip can start before transit knows whether its exit or carrier exists. An authored
  exit that has been renamed can fail only when the traveller is due out, after physics and any
  commands for that tick have run. Retrying runs physics again at the same clock count. A passage
  with a carrier and no locator can fail in a skip after the clock has already jumped. The portal
  batch itself is prepared before it moves anyone, but `docs/transit.md:207-209` promises that the
  whole step changes nothing. An exit can also disappear from a valid in-flight save when a mod
  changes, a load the shell permits by default (`docs/persistence.md:292-297`).
- **Better:** Check exit and carrier identities when accepting a trip and when loading an in-flight
  trip, with errors naming the entity, frame and missing reference. Give the locator a checked
  identity to evaluate at the end of each step, with placement defined for the lifetime of that
  trip. Document the requirement for games composing their own systems. Keep arriving after
  physics so clearance sees bodies at their end-of-step places.
- **Checked:** In the scratch probe, a missing exit left the clock at step 1 while another car
  advanced to x = 52 m and then to 53 m on retry. A quiet passage with a missing carrier
  moved the clock from 2 to 60 before throwing and left its traveller at the start. The existing
  missing-exit test checks the traveller alone (`source/engine/transit/tests/PortalTests.cpp:227-240`).
- **Effort:** medium, across the locator interfaces, the in-flight load checks and both systems' tests.

### 2. [bug] [medium] A traveller can be in a passage and a portal at the same time

**Fixed 2026-12-10.**

- **Where:** `source/engine/transit/src/Passage.cpp:136-149`, `Passages::Begin`;
  `source/engine/transit/src/Portal.cpp:85-99`, `Portals::Enter`.
- **Now:** A portal retains the body and sets the frame to `kNoFrame`. A passage checks for the
  frame component, so it still accepts that traveller. The reverse order also works because a
  passage retains its frame and a portal accepts entities without bodies. Both systems can then
  place the same traveller and report arrival. For example, a lift and a doorway can both accept
  a traveller in the same command batch.
- **Better:** Require a real frame before beginning a passage and reject an active `Passage`
  before entering a portal. Check both before changing anything. Exercise both command orders
  with both systems attached. Manifest already enforces these exclusions in its own systems
  (`../manifest/source/game/space/src/Cruise.cpp:979-989` and
  `../manifest/source/game/space/src/Lanes.cpp:98-102`).
- **Checked:** Both orders succeeded in the probe. Passage first restored the body while the
  traveller was still out of frame. Portal first restored the frame without the body and the
  passage overwrote the exit position in that same step.
- **Effort:** small, in the two entry points and a joint test.

### 3. [speed] [medium] Arrival clearance tests whole rings that one body already blocks

**Fixed 2026-12-10.**

- **Where:** `source/engine/transit/src/Passage.cpp:67-98`, `ClearPlace`;
  `source/engine/transit/src/Portal.cpp:31-42`, `ComeOut`;
  `../manifest/source/game/space/src/Cruise.cpp:1273-1278`, `CruiseTravel::Place`.
- **Now:** The search tries six points per ring number, so the number of candidates grows
  quadratically with the distance to the first clear ring. A small arrival above the middle of a
  large landing deck can be deep inside its bounding sphere. Even one such occupant makes the
  simulation spend a long time testing points it could dismiss together.
- **Better:** Project each expanded occupant sphere into the arrival plane. If the resulting disc
  has radius `R` and its centre is `D` from the desired point, it covers every ring of radius
  strictly below `R - D`. Start at the first ring that could have a clear point, keeping the boundary
  ring for the usual clearance test. Preserve candidate order and compare with the current search
  on centred, off-centre and nearly tangent obstacles.
- **Checked:** In the debug build, a 0.5 m radius arrival at the centre of a single 5 km radius
  occupant took about 505 ms to find a place. A full passage ending 3 m above a 10 km by 200 m
  deck took about 101 ms for the arrival step. The suite's ring case needs just one ring
  (`source/engine/transit/tests/PassageTests.cpp:249-257`).
- **Effort:** medium, in the shared placement helper and its regression cases.

### 4. [bug] [medium] Ordinary slots can report gated crossings

**Fixed 2026-12-10.**

- **Where:** `source/engine/transit/include/jettison/transit/Slot.h:189-210`, `Crossed`;
  `source/engine/physics/include/jettison/physics/PhysicsWorld.h:67-79`, `ContactEvent::sensor`.
- **Now:** The holder check accepts any contact with a slot, so a holder touching a solid bay
  can go through. The started-contact check assumes the slot is the sensor when the flag only
  says that one member of the pair is a sensor. It also reports passed bodies for slots outside
  the supplied list. This breaks the sensor rule in `docs/decisions.md:200-203`.
- **Better:** Select the supplied slots with sensor bodies once and use that set in both checks.
  For each beginning, check each endpoint against the set, and exclude the holder from that
  slot's passed results. Keep the caller's slot order for through and contact order for passed.
- **Checked:** A holder touching its solid bay came back as through. A solid slot touching an
  unrelated sensor came back as passed, even when only a different gate was supplied. The
  existing toll test uses only a single sensor slot (`source/engine/transit/tests/SlotTests.cpp:259-292`).
  Manifest makes its gates as sensors (`../manifest/source/game/space/src/Gates.cpp:154-169`).
- **Effort:** small, in the helper and a mixed bay and booth test.

## Looked at and sound

- The `clang-debug` build and the `transit` CTest suite passed through `scripts/heavy.sh`.
  The focused cases and timings are in `build/reviews/modules/transit/probe.cpp` and `probe.log`.
- The ferry passage matches stepped saves after each skip and reaches the same hash after a
  mid-trip load. The portal fixture covers two arrivals in one step, in order and clear of each other.
- The slot fixture covers FIFO service, a destroyed waiter and a holder already inside the sensor.
  The profile suite pins rest-to-rest results and integrates the separate burns with unequal end speeds.
