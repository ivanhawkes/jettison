# Review: geometry

Reviewed at `2dff4636`, 2026-12-08, by Fable at high effort.

The module is in good order: the reader, the cook and the meshlet file each do what their headers say, the
suite is mostly tests of properties (every cut closed, the same bytes twice, a morphed vertex where the
source's is), and nothing was found that breaks in ordinary use. The one thing most worth doing is in the
cook: a model's morph targets are given their tangents one after another on one thread, and that is nearly
all of the 53 s a MetaHuman takes to cook.

## Findings

### 1. [speed] [high] Morph targets get their tangents one at a time, which is most of a MetaHuman's cook

- **Where:** `source/engine/geometry/src/Cook.cpp:395-461`, `AddTargetTangents`, its loop at `:434-460`;
  called once a primitive at `:1294`. The measurement it explains: `docs/characters.md:469`.
- **Now:** For each target with no tangent deltas of its own, which is every target Blender exports by
  default and every shape of a MetaHuman's DNA, the cook copies the primitive's positions and normals, adds
  the target's deltas and runs MikkTSpace over the whole primitive. The targets are taken in turn on the
  calling thread. One target costs as much as cooking the whole mesh without targets: 65 ms a target on
  48,672 triangles in the debug build, against 0.08 s for the mesh. Betty's head is 24,408 vertices and
  737 shapes, so about 48 s of the 53 s her model is recorded as taking, on one thread of twenty-four. The
  tool cooks sources on threads (`source/tools/cook/CookTree.cpp:1105`), but a character is one source.
- **Better:** The targets do not depend on one another: each reads the primitive's positions, normals,
  texture coordinates and indices, and writes its own `Stream`. Make the base's tangents first, then share
  the targets out over threads, each making its `shape`, `shading` and stream; push the streams back in
  target order afterwards, so the bytes stay the same on any number of threads. `CookModel` takes the
  number of threads it may use (1 by default, as the tests want it), so the tool's threads over sources and
  these do not multiply. A further eightfold is there for later if it is wanted: a shape moves an eighth of
  the vertices, and only the triangles round them can change a tangent. The larger cut, not sketched here
  because `docs/characters.md:151` settles the other way, is to store no tangent deltas and have the
  deform pass turn the base tangent to the morphed normal; that is the developer's to reopen or not.
- **Checked:** `build/reviews/modules/geometry/target_tangents.cpp`, against the built debug library, on
  a grid with targets that each move an eighth of its vertices: at 23,762 triangles 0.04 s with no
  targets, 0.56 s with 16 and 1.53 s with 48; at 48,672 triangles 0.08 s, 1.16 s and 3.19 s. With zero
  tangent deltas given to each target, so the cook makes none, 48 targets cost 0.02 s: the time is
  `AddTargetTangents`. The machine was busy with other reviews (load 25), so the times are rough; the
  ratio is not. Betty's own cook was not profiled, which would settle the share exactly.
- **Effort:** small to medium: one function and `CookModel`'s signature, the tool's call
  (`CookTree.cpp:1323`), a test that two thread counts give the same bytes, and the number in
  `docs/characters.md:469`.

### 2. [tests] [medium] The levels' errors and joins can be broken four ways with the suite green

- **Where:** `source/engine/geometry/src/LevelError.cpp:279-287` (`MeshDistance`) and `:192-219`
  (`TriangleGrid::NearestSquared`); `src/Cook.cpp:555` and `:569` (`BuildLevels`). The tests that should
  hold them: `tests/GeometryTests.cpp:3002-3034`, `:670-689` and `:888-898`.
- **Now:** A level's error decides at what distance it is drawn, and the locked border is what keeps a
  mesh's materials from cracking apart at a coarser level. Each of these passes all 54 cases:
  - `MeshDistance` measuring only the level's vertices against the finest's surface. The half it drops,
    the finest's vertices against the level, is the one that sees what a coarser level has lost (an ear, a
    spike); the test's levels are larger cubes, which only the kept half sees.
  - `NearestSquared` stopping at the first ring of cells that holds any triangle, which returns a triangle
    that is near and not the nearest. The only meshes it is run on are cubes of twelve triangles.
  - `meshopt_simplify` without `meshopt_SimplifyLockBorder`. The meshlet cuts are tested for staying
    joined (`:1951-1995`); the cooked levels are not, and the test of a mesh of several primitives counts
    them and reads their materials.
  - A level's error taken from its last primitive in place of the largest of them all (`:569`). Every
    test that reads an error cooks one primitive.
