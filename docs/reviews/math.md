# Review: math

Reviewed at `f9726d43`, 2026-12-08, by Fable at high effort.

What the tree uses of math is sound: `Random` is PCG32 to the reference's published values, and the easings
and the tangents do what their headers say. But about half of the module's 1,500 lines has never had a caller,
and render, scene and spatial each wrote their own of what it offers. The one thing most worth doing is to
settle that: cut what nobody calls, or bring the copies home.

## Findings

### 1. [structure] [high] Half the module has no caller, and the callers it was written for wrote their own

**Fixed 2026-12-10**, converged and cut (dry-yagni.md H10, Y1, W2): the rail's spline is
`Math::CatmullRomSpan` in double, the octree's box test and render's frustum test are math's, the dock's
separating axis test came to math, and the rest of the unused half is gone with FastNoiseLite.

- **Where:** `source/engine/math/include/jettison/math/Intersect.h:14-34` (all of it), `Bounds.h:49-72` (the
  float shapes, `DSphere`, `DPlane`, `DObb`, `Frustum`, `Transformed`), `Spline.h:11-19`, `Noise.h:17-45`.
  The copies: `render/include/jettison/render/Culling.h:42-52`, `scene/src/Sequence.cpp:165-183`
  (`SplinePoint`), `spatial/include/jettison/spatial/Queries.h:72-76` (`Overlaps`).
- **Now:** Outside math and its own tests, Jettison and Manifest use `DAabb`, `DRay`, `Ease`, `Random` and
  `GenerateTangents`, and nothing else of the module. Each caller the rest was meant for needed something the
  float API did not have, and went its own way:
  - Culling builds five planes in double from the camera, with no far plane (`Render::ViewFrustum`); math's
    `Frustum` is six float planes from a matrix.
  - The cinematic rail's `SplinePoint` is `CentripetalSpan` (`math/src/Spline.cpp:23-40`) line for line, in
    double and by span, since a rail is in a frame's metres and is walked by its length.
  - The octree's `Overlaps` is `Intersects(DAabb, DAabb)`, written inline for its loop
    (`spatial/src/Octree.cpp:356`), where math's is a call into another library.

  Code with no caller is not proved by use, and it shows. The float ray and sphere test subtracts two large
  squares (`math/src/Intersect.cpp:85`) and loses the sphere: of 101 rays aimed within half a metre of the
  centre of a sphere of radius 1 m, 51 hit from 5 km and 54 from 10 km. The suite passes with the spline made
  uniform, which is the overshoot `Spline.h:15-16` says it avoids, and with the box test's transpose or its
  centre taken out (`Intersect.cpp:69-70`). FastNoiseLite is fetched into every tree for a class nothing
  constructs. And the documents describe the callers that never came: `math/CMakeLists.txt:1-3` has the double
  tests "called from simulation code", `docs/coordinates.md:134-136` has the float shapes "for culling and
  picking in render space", and `docs/scope.md:72-74` lists the three areas as in.
- **Better:** One of two, and it is the developer's choice, since scope has these as in.
  - **Cut**, which I would take: delete `Intersect`, `Spline` and `Noise` with their tests, `Frustum`,
    `Transformed` and the aliases nobody names. `Bounds.h` is left as `DAabb` and `DRay`, two plain structs
    with no template. FastNoiseLite leaves `source/external/CMakeLists.txt` and the dependency probe. Each
    comes back with its first caller, in the precision and the shape that caller needs, which is what the
    three copies say the guess got wrong.
  - **Converge:** `SplinePoint` moves to math in double (`CatmullRomSpan(points, span, u)`) and scene calls
    it; `Intersects` for boxes goes inline in the header and replaces `Overlaps`; the ray and sphere test
    works from the ray's closest point to the centre (`radius² - |closest|²`, which keeps its digits) in
    place of `along² - length² * outside`; a test with uneven points that a uniform spline fails, and a box
    off the origin with unequal half extents. `Noise`, the frustum and the float shapes stay unused.
- **Checked:** `rg` for every public name over `source` and `../manifest`: the includes outside math are
  `Random.h`, `Bounds.h`, `Easing.h` and `Tangents.h` only. `build/reviews/modules/math/ray_sphere.cpp`
  against the built library gave the counts above (the double test hit all 101).
  `build/reviews/modules/math/mutants/`: `CurveTests.cpp` passed 290 of 290 over `KnotInterval` returning 1,
  and `IntersectTests.cpp` 67 of 67 over each of the two box mutants.
- **Effort:** the cut is small: deletions, `math/CMakeLists.txt`, `source/external/CMakeLists.txt:348-359`,
  `source/test/dependency_probe.cpp:194-204`, and the lines in `docs/architecture.md:49-50`,
  `docs/coordinates.md:134-138`, `docs/scope.md:72-74` and `docs/build-and-gates.md:45`. Converging is
  medium: it touches scene and spatial, and their suites.

### 2. [bug] [medium] Generators made from neighbouring seeds and streams share their first draw

**Fixed 2026-12-10.** `Random::FromKeys(first, second)` puts each key through SplitMix64's finaliser
first, pinned by a recorded output; the constructor's comment says its seeds are taken as they are. On
Manifest's side, `Policy.cpp`'s two `Random{step, ship}` sites become `Random::FromKeys(step, ship)`,
and any outcome pinned on an autopilot's pick moves with them.

- **Where:** `source/engine/math/src/Random.cpp:16-21`, the constructor; what the header offers the stream
  for, `include/jettison/math/Random.h:23-25`. Manifest's `game/policy/src/Policy.cpp:1166` and `:1365`.
