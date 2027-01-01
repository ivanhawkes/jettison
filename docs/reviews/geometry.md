# Review: geometry

Reviewed at `c5ac8795`, 2026-12-31, by Astra 6.3 at medium effort.

Both earlier fixes hold. The first change worth making is to keep uncertain opacity decisions
with the shader. The cook can currently erase a narrow stripe or fill a gap in a shadow.

## Findings

### 9. [bug] [medium] The opacity bake can give a definite answer opposite to the texture

- **Where:** `source/engine/geometry/src/Opacity.cpp:292-350` (`Baker::State` and `Sampled`),
  `source/engine/geometry/tests/OpacityTests.cpp:83-119` and `docs/rendering.md:3137-3140`.
- **Now:** When the texel bounds straddle the cutoff, the bake replaces them with extrema from
  samples up to half a texel apart. A narrow peak can fall between samples. The four-byte-step
  margin covers filter rounding but cannot cover that miss. A definite answer bypasses the
  shader even where the texture would give the opposite answer.
- **Better:** Keep the bounds when sampling cannot prove the answer. Start by returning undecided
  for a box that straddles the threshold. Measure how many more shader reads that costs on hair.
  If needed, subdivide ambiguous boxes and bound each piece, leaving any unresolved piece to the
  shader. Add the stripe and its inverse to the existing square test.
- **Checked:** In `build/reviews/modules/geometry/stripe.cpp:212-223`, the one-metre square has
  a 64 by 64 texture with column 10 at alpha 145 and the rest zero. At triangle 0 barycentrics
  u = v = 5.25/64 the filter reads the column centre. At cutoff 0.5, `OpacityAt` returned empty.
  With 110 on 255 it returned solid. The 255 and 0 controls both returned undecided. CPU bake only.
- **Effort:** small for the conservative fix and tests, medium if tighter bounds are needed.

### 10. [bug] [medium] Cut-out rays can choose a mip level from the wrong UV set

- **Where:** `source/engine/geometry/src/Opacity.cpp:369-425,578-583` (`ReadCorners`, `BakeOpacity`),
  `source/engine/render/src/vulkan/ModelGltf.cpp:41-52,522-534` and
  `source/engine/render/src/vulkan/Model.cpp:47-70,672-676` (`MeanCoordinatesPerUnit`).
- **Now:** The bake measures the set named by the library material. Loading a library material
  skips the glTF image reader, leaving `baseColorTexCoord` at zero. The shader reads the bound
  set but chooses its mip from set zero's density. If the named set repeats four times as often
  along both axes, the shader reads two levels too fine where neither level is clamped. Fine
  gaps can reappear where the bake leaves the decision to the shader.
- **Better:** Store the mean density per primitive per UV set and select it with the bound base
  colour slot when making the ray geometry. Share the area calculation with the bake in geometry.
  Test a library cut-out on set one with four repeats and check the density sent for both bindings.
- **Checked:** Traced `source/engine/render/src/vulkan/Model.h:248-252`,
  `source/engine/render/src/vulkan/MaterialCache.cpp:877-878,1408-1416`,
  `source/engine/render/src/vulkan/RayScene.cpp:698-710` and
  `assets/shaders/include/rays.glsl:228-234,267-281` (`HitLevel`, `CutOutStops`). Searched both
  trees for `spanned / surface` and found the two calculations above. No GPU run.
- **Effort:** medium, across geometry, model loading, ray scene assembly and tests.

### 11. [bug] [medium] Reordering a collapsed triangle changes the measured level error

- **Where:** `source/engine/geometry/src/LevelError.cpp:84-117,232-246` (`ClosestPoint`, grid search)
  and `source/engine/geometry/src/Cook.cpp:1470-1475` (authored levels).
- **Now:** With the first two corners coincident, a point partway along the remaining edge can
  take the first edge branch and divide zero by zero. The minimum then ignores that triangle.
  A more distant face sets the error, which the cook carries forward to every coarser level.
- **Better:** Handle zero area by projecting onto the longest edge, or returning the sole point
  if all three coincide. Share the region tests with `NearestShares` in
  `source/engine/geometry/src/Garment.cpp:394-428` using a private helper returning barycentric
  weights at the caller's precision. Keep independent expected values for all corner orders.
- **Checked:** `build/reviews/modules/geometry/edge.cpp:213-221` compares the same two-unit segment
  with and without a midpoint, beside a shared upright face. The built `SurfaceDistance` gave 2
  for (A,A,B) and 0 for (A,B,A). Searching both trees for `d1 * d4` also found the test reference
  at `source/engine/geometry/tests/GeometryTests.cpp:3534-3569`, which repeats the same division.
- **Effort:** small for the projection and regression, medium to share it with garment fitting.

## Looked at and sound

- The clang-debug build at `-j 5` and geometry suite at `-j 4` passed through `scripts/heavy.sh`.
- Meshlet insertion and lookup both use `BitsOf`, which maps either sign of zero to positive zero.
  The join test now splits the seam and gives one half negative zero.
- `FirstSharing` sorts attributes within each target and keeps target order. The renderer uses
  that table too. Manifest's ship-face test still reads the cooked GLB through `GltfFile::Parse`.
