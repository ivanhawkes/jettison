# Review: ai

Reviewed at `c5ac8795`, 2026-12-31, by Astra 6.3 at medium effort.

The five previous fixes are in place. The first priority is to keep a fully covered polygon
closed to route searches. A walker can also report arrival several metres short of a blocked goal.

## Findings

### 10. [bug] [high] A route can cross a completely blocked polygon

**Fixed 2026-12-31.**

- **Where:** `source/engine/ai/include/jettison/ai/Navigation.h:439-442` (`NavigationCuts::Empty`)
  and `source/engine/ai/src/Navigation.cpp:901-905,1044-1048,1272-1277` (`Nearest`, `FindWay`, cuts).
- **Now:** Covering a polygon completely records the cut with no pieces left. If every cut is
  complete, `Empty` returns true. The search then follows the original edges straight through
  the obstruction. Both the nearest-point query and the overlay already treat that ground as shut.
- **Better:** Return `m_cut.empty()`. Test a passage of three polygons with only the middle one
  covered. Require a partial way ending on the near side, then a whole way without the blocker.
- **Checked:** In `build/reviews/modules/ai/probe.cpp` three adjoining 10 m squares had a box
  spanning X from 10.2 to 19.8 m and the full width, with a 0.2 m walker radius. The middle
  had no nearest point within 1 m of its centre. Cuts reported empty and the way from X = 5
  to X = 25 was whole at cost 20. The door tests at `source/tools/navigation/tests/WayTests.cpp:122-155`
  also exercise cuts that leave pieces.
- **Effort:** small, in the header and navigation suite.

### 11. [bug] [high] A walker reports arrival at the edge of a crate covering its goal

**Fixed 2026-12-31.**

- **Where:** `source/engine/ai/src/Walking.cpp:194-198,296-303,636-645,740,763-781`
  (`SetWalk`, `LookForWays`, `GetOn` and `Person::Walks`).
- **Now:** The command checks the destination on the base mesh. Replanning snaps it to open ground
  up to 6 m away, using the walker's recovery distance. Reaching that substitute counts as arrival
  and ends replanning. The ground sample advances to the next leg on that state alone
  (`source/samples/ground/src/Ramblers.cpp:119-128`).
- **Better:** Resolve the intended point on the uncut mesh first. If a cut displaces the endpoint
  beyond arrival range, mark the final leg short, report blockage once and keep looking. Preserve
  the separate rules for a place taken by another walker and for ground still to load.
- **Checked:** `build/reviews/modules/ai/walk.cpp` used the baked walking fixture with a 6 m
  square crate centred at (10, 10) in X and Z. A lone walker sent from X = 2 to X = 9 reported
  one arrival and no blockage at X = 6.317 with a 0.5 m arrival radius. Eight seconds after
  removing the crate it was still there. Extend `source/tools/navigation/tests/WalkingTests.cpp:390-423`
  with a blocked endpoint.
- **Effort:** medium, in walking and its integration tests.

### 12. [bug] [medium] Sliding along a face while backing away exceeds the approach speed

- **Where:** `source/engine/ai/src/Steering.cpp:351-366,560-567,851-859` (`SpeedAlong`,
  `ShapeLimited` and `Step`).
- **Now:** The earlier fix bounds a straight retreat. The slide added in J61 keeps the sideways
  velocity and adds the independently limited retreat. Together they can exceed the speed cap.
  The traffic calculation also gives the retreat the entire closing allowance even when the
  slide already uses some of it.
- **Better:** Solve for the allowed retreat with the slide included. For each obstacle subtract
  the slide's closing speed from its allowance. Apply both speed limits to the combined vector
  and sweep the resulting direction. Reduce the slide too if necessary to stay within the limits.
- **Checked:** `build/reviews/modules/ai/slide.cpp` used the fixture at
  `source/engine/ai/tests/SteeringTests.cpp:565-593` with fixed facing and the target offset
  100 m along X. On step two the controls demanded 1.631 m/s along X and 2 along Z, or
  2.581 m/s at a 2 m/s cap. Measured demand only. Add a diagonal neighbour to the regression.
- **Effort:** medium, in steering and its suite. Recheck covered approaches in dock.

### 13. [bug] [medium] The search can discard a cheaper link that starts behind the walker

- **Where:** `source/engine/ai/src/Navigation.cpp:696,763,995,1026-1037,1059-1060`
  (`NavigationMesh`, `AddLinks` and `FindWay`).
- **Now:** The estimate prices the remaining straight-line distance at the cheapest surface rate.
  A lift or jump can cover that distance for less. The search stops when the estimate reaches
  the best complete cost, before it has even visited the polygon containing the cheaper link.
- **Better:** Give the estimate its own rate, the minimum of the surface rate and each usable
  link's cost divided by the distance between its snapped ends. Skip zero lengths. A free link
  can reduce the estimate to zero. Keep the surface rate for pricing travel over unloaded ground.
- **Checked:** On the same three squares without cuts, `probe.cpp` found cost 18 from X = 11
  to X = 29. Walking back to X = 9 and taking the one-way link costing 1 costs 3 in all.
  The ladder at `source/tools/navigation/tests/WayTests.cpp:202-226` is the only route between
  floors. Test a competing walk and check the return trip still walks.
- **Effort:** small, in mesh construction, search and the navigation suite.

## Looked at and sound

- The clang-debug build at `-j 5` and AI CTest at `-j 4` passed through `scripts/heavy.sh`.
  The three scratch probes ran separately through the same wrapper.
- Forward thrust now counts in braking. Courses leave a box face outwards. Steering, dock and
  Manifest's helm readout share `Physics::PlaceOn`. The bulk tree loader is gone.
- Tree resumption checks the fingerprint even at equal node counts. Quiet skips match stepped
  saves. Graph costs agree with independent all-pairs results and utility ties keep the first option.
