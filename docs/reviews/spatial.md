# Review: spatial

Reviewed at `70c3fd5c`, 2026-12-09, by Sol at high effort.

Query results held up through movement, frame changes and identifier reuse. The first change I would make
is to separate the root's overflow points from the points that drive splits and merges.

## Findings

### 1. [bug] [medium] Points outside the root can split it and keep it split when empty

**Fixed 2026-12-09.**

- **Where:** `source/engine/spatial/src/Octree.cpp:202` and `:223`, `Place` and `Unplace`;
  `:262-268`, `Split`; the merge rule in `docs/scene.md:207-211`.
- **Now:** Overflow points stay at the root and count towards its split threshold.
  They also count against merging an almost empty tree. When one is removed, the merge search starts at
  the root's parent, so it skips the root even when the last point leaves. The tree can retain eight
  empty children and check them on every query. This breaks the documented merge rule.
- **Better:** Give overflow points their own list, checked by every query, and split and merge using the
  population inside the cube. Move points between the list and tree when they cross the root boundary.
  Exercise overflow alone and a mixed tree whose local cluster leaves while the overflow stays.
- **Checked:** `build/reviews/modules/spatial/probe.cpp` inserted 65 points beyond a 1,024 m half extent.
  The tree grew from one node to nine and still had nine after all 65 were removed. After mixed use it
  still had nine with one overflow point left, which a zero-radius query found.
- **Effort:** medium, in the octree's item placement, three query walks and the split and merge tests.

### 2. [speed] [medium] Each frame pays for entity slots up to its highest world identifier

**Fixed 2026-12-09.**

- **Where:** `source/engine/spatial/include/jettison/spatial/Queries.h:101-134`, `EntitySlots`;
  `source/engine/spatial/src/FrameIndices.cpp:65-79`, `FrameIndices::Update`.
- **Now:** EnTT assigns indices across the world. Each frame's octree separately grows a slot vector to its
  largest index and keeps the storage as traffic leaves. With entities interleaved across frames, every
  active frame can hold a nearly world-sized table even when it has few entities of its own.
- **Better:** Make the lookup proportional to each tree's membership. Start with a sparse map from EnTT
  index to item slot and keep the full identifier check. Keep the map out of query traversal and use the
  existing single-frame benchmark to check the cost on the update path before choosing the representation.
- **Checked:** `probe.cpp` measured 49.3 MiB of live allocations for 100,000 points interleaved across
  100 octrees. The same positions and distribution used 10.6 MiB when the probe assigned dense
  identifiers within each tree, isolating 38.7 MiB in the slot tables.
- **Effort:** medium, in `EntitySlots` and the traffic benchmark. Exercise sparse identifiers and
  generation reuse in a world with several frames.

### 3. [speed] [medium] Large range queries keep allocating after their output is warm

**Fixed 2026-12-09.**

- **Where:** `source/engine/spatial/src/Queries.cpp:22-38`, `SortByIdentifier`;
  `source/engine/spatial/include/jettison/spatial/Octree.h:73-77`, the output-vector contract;
  `source/engine/ai/src/Steering.cpp:464` and `:543-548`, `Steering::Step`.
- **Now:** The radix sort allocates a second vector for each query of 512 hits or more. With an odd
  number of active byte passes, the final swap also gives the caller the new vector and frees its
  reserved storage. Steering already reuses its result vector across vehicles in a step.
- **Better:** Let repeated callers keep both radix buffers in a caller-owned workspace. Alternate the two
  buffers during sorting and return a view of the active one. Use the workspace in steering and in the
  sensor benchmark, and keep the existing convenience overloads for individual queries.
- **Checked:** In `probe.cpp` a sphere with 1,024 hits cut the result's capacity from 16,384 to 1,024.
  Another 1,000 identical queries made 1,000 allocations. The decision to radix sort wide sweeps is
  recorded in `docs/decisions.md:41-47`.
- **Effort:** medium, in range-query storage, steering and the benchmark.

### 4. [tests] [medium] Boundary and tie tests can pass when octree pruning drops the right hit

**Fixed 2026-12-09.**

- **Where:** `source/engine/spatial/tests/SpatialTests.cpp:124-153`, the boundary case;
  `source/engine/spatial/src/Octree.cpp:381` and `:415`, sphere and nearest pruning.
- **Now:** The boundary case inserts five points into a default leaf of capacity 64. It checks membership
  and ordering inside the root. The randomised traversal cases still pass with strict pruning at equality.
- **Better:** Use capacity one to put two equally distant points in separate children. From
  `(-1, 1, 1)`, query points at `(-2, 1, 1)` and `(0, 1, 1)`, with the lower identifier on the split
  plane. Check that a radius of 1 finds both and that nearest-one with a limit of 1 picks the lower
  identifier. A box ending at the same plane can check that traversal too.
- **Checked:** `build/reviews/modules/spatial/check-boundaries.py` tightened each comparison in turn.
  Both scratch builds passed all 11,932 suite assertions. The focused probe lost the sphere's plane hit
  in one build and returned the higher identifier in the other.
- **Effort:** small, one case in `SpatialTests.cpp`.

## Looked at and sound

- The `clang-debug` build and `spatial` CTest suite passed through `scripts/heavy.sh`.
- The brute-force comparisons cover moves within and between leaves, coincident points and results
  outside the root. The radix test covers all four identifier bytes and both sides of the sort threshold.
- The frame suite covers membership after component loss, transit, frame changes, identifier reuse and
  the first step after load. Steering takes its borrowed index within its step after `spatial`
  (`source/engine/ai/src/Steering.cpp:368`, `:543`).
- Manifest attaches the same index through travel (`../manifest/source/game/travel/src/Travel.cpp:1283`).
  Its trade and policy registrations use the system name for ordering.
