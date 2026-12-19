# Review: profile

Reviewed at `f6642c96`, 2026-12-20, by Astra 6.3 at medium effort.

The engine now names its threads and records each worker's share of a pass. The most useful fix is
to keep CPU profiling working when the graphics queue cannot supply GPU timestamps.

## Findings

### 3. [bug] [medium] Connecting Tracy can crash a renderer without GPU timestamps

**Fixed 2026-12-20.**

- **Where:** `source/engine/render/src/vulkan/GpuProfiler.cpp:54-62,88-93` (`GpuProfiler::Init`) and
  `source/engine/render/src/vulkan/Renderer.cpp:3422-3424` (`Renderer::Record`).
- **Now:** A queue with zero timestamp bits takes the documented fallback. Initialisation warns and
  returns with a null Tracy context. Every pass still opens a GPU zone with `active = true`. Once
  a profiler connects, the first such zone calls `NextQueryId()` through that null pointer.
- **Better:** Pass `m_pProfiler->TracyContext() != nullptr` as the zone's final argument. Keep the
  scope around the whole pass. Check a connected capture with timestamps disabled and expect CPU
  zones, no GPU zones and a completed frame.
- **Checked:** Traced the fallback and both transient constructors in the pinned
  `build/clang-debug/_deps/tracy-src/public/tracy/TracyVulkan.hpp:572-584,597-609,726,736`.
  Both check activity before using the context. No connected capture was run.
- **Effort:** small, in the renderer and the context contract in `GpuProfiler.h:58-60`.

### 4. [docs] [medium] The stated zero cost before connection makes a misleading benchmark baseline

**Fixed 2026-12-20.**

- **Where:** `source/engine/profile/include/jettison/profile/Profile.h:10-14` and
  `docs/runtime.md:393-396` (Profiling).
- **Now:** Both say a profiling build costs nothing until a profiler connects. Tracy starts worker
  threads at initialisation. Where Linux permits sampling, it enables the perf rings and drains
  them every 10 ms even while disconnected. An unattached run can therefore include sampling work.
- **Better:** Reserve the zero-cost claim for compiled-out instrumentation. Explain that on-demand
  zones wait for a connection and recommend `JETTISON_PROFILE=OFF` for baseline timings.
- **Checked:** Read `source/external/CMakeLists.txt:405-413` and the pinned client under
  `build/clang-debug/_deps/tracy-src/public/client/`, particularly
  `TracyProfiler.cpp:1173-1192,1555-1557,1621-1638` and `TracySysTrace.cpp:1213-1245`.
  The work is present in source. Its effect on frame time was not measured.
- **Effort:** small, in the public header and runtime guide.

## Looked at and sound

- The clang-debug build and profile suite passed through `scripts/heavy.sh` with CTest at `-j 24`.
  All three cases passed with `JETTISON_PROFILE=OFF`. The enabled build was not run.
- Verified the pool, I/O, simulation and watchdog thread names and the `jobs.work` zone around
  each admitted worker's call to `Work`.
- Jettison and Manifest use literal names for static zones. The scheduler copies dynamic names
  through transient zones. Both simulation paths compute their step count outside the plot macro,
  so compiling out its argument leaves the simulation unchanged.