- **Better:** Three tests, from helpers the file has already.
  - An authored group whose finest is the cube with a spike on one face and whose second level is the plain
    cube: its error is the spike's height.
  - The rock as a group's finest with a coarser rock as its level, the error compared with one found in the
    test by trying every triangle for every vertex, both ways.
  - `MakeParts`' two halves of a grid cooked to levels: at every level `Edges` finds an edge with one
    triangle only on the grid's outer border, and with one half flat and listed last the level's error
    is still above 0.
- **Checked:** `build/reviews/modules/geometry/mutants/`, a copy of the sources for each change, built
  and linked against the suite's own object (`run.sh`, results in `run.out`): `level_one_way`,
  `level_first_ring`, `cook_no_lock_border` and `cook_level_error_last` all pass. Two more were tried
  and are caught: a target's tangents made without its normal deltas, and the thickness as an arithmetic
  mean. The ring search itself reads correctly (below); it is the test that is missing, not a bug found.
- **Effort:** small: `GeometryTests.cpp` only.

### 3. [docs] [medium] What the reader refuses is listed three times, and the header's list is behind

- **Where:** `source/engine/geometry/include/jettison/geometry/GltfFile.h:167-204`, the comment on
  `GltfFile::Parse`; `docs/rendering.md:1267-1288`; `docs/files-and-mods.md:289`.
- **Now:** The comment on `Parse` has one sentence of over thirty lines that sets out to name every refusal,
  and `docs/rendering.md:1288` relies on it: "`GltfFile.h` lists every refusal". It does not. Missing
  from it are a compressed view that uses a filter (`src/GltfFile.cpp:834`), that decodes into a buffer
  not its fallback (`:800`) or sits at a misaligned offset (`:814`); a material's factors outside glTF's
  ranges, the whole of `CheckMaterials` (`:539-616`); a clip's channel of a path glTF does not define
  (`:1044`); a node with weights and no mesh (`:1459`); and a level group of more than
  `kMaxGroupLevels` (`:1821`). The two documents each list a different part. Nobody can check a list of
  sixty conditions in a sentence against thirty functions, so each new check leaves it further behind,
  and a caller cannot find in it the one thing they need: what they may rely on.
- **Better:** The header keeps the contract and drops the catalogue, in about ten lines: what `directory`
  is for; that it throws `std::runtime_error` naming the file; the promise its last sentence already
  makes (a file it returns can be read by fastgltf's accessor tools, as the type its use allows and at any
  index, without leaving its buffers); the limits a caller meets, by constant (`kMaxReadVertices`,
  `kMaxReadIndices`, `kMaxVertexSets`, `kMaxWrinkleRegions`, `kMaxGroupLevels`); and what it allows that
  a caller must handle (a morph target with no view, a sparse one). The refusals are stated once, in
  `docs/rendering.md`'s "The cooked model", by the name of each check function (`CheckIndices`,
  `CheckMaterials`, `CheckHierarchy`, `CheckReads`, `DecodeCompressedViews`, `CheckBounds`,
  `CheckUses`), whose own comments are the detail; `files-and-mods.md`'s row links there, as its other
  rows link to theirs. `CookModel`'s comment (`Cook.h:67-114`, forty-eight lines) wants the same
  treatment when it is next touched; its list was not checked against the code.
- **Checked:** Each refusal's message in `GltfFile.cpp` (52 of them) looked for in the comment's text; the
  seven above have no word of theirs in it (no "filter", "align", "factor", "path", "no mesh" or
  `kMaxGroupLevels`).
- **Effort:** small: a comment and two documents, no code.

### 4. [structure] [medium] Two public headers are the cook's own, and one names the renderer's program

