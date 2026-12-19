# Review: spatial

Reviewed at `f6642c96`, 2026-12-20, by Astra 6.3 at medium effort.

The four earlier fixes hold. The most useful next step is a test that catches a vehicle leaving
its indexed position behind while it stays in the same frame.

## Findings

### 5. [tests] [medium] The suite passes when the index ignores all movement within a frame

**Fixed 2026-12-20.**

- **Where:** `source/engine/spatial/src/FrameIndices.cpp:60-61` (`FrameIndices::Update`) and
  `source/engine/spatial/tests/FrameIndicesTests.cpp:104-130` (the second step).
- **Now:** The ships move, but none of the moves that rely on this branch changes membership of
  the three spheres checked. Steering could keep looking for neighbours at their original positions
  and the suite would still pass. The brute-force octree test calls the tree directly.
- **Better:** Add one ship at the origin, step, move its transform four metres along X and step
  again in the same frame. Query with radius zero at both positions. Expect nothing at the origin
  and just that ship at the new position.
- **Checked:** In `build/reviews/modules/spatial/Frozen.cpp` I omitted the call to `Octree::Update`.
  All 2,347 existing assertions passed. Both checks in the proposed case in `Motion.cpp` failed
  against that build and passed against the unmodified library.
- **Effort:** small, one case in the frame suite.

### 6. [simplify] [medium] Merging a branch walks its descendants twice and copies every item twice

**Fixed 2026-12-20.**

- **Where:** `source/engine/spatial/src/Octree.cpp:277-313` (`Collapse` and `FreeChildren`).
- **Now:** When traffic thins, a stack walk gathers item indices in a temporary vector. A recursive
  walk then frees the same descendants. Finally the gathered indices go into the branch's own vector.
  A non-empty merge pays for temporary storage even though the final count is already known.
- **Better:** Reserve the branch's item vector to its subtree count. Pass the destination node down
  the existing recursive walk. For each leaf, call `AddToNode` for its items before clearing it.
  Return each block to the free list on the way back up. Drop the temporary vector and stack walk.
- **Checked:** Traced `AddToNode` at `source/engine/spatial/src/Octree.cpp:180-186`. It repairs both
  item links and appends only to the destination, so the source leaf remains valid throughout.
  The destination is an empty branch until gathering starts. No timing claim was tested.
- **Effort:** small, confined to the octree's private helpers and a merge test with surviving points.

## Looked at and sound

- The clang-debug build and spatial CTest suite passed through `scripts/heavy.sh` with CTest at
  `-j 24`. All ten active cases passed. The opt-in traffic benchmark stayed skipped.
- Overflow has its own node. A split-plane test checks inclusive pruning. The radix sort reuses
  the output vector across odd and even pass counts. Frame trees share one slot table and check
  the full identifier through frame changes and generation reuse.
- Steering orders itself after the index and borrows each tree within the step
  (`source/engine/ai/src/Steering.cpp:446,653-665`). Manifest attaches it with steering in
  `../manifest/source/game/travel/src/Travel.cpp:2315`. Trade and policy use its name for ordering.