- **Now:** PCG32 starts at `(increment + seed) * multiplier + increment`, where the increment is twice the
  stream plus 1. Two more of seed and one less of stream leave the product as it was and move the state by 2,
  in bits the output never reads (it takes bits 27 and up), so the first draws are equal; the second are not.
  The header offers the stream so that "one seed gives each frame or vehicle a sequence of its own", and
  Manifest does as invited: a generator per decision, `Random{step, ship}`, and one draw from it. So what a
  ship picks among its good deals, or among tenders, depends only on the step plus twice its id: ship 7 on
  step 1000 picks the index ship 6 picks on step 1002 and ship 5 on step 1004. Along one stream the first
  draws of seeds 0, 1, 2 and so on are a stepped sequence too, evener than chance: over 200,000, a four-way
  pick's pairs gave a chi-square of 3.8 where chance gives about 15.
- **Better:** The generator is the reference's and stays as it is, pinned values and all. Give `Random` a
  named way to be made from keys that sit next to one another, which mixes each through the whole word first,
  and say in the header that the plain constructor's seeds do not:

  ```cpp
  // A generator for one decision, from keys that sit side by side (a step, an entity): each goes through
  // SplitMix64's finaliser, so neighbouring keys start nowhere near one another.
  static Random FromKeys(std::uint64_t first, std::uint64_t second);
  ```

  A test that the pair above no longer agrees, a recorded output to pin it, and Manifest's two sites call it.
- **Checked:** `build/reviews/modules/math/random_first_draw.cpp`: of 1,000,000 pairs `{step, entity}` and
  `{step + 2, entity - 1}`, the first draw and `Range(0, 4)` were equal in all of them and the second draw
  in none. `random_seq.cpp` prints the picks of ships 1 to 40 on steps 1000 and 1002, one row the other
  moved along by one, and the chi-squares.
- **Effort:** small: `Random.h`, `Random.cpp`, `RandomTests.cpp`, and two lines of Manifest's `Policy.cpp`,
  where any pinned outcome of an autopilot's pick moves.

### 3. [structure] [medium] Tangents serve only the cook, and three modules name math for nothing

**Fixed 2026-12-10.** `GenerateTangents` is `Geometry::GenerateTangents`, with mikktspace in geometry's
libraries, and input's edge to math is gone. Dock's and physics' edges stay: they now call math
(`Math::IsFinite`, the dock's boxes), as ai's sources do.

- **Where:** `source/engine/math/include/jettison/math/Tangents.h`, `src/Tangents.cpp` and
  `CMakeLists.txt:33` (`mikktspace`); the one caller, `geometry/src/Cook.cpp:355` and `:416`. The edges:
  `input/CMakeLists.txt:4`, `dock/CMakeLists.txt:8`, `physics/CMakeLists.txt:7`, and
  `docs/architecture.md:217`.
- **Now:** `GenerateTangents` wraps MikkTSpace for a triangle mesh. Its only caller is geometry's cook, and it
  is all geometry includes of math (its other engine headers are core's `Log.h` and `Hash.h`). It sits in
  math because math came first, in phase 2, and geometry later. So the module that is deterministic "because
  the simulation calls it" carries a mesh tool and a C library for the cook. Apart from that, input, dock and
  physics list `math` in `DEPENDS` and include no header of it, and input's edge is drawn in the
  architecture's graph.
- **Better:** `Tangents.h`, `Tangents.cpp` and `TangentTests.cpp` move to geometry
  (`Geometry::GenerateTangents`), with `mikktspace` in its `PRIVATE_LIBRARIES`; geometry then depends on
  `core` and names `glm` itself. The three unused edges go, and `input --> math` from the graph. With the
  cut of finding 1, math is left with core and GLM: no library of its own, and one job.
- **Checked:** `rg -c 'jettison/math/'` is empty for input, dock and physics, and `Math::` appears in none.
  Input's five units pass `-fsyntax-only` with math's include directory taken off their commands; dock and
  physics reach math through sim whatever they list. Not built with the edges gone: a configure and a build
  would settle it.
- **Effort:** small: three files move, five `CMakeLists.txt`, the comment at
  `source/external/CMakeLists.txt:361-362`, `docs/architecture.md` (the layout's line and the graph),
  `docs/dense-geometry-and-ray-tracing.md:204` and `docs/build-and-gates.md:46`.

## Looked at and sound

- **The suite** builds and passes (`ctest -R '^math$'`, 0.01 s).
- **`Random`** otherwise: the constructor and `NextU32` against `pcg32_srandom_r` and `pcg32_random_r`;
  Lemire's range, its threshold and the whole-`int32` span; the floats from a draw's top bits; the state's
  round trip. The tests pin every one, bit for bit, and nothing in the generator wants changing.
- **`GenerateTangents`**: the lengths and indices are checked before MikkTSpace reads through them; the weld
  by exact comparison holds, since MikkTSpace hands one smooth vertex's corners the same bits; a chain is as
  long as a vertex's distinct tangents, so the pass is linear on real meshes.
- **`Ease`**: each formula against easings.net, the clamp, and `OutElastic`'s pinned ends.
- **Determinism:** math's sources and FastNoiseLite's header compile with `-ffp-contract=off`, and no target
  in the tree asks for an instruction set that could fuse. `mikktspace.c` compiles plain, which is right:
  tangents are cooked content, not simulation state.
- **The slab test and the frustum from a matrix**, should finding 1 keep them: the axis-parallel ray, the
  plane at infinity of a reversed-Z projection and the corner test read correctly and are tested. ai's
  `LegIntoBox` (`ai/src/Courses.cpp:97`) and geometry's `Crosses` (`geometry/src/Thickness.cpp:149`) are
  slab tests with rules math's does not have, a segment with a margin and a precomputed inverse, not copies.
