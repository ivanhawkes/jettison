# Review: math

Reviewed at `f6642c96`, 2026-12-20, by Astra 6.3 at medium effort.

The earlier fixes hold, including the keyed draws in Manifest and the move of tangents to geometry.
The most useful next step is to pin a rejected random draw, since it changes every later draw in a replay.

## Findings

### 4. [tests] [medium] The recorded random sequence still passes with rejection sampling removed

**Fixed 2026-12-20.**

- **Where:** `source/engine/math/src/Random.cpp:86-108` (`Random::Range`) and
  `source/engine/math/tests/RandomTests.cpp:30-55,150-163` (recorded distributions and die rolls).
- **Now:** None of the pinned ranges forces a retry. For six faces only four of the possible 32-bit
  draws need rejecting, so counting faces over 60,000 rolls cannot usefully check this branch.
  Losing it biases wide ranges and advances the saved generator by too few draws.
- **Better:** With a fresh `Random{42, 54}`, check that `Range(-1, INT32_MAX)` gives `1034156547`
  and the following `NextU32()` gives `0xba1d3330U`. The first product's low word is `0x215c02b7`,
  below the threshold `0x7fffffff`, so the range must consume the second draw too.
- **Checked:** Built the random and intersection tests under `build/reviews/modules/math/` with the
  retry block and the edge loop below removed. All 80,105 assertions passed. The proposed checks
  passed against the built library and both failed without the retry, which returned `1353580891`.
- **Effort:** small, confined to the random tests.

### 5. [tests] [medium] The edge separation test passes using face normals alone

**Fixed 2026-12-20.**

- **Where:** `source/engine/math/tests/IntersectTests.cpp:57-62` (turned boxes) and
  `source/engine/math/include/jettison/math/Intersect.h:55-59` (`Intersects` for oriented boxes).
- **Now:** The centre offset (2, 2, 0) lies along the first box's rotated X axis. The projected
  distance is 2.828 and the combined reach is 2.707. That face already separates the boxes, so
  the test misses the loss of all nine edge axes used to check berth clearances.
- **Better:** Keep the rotations and move the second centre to (1.75, 1.75, -1.75). All six face
  projections overlap and the cross of the first box's Y axis and the second's Y axis separates them.
- **Checked:** The original tests passed without the cross products. The new case passed with the
  current code and reported an overlap with the loop removed.
- **Effort:** small, one fixture in the intersection tests.

### 6. [yagni] [medium] The public bounds templates and floor helpers exceed what either tree uses

**Fixed 2026-12-20.**

- **Where:** `source/engine/math/include/jettison/math/Bounds.h:13-65` (the five shapes and `Corners`),
  `Intersect.h:13-35` (the overloads) and `Integer.h:28-40` (`FloorDivide` and `FloorModulo`).
- **Now:** Every shape uses double. The octree still needs a box, but its queries now use point
  containment and squared distance (`source/engine/spatial/include/jettison/spatial/Queries.h:35-58`).
  Only tests call the box against box overload for axis-aligned boxes or the two floor helpers.
  The unused modulo also reconstructs a product below the signed minimum for `FloorModulo(INT_MIN, 3)`.
- **Better:** Make `DAabb`, `DSphere`, `DRay` and `DObb` concrete and keep only the plane count on
  the frustum. Update `source/engine/render/include/jettison/render/Culling.h:36` and the frustum test.
  Drop the unused overload and floor helpers with their dedicated tests.
- **Checked:** Ran `rg 'FloorDiv|FloorMod|Basic(Aabb|Sphere|Ray|Obb|Frustum)|Intersects\('` over
  both trees and checked open cards. Render uses five double planes and the test uses four.
  Dock calls the oriented overload and render calls the sphere overload.
- **Effort:** small, public maths headers, tests, render's alias and `docs/coordinates.md:134-136`.

## Looked at and sound

- The clang-debug build and `ctest -j 24 -R '^math$'` passed through `scripts/heavy.sh`.
- Checked the PCG32 state round trip, keyed policy choices and whole signed range. The production
  rejection and edge tests both gave the expected answers in the additional cases above.
- Checked the uneven rail against scene's span sampling, the shared light and material waves,
  and signed half-up rounding in `MulDiv` against Manifest's use of the integer helpers.
