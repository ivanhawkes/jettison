# Review: geometry

Reviewed at `f6642c96`, 2026-12-20, by Astra 6.3 at medium effort.

The six earlier fixes hold. The first thing to fix is a crack between meshlets on a mirror plane.
The other finding affects shading across a material boundary when the exporter reorders attributes.

## Findings

### 7. [bug] [medium] Opposite signs of zero let meshlet cuts split a shared edge

**Fixed 2026-12-20.**

- **Where:** `source/engine/geometry/src/Meshlets.cpp:459-474,735-758` (`UsedPositions`, `CookMeshlets`)
  and the join guarantee in `source/engine/geometry/include/jettison/geometry/Meshlets.h:192-198`.
- **Now:** A mirrored half can have X equal to negative zero where the other half has positive zero.
  Comparing the three float bit patterns misses every such match. The simplifier can then remove
  vertices on one side while the other side still draws the original curved edge.
- **Better:** Use one position key that maps both zeros to the same bits for insertion and lookup.
  Keep every other coordinate exact. Alternatively, run `meshopt_generatePositionRemap` once over
  the mesh's used positions and mark representatives used by distinct primitives. That also removes
  the search through every other primitive for each vertex. The pinned implementation handles both
  zeros in `build/clang-debug/_deps/meshoptimizer-src/src/indexgenerator.cpp:108-133,563-586`.
- **Checked:** Adapted `source/engine/geometry/tests/GeometryTests.cpp:2035-2077` in scratch. Shifted
  the grid to put the join at X zero and duplicated the seam for the right half. With negative zero
  on the right, an interior edge had only one triangle at thresholds 0 and 0.00453357. Positive zero
  on both sides passed every pair of cuts. See `build/reviews/modules/geometry/{joins,control}.log`.
- **Effort:** small for the shared key and a regression in the existing grid test.

### 8. [bug] [medium] Reordering glTF attribute names splits shared normals

**Fixed 2026-12-20.**

- **Where:** `source/engine/geometry/src/GltfFile.cpp:1584-1597,1695-1717` (`SameVertices`, `FirstSharing`),
  `source/engine/geometry/src/Cook.cpp:249-284,1136` (`AddNormals`) and
  `source/engine/render/src/vulkan/ModelGltf.cpp:486-508,533-551` (vertex reuse and normal generation).
- **Now:** Both comparisons depend on the order of members in each attribute object. Split a curved
  mesh by material, omit normals and list the same POSITION and TEXCOORD_0 accessors in opposite
  orders. The cook and renderer sum each side's faces separately, leaving a hard shading seam.
  The reader and collision bake also count the vertices twice (`GltfFile.cpp:1086` and
  `source/tools/collision/Bake.cpp:41-60`).
- **Better:** Give `FirstSharing` one key with the base attributes sorted by name and each target's
  attributes sorted separately. Preserve target order. Have render use that same table to look up
  vertex offsets, removing its linear scan and the second definition of sharing. Extend the split
  tetrahedron in `source/engine/render/tests/ModelTests.cpp:711-754` with a shared UV accessor
  listed first on only one side. Keep the checks on vertex count and the normal at the origin.
- **Checked:** The pinned `build/clang-debug/_deps/fastgltf-src/src/parser.cpp:407-427` appends fields
  in input order. In `build/reviews/modules/geometry/joins.cpp:3423-3432` the reversed pair compared
  unequal and primitive 1 mapped to itself. With equal ordering both checks passed. The shading
  effect follows from the two accumulation loops. The geometry test at
  `source/engine/geometry/tests/GeometryTests.cpp:1838-1867` repeats identical faces, so separate
  sums would still give the expected direction.
- **Effort:** medium, across geometry, the model loader and their tests.

## Looked at and sound

- The clang-debug build and `ctest -j 24 -R '^geometry$'` passed through `scripts/heavy.sh` in this
  worktree. The geometry suite took 1.05 s. Both scratch controls passed under the same lock.
- Target tangents use the cook's shared thread budget. Moving positional shapes keep the finest
  automatic level alone. Authored groups and mesh use counts follow the default scene.
- The suite checks two-sided distance against a reference, a missing spike, indexed joins and the
  largest primitive error. The shader values now live in the tool and thickness baking is private.
- The reader contract covers viewless morph targets and directs callers to the format rules.
  Manifest's ship-face test reads the cooked GLB through that same parser.
