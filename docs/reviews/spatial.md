# Review: spatial

Reviewed at `c5ac8795`, 2026-12-31, by Astra 6.3 at medium effort.

Both previous fixes hold. The most useful addition is an independent check of sphere membership
on all three axes. The current suite passes even when the query misses neighbours along Z.

## Findings

### 7. [tests] [medium] An ellipsoid passes every sphere query test

- **Where:** `source/engine/spatial/include/jettison/spatial/Queries.h:27-30,49-52`
  (`DistanceSquared`, `InSphere`), `source/engine/spatial/tests/SpatialTests.cpp:48-53,95-117`
  (`BruteForce::QuerySphere`, boundary case) and
  `source/engine/spatial/tests/FrameIndicesTests.cpp:54-62` (`Fixture::Expected`).
- **Now:** Both reference walks use the production membership test. The explicit radius-100
  examples put boundary points on X and Y. The point on Z is already 250 metres away, so
  overestimating its distance still gives the expected answer.
- **Better:** Keep the shared predicate for checking traversal. Add points offset from a non-zero
  centre by (2, -3, 6) and (2, -3, 7). At radius 7 expect only the first identifier, since the
  squared distances are 49 and 62. At radius 6 expect neither. Use literal expected results.
- **Checked:** Rebuilt the module and tests with a scratch header in
  `build/reviews/modules/spatial/dec31` that doubled the Z term in point distance alone.
  All 2,349 assertions passed. The first proposed point would score 85 and be missed.
- **Effort:** small, one case in the octree suite.

### 8. [structure] [medium] The public API exposes frame updates and slot sharing

- **Where:** `source/engine/spatial/include/jettison/spatial/FrameIndices.h:38-46`
  (`Attach`, `Update`), `source/engine/spatial/include/jettison/spatial/Octree.h:54-58`
  (shared constructor) and `source/engine/spatial/src/FrameIndices.cpp:17-25,41-46,64-70`.
- **Now:** The world owns the index, yet any reader can refresh it from any registry, erasing
  trees borrowed through `Find` and changing what later readers see that step. Separately, the
  public octree constructor makes callers responsible for keeping entity slots exclusive across
  trees and emptying each tree before discarding it. Only the frame system needs that arrangement.
- **Better:** Make `Update` private and return a const reference from `Attach`. Make the shared
  constructor private to `Octree` and friend `FrameIndices`, which already constructs the tree
  before inserting it into the map. Keep the standalone constructors and the single slot table.
- **Checked:** `rg 'EntitySlots|indices->Update|indices\.Update' source ../manifest/source`
  found only spatial's own uses. Neither open queue calls for external maintenance. Steering and
  walking take const references at `source/engine/ai/src/Steering.cpp:447` and
  `source/engine/ai/src/Walking.cpp:271`. No misuse observed.
- **Effort:** small, in spatial and the reference declarations in spatial, AI, dock and navigation tests.

## Looked at and sound

- The clang-debug build at `-j 5` and spatial CTest at `-j 4` passed through `scripts/heavy.sh`.
  All 11 active cases passed. The opt-in benchmark stayed skipped.
- The movement case checks both positions at radius zero. Merging now gathers surviving items
  directly into the branch, repairs their links and frees child blocks in the same walk.
- Checked inclusive pruning at a split plane, overflow moves, slot reuse across generations and
  radix sorting with odd and even pass counts. Ground attaches walking and Manifest attaches
  steering after the index. Manifest's trade and policy systems order work before it.
