# Review: platform

Reviewed at `cd608f24`, 2026-12-08, by Fable at high effort.

Paths, the CPU guard and the watcher's ordinary path are sound, and the crash handler does what its header
says while every step inside it works. It is weakest where a crash handler has to be strongest: a report is
written in an order that lets one failed step take the whole of it. The one thing most worth doing is to put
what cannot fail on the disk first.

## Findings

### 1. [resilience] [high] A step that fails inside the handler takes the report with it

**Fixed 2026-12-09.**

- **Where:** `source/engine/platform/src/Crash.cpp:703-820`, `WriteReport`; the buffer at `:224`; the read at
  `:464-480`, `ReadMapping`; the promise in `include/jettison/platform/Crash.h:23-25` and
  `docs/decisions.md:1091-1094`.
- **Now:** The head goes into the writer's 1 KiB buffer (`:724-743`) and is still there when the stack is
  walked (`:749`) and the mappings read (`:768`); the log's tail, where an assertion's text and an uncaught
  exception's message are, is written last (`:803-810`), after the symboliser. Three steps before it can fail:
  - `backtrace` walks the stack that crashed. Where a frame pointer has been written over, it reads through
    it and faults; SIGSEGV is blocked in its own handler, so the kernel ends the process there. The report is
    an empty file and stderr has nothing, and the next start names the empty file as a crash's report.
  - `ReadMapping` reads two bytes of ELF header from every readable file mapping at offset 0, a module of the
    stack or not: a font, a shared-memory file, a driver's device. One that cannot be read ends the same way.
  - The symboliser is another program. If it does not finish, SIGALRM ends the process at 30 s with the tail
    unwritten, a status that is not the crash's, and the child left running. The header and the decision
    both say the rest is written before it starts; the tail is not.
- **Better:** Write in the order of what can fail. The head, with the instruction's address from the context
  (it is frame 0, known without a walk), then `Flush`. Then the log's tail, to the file. Then the walk, the
  modules and the frames; then `fsync`; the symboliser last, as the decision has it. The ELF type is read
  when a frame first lands in a file (`FindModule`'s new-module branch, `:431-439`), not for every mapping.
  The layout in `docs/runtime.md:259-279` moves its tail up; `scripts/symbolise-crash.sh` matches lines, not
  their order. If the tail must stay last for the reader, the other way is `SA_NODEFER` and a
  `sigsetjmp` around each of the two steps, so a fault abandons the step and not the report; it is more
  code for the same result.
- **Checked:** `build/reviews/modules/platform/crash_probe.cpp` against the built library, run by
  `run_crash.sh`. A plain null write: 1,294 bytes, head, 5 frames and tail. `smash` (rbp set to 0x1000,
  then the same write) and `overrun` (24 bytes into a 16-byte local, built `-O0` without the stack
  protector): a report of 0 bytes, nothing of the handler's on stderr. `short-map` (a file mapped past its
  end, then the null write): 0 bytes, and the process ended by SIGBUS, not SIGSEGV. `hang` (a symboliser
  that sleeps): ended by SIGALRM at 30.0 s, the report with its frames and no tail, the child still running.
- **Effort:** small: `WriteReport` and `ReadMapping`, a case in `CrashTests.cpp` for each of the three,
  the layout in `docs/runtime.md`.

### 2. [bug] [medium] The named frames are grouped by module, so the stack does not read in order

- **Where:** `source/engine/platform/src/Crash.cpp:797-799` and `Symbolise`, `:549-600`.
- **Now:** The symboliser runs once a module, over all of that module's frames, and its lines carry an
  address less one and no frame number. A report the shell left on 2026-12-06 lists frames #00 to #10 as
  libc, the shell, libc, the shell; its named section reads `Destroy`, `Shutdown`, `~Application`,
  `RunRenderApplication`, `main`, `_start`, then `__pthread_kill_implementation`, `raise`,
  `abort`, `__libc_start_call_main`. The part of the report a person reads first has to be put back in
  order by matching offsets against the list above it.
- **Better:** Walk the frames in order and run the symboliser once for each run of neighbouring frames in one
  module, with a line from the handler before each (`#03 to #07:`). That report's two launches become
  four. A launch of GNU's `addr2line`, the one found on PATH, takes 2.7 s on the debug shell and 1.3 s on
  the release one; LLVM's takes 0.14 s and 0.10 s and is on the same PATH, so look for
  `llvm-addr2line` first.
- **Checked:** the report named, and `run_crash.sh plain <addr2line>`: frames #00, #01, #04 named, then #02
  and #03. The times are eight addresses to each tool over `build/clang-debug`'s and `clang-release`'s
  `render_test`. The 29 reports in the shell's state directory each took 1 to 2 s to write.
- **Effort:** small: the loop at `:797`, `Symbolise`'s arguments, `FindOnPath`'s caller at `:901`, and
  a check of the order in `CrashTests.cpp`.

### 3. [resilience] [medium] A crash directory that cannot be made leaves no handler and stops the shell