- **Where:** `include/jettison/geometry/MaterialValues.h:34-70` and `src/MaterialValues.cpp:11-159`
  (`MaterialValues`, `MaterialValue` and the four constants); `include/jettison/geometry/Thickness.h`.
- **Now:** `MaterialValues` turns a glTF material into the parameters of `assets/shaders/mesh.program.yaml`
  by name, with that program's defaults (a roughness of 0.6) and its `alphaTest` range. Its one caller is
  the cook tool's `Fill` (`source/tools/cook/CookTree.cpp:1368`), which writes them into a material file,
  and `MetaHuman.cpp:456` uses two of the constants. Its tests are in the tool's suite too
  (`source/tools/cook/tests/CookTests.cpp:1288`, `:1393`, `:1515`, `:1569`); geometry's suite calls it
  nowhere, so `ctest -R '^geometry$'` passes whatever is done to it. So the module of triangle meshes
  holds a table that must change with the renderer's program, used and tested somewhere else.
  `Thickness.h` is public, and `BakeThickness` and `kMaxThickness` are named by nothing outside
  `Cook.cpp` and the suite.
- **Better:** `MaterialValues`, `MaterialValue`, `kDefaultMetallic`, `kDefaultRoughness`, `kUnscaled` and
  `kClearcoatNormalScale` move to `source/tools/cook`, beside `FillMaterial`, which is the other half of
  the same job. `MaterialTextures` and `MaterialTextureUse` stay: the reader checks a material's texture
  indices through them (`src/GltfFile.cpp:966`) and the cook its sets (`src/Cook.cpp:1160`).
  `Thickness.h` moves to `src/`, as `LevelError.h` is; the suite already has `src/` on its include path.
  This sits beside math's record, finding 3, which brings `Tangents` the other way: after both, geometry
  holds what the cook does to a mesh, and nothing of the renderer's names but the texture slots.
- **Checked:** `rg` for each public name of the module over `source` and `../manifest` (Manifest names
  none of them). Not built with the files moved.
- **Effort:** small: two files move, `geometry/CMakeLists.txt`, the tool's `CMakeLists.txt` and three
  includes; `docs/rendering.md`'s lines on the material library where they name `Geometry::`.

## Looked at and sound

- **The suite** builds and passes: 54 cases, 206,398 assertions, 0.69 s (`ctest -R '^geometry$'`).
- **Thickness.** A ray starts on a corner of the triangles round its vertex, and misses them exactly, not
  by the tolerance: the origin and the corner are the same bits, so the cross product is zero, and the
  module is built with no instruction set that would fuse it. A ray along an axis gives the slab test a
  NaN only where its origin lies in a box's face, and in y or z that is passed over, which keeps the box;
  in x it would drop the box, and needs a direction of exactly 0 in x, which the cone's turns do not give.
  The stack of 128 is past any depth a median split reaches.
- **`NearestSquared`.** The bound that ends the rings holds for a point outside the grid too, since its
  cell is the nearest one; the step of `2 * ring` visits each ring's cells once.
- **The cook's order.** Normals, thickness and tangents are made before the vertices are reordered, and
  every reorder goes through `ForEachStream`, so targets and the thickness move with their vertices. The
  thickness set, at most 0.05, is stored in 16 bits to 15 micrometres.
- **What the cook drops.** A material's subsurface properties are not in the cooked GLB; the tool reads
  them from the source and writes them into the material file (`CookTree.cpp:1368`), so nothing is lost.
- **The cooked file read back.** `CookModel` parses what it wrote and the tool parses it again for the
  meshlets: 4 ms for 48,672 triangles and 48 targets, so not worth passing the parsed file along.
- **The meshlet file.** The writer and the cook hold themselves to the reader's `Check`; the groups come
  from clusterlod in the order the page builder assumes; the tests of the cuts are of every threshold.
- **Callers.** The engine parses a model once for its rig and its geometry (`Animation::ModelFile`).
  `SameVertices` (render) and `FirstSharing` (the bake, the reader, the cook) are one relation in two
  shapes, each with a caller it suits.
- **Not looked for,** as the brief has it: further ways a malformed file could get past the reader.
