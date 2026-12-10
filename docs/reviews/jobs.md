# Review: jobs

Reviewed at `b820e60c`, 2026-12-08, by Fable at high effort.

Both types do what their headers say and the suite passes; the I/O worker is as small as its job. The pool
is correct, but every worker goes through its one mutex on the way into a pass and on the way out, and a
short loop pays about a third of its time for that. The one thing most worth doing is to let a worker enter
and leave a pass through one atomic word.

## Findings

### 1. [speed] [high] Every worker takes the pool's one mutex twice a pass, and a short loop pays for it

**Fixed 2026-12-10.** The gate, with the seat check and the observer kept (finding 2 left); the second step, workers
looking before they sleep, not taken. The suite ran 40 times under ThreadSanitizer, clean. Not benchmarked here:
the other lanes were building.

- **Where:** `source/engine/jobs/src/WorkerPool.cpp:243-252` and `:259-261` (`State::Serve`), `:273-286`
  and `:295-297` (`State::Pass`); the sleep at `:232`.
- **Now:** A pass wakes up to eleven workers at once, and each locks `mutex` to be let in (`:244`) and again
  to leave (`:259`), while the caller waits on the same mutex for the count (`:297`). Woken together they
  meet at the lock, and a thread that finds a `std::mutex` held sleeps in the kernel, so a wake becomes
  several. A worker also sleeps the moment a pass ends, though the frame's loops come in runs (four on end
  in `CollectDraws`, five more in the renderer), so the next pass wakes it through the kernel again.
  Measured on a loop shaped like the frame's (10,000 items of 10 ns, chunks of 256, 101 µs on one thread,
  eleven workers and the caller): 29 µs a loop, where an even share is 8 µs, and 11.5 µs for a pass with
  nothing in it.
- **Better:** Keep the pass's generation, whether it is open and the count of workers inside in one word.
  A worker enters with one exchange and leaves with one subtraction; the caller opens with a store and
  closes by clearing the bit, then waits for the count:

  ```cpp
  std::atomic<std::uint64_t> gate; // generation, open, workers inside

  // a worker, woken:
  std::uint64_t seen = gate.load(std::memory_order_acquire);
  while ((seen & kOpen) != 0 && Generation(seen) != served)
  	if (gate.compare_exchange_weak(seen, seen + 1, std::memory_order_acquire))
  	{ /* let in */ }
  Work(loop, seat); // the pass cannot change while a worker is inside it
  if (Inside(gate.fetch_sub(1, std::memory_order_acq_rel) - 1) == 0)
  	gate.notify_all();
  ```

  The caller writes `loop` and the ranges only while the gate is shut and empty, so a worker reads `loop`
  in place and the copy at `:249` goes; the mutex is left guarding `error` alone. Sixteen bits hold the
  count and leave the generation 47, which no run wraps. The caller looks at the count for a few
  microseconds before it sleeps on it, since the workers inside are each finishing one chunk. Then, as a
  second step and the developer's choice: a worker looks for the next pass for about 100 µs before it
  sleeps, which keeps it awake through a run of loops at the price of eleven cores busy for that long after
  a frame's last loop.
- **Checked:** `build/reviews/modules/jobs/pool_bench.cpp`, built by `run_bench.sh` at `-O2` against the
  module's pool and three copies of it (`WorkerPoolGate.cpp`, `WorkerPoolSpin.cpp`,
  `WorkerPoolGateSpin.cpp`), each run three times in turn under `scripts/heavy.sh`'s lock
  (`bench-2.log`). Median time of a loop, and of a frame of eleven such loops:

  | Pool | A loop | Eleven loops |
  | --- | --- | --- |
  | As it is | 29.2 to 29.6 µs | 318 to 329 µs |
  | The mutex, workers looking 100 µs before sleeping | 24.3 to 26.6 µs | 270 to 292 µs |
  | The gate | 19.8 to 20.4 µs | 217 to 227 µs |
  | The gate, workers looking 100 µs before sleeping | 12.3 to 13.5 µs | 136 to 150 µs |

  With 8 ms between frames, as a paced game has, the four stay in that order (30, 26, 20 and 13 to 15 µs
  a loop). The empty pass falls from 11.5 µs to 3.9 µs with both. Each copy ran every item of 5,000 loops
  once. The copies are sketches for the measurement: none has run under ThreadSanitizer, and the suite's
  admission case would not pass them. Not confirmed on the engine's own loops: the benchmark scene, with
  the lanes quiet, settles what the frame's 1.56 ms gains. One caution for the second step: on the first
  run (`bench-1.log`), with other lanes' work on the cores (load average 21), the mutex with looking
  workers was the slower of the two then built in two rounds of three back to back (657 and 688 µs for
  the eleven loops against 320 to 430 µs) and in all three paced (706 to 926 µs against 343 to 504 µs).
