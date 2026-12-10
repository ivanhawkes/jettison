# Review: geometry

Reviewed at `09e287c9`, 2026-12-10, by Sol at high effort.

The reader and meshlet format are well tested, and the matrix round trip now preserves mirrors and half
turns. The automatic levels can lose an active morph, and authored levels can group meshes from different
scenes. Sharing tangent generation across workers is still the biggest improvement to the daily cook.

## Findings

### 1. [speed] [high] Serial tangent generation dominates a dense character's model cook

**Fixed 2026-12-10.** The developer's option (b): the worker pool keeps its no-nesting rule, and the
cook's sources and each model's targets share `Cook::ThreadBudget`, one thread a core. Betty's model
(her DNA and materials, no textures) cooked in 107.6, 73.8 and 87.2 s before and 16.0, 19.5 and
23.6 s after, Release, run in turn while other lanes built (load 21 to 32 on 24 threads): medians
87.2 s and 19.5 s, 4.5 times as fast. Cooked fresh into empty directories, her 22 files and the
test content's 150 are the same bytes before and after.

- **Where:** `source/engine/geometry/src/Cook.cpp:395`, `AddTargetTangents`, and its loop at `:434`.
  The tool splits work by source in `source/tools/cook/CookTree.cpp:1094` and calls the cook at `:1323`.
- **Now:** Each target without tangent deltas copies the base positions and normals, applies its own
  deltas and runs MikkTSpace over the whole primitive. That work is serial within a model. Betty's head
  has 737 shapes, and her model cook took 53 seconds in Debug (`docs/characters.md:464`). The measured
  cost per target on a grid of comparable density accounts for most of that time.
- **Better:** Generate the base once and let a bounded set of workers fill one result per missing
  target. Attach results in the original order to keep the bytes stable. Share the thread budget with
  source-level work so a cold tree cook stays bounded and one edited character can use idle cores.
  Retain tangent deltas as specified in `docs/characters.md:151` and compare bytes at two thread counts.
- **Checked:** Re-ran the prior grid probe under the build lock. A 48,672-triangle grid took 0.08 s
  without targets, 3.13 s with 48, and 0.14 s with 48 and supplied tangent deltas. The geometry and
  cook-tool implementations for this path are unchanged since the last review. Betty's own cook was
  timed in the feature record, and the share spent on tangents is an estimate from the grid.
  See `build/reviews/modules/geometry/recheck.log`.
- **Effort:** medium, in the tangent pass, the cook tool's scheduling and the byte-for-byte test.

### 5. [bug] [medium] An automatic level can erase a shape that is still visible

**Fixed 2026-12-10.** The small fix: the finest level alone for such a mesh; pose-aware reduction
is left for when its cost is measured.

- **Where:** `source/engine/geometry/src/Cook.cpp:517` (`BuildLevels`) and `:1329` (writing the levels).
  `source/engine/render/src/vulkan/Renderer.cpp:2143` feeds the errors to `SelectLod`.
- **Now:** Simplification measures the rest positions and can remove the only triangles using the
  vertices that move in a shape. Every level still carries the same target accessors, so the format
  round trip passes. The renderer projects the rest error for an active morph and can choose a level
  that drops a visible bulge. Widening the draw's sphere keeps it in view but does not account for the
  shape the level lost (`source/engine/render/src/vulkan/SceneDraws.cpp:110`).
- **Better:** Keep automatic levels on meshes whose positional shapes move no vertices. For meshes
  with positional movement, keep the finest level unless the artist supplied levels, or add automatic
  reduction that measures the shape changes and includes them in the projected error. Run a regression
  through the cook and level selection with a localised shape on an otherwise flat mesh.
- **Checked:** `build/reviews/modules/geometry/ordinary_models.cpp` cooked a 512-triangle panel whose
  centre moves 0.25 m at weight one. The 128- and 64-triangle levels showed no movement at all. The
  coarsest reported 0.000142 m of error. The CPU selector accepts this error at ordinary viewing
  distances when the level is resident. The pose loss was checked from the cooked indices and deltas.
- **Effort:** small to keep the finest and add a cook test, medium or larger to preserve automatic
  reduction with pose-aware selection. Keeping the finest increases the cost of deforming distant meshes.

### 6. [bug] [medium] Authored levels in separate glTF scenes can prevent collision baking

**Fixed 2026-12-10.** Cooked files are rewritten rather than migrated (formats stay in place until
player testing), so no reading of older file-wide groups was added.

- **Where:** `source/engine/geometry/src/GltfFile.cpp:1642` (`FindLevelGroups`) and `:1619`
  (`SceneNodes`), with the group consumed by `source/tools/collision/Bake.cpp:111`, `:121` and `:136`.
- **Now:** All roots use one parent key, and the name scan includes nodes outside the default scene.
  Put `panel_lod0` in an alternate preview scene and `panel_lod1` in the default scene, both at the
  same transform. The reader groups them. Render keeps the available panel
  (`source/engine/render/src/vulkan/SceneDraws.cpp:332`), while the bake marks it coarse and skips it.
  A file with only that visible mesh is refused by the tool. Other meshes can mask the omission.
- **Better:** Use the default-scene membership for group discovery and mesh-use counts, with scene
  zero as the existing fallback. Carry those groups through the cook and the reader. When reading
  older cooked files, recognise the old file-wide groups and normalise them for the scene being
  drawn. Test both the separate-scene case and a complete group in the default scene.
