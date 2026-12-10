# Review: profile

Reviewed at `5c5b7659`, 2026-12-08, by Fable at high effort.

The module is 96 lines that do what they say: four macros over Tracy, compiled out unless asked for, and a
profiling tree that builds clean and captures as the documents describe. What a profile lacks is outside
these files: the engine's own threads have no names and the worker pool's open no zone, so a capture shows
the main thread and little else. The one thing most worth doing is to name the threads.

## Findings

### 1. [structure] [medium] The engine names none of its threads, so nothing that lists them tells them apart

**Fixed 2026-12-10.**

- **Where:** where each thread starts: `source/engine/jobs/src/WorkerPool.cpp:216` (`Serve`),
  `source/engine/jobs/src/IoWorker.cpp:46` (`Run`), `source/engine/app/src/StepThread.cpp:46` (`Run`),
  `source/engine/script/src/ScriptHost.cpp:347` (`Watchdog::Watch`). Where a name is read:
  Tracy's `GetThreadName` (`_deps/tracy-src/public/common/TracySystem.cpp:233-294`) and
  `source/engine/platform/src/Crash.cpp:736`.
- **Now:** A thread inherits its name from the one that started it, and nothing in `source/engine` sets
  one. `render_test` drawing offscreen has 19 threads named `render_test`: the main thread, the pool's
  workers, the I/O worker and whatever else it and the driver started. Tracy on Linux reads a name from
  `/proc/self/task/<tid>/comm`, so its timeline has 19 rows of one name; `perf`, `hotspot` and a debugger
  list the same. The crash report prints the crashed thread's name, which is the executable's whichever
  thread it was. Jolt names its own (`Worker 0` to `Worker 22` in the belt benchmark), and so do Tracy and
  the driver for theirs; the engine's are the only ones left unnamed.
- **Better:** One function in platform beside `PinThread`, called first thing by each thread:

  ```cpp
  // Names the calling thread for the profiler, the crash report and a debugger; at most 15 bytes
  // are kept, as Linux keeps them.
  void NameThread(std::string_view name); // pthread_setname_np(pthread_self(), ...)
  ```

  `pool 1`, `pool 2` and so on in `Serve` (not `worker`, which is Jolt's), `io`, `sim step` and
  `script watchdog`. Tracy needs no call of its own: it asks for a name when it first sees a thread's
  zone or sample, after the thread has set it.
- **Checked:** `build/reviews/modules/profile/capture.sh` lists `/proc/<pid>/task/*/comm` of the shell
  under a capture: 19 of `render_test`, 4 of Tracy's, 3 of the driver's; of `belt_benchmark`, 20 of its
  own name and 23 of `Worker`. `rg 'setname|PR_SET_NAME|SetThreadName' source` finds nothing.
- **Effort:** small: `Cores.h` and `Cores.cpp` (or a `Thread.h`), four call sites, a case in platform's
  suite that reads the name back, a line for J84's list, and the threads' table in `docs/architecture.md`.

### 2. [structure] [medium] The pool's workers open no zone, so their share of a loop is in no export

**Fixed 2026-12-10.** Not seen in a capture: no profiling tree was built here.

- **Where:** `source/engine/jobs/src/WorkerPool.cpp:258`, `Work(work, seat)` in `Serve`; the eleven
  loops handed to it (`render/src/vulkan/SceneDraws.cpp:179`, `:209`, `:255`, `Renderer.cpp:2071`,
  `:2122`, `:2365`, `:2549`, `:2665`, `ModelCache.cpp:260`, `scene/src/SceneSystems.cpp:543`, `:656`).
- **Now:** Every zone of the engine's is opened by the thread that calls a system; no loop's body opens
  one and `jobs` does not link `profile`. In a capture of `orbit.yaml` all 16,873 zones are the main
  thread's. `render.collect` is 1.71 ms a frame there, the largest zone under `Tick`, and it is three
  loops over the pool; what the workers did of it is nowhere. Tracy's sampling does run (the client had
  144 perf events open), so its window shows sampled stacks on those rows, at 100 µs a sample against
  loops of a millisecond. But `tracy-csvexport`, which is how the documents and an agent read a capture,
  and Tracy's zone statistics and trace comparison read zones alone. The threading rule
  (`docs/architecture.md:360-363`) spreads work "wherever a profile shows" it, and the profile cannot
  say how many workers a loop woke, how long each ran, or how long after the caller they began.