- **Effort:** medium: `Serve` and `Pass`, about forty lines, no change to the header or a caller; the suite
  again under ThreadSanitizer, as J75's forty runs were; the benchmark before and after.

### 2. [simplify] [medium] The pool carries three defences against cases only its own suite can make

**Fixed 2026-12-10.**

- **Where:** `source/engine/jobs/src/WorkerPool.cpp:111-116`, `:228`, `:206`, `:245`, `:253-255`, `:283`,
  `:28-30`, `:362-366`; `src/WorkerPoolSeams.h:18-27` and `:34-35`; `tests/JobsTests.cpp:354-409`,
  `:443-546`, `:560-566`.
- **Now:** Each came from a round of J75's review, and each answers a case that ordinary use does not have.
  - **A stop that reaches every worker from any thread's stop.** `Serve` registers a stop callback that
    stops all the workers (`:228`), and `~State` asks every thread to stop before any is joined
    (`:114-115`), for a starter that starts a thread and then throws, or a thread that waits on a peer as
    it ends. The pool's own starter does neither: it returns the thread it made (`:304-305`), and the
    vector is reserved (`:321`), so nothing throws after a start. `StopAll()` in `~State`, then the joins,
    is all a pool needs, and `Serve` needs no stop token. Three cases (`:443-546`) and half of a fourth
    (`:560-566`) test the rest, with a barrier, a latch and a semaphore between threads the suite wrote.
  - **Three guards on a worker with no seat.** It is refused at the door (`:245`), `Work` would not let it
    take its own chunks (`:206`), and its range is emptied (`:283`). The last alone is enough: such a
    worker finds nothing of its own and steals, which is what an awake thread is for. The refusal brings
    the observer (`:95`, `:253-255`, `:341-344`, a load on every wake in the shipped pool), its type and
    setter in the seams, a global and a 56-line case (`:354-409`).
  - **Loops of more than 2^32 − 1 chunks.** `ParallelFor` runs them in passes (`:362-366`), which gives
    `Loop` its `first` and `Pass` two arguments. The engine's loops are over entities and draws, in
    chunks of 256 and 512.
- **Better:** `~State() { StopAll(); }`; `Serve` without a stop token or callback; no seat check at the
  door or in `Work`, and no observer; `JETTISON_ASSERT(chunks <= kMaxChunks)` and one pass. The start seam
  stays, since a thread that cannot start is real and its case (`:412-440`, and `notStarted` in
  `:549-585`) is worth its lines, as are the held-worker cases that need it. About thirty lines leave the
  pool and a hundred and sixty the suite, and `Serve`, the function a reader most needs to follow, is
  left with the wake, the gate and the work. The arithmetic that does not overflow near `SIZE_MAX` costs
  two expressions and can stay. The developer's decision: it takes back answers given to Codex's four
  rounds on 2026-12-03, as platform's finding 4 does for the cores.
- **Checked:** read. `rg` finds no caller of `SeeAdmissions` or `Started` but the suite. With the
  callback gone the `startedThenThrew` half of `:549-585` would wait for ever, which is why it goes with
  it. The gate copies of finding 1 run without the seat check at the door, and ran every item once.
- **Effort:** small, and best done with finding 1, which rewrites the same thirty lines of `Serve`.

### 3. [docs] [medium] The gate's document excuses a failure that would now be a bug, and three more are stale

**Fixed 2026-12-10.**

- **Where:** `docs/build-and-gates.md:416-418`; `docs/architecture.md:54` and `:128-141`;
  `docs/runtime.md:496` and `:499`; `include/jettison/jobs/IoWorker.h:44`.
