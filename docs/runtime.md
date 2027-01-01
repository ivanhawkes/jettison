# Runtime: core and platform

The rest of the engine stands on four small modules. `core` is the common vocabulary: logging,
assertions, layered configuration, hashes, string IDs, typed handles and the engine's version.
`platform` is the contact with the operating system: where user files live, the start-up CPU check,
the crash handler, the directory watcher and the cores' order for pinning threads. `jobs` holds the one worker thread that reads and decodes files, and the worker pool ([threading](architecture.md#threading)). `profile`
says what a slow frame waited for, and puts Tracy behind macros that cost nothing when profiling is compiled out. They are the bottom of
the [module graph](architecture.md#module-dependencies) and know nothing of the simulation, the
renderer or a game.

## Concepts

| Term | What it is |
| --- | --- |
| Severity | How serious a log message is: `Trace`, `Debug`, `Info`, `Warning`, `Error`, `Fatal`. |
| Category | The name a log message is filed under (`"render"`, `"sim"`), for a sink to filter on. |
| Sink | Where log messages go: stderr, a file, or a callback such as the console's log view. |
| Log tail | The last 64 KiB of log lines, kept in memory for a crash report. |
| Config layer | One source of settings: defaults, the user's file, or the command line. A higher layer overrides a lower one. |
| `StringId` | A 64-bit hash of a name, compared as an integer. Part of the save format. |
| `Handle` | An index into an owner's table and the slot's generation, so a stale handle is detected. |
| User directories | The three XDG directories for saves, settings and logs. |
| CPU baseline | x86-64 with AVX2, BMI1, LZCNT, POPCNT and F16C. A machine below it is refused at start-up. |
| Crash report | A text file written on a fatal signal, or as the program ends itself: the signal, why, the stack, the build and the log tail. |
| I/O worker | One thread that runs file reads and decodes, and hands their results back on the main thread. |
| Zone | A named span on the profiler's timeline. |
| Frame event | What something a frame may wait for took, by its kind and its name, kept for that frame in every build. |

The durable file writes and the directory lock are also in `core` (`core/File.h`,
`core/FileLock.h`); [persistence](persistence.md#durable-writes) describes them.

## How it works

### Start-up

Two things in start-up are this layer's. The CPU check runs before any instruction the machine
might lack, and the crash handler is in place before the rest of the engine starts, so a crash
during start-up is reported too. The flowchart shows the order in the [shell](glossary.md#shell);
the rest is in [the app shell's start-up](app-shell.md#start-up).

```mermaid
flowchart TD
    A["Dynamic loader runs .preinit_array"] --> B{"CPU meets the baseline?"}
    B -- no --> X["Message to stderr, exit status 1"]
    B -- yes --> C["Static initialisers, then main"]
    C --> D["InitUser: resolve the user directories (XDG, or --user-dir)"]
    D --> E["InstallCrashHandler into state/crashes"]
    E --> H["The rest of start-up: settings, resources, scene, renderer, UI, audio"]
```

### Logging

Engine code logs through `Core::Log` (`core/Log.h`), never through spdlog directly, so the
categories and sinks are the engine's own: spdlog writes the stderr and file sinks, and `Log.cpp`
decides which messages reach them.

A call names a severity, a category and a `std::format` string:

- **The format is checked at compile time.** A runtime string is logged as `Log(severity, category,
  "{}", text)`.
- **Disabled messages cost almost nothing.** Arguments are formatted only when the severity is at or
  above its category's minimum (`IsLogEnabled`). One below every minimum costs one atomic load; past
  that the category is looked up under the lock.
- **The caller's location is captured** with the format string, so the file sink can name it.
- **A category is not copied.** Its name must outlive the call, so a module declares one constant,
  in a private header when several of its files log (render's `src/RenderLog.h`):
  `inline constexpr Core::Category kRender{"render"};`.

Each message goes to the log tail, then to every sink, then to every callback, all under one lock.
None of them can throw into the code that logged: a file that cannot be written, on a full disk say, is
dropped and the rest are told once, and a callback that throws is passed over. A flush is the same,
whether `FlushLogging`'s, the last at `ShutdownLogging` or the old file's as `InitLogging` replaces
it: the file goes, the replacement takes over all the same, and the failure is said once.
Each line is given to the kernel as it is written (one system call, as stderr's is), so a process that
is killed leaves its whole log. A power cut or a frozen machine costs what the kernel had not yet put on the disk, which
may be the last half minute. The stderr line has the time of
day, the severity in colour, the category and the message; the file line adds the date and the
source location.

`InitLogging(minimum, file)` installs the sinks: stderr always, and the file when one is given
(truncated). Before it is called, and after `ShutdownLogging`, messages at `Info` and above go to
stderr, because a report that goes nowhere is lost. Every function in `Log.h` is thread-safe.

A category may have a minimum of its own, over the general one: `SetLogLevel`, `ResetLogLevel`.
`ParseLogLevels` reads them as text, `info, resource=debug, render=trace`, with the severities'
names as a line has them (`trace`, `debug`, `info`, `warning`, `error`, `fatal`). `ShutdownLogging`
drops them; `InitLogging` leaves them.

A callback (`AddLogCallback`) sees each `LogRecord` on the thread that logged it, with the lock
held, so it must not log and should return quickly. The console (`console`) registers one for its log
view ([the console](ui.md#the-console)).

The shell calls `InitLogging` when it resolves the user directories (`Application::InitUser`), with
`Info` as the general minimum and `jettison.log` in the `state` directory (`app/src/RunLog.h`):
`~/.local/state/<game>/jettison.log`, or `<directory>/state/jettison.log` under `--user-dir`. The next start
[keeps it](#the-last-five-crashes): with the crash if the run crashed, else as `jettison.previous.log` until the start after. A file that cannot be opened costs a warning on stderr, not
the run. It then reads the settings' `log.level`, that text, before anything loads; a bad one is a
warning, and the default stands. The console's [`log`](app-shell.md#the-console) changes the levels for
the run. The failure report, the usage line and teardown stay on `std::cerr` ([coding
standards](coding-standards.md#errors)). A tool given arguments it does not take reports its usage line
and exits with `Core::kUsageExitCode`, 2.

The log tail is a 64 KiB ring of lines in the file's format, filled whether or not there is a file.
A crash handler reads it without the log's lock: `WriteLogTail` calls only `write(2)`. Each byte of
the ring is an atomic, and a writer publishes how far it is about to write before it writes and how far
it wrote after, so a reader copies what was written, drops what a writer reached as it copied, and
writes the whole lines left: lines from before it began, never one logged after. The ring is
constant-initialised apart from the sinks, so a signal before the first line reads it empty.

### Assertions

`core/Assert.h` has three macros. Their conditions must have no side effects, because a release
build does not evaluate `JETTISON_ASSERT`'s.

| Macro | Checked | On failure |
| --- | --- | --- |
| `JETTISON_ASSERT(condition)` | Debug builds only | Logs at `Fatal`, flushes, stops in an attached debugger, aborts |
| `JETTISON_VERIFY(condition)` | Every build | The same |
| `JETTISON_NOT_IMPLEMENTED()` | Every build | Throws `Core::NotImplementedError` (a `std::logic_error`) |

A failed check names the expression, the function, the file and the line, through the log, so it
reaches the file, the console and the crash report's tail (or `fprintf` to stderr if the log cannot
take it). An attached debugger (`TracerPid` in `/proc/self/status`) stops at the failure with
`SIGTRAP` rather than inside `abort`; the abort then reaches the crash handler as `SIGABRT`.

`JETTISON_NOT_IMPLEMENTED` throws instead of aborting, so a test can prove a stub fails loudly by
catching it. Assertions are for defects only; errors a caller can recover from are in the [coding
standards](coding-standards.md#errors).

### Configuration

`Core::Config` (`core/Config.h`) holds the player's settings, one map of values. What overrides a
setting (a flag) and what stands in for a missing one (a default) is the caller's, at the read: the
shell takes a flag over the setting over its default.

Keys are dotted paths (`render.vsync`, `audio.music`), each segment a level of a YAML map in a
file. Values are stored as text and read as the type asked for (`GetString`, `GetNumber`, or
`GetBool`: `true` or `false` only). A value that does not read as that type is nothing, with a
warning, so a bad edit to the user's file falls back to the caller's default.

The rules keep the map writable as YAML:

- A key is dotted segments of letters, digits and underscores. Anything else throws
  `std::invalid_argument`.
- The map cannot hold both `render` and `render.vsync`: a key cannot be a value and a map.
- `Load` treats a missing file as nothing to load. A malformed file throws naming the path and
  leaves the values as they were.
- `Save` writes the map through `Core::WriteFileDurably`.

`Config` is not thread-safe; it is read and written on the main thread. It does not know where the
file lives: the shell keeps it in `<config>/settings.yaml`
([settings apart from saves](persistence.md#settings-apart-from-saves)).

### Bytes

`core/Bytes.h` holds what every format reads and writes bytes with: `AsText` and `AsBytes`, views of
bytes as text and of text as bytes, and `LoadLittleEndian`, `StoreLittleEndian`,
`AppendLittleEndian` and `LoadBigEndian` for unsigned numbers of up to 8 bytes, and `kKibibyte` and
`kMebibyte` for sizes. They do not check
bounds: each format's checking function has done so, and names its file when it refuses.

### Sorted lookups

`core/Sorted.h` holds `FindSorted(range, key, projection)`: the element of a sorted contiguous range
whose projection equals the key, or null, for the vectors the engine keeps sorted in place of a map
(snapshots, pack indexes, placements, the renderer's level histories). A site that needs an insertion
position or the start of a scan calls `std::ranges::lower_bound` itself.

### Text

`core/Text.h` holds the text functions every module shares. `ParseNumber<T>` reads a number from the
whole text, refusing empty text, a value out of the type's range and a float that is not finite;
`FormatShortest` writes the shortest text that reads back the same, the form the YAML files store;
`ParseSwitch` reads a setting from true, on or 1 and false, off or 0. A caller with other spellings
(YAML's `+` and `.inf`) handles them first. Beside them are `Trim`, `ToLowerAscii` and
`ContainsIgnoringCase` (ASCII letters only, whatever the locale), `Join`, `JsonQuote` and
`Utf8SequenceLength`.

### Hashes, string IDs and handles

`Core::Fnv1a64` (`core/Hash.h`) is 64-bit FNV-1a: a few lines that run the same at compile time
and at run time, over short names, where a faster hash would not show. It hashes text or bytes, the
same value for the same bytes, and a seed carries a hash on over bytes that come in parts.
`HashCombine` folds one hash into another for a composite key; order matters. Both are pinned by
recorded values in `core/tests/HashTests.cpp` and never change in place, because saves and caches
depend on them.

`Core::StringId` (`core/StringId.h`) is a name hashed with `Fnv1a64`, compared as an integer. In
development builds (no `NDEBUG`), every ID made at run time records its text in a
thread-safe table. `Text()` then names it in a message, and two different strings with the same hash
stop the program at the second. Release builds keep no table, and `Text()` says `<unknown>`.

`Core::Handle<Tag>` (`core/Handle.h`) is a 32-bit index and a 32-bit generation. The owner bumps a
slot's generation when the slot is reused, so a handle to the old occupant no longer matches and the
owner reports it stale. The tag type makes handles to different things different types; null is
generation 0. Caches key on handles, not addresses, because a reload can reuse an address ([coding
standards](coding-standards.md#ownership-and-lifetime)). The resource manager's
`Resource::ResourceHandle<T>` is this type ([resources](files-and-mods.md#resources)).

### The engine's version

`Core::EngineVersion()` (`core/Version.h`) returns the project version from `CMakeLists.txt`. A save
records it for a report, though whether a save reads is decided by its
[format version](glossary.md#format-version). A [package](glossary.md#package)'s `engine`
requirement is checked against it ([packages](files-and-mods.md#packages-and-modyaml)), and the
crash report's build line includes it.

### User directories

`Platform::ResolvePaths(applicationName)` (`platform/Paths.h`) returns where the engine reads and
writes outside its asset tree. It follows the XDG base directory specification (0.8):

| Field | Variable | Default | Meant for |
| --- | --- | --- | --- |
| `userData` | `XDG_DATA_HOME` | `~/.local/share/<name>` | Saves, the user's mods |
| `config` | `XDG_CONFIG_HOME` | `~/.config/<name>` | Settings, keybindings, the mod list |
| `state` | `XDG_STATE_HOME` | `~/.local/state/<name>` | Logs, console history, crash reports, where the dev tools' windows are (`dev-tools.ini`; a run offscreen or by `--smoke-test` keeps none) |
| `cache` | `XDG_CACHE_HOME` | `~/.cache/<name>` | What is made again where it is gone: the [pipelines](rendering.md#pipelines-made-off-the-frame) the driver made |

A variable that is empty or relative is ignored, as the specification says; `HOME` is needed only
then, and resolving throws without it. The name must be one path component. `ResolvePath(Directory,
name)` resolves one directory alone. Resolving touches nothing on disk: a writer creates its
directory when it first writes. The tests pass an environment of their own (`platform/src/Environment.h`), so they
do not depend on the machine's. `ExecutablePath()` reads `/proc/self/exe`.

The shell resolves the paths for the name its game gives
([the user's directories](app-shell.md#the-users-directories)), `jettison` with none. With `--user-dir <directory>` it uses `data`,
`config`, `state` and `cache` under that directory instead, which keeps a run's settings, saves
and mods apart, as the smoke test's fresh temporary directory does.

### The CPU check

Jolt adds its AVX2 flags publicly, and physics links it privately, so they reach only physics's and
Jolt's own units (`source/external/CMakeLists.txt`). That is enough to fault: an inline function or
template compiled there may be the copy the linker keeps for every unit, and on an older machine
the first AVX2 instruction is an illegal-instruction fault, wherever it falls. Instead, the player
is told what is missing.

So the check is not a call. Every executable that links `platform` runs a guard from
`.preinit_array`, which the dynamic loader calls before any static initialiser. On a machine below
the baseline, the guard writes the missing features to stderr with `write(2)` and exits with status
1. Three things make it safe:

- `platform/src/Cpu.cpp` is compiled with `-mno-avx -mno-bmi -mno-lzcnt -mno-popcnt -mno-f16c` after
  every other flag, so neither Jolt's `-mavx2` nor `-march=native` reaches it.
- The guard calls no inline function or template, whose linked copy could come from an AVX2-compiled
  unit.
- `platform` links with `--require-defined=JettisonCpuGuard`, so an executable that links it carries
  the guard or fails to link.

The tests run the guard's own detection and check, `DetectCpuFeatures` and `MeetsCpuBaseline`
(`platform/src/CpuBaseline.h`), the check on features they choose, reading what it writes from a pipe. AVX2 counts only when the operating system saves the AVX register state.

### Crash reports

A player's machine may have no debugger, so a crash writes its own report.
`Platform::InstallCrashHandler` (`platform/Crash.h`) writes a report on SIGSEGV, SIGBUS, SIGFPE,
SIGILL or SIGABRT, the last covering a failed assertion and `std::terminate`. Its terminate handler
first logs the uncaught exception at `Fatal`, so the log tail says what it was.

**An end the program chooses does not wait for a signal.** `Platform::ReportAndAbort(why)` writes the report by a call
of its own, with why at its head, and then aborts. A lost graphics device ends so (`check_vk_result`), its report naming the call
and where it was made, the `VkResult`, the card, its driver and the driver's own account of the fault, and so does an uncaught exception.
It is needed because NVIDIA's shader compiler takes SIGABRT for a handler that does nothing, at the first program it
compiles in a process ([faults of others](faults-of-others.md#drivers-and-tools-gone-round)): an abort then ends the process with no report. The aborts that
do come by the signal, an assertion's or a library's, are reported since the shell takes it back (`Platform::KeepAbortSignal`), each frame
and after each pipeline. PulseAudio's library takes SIGBUS, for its shared memory, and aborts for any other, which is then reported as an abort.

A crash can happen anywhere, inside `malloc` or with the log's lock held, so until the frames are on
the disk the handler calls only what a signal handler may: system calls into buffers made at
installation, glibc's `backtrace` with its unwinder loaded at installation, and `/proc/self/maps`
for each frame's module, since `dladdr` takes the loader's lock. The flowchart shows the handler
from signal to exit.

```mermaid
flowchart TD
    S["Fatal signal"] --> R{"First thread to report?"}
    R -- "no, another thread" --> W["Wait; the report ends the process"]
    R -- yes --> T["Arm SIGALRM for 30 s, to raise the signal; ignore SIGPIPE"]
    T --> A["Call what asked to be, by AtSuddenEnd"]
    A --> H["Write the head: signal and cause, thread, time, build, command line"]
    H --> L["Append the log tail"]
    L --> F["Frames from backtrace, as module+offset from /proc/self/maps; fsync"]
    F --> Q{"Symboliser found at installation?"}
    Q -- yes --> N["Per run of frames in one module, in order: vfork and exec addr2line; append them under their frame numbers"]
    Q -- no --> E
    N --> E["Copy the head and frames from the finished file to stderr, giving up on a stderr that takes nothing for a second"]
    E --> D["Restore the default action and raise the signal again"]
```

Each step has a reason:

- **What the program leaves outside itself is seen to before the report**, which may take seconds: `Platform::AtSuddenEnd` has up to four functions called, once each, such as the one that lets go of the
  notes that sound on an instrument ([MIDI output](ui.md#midi-output)). They do only what a signal handler may. SIGINT, SIGTERM and SIGHUP call them too, where nobody else has taken those, and then end the program as they would have.
- **What cannot fail is written first.** Walking a stack that has been written over can fault inside the
  handler, which ends the process there, with the head and the log's tail already in the file.
- **The symboliser runs last, in a child.** `vfork` and `exec` run none of the fork handlers that
  would take malloc's locks. The report is already on the disk if the child hangs, and SIGALRM ends
  the process after 30 seconds, its handler raising the signal being reported, so the process still
  ends of that signal.
- **The signal is raised again** under its default action, so the process ends with the status and
  core dump it would have had without a handler.
- **The handler runs on a stack of its own** (`sigaltstack`, 128 KiB), so the main thread's stack
  overflowing is reported too.
- **The report's head and frames go to stderr as well**, with the line `The crash report is <path>`,
  copied from the file once it is finished, so a stderr that blocks or whose reader has gone cannot cut
  the file short. Stderr is written without blocking, and a stderr that takes nothing for a second
  (a full pipe whose reader is not reading) is given up on, so it cannot hold the handler until the
  time limit; SIGPIPE is ignored, so a lost reader fails the copy rather than ending the process
  under another signal. The tail goes only to the file. With no file, the report goes to stderr alone,
  on the same terms. So it does from the write that fails when the disk is full: stderr is given what the
  file took, and the rest straight after.

The report is `crash-<UTC time>-<process id>.txt` in the directory given, which installing the
handler makes if it is missing, through `Core::CreateDirectoriesDurably`, and refuses with
`std::runtime_error` if it cannot; the shell gives `<state>/crashes`, and when that cannot be made plays
on with no handler, warning `No crash reports` once the log is open. No GPU pass is named: a lost device no longer gives its
timestamps. Its layout, from `WriteReport` in `platform/src/Crash.cpp`:

```text
Fatal signal SIGSEGV (11), an address that is not mapped, at 0x0
<why, where the program ended itself>
Thread <tid> '<name>', the main thread, of process <pid>
Time <UTC time>
Build <CrashOptions::build>
Command <command line>
Instruction <address>

The log's tail:
<the last 64 KiB of the log>

Frames, as module+offset:
  #00 <address>  <module>+<offset>
  ...

Modules:
  <module> build-id <hex>
  ...

Frames, named by <symboliser>:
  #00 to #01:
<address>: <function> at <file>:<line>
  ...
```

A machine without `addr2line`, such as a player's, writes only modules and offsets, which
`scripts/symbolise-crash.sh <report> [build directory]` names later against the build that wrote
the report, finding each module's debug file by the GNU build ID the report lists for it
(`<directory>/.build-id/<2 digits>/<rest>.debug`, the layout a stripped release's kept debug files
have), else by its name. Every binary the engine links carries a SHA-1 build ID
(`--build-id=sha1`). The handler runs on a stack of its own on the thread that installs it and on
each thread holding a `Platform::ThreadCrashStack`, as the I/O worker and the scripts' watchdog do,
so any of those overflowing its stack is reported. Under the address or thread sanitiser nothing is installed and `InstallCrashHandler` returns
false, since the sanitiser's report names more, after it has made its directory, so a bad one is
refused there as in any build. Tracy's crash handler is compiled out
(`TRACY_NO_CRASH_HANDLER`), so there is only one. The console's `crash fault | assert |
exception` command crashes the shell each way, to see a report.

### The last five crashes

A crash is kept whole: its report and, beside it under the same name, its run's whole log, `crash-<UTC time>-<process id>.txt` and `.log`. All of
it is done at the next start, never in the signal handler:

- **A run marks that it is on.** `Platform::RunLog` locks `jettison.running` beside the log, which names the process, and empties it as the run ends as
  asked: its window closed, `quit`, SIGINT, SIGTERM or SIGHUP. A mark that still names a process which is gone is a crash's, whether a handler saw it or not:
  `kill -9`, a power cut, a machine that froze. So is that of a run an error took out of its frame loop. An error in start-up is no crash, nor is a line of `--run` that fails.
- **Its log goes to `crashes/`,** beside the report that process wrote. With no report the log is kept alone, named by when it was found; its last line says when the run ended.
- **The newest five stay** (`Platform::kKeptCrashes`), those of before the last start removed oldest first. One that the player has not been told of is never removed, so there are
  more than five for one start where more than five came at once.
- **Runs at once have a log each,** `jettison.log`, `jettison-2.log` and so on, by the first mark that is free.
- **A state directory that cannot be written, or a full disk,** costs a warning, `No log file`, and what was there stays as it was.

### Watching a directory

`Platform::DirectoryWatcher` (`platform/DirectoryWatcher.h`, which documents the contract) reports
the files and directories that change under a directory, new directories watched as they appear. A
caller waits on it with a timeout and gets the changed paths, so it can look at a stop flag between
waits; it needs no thread of its own. On Linux it is inotify, a watch a directory; a link below the
root is not followed, so nothing outside the tree is watched. Its queue overflowing costs the events
lost: the root is reported, and the tree watched again from a fresh queue, so a directory moved out
unseen is no longer watched; the root itself moved or deleted is an error naming it. The cook's watch
is its user ([the cook](dense-geometry-and-ray-tracing.md#the-cook)); the resource manager's hot
reload still polls the file system's stamps, since a pack or a mod's directory is not a tree to watch.

### The I/O worker

Reading and decoding a model or a texture can take longer than a frame, so `Jobs::IoWorker`
(`jobs/IoWorker.h`) runs that work on one thread. Each item is a pair: the work, run on the worker,
and a completion, run later on the main thread, so engine state is touched only there.

```mermaid
sequenceDiagram
    participant Main as Main thread
    participant Worker as I/O worker
    Main->>Worker: Enqueue(work, completion)
    Worker->>Worker: run work (read, decode)
    Worker-->>Main: completion queued
    Note over Main: next frame, resource.update
    Main->>Main: Drain() runs completions in order
```

- **Order.** Work runs one item at a time, in the order enqueued, and completions in the same
  order. `Enqueue` is safe from any thread, a completion included.
- **Failure.** Work that throws does not take the worker down. Its completion is skipped, and
  `Drain` rethrows the exception on the main thread after the completions before it. Work should
  still catch what it expects, as the resource manager does for a load.
- **Shutdown.** The destructor finishes the item in progress and drops the rest, with no
  completions. Call `WaitIdle` and `Drain` first to finish everything.

The shell makes one worker in `InitResources` and gives it to `Resource::ResourceManager`, whose
`Update` drains it once a frame ([resources](files-and-mods.md#resources)). The engine's threads are
listed in [architecture](architecture.md#threading). Loops a frame runs item by item are shared out
to `Jobs::WorkerPool`, the second type beside this one, which the shell also makes and gives to the
scene's update and the renderer.

### Slow frames

A frame that takes too long says why, with no profiler and in any build. In the console, or by `--run`:

```text
log frames debug
slow_frame 20
```

The first shows the lines, in the category `frames` ([logging](#logging)); the second sets the limit in milliseconds, for the run. It is
50 unless set: three refreshes of a 60 Hz monitor, which is seen as a hitch, while a device that draws 30 frames a second all the time
says nothing. A line, whole:

```text
a frame of 2,340 ms at 60.99 s: pipelines 2,326 ms (mesh_rays 2,128, unlit 198), textures 6 ms (3), other 8 ms
```

- **When** is in the run's own seconds, those `--run @60.99s` takes.
- **The kinds** come longest first. The frame's four longest names are said, where each took a twentieth of it or more; the rest of a kind is
  a count. One name that comes several times, a system over several steps, is one.
- **An event's time is its own,** less what the events inside it took. A texture placed as a resource is finished is the texture's time,
  so the kinds add up to no more than the frame.
- **Other** is what no event covers, with any kind that took less than a thousandth of the frame, or than 0.1 ms.
- **Beside it, on other threads,** is what ended there while the frame ran. It did not hold the frame up, and may be longer than it.
- **The frame** is from after the frame limit's wait to the end of its last system. Between two frames nothing is timed.

| Kind | What it is round | Named by |
| --- | --- | --- |
| `pipelines` | A pipeline made, on [its own threads](rendering.md#pipelines-made-off-the-frame), so beside the frame; on the frame's, its SPIR-V read, and any wait for one | The program, `/meshlets` if it draws those, and its variants' bits: `mesh_rays/meshlets/0x5`, with `read` for the first; `waited for` |
| `textures` | A texture's levels placed on the device | The texture and its size |
| `models` | A model's buffers placed, its finer levels' and its meshlets' | The model |
| `ray structures` | The structures rays are traced against, and opacity micromaps, built for models. A deformed draw's are built by the frame's own commands | The first of them, and how many more |
| `sky light` | The sky's light baked again | |
| `device waits` | The frame before and an image to draw to, both [before the input](rendering.md#the-wait-before-the-input); the present, the device idle, a window with no size | Which |
| `swapchain` | The swapchain and its targets made again | |
| `resources` | A resource finished on the main thread, or a look for changed files | Its path |
| `load waits` | A run by a fixed step waiting for all it loads | |
| `scenes`, `groups`, `documents` | One loaded, or read again. A cluster's group is read on the scene's reader, so beside the frame, and made on the frame's thread | Its path |
| `saves`, `commands`, `screenshots` | A game saved or loaded, a console line of `--run`, a picture written | The name, the line, the file |
| `systems` | A system the [scheduler](simulation.md#the-scheduler) runs, the frame's or a world's, less all of the above | The system |
| `loads` | A file read and decoded, on the I/O worker | Its path |

A wait for a copy or a build that is submitted by itself counts to what asked for it, a texture or a model, not to the device. The benchmark
says its three slowest frames by the same text, whether or not the log shows them ([benchmark](build-and-gates.md#benchmark)).

Code opens one round whatever a frame may stall in, to the end of the block (`profile/FrameEvents.h`). It is Tracy's zone too where the
client is compiled in, so a place needs only the one:

```cpp
const Profile::ScopedEvent event{"documents", path};
```

The kind is a literal, and the name outlives the event. Any thread may, and which one it is tells whose time it was.

An event costs some 60 ns, two reads of the clock at 23 ns each among them (a release build on a Ryzen 9 3900X, 2026-12-28), and copies its name
into room kept from the frames before. The ground sample's quiet frame has some 30, nearly all of them systems: 2 us of the frame, shown or not.

### Profiling

Code calls Tracy's own macros, which `profile/Profile.h` brings in:

| Macro | What it records |
| --- | --- |
| `ZoneScopedN(name)` | A named zone, from here to the end of the block |
| `ZoneScoped` | A zone named after the enclosing function |
| `FrameMark` | The end of a frame |
| `JETTISON_PROFILE_PLOT(name, value)` | A value plotted against time; integers plot as `int64_t` |

The plot is the one macro of ours: it settles which of Tracy's three plot overloads an integer takes,
and, compiled out, keeps a value only a plot reads from being an unused variable.

Names are string literals, since Tracy keeps the pointer and identifies a zone by it; a name that is
not one is a [frame event](#slow-frames)'s, whose zone Tracy copies it for each time. The CMake
option `JETTISON_PROFILE` (off by default) compiles the client in. Off, the macros expand to nothing.
On, the client listens on localhost only, and on demand: a zone records nothing until a profiler
connects. The client's threads run all the same, and sample the process where the system allows it, so
a baseline timing is taken with the option off.
`Profile::IsEnabled()` says which.

Tracy is a public dependency of `profile`, so its `TRACY_ENABLE` definition travels with the target
and every unit agrees on it. Jolt's zones reach Tracy through its external-profile hooks
(`physics/src/JoltProfile.cpp`). GPU zones, one per declared pass, are the renderer's
(`render/src/vulkan/GpuProfiler.h`, [measuring the frame](rendering.md#measuring-the-frame)). The
client's version must match the profiler's; building a profiling tree and capturing a run are in
[profiling](build-and-gates.md#profiling).

## Using it

### Logging and asserting

A module declares its category once and logs through it. From
`source/engine/app/src/Application.cpp`, the console's `crash assert`:

```cpp
constexpr Core::Category kShell{"shell"};
// ...
Core::Log(Core::Severity::Warning, kShell, "Crashing: an assertion that fails");
JETTISON_VERIFY(how == "a defect");
```

A debug-only check of a caller's contract, from `source/engine/time/src/Clock.cpp`:

```cpp
JETTISON_ASSERT(fixedStep > 0.0);
```

From `source/engine/core/tests/LogTests.cpp`: below the minimum, a message is dropped before its
arguments are formatted.

```cpp
InitLogging(Severity::Warning);
int formatted = 0;
Log(Severity::Info, kTestLog, "{}", CountsFormats{&formatted});
Log(Severity::Warning, kTestLog, "kept {}", CountsFormats{&formatted});
CHECK(formatted == 1);
ShutdownLogging();
```

### Reading settings

From `source/engine/core/tests/ConfigTests.cpp`: a nested YAML file reads as dotted keys.

```cpp
const auto path = scratch.Write(
    "settings.yaml",
    "render:\n  fullscreen: false\n  window:\n    width: 1280\naudio:\n  music: 0.25\n");
Config config;
config.Load(path);
CHECK(config.GetBool("render.fullscreen") == false);
CHECK(config.GetNumber("render.window.width") == 1280.0);
```

### Resolving user directories

From `source/engine/platform/tests/PathsTests.cpp`, with the environment passed in:

```cpp
const Paths paths = ResolvePaths("jettison", Environment({{"HOME", "/home/pilot"}}));
CHECK(paths.userData == "/home/pilot/.local/share/jettison");
CHECK(paths.config == "/home/pilot/.config/jettison");
CHECK(paths.state == "/home/pilot/.local/state/jettison");
CHECK(paths.cache == "/home/pilot/.cache/jettison");
```

### Installing the crash handler

The shell, in `Application::InitUser` (`source/engine/app/src/Application.cpp`), right after it
resolves the user directories:

```cpp
Platform::InstallCrashHandler(
    {m_userPaths.state / "crashes",
     std::format("{}, engine {}", m_windowTitle, Core::EngineVersion()),
     {},     // the symboliser: addr2line found on PATH
     true}); // name the frames
```

A program built on the engine without the shell calls it the same way, from the main thread, before
it starts other threads.

On its next start the shell names each crash since the start before, once, as a warning in the log, by its report or, where it has none, its
log: `Platform::TakeNewCrashReports` returns those newer than the one a `seen` file beside them names, marks the newest seen, and removes the
oldest [past five](#the-last-five-crashes).

### Work on the I/O worker

From `source/engine/jobs/tests/JobsTests.cpp`: a failing item skips its completion, and `Drain`
rethrows on the main thread.

```cpp
IoWorker worker;
std::vector<std::string> finished;
worker.Enqueue([] {}, [&] { finished.emplace_back("before"); });
worker.Enqueue(
    [] { throw std::runtime_error{"disk on fire"}; }, [&] { finished.emplace_back("failed"); });
worker.Enqueue([] {}, [&] { finished.emplace_back("after"); });
worker.WaitIdle();

CHECK_THROWS_WITH_AS(worker.Drain(), "disk on fire", std::runtime_error);
CHECK(finished == std::vector<std::string>{"before"});
worker.Drain(); // the worker survived; the next drain carries on
CHECK(finished == std::vector<std::string>{"before", "after"});
```

### Profiling a system

`Ecs::Scheduler::Run` opens a [frame event](#slow-frames), and so a zone, for each system it runs, named by the system, so a system
needs no zone of its own; one inside it names a part of its work (`render.collect`). The shell's
simulation system, in `source/engine/app/src/Application.cpp`, plots the steps a frame ran:

```cpp
[this](entt::registry &, double deltaTime)
{
	const int steps = m_simStepper->Advance(deltaTime);
	JETTISON_PROFILE_PLOT("sim.steps", steps);
}
```

`Application::Tick` opens with `ZoneScoped` and ends with `FrameMark`.

## Limits and open work

- A thread with no `Platform::ThreadCrashStack`, one the engine did not start, goes unreported if its
  stack overflows. Reports carry each module's build ID and the frames of the thread that crashed,
  and are sent nowhere and have no minidump: [J11](kanban/01-to-do/runtime-and-platform/p3-ft-j11-crash-reports-sent-and-minidumps.md).
- The shell fills only the user configuration layer. Defaults live in the code that reads each key;
  the console's variables are the `console` module's ([console variables](ui.md#console-variables)).
- `StringId` is used little so far; most of the engine still keys on strings.
- Paths, the CPU check, the crash handler and the directory watcher are Linux and x86-64 only, as
  the engine is.

## Decisions

The settled choices are in [decisions](decisions.md#runtime-core-and-platform); the AVX2 baseline
is under [build and platform](decisions.md#build-and-platform). The modules' history is in
[history](history.md).

## Source

| Module | Key headers | Tests |
| --- | --- | --- |
| `core` | `source/engine/core/include/jettison/core/Log.h`, `Assert.h`, `Config.h`, `Hash.h`, `StringId.h`, `Handle.h`, `Version.h`, `Descriptor.h` (and `File.h`, `FileLock.h`: [persistence](persistence.md)) | `source/engine/core/tests` |
| `platform` | `source/engine/platform/include/jettison/platform/Paths.h`, `Cpu.h`, `Crash.h`, `DirectoryWatcher.h` | `source/engine/platform/tests` |
| `jobs` | `source/engine/jobs/include/jettison/jobs/IoWorker.h`, `WorkerPool.h` | `source/engine/jobs/tests` |
| `profile` | `source/engine/profile/include/jettison/profile/FrameEvents.h`, `Profile.h` | `source/engine/profile/tests` |

`core` links spdlog and yaml-cpp privately; `platform`, `jobs` and `profile` depend on `core`, and
`jobs` on `platform`, `math` and `profile` too. The
build settings are in each module's `CMakeLists.txt` (the CPU guard's flags in
`source/engine/platform/CMakeLists.txt`) and Tracy's in `source/external/CMakeLists.txt`.
`scripts/symbolise-crash.sh` names a report's frames after the fact.