- **Checked:** The same scratch probe produced two valid two-scene GLBs. `jettison_bake_collision`
  reported “has no mesh node in its scene” with the paired names and wrote one convex part when the
  default scene's node had an ordinary name. The two files contain the same tetrahedron geometry.
- **Effort:** medium, in group discovery, compatibility with cooked files and a collision bake test.

### 2. [tests] [medium] The suite misses four breaks in level errors and joins

**Fixed 2026-12-10.** Each of the four breaks, applied to the source, fails its new test.

- **Where:** `source/engine/geometry/src/LevelError.cpp:192` and `:279` (`NearestSquared` and
  `MeshDistance`), and `source/engine/geometry/src/Cook.cpp:555` and `:569` (`BuildLevels`).
- **Now:** The authored-level test uses enlarged cubes
  (`source/engine/geometry/tests/GeometryTests.cpp:3002`), so measuring only the coarse vertices against
  the fine mesh passes, even though it misses features removed from the fine mesh. Stopping the grid
  search at its first occupied ring also passes. The meshlet tests check that cuts stay joined, but
  the indexed test at `:888` checks materials and primitive counts only. Removing the indexed border
  locks or using the last primitive's error also passes.
- **Better:** Compare an authored level missing a spike, and compare a nontrivial pair of surfaces
  against a brute-force point-to-triangle reference. Cook two halves of a grid and check the shared
  edge at each indexed level. Put a flat half last and require the curved half's error to survive.
- **Checked:** The four existing mutant binaries under `build/reviews/modules/geometry/mutants/`
  still pass all 54 cases. Their changed algorithms and the suite's source are unchanged at this
  revision. Read the ring exit bound against the unvisited cells and the current two-sided search.
- **Effort:** small, in the geometry suite's existing mesh fixtures.

### 4. [structure] [medium] The geometry API exposes cook details and shader parameters

**Fixed 2026-12-10.**

- **Where:** `source/engine/geometry/include/jettison/geometry/MaterialValues.h:34` and
  `source/engine/geometry/src/MaterialValues.cpp:57` (`MaterialValue` and `MaterialValues`), and
  `source/engine/geometry/include/jettison/geometry/Thickness.h:12` (`kMaxThickness`, `BakeThickness`).
- **Now:** `MaterialValues` knows the mesh shader's parameter names, defaults, and alpha cutoff
  range. `source/tools/cook/CookTree.cpp:1368` is its only caller, and the MetaHuman converter
  shares its defaults (`source/tools/cook/MetaHuman.cpp:456`). Its behaviour is tested in the
  cook tool. Thickness generation has callers only in geometry's cook and tests.
- **Better:** Move the shader parameter translation and its defaults beside `FillMaterial` in the
  tool. Keep the glTF texture enumeration shared with the reader and the cook, which check texture
  indices and sets through it. Make the thickness baker private. The move pairs with finding 3 in
  `docs/reviews/math.md`, which places MikkTSpace's wrapper with its sole caller in geometry.
- **Checked:** Traced includes and uses across Jettison and Manifest. Manifest calls the cook tool
  through `../manifest/CMakeLists.txt:131` and includes none of geometry's public headers. The
  shader parameter tests and the texture enumeration callers support the split above.
- **Effort:** small, in the two targets, their callers and the material-library documentation.

### 3. [docs] [medium] The reader's public contract is buried in three different checklists

**Fixed 2026-12-10.**

- **Where:** `source/engine/geometry/include/jettison/geometry/GltfFile.h:168` (`GltfFile::Parse`),
  `docs/rendering.md:1267` and `docs/files-and-mods.md:289`.
- **Now:** Rendering sends callers to the header for “every refusal”, but the header omits the
  material checks (`source/engine/geometry/src/GltfFile.cpp:542`), the compression restrictions
  at `:803` and `:837` and the group limit at `:1857`. Rendering also describes all accessors
  with neither sparse values nor a view as refused, although the cook uses those for zero morph
  channels and the reader permits them. The loader table maintains a third list.
- **Better:** Give callers the directory rules, the exception type, the supported limits and the
  guarantees about accessors in the header. Keep the format restrictions and their reasons in
  “The cooked model”, with the loader table pointing there. Describe viewless morph targets in the
  contract so readers know to handle them.
- **Checked:** Compared the three descriptions with `CheckMaterials`, `DecodeCompressedViews`,
  `CheckIndices` and the parsed group checks. The wrinkle test at
  `source/engine/geometry/tests/GeometryTests.cpp:2578` proves the zero-target exception.
- **Effort:** small, in the header and two documents.

## Looked at and sound

- The locked Clang debug build succeeded and the locked geometry suite passed in 0.69 s. All four earlier
  findings remain open at this HEAD. The change since `2dff4636` in geometry is matrix decomposition.
- The focused animation test passed 198 assertions for a mirror, a rotated and stretched mirror, and a
  diagonal half turn, through both the source and cooked rig. The collision bake takes the same parsed
  transforms and reverses triangle order for a mirror.
- The meshlet writer and reader share the format checks. The suite exercises complete cuts on the
  closed rock, joins between separately simplified primitives, and the ranged header and page round trips.
- The cook remaps its base attributes and morph streams together after making shading attributes.
  Tests compare sparse and dense morphs after reordering, with negative weights and weights over one.
  The engine's model and rig loaders share the parsed asset while deriving their resources.