- **Now:** Build and gates says the case "a completion can enqueue more work" fails under load, that a gate
  failing only there should be run again, and that "the race is the suite's to fix". It was fixed on
  2026-11-29 (`55f65c81`: a drain runs only what had finished as it began), and the case now waits inside
  the completion, so a failure there is the worker broken and the document says to ignore it. The
  architecture document shows `jobs/CMakeLists.txt` as "a minimal module" from before the pool, without
  `platform`, `WorkerPool` or the seams, and its tree calls the module "the I/O worker thread". Runtime's
  source table names `IoWorker.h` alone, and says `jobs` depends on `core`, not on `platform` too.
  `WaitIdle`'s comment says it is "used by shutdown and by tests": shutdown drops what is queued
  (`app/src/Application.cpp:2590-2591`), and the caller that matters is the resource manager's settled
  loads (`resource/src/ResourceManager.cpp:589`), which fixed-step runs and the reference frames rest on.
- **Better:** Delete the paragraph at `:416-418`. Show a module that is still minimal (`time` or
  `profile`), or the file as it is. Add `WorkerPool.h` and `platform` to runtime's table and sentence.
  Say in the header who waits: the resource manager, when loads are settled.
- **Checked:** read each against the code and `git show 55f65c81`; the case's stages cannot be read out of
  order now, since `Drain` counts before it runs (`src/IoWorker.cpp:118-123`).
- **Effort:** small: four edits.

### 4. [resilience] [medium] A second caller, or a body that calls `ParallelFor`, breaks a pass without a word

**Fixed 2026-12-10.**

- **Where:** `source/engine/jobs/src/WorkerPool.cpp:270-286`, `State::Pass`; the contract,
  `include/jettison/jobs/WorkerPool.h:25`.
- **Now:** "One caller at a time, and a body does not call ParallelFor" is kept by nothing. A second `Pass`
  writes `loop` and every range over the first's: the workers inside run the first body over the second's
  chunk numbers, and `work.count - begin` (`:186`) can wrap into a range past the end. From a worker's
  body it hangs as well, at `:297`, since that worker is one of the `inside` it waits for. Every caller
  today is the main thread, so nothing trips it; whole systems side by side
  ([J31](../kanban/01-to-do/simulation/p3-ft-j31-a-parallel-scheduler.md)) are when two of them will hold
  the one pool.
- **Better:** `JETTISON_ASSERT(!loop.open)` under the lock at the top of `Pass` (the gate's open bit, after
  finding 1): the state is already there, and the coding standards ask an assertion of a programming
  error on a hot path.
- **Checked:** read; the eleven call sites (`scene/src/SceneSystems.cpp:543`, `:656`,
  `render/src/vulkan/SceneDraws.cpp:179`, `:209`, `:255`, `ModelCache.cpp:260`, `Renderer.cpp:2071`,
  `:2122`, `:2365`, `:2549`, `:2665`) are the scene's update and the renderer, which the main thread
  runs (`docs/architecture.md`, "Threading"); Manifest calls the pool nowhere. Not run.
- **Effort:** small: one line, and a sentence in the header.

## Looked at and sound

- **The suite** builds and passes (`ctest -R '^jobs$'`, 0.09 s).
- **The I/O worker.** Order, a stop while an item runs, work that throws, a completion that enqueues and
  waits, and a drain that rethrows part-way: read and covered. Its users keep what the work writes in a
  shared pointer and reach their owner through a weak one or a shared queue
  (`resource/src/ResourceManager.cpp:168-212`, `render/src/vulkan/MeshletStreamer.cpp:221-233`,
  `MaterialCache.cpp:1143-1160`), so items dropped at shutdown touch nothing freed, and the shell resets
  the manager before the worker (`app/src/Application.cpp:2589-2591`).
- **One thread for every load.** Measured rather than assumed to be too few: the MetaHuman test model,
  83 MiB, is read, parsed and rigged in 0.26 s on the worker in a release build
  (`build/reviews/modules/jobs/load_bench.cpp`). A streamed page or texture level queued behind it waits
  that long, and longer by the renderer's making of the model's geometry in the same job, which was not
  measured, as texture decoding was not. Nothing here asks for a second worker yet.
- **The pool's states.** A wake folded into one, a wake taken late, a stop that lands between a wake and
  the pass, a pass that closes with a worker on its way, a steal against the owner's take, a throw in the
  caller's chunk and in a worker's, a start that fails part-way: each traced, none found wrong. The home
  blocks and the pinning are settled decisions (`docs/decisions.md:1067-1086`) and were not reopened.
- **`Body` as a `std::function`.** A loop's lambda is wrapped once a call, on the heap when it captures
  more than two pointers, eleven times a frame; a borrowed callable would save that and no more, so it is
  not a finding.
