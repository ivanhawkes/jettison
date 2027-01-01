# Review: render-rays

Reviewed at `c5ac8795`, 2027-01-01, by Astra 6.3 at medium effort.

The ray queries and filters have good numerical and offscreen tests. The first change I would make is
to wake settled probes when a decal changes how much light a surface reflects.

## Findings

### 57. [bug] [medium] A new floor decal can leave the ceiling lit by the old floor

- **Where:** `source/engine/render/src/vulkan/RendererProbes.cpp:93-165` (`WatchProbes`) and
  `source/engine/render/src/vulkan/RendererDecals.cpp:30-61` (`WriteDecals`).
- **Now:** Probe rays account for decals when tracing, but only models, lights and the sun enter
  the change detector. Once the room settles, covering a bright floor with a black decal leaves
  its old bounce light in place until something else wakes the probes.
- **Better:** Track nearby decals by entity, transform and resolved appearance in the same detector.
  Include material readiness and removal. Check the ceiling after the room settles again without
  calling `FillProbes` in `source/engine/render/tests/ProbeTests.cpp:418-423`.
- **Checked:** In `build/reviews/modules/render-rays/decal.cpp:421` I waited 150 frames before
  laying the decal and another 150 after loading. With ray reflections both off and on, zero probes
  traced in the last frame and the ceiling still measured 109 against a target below 81. The same
  check passed after the test's manual refill.
- **Effort:** Small, in the probe watch and the existing decal test.

### 58. [bug] [medium] Most probes can keep the same ray directions while a scene changes

- **Where:** `source/engine/render/src/Probes.cpp:212-250` (`ProbeKeep::Next`),
  `source/engine/render/src/vulkan/ProbeField.cpp:347-358` and `assets/shaders/probe_fill.comp:168-173`.
- **Now:** The frame number chooses which quarter of a batch gets new directions. When a pass takes
  four frames, each batch gets the same quarter every time. At high quality only the last round gets
  new directions, so a volume that takes three rounds always refreshes its last third. While something
  keeps moving, the other probes can keep missing a newly visible light source between their fixed rays.
- **Better:** Rotate the selection on each completed pass of the volume, independently of the frame
  number and of the pass count reset by `Stir`. At high quality rotate which round gets fresh rays.
  Keep the same budget and check coverage by probe index across repeated passes.
- **Checked:** Linked `build/reviews/modules/render-rays/coverage.cpp` to the debug renderer's
  `Probes.cpp.o`. Over 120 frames stirred every frame, all probes were followed. Only 896 of 3,584
  received fresh directions at `on`, and 1,280 of 3,840 at `high`. The checks at
  `source/engine/render/tests/ProbeTests.cpp:493-534` count work per volume.
- **Effort:** Small, in the scheduler, its per-volume state and tests.

### 59. [bug] [medium] Water can read the bed beyond the part of the frame copied this time

- **Where:** `source/engine/render/src/vulkan/Renderer.cpp:225,4962-5002,7958-7975`
  (`WriteInstances`, `RecordOpaqueCopy`) and `assets/shaders/water.frag:225-264,301` (`main`).
- **Now:** With water alone refracting, the copy extends 64 pixels past the projected mesh. Refraction
  and the search beside an obstruction can both reach further. The shader checks depth across the
  whole frame, so it can accept a bed whose colour is stale or has never been copied.
- **Better:** Pass the copied rectangle to the shader. Reject bed samples whose bilinear footprint
  leaves it and use the existing straight view fallback. Compare against a full copy with a moving
  camera and a contrasting bed near the edge of a flat water mesh.
- **Checked:** Calculated the projection for a 1440-pixel height, 60° vertical field of view and a
  camera 2 m above still water looking down 45° at its near edge 2 m ahead. With a level bed 2 m
  below and index 1.333, the bent ray meets it 3.25 m ahead. That projects 129 pixels below the edge.
  `source/engine/render/src/Temporal.cpp:142-180` bounds the mesh alone. No pixel capture for this case.
- **Effort:** Medium, across the copy bounds, frame data, water shader and an offscreen test.

### 60. [bug] [medium] The shortest setting for water produces invalid phases for every wave

