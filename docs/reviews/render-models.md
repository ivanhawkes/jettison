# Review: render-models

Reviewed at `c5ac8795`, 2027-01-01, by Astra 6.3 at medium effort.

The tests check individual cuts, poses and particle paths well. The main gap is where one step
depends on another. Start by keeping a spark's last step when its death should make a wisp.

## Findings

### 41. [bug] [medium] The last spark of a burst can die without leaving its wisp

- **Where:** `source/engine/render/src/Particles.cpp:238,332-345,408,447,464`, `ParticlePool::Update`,
  and `assets/shaders/particles.comp:88,131`, `Leave`.
- **Now:** When the clock reaches the last possible death, the pool skips the source's dispatch.
  The `leaver` check keeps the receiving emitter running. Only the source's shader can detect the
  death and fill the receiver's slot. A burst of one with no lifetime jitter loses its entire
  `leavesAt: death` effect even with an empty slot available (`docs/rendering-effects.md:355`).
- **Better:** For a source linked to a receiver on death, keep the last birth bounds and dispatch
  both emitters through the step crossing expiry. Finish any remaining live slots on that step
  even if float age rounds short. Retire the run afterwards and keep the idle shortcut elsewhere.
- **Checked:** Ran the pool with `source/engine/render/tests/ParticleTests.cpp:167`, `DispatchPushed`.
  With one slot each, 0.125 s steps and lifetimes of 0.25, 0.26 and 0.375 s, no wisp appeared.
  At 0.25 s the spark still held age 0.125. The case at line 1908 counts many jittered births.
- **Effort:** Medium. Change the pool, the final shader step and the linked emitter test.

### 42. [bug] [medium] The upload cap lets four models take every turn at finer detail

- **Where:** `source/engine/render/src/GeometryBudget.cpp:110-141`, `PlanLevels`, and
  `source/engine/render/src/vulkan/ModelCache.cpp:552-562,599-621`, `ForEachModel` and `LoadLevels`.
- **Now:** The planner gives priority to models with the fewest levels loaded, as J43c requires
  (`docs/decisions.md:870`). It returns counts in input order. The cache applies all reductions,
  then takes the first four increases in cache order. This can also unload levels to make room
  for uploads that will not happen this frame.
- **Better:** Apply the model limit in the planner's priority loop. Count only increases that fit
  and stop before freeing space for a fifth. Keep texture planning unlimited and apply reductions
  before uploads as today. Test the order over several frames with more than two levels.
- **Checked:** Requested four levels for five differently coloured cylinders in a Vulkan cache
  with room for all. Successive loaded counts were `11111`, `22221`, `33331`, `44441`.
  `source/engine/render/tests/InjectedResultTests.cpp:546-591` requests only the second level.
- **Effort:** Small. Change the planner, its cache call and the existing cap test.

### 43. [bug] [medium] Landing ignores the particle's size over its life

- **Where:** `assets/shaders/include/particle_landing.glsl:52-57,143-152`, `HeightOver` and
  `StepLandingParticle`, and `assets/shaders/particle.vert:149-159`, `main`.
- **Now:** The vertex shader takes the diameter from `overLife` when present. For ordinary particles
  the landing test always interpolates the two fallback sizes. A spark can sink into a deck or
  bounce above it. Changing a size the artist has overridden can change the landing.
- **Better:** Use `ParticleDiameter(emitter, life)` from `assets/shaders/include/particles.glsl:358`
  for both paths. Multiply by `emitter.form.x` for debris and by half otherwise. Test a sticking
  particle with a size curve and vary only its fallback sizes.
- **Checked:** Traced the separate sizes through `source/engine/render/src/Particles.cpp:362-373`.
  Ran the shared GLSL with a 20 cm curve and 2 cm fallback. A centre 10 cm up put the drawn edge
  on the plane while the landing test reported 9 cm of clearance.
- **Effort:** Small. One shader helper and a case in `ParticleTests.cpp`.

### 44. [bug] [medium] A meshlet fade can draw a stand-in over pixels it has given up

- **Where:** `assets/shaders/include/meshlet_cull.glsl:135-141`, `CutShare`,
  `source/engine/render/src/vulkan/SceneDraws.cpp:379-386`, `ditherOf`, and
  `source/engine/render/src/vulkan/Renderer.cpp:4633-4635,5040-5052`, `WriteInstances`.
- **Now:** A terrain stand-in hands the low end of its dither range to the near meshes. If new
  pages change its meshlet cut during that handover, the previous cut replaces the lower bound
  with its own fade. It can reclaim pixels already assigned to the near meshes in both passes.
- **Better:** Intersect both cuts with the instance range. Use `max(share.x, cutFade)` for the
  previous cut. Test that exactly one cut accepts each value inside the range and neither accepts
  any outside it, including when the cut fade lies below or above the range.
- **Checked:** Compiled the shared GLSL as C++. For `[0.75, 1)` and fade 0.25 the previous cut
  returned `[0.25, 1)`, overlapping the near draw by half the pattern. Traced both uses in
  `assets/shaders/meshlet.mesh:48` and `assets/shaders/include/prepass_instance.glsl:26,54`.
  The terrain path builds this stage (`assets/CMakeLists.txt:171`). I did not capture a frame.
- **Effort:** Small. One shared shader and a range test in `MeshletCullTests.cpp`.

### 45. [bug] [medium] Distant plants can displace nearby ones of another kind

- **Where:** `source/engine/render/src/vulkan/PlantRenderer.cpp:58-59,161-164,228-239,268-320`,
  `kMostPatches` and `PlantRenderer::Collect`.
- **Now:** The frame has room for the nearest 16,384 patches. Each model sorts its own patches
  by distance, then takes as many slots as it can in terrain, kind and model order. A later kind
  can disappear at the camera's feet while the first still draws out to its distance limit.
- **Better:** Choose the nearest patches across all models before building the draw runs. Merge
  the sorted lists by distance with stable ties and keep the count taken from each. Skip the
  merge when everything fits. Test that changing kind order preserves every strictly nearer patch.
- **Checked:** Ran `PlantGridOf` and `SeePatches` on flat 64 m tiles, 2 m above ground, 90 degrees
  vertical at 16:9, on High. With two models per kind, 36 plants per square metre and 70 m range
  (`docs/terrain.md:174-186`), each model returned 5,278 patches. The loop leaves 550 for the
  fourth and none for a fifth. This checks selection before GPU placement.
- **Effort:** Medium. Keep the candidate lists across terrains until the frame's selection is made.

## Looked at and sound

The Clang debug build passed. Two filtered runs of `jettison_render_tests` passed 132 and 26 cases.
The meshlet tests kept cuts whole through eviction and shared page requests. The deform pass
matched the CPU calculation for eight joint weights and morphs, including untouched padding.
The cluster tests covered narrow spots and the fallback to all lights. I verified the fixes for
findings 37 to 40 in the previous combined review.