- **Better:** One zone a worker a pass, not one a chunk:

  ```cpp
  {
  	JETTISON_PROFILE_ZONE("jobs.work");
  	Work(work, seat);
  }
  ```

  `jobs` gains `profile` in `DEPENDS`, a sibling edge the order already allows (`profile` is added
  before `jobs`). Which loop a worker served is read from the caller's zone over the same span. A name
  a loop, passed to `ParallelFor`, is the next step only if that proves not enough.
- **Checked:** `capture.sh orbit` and `capture.sh figures`, then `tracy-csvexport -u`: one thread in
  the zones of each. In the second, nine of the pool's threads had used 40 to 90 ms of CPU each in 3 s.
  Read every `JETTISON_PROFILE_ZONE` in both repositories against the eleven loops: none is in a body.
- **Effort:** small: three lines in `WorkerPool.cpp`, one in `jobs/CMakeLists.txt`, and
  `jobs --> profile` in the graph of `docs/architecture.md`.

## Looked at and sound

- **Both builds.** The debug tree builds and the suite passes. The profiling tree (`build/profile`,
  Release with `JETTISON_PROFILE=ON`) had last been built 259 commits ago; at this commit it built in
  97 s with no warning from the project's code, and the suite passes there. So the five places that
  compile only under `TRACY_ENABLE` (`Profile.h`'s plot, `Profile.cpp`, `physics/src/JoltProfile.cpp`,
  `render/src/vulkan/GpuProfiler.cpp` and `Renderer.cpp:3405`) have held without a gate stage, and I
  would not add one.
- **A capture, as `docs/build-and-gates.md` gives it:** 23 zone names, `sim.steps` a point a frame, and
  a GPU zone for each declared pass. The uneven counts in `tracy-csvexport -g` (783 of `opaque`, about
  230 of `outlines`) are passes that drew nothing: both timestamps land on one 32 ns tick and Tracy keeps
  no statistics for a zone of no length (`server/TracyWorker.cpp:5977`). They are not lost zones.
- **Jolt's hooks.** The belt benchmark opens about 4,200 of Jolt's zones a step, 99% of the capture's
  1.5 million, each one a transient zone. With a profiler connected a frame took 1.78 ms against 1.70 ms
  without (`belt-cost.sh`, three runs each, on a machine that was not quiet), so the capture does not
  bend what it measures by much. Compiled out, each is still two calls into
  `JoltProfile.cpp`'s empty constructor and destructor (`JPH_USE_EXTERNAL_PROFILE` is on in every tree,
  `source/external/CMakeLists.txt:622`): by my reckoning 1% of a step at most, not measured, and
  physics' review's to weigh.
- **`IsEnabled`, `IsConnected` and `core`.** Nothing outside the suite calls either function, and no
  file of the module includes `core`. I left them: the two functions are the module's one source file,
  `jettison_add_module` builds static libraries only, and a header-only branch there would cost more
  than the 20 lines it removed. `core` can leave `DEPENDS`, and the graph, when the file is next open.
- **The macros.** A plot of an `int`, a `size_t`, a `float` and a `double` compiles in both trees;
  compiled out, a variable only a plot reads raises no warning under `-Werror`. Tracy's definitions are
  public on `Tracy::TracyClient`, which `profile` links publicly, so no two units can disagree.
- **The documents.** `docs/runtime.md`'s profiling section and `docs/build-and-gates.md`'s match the
  code, and the commands there work as written.