- **Where:** `source/engine/platform/src/Crash.cpp:882-889`, `InstallCrashHandler`; its contract,
  `Crash.h:52-55`; the shell, `source/engine/app/src/Application.cpp:1232-1250`.
- **Now:** Installing throws when the directory cannot be made. The shell catches the same failure for the
  state directory three lines above, saying "a read-only one is no reason to refuse to play", then installs
  with no catch, so the run ends there. Yet the handler copes with having no file: `:814-819` writes the
  head and the frames to stderr and says the report could not be written. All that the refusal buys is a
  process with no handler at all.
- **Better:** The developer's choice, since the refusal was made on purpose (the suite's last case, and the
  commit of 2026-11-29 that keeps it under the sanitiser). I would have `InstallCrashHandler` install
  whatever becomes of the directory, and log at Warning that reports will go to stderr alone; the log's tail
  then goes to stderr too, since nothing else will keep it. Manifest's server makes its directory itself
  before it installs (`source/apps/manifest/main.cpp:311`) and loses nothing. The smaller change is a catch
  in the shell, which plays on without a handler.
- **Checked:** `render_test --offscreen --user-dir <a directory of mode 555>` printed "Crash handler:
  .../state could not be made: Permission denied" and exited with status 1, before anything was drawn.
- **Effort:** small: `InstallCrashHandler`, `Crash.h`, the last case of `CrashTests.cpp`, and the
  paragraph at `docs/runtime.md:255-257`.

### 4. [simplify] [medium] `ReadProcessors` cross-examines the kernel, at four times the code of reading it

- **Where:** `source/engine/platform/src/Cores.cpp:135-298` (`Listed`, `Agree`, `Caches`, `LastLevel`,
  `ReadProcessors`); `include/jettison/platform/Cores.h:16-45`; `tests/CoresTests.cpp:28-62` and
  `:182-405`.
- **Now:** What the pool needs is a core and a last-level cache for each processor of the affinity mask. The
  code reads every cache of every processor and refuses the lot unless all of it agrees: siblings with each
  other, each level and type across the processors, a core's two threads cache by cache, a data cache with a
  unified one. These came from the four review rounds of J75, each asking what a sysfs that contradicts
  itself would do. But sysfs is the kernel's account of its own machine, and what rides on it is only where
  workers sit: a pin's target is always a processor of the mask (`OrderCores`), and a refused pin is
  tolerated (`jobs/src/WorkerPool.cpp:222`). Believing a wrong description costs speed, never correctness.
  The suite follows: 220 lines of contradictions, and a `readdir` of its own in front of the C library's
  to fail a listing part-way and to reorder it. And `Processor`, `OrderCores`, `LowestInList` and
  `ReadProcessors` are in the public header for the suite alone; jobs calls `CoresByCache`,
  `CurrentProcessor` and `PinThread`.
- **Better:** Read what is needed, and still pin nothing when it cannot be read:

  ```cpp
  for (const unsigned id : ids)
  {
  	const std::optional<unsigned> core = Lowest(base / "topology" / "thread_siblings_list", id);
  	if (!core)
  		return {};
  	unsigned cache = *core; // no cache directory: a cache of its own
  	unsigned top = 0;
  	// each index*: its level, type and shared_cpu_list, malformed returning {};
  	// a data or unified cache of a level above top becomes the cache
  	processors.push_back({id, *core, cache});
  }
  ```

  About 40 lines for 160. The suite keeps the list parser, the shared second level at any index, the absent
  cache directory, a malformed attribute, and the ordering; the interposed `readdir` goes. The four
  seams move to a private `src/CoresSeams.h`, as `jobs/src/WorkerPoolSeams.h` is, and the public header
  is three functions. The developer's decision: it takes back answers given to a review five days ago.
- **Checked:** read; `rg` for the four names over `source` and `../manifest` finds platform and its suite
  only. The pinning rules of `docs/decisions.md:1073-1085` do not rest on the cross-checks. Not rewritten:
  the count of lines is from the sketch.
- **Effort:** medium: `Cores.cpp`, `Cores.h`, about half of `CoresTests.cpp`, and `Cores.h`'s long
  comment.

### 5. [bug] [medium] After an overflow the watcher still watches a directory that has left the tree

- **Where:** `source/engine/platform/src/DirectoryWatcher.cpp:113-118`, `State::Take`; the contract,
  `DirectoryWatcher.h:13-16`.
- **Now:** On `IN_Q_OVERFLOW` the root is reported and the tree watched again, over the watches already
  held. A directory moved out while events were being lost keeps its watch and its old path, since its
  `IN_MOVED_FROM` was among the lost: what is then written in it, outside the tree, is reported as a path
  inside the tree that no longer exists. The cook does not read the watcher while it cooks
  (`tools/cook/Watch.cpp:62-83`), so a long cook is when the queue fills. No case of the suite overflows it.