- **Where:** `assets/shaders/water.program.yaml:13-16`, `assets/shaders/water.frag:48,159`,
  `source/engine/render/src/vulkan/MaterialCache.cpp:912-918` and
  `source/engine/render/src/WaterWaves.cpp:82-89` (`GpuWaterWave`).
- **Now:** The waves control permits zero. The fragment shader treats that as 1 cm, but the CPU uses
  zero in the period calculation. Subtracting the floor of an infinite phase gives NaN, which feeds
  the slope of every texel in the water tiles.
- **Better:** Apply the 1 cm minimum to the resolved parameter before looking up its tile and writing
  its length. Use that same length for sampling. Test that zero and 1 cm share a tile and finite phases.
- **Checked:** `build/reviews/modules/render-rays/wave.cpp` called the debug build's `GpuWaterWave` at
  one second for every generated wave. All 384 phases were non-finite at zero, none at 1 cm or 3 m.
- **Effort:** Small, in material resolution, the water shader and tests.

### 61. [bug] [medium] A second paint colour can cost the ray budget a second copy of the model

- **Where:** `source/engine/render/src/vulkan/RayScene.cpp:337-356,505-521,597-604` (`Gather`,
  `PlanLevels`, `Write`) and `source/engine/render/src/vulkan/AccelerationStructures.cpp:218-221,603-612`
  (`KeyOf`, `Plan`).
- **Now:** Two stationary draws of one model with different opaque material bindings get separate
  surface indices. Each is charged for the same geometry and bottom-level structure. The builder
  shares that structure. Under pressure the planner can drop detail or omit the farther draw from
  shadows and reflections even when both fit.
- **Better:** Keep material offsets per surface. Group equivalent geometry for level selection and
  use the builder's source identity for shared structure costs at the chosen level. Count resident
  model levels once per model. Preserve distinct structures where the primitive sets differ.
- **Checked:** Traced named overrides from `source/engine/render/src/vulkan/Renderer.cpp:5786-5788`.
  With two bindings and one opaque primitive, the builder inserts one key. The two indices both
  incur the full charge at `source/engine/render/src/RayTracing.cpp:48-51`. Test with room for one
  structure and two instances, then change one material to a cut-out. No GPU budget run.
- **Effort:** Medium, across both planning steps and ray budget tests.

### 62. [bug] [medium] Two lamps can use the same soft shadow in one frame

- **Where:** `source/engine/render/src/vulkan/Renderer.cpp:5351` (`WriteLights`),
  `assets/shaders/shadow_rays.frag:137-138` and `assets/shaders/include/lighting.glsl:772-782,847-863`
  (`SoftShare`, `TraceLights`).
- **Now:** Lamp numbers wrap every 65,535 entity slots and discard the generation. Two sized lamps
  with indices 7 and 65,542 both get number 8. Where one dominates, the other can skip its own hard
  shadow and take the winner's mask. A replacement in a reused slot can also inherit the old history,
  contrary to `docs/rendering.md:859-860`.
- **Better:** Allocate stable non-zero numbers to sized shadow casters by full entity handle. Delay
  reuse until the previous history is gone. Use hard shadows for any lamp without a free number.
- **Checked:** Traced the same comparison through `assets/shaders/include/shadow_history.glsl:63`
  and `assets/shaders/shadow_blur.frag:108`. The round trip at
  `source/engine/render/tests/SoftShadowTests.cpp:437-443` starts with numbers already assigned.
  Test overlapping lamps at the indices above with a blocker in front of just one. No pixel run.
- **Effort:** Medium, in light collection, history management and lamp tests.

## Looked at and sound

The debug build passed with five jobs. Six individual render cases passed all 59 assertions on
llvmpipe. They covered pane masks and geometry offsets, probe updates split across frames, water
slope scatter, steady sun shadows, mirror backs and ray hits on mirrored and double-sided geometry.
I did not exercise hardware opacity micromaps.

The stride issue in the previous review (31) is fixed. J51 in `docs/decisions.md` now gives 40 bytes,
matching `sizeof(GpuDeformedVertex)` in `source/engine/render/src/vulkan/AccelerationStructures.cpp:525`.