- **Better:** Start again on an overflow: `inotify_rm_watch` each watch held, clear `directories`, then
  `Watch(root, changed)`, which reports everything in the tree as it already does. A case that makes 20,000
  files without waiting, then checks the root is reported, a directory made meanwhile is watched and one
  moved out meanwhile is not.
- **Checked:** `build/reviews/modules/platform/watch_probe.cpp`, with the queue at its default of 16,384:
  the root was reported with 20,003 distinct paths, a file in the directory made during the overflow was
  reported, and so was `outside.txt` in the directory moved out, as `tree/leaves/outside.txt`.
- **Effort:** small: four lines in `Take` and the case, about half a second of the suite.

### 6. [structure] [medium] A public function has no caller, and the suite tests a copy of the CPU guard

- **Where:** `UninstallCrashHandler`, `Crash.h:58-59` and `Crash.cpp:1011-1022`, with `g_previous` and
  `g_previousTerminate` (`:70-71`); `CheckCpuBaseline`, `Cpu.h:33-37` and `Cpu.cpp:74-94`.
- **Now:** Nothing calls `UninstallCrashHandler`, the suite included, so it has never run; the two globals
  are kept for it. `CheckCpuBaseline` is called by the suite alone, and is a second writing, with
  `std::string`, of the loop the guard runs (`GuardCpuBaseline`, `:35-52`). `CpuTests.cpp` checks that
  copy's message; the guard's own loop and text are run by no test, and cannot be on a machine that meets
  the baseline.
- **Better:** Delete `UninstallCrashHandler` and its two globals. Split the guard's loop into a function of
  a `CpuFeatures` and a descriptor that writes the message and says whether anything was missing; the guard
  calls it with the machine's features and stderr, the suite with made-up features and a pipe. Both
  `CheckCpuBaseline`s go, and the text a player would see is the text tested.
- **Checked:** `rg` over `source`, `docs` and `../manifest/source`: `UninstallCrashHandler` appears in
  its header and its source only; `CheckCpuBaseline` and `DetectCpuFeatures` outside platform nowhere.
- **Effort:** small: `Crash.h`, `Crash.cpp`, `Cpu.h`, `Cpu.cpp`, `CpuTests.cpp`, and the last paragraph
  of the CPU check in `docs/runtime.md:213-214`. The new function stays within the guard's rule: no inline
  function, no template.

### 7. [docs] [medium] The runtime document lists as open what is built, and leaves out the cores

- **Where:** `docs/runtime.md:476-477`, `:495`; `include/jettison/platform/Crash.h:34-35`;
  `docs/architecture.md:176-228`.
- **Now:** The limits say "another thread's stack overflow goes unreported, and reports carry no build IDs";
  both were built on 2026-11-27 (`ThreadCrashStack`, `WriteBuildId`), and the same document describes them
  at `:283-288`. The source table names four of platform's five headers, without `Cores.h`. `Crash.h`
  says nothing is installed "under the address sanitiser"; the thread sanitiser is the same
  (`Crash.cpp:48-58`). The module graph has no edge from physics to platform, which physics names
  (`physics/CMakeLists.txt:8`) for Jolt's threads' crash stacks.
- **Better:** The limits keep what J11 still holds (reports sent nowhere, no minidump); the table gains
  `Cores.h`; the header says "a sanitiser"; the graph gains `physics --> platform`.
- **Checked:** read each against the code.
- **Effort:** small: four edits, with finding 1's change to the same document.

## Looked at and sound

- **The suite** builds and passes (`ctest -R '^platform$'`, 1.62 s).
- **The handler otherwise.** The main thread's own overflow is reported (`run_crash.sh main-overflow`: head,
  61 frames and tail), which the suite checks only for another thread. A second thread's signal waits for
  the first's report, and a fault of another kind inside the handler falls to the default action. The signal
  raised again under its default leaves the status a crash would have had. The `vfork` child touches only
  its descriptors before it execs. `TakeNewCrashReports` names each report once. The 29 reports the shell
  has left on this machine are each whole; nothing prunes them, at 8 KiB each.
- **The CPU guard.** `render_test` carries `JettisonCpuGuard` and a `.preinit_array`; `Cpu.cpp`'s
  command has the five negations last and no flag that adds an instruction set, and its object has no
  instruction beyond the baseline.
- **The watcher's ordinary path.** A directory renamed within the tree gets a new watch under its new path,
  and the old one's `IN_IGNORED` finds nothing to remove; one deleted is dropped by its `IN_IGNORED`; a
  directory gone before it is reached is passed over. An overflow recovers what it should, apart from
  finding 5. The cook treats the root's own report as hidden (`IsHidden(".")`), which is harmless while the
  tree's entries come with it; that is the cook's to look at.
- **Paths** against the XDG specification's rules for empty and relative variables, and the one-component
  name. **`OrderCores`**, **`LowestInList`** and **`PinThread`** do what their comments say.
- **Core's finding 1** (a log call that throws) reaches `OnTerminate` here (`Crash.cpp:856-876`); it is
  recorded there and fixed there.
