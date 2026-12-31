---
title: 'Linux-only code for the Windows port'
description: 'What a Windows build must replace'
date: '2026-12-03'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: null
    references: null
---

The Linux-only code a Windows build must replace, kept as a list as it lands. Android, not intended now, would stand on
the same work ([J221](p6-ft-j221-android-on-high-end-phones-and-tablets.md)).

<!--more-->

## What remains

What a Windows build must replace, recorded as found (the user's, 2026-12-03), so the port near the
phase's end starts from a list ([decisions](../../../decisions.md#build-and-platform)):

- **`platform`, Linux by design:** crash handling (`Crash.cpp`: signals on an alternate stack,
  its time limit by `SIGALRM`, SIGABRT taken back from who took it, a run's mark emptied by `truncate` in a handler, `AtSuddenEnd` by SIGINT, SIGTERM and SIGHUP too, stderr written non-blocking by `fcntl` and `poll`, `backtrace`,
  `/proc/self/maps` and `/proc/self/cmdline`, the symboliser by `fork`/`execv`), the user's directories by XDG and the executable by `/proc/self/exe` (`Paths.cpp`), core pinning
  and thread names (`Cores.cpp`, `pthread`), the CPU's description (`Cpu.cpp`) and the directory watcher (inotify,
  `DirectoryWatcher.cpp`).
- **Outside `platform`:**
  - the VFS's files (`vfs/src/FileSystem.cpp`, `Pack.cpp`): POSIX `open`/`fstat` in the one
    `Detail::File` both sources read through, `O_NONBLOCK` to refuse a FIFO, and a file's identity by
    device, inode and change time in `Vfs::FileInfo` (Windows has a volume serial and file ID, and no
    inode change time);
  - `core`: atomic writes and their partial files (`File.cpp`, `getpid`, signals), the file lock
    (`FileLock.cpp`, `flock`, glibc's `program_invocation_short_name`), file descriptors and their
    writes (`Descriptor.cpp`, `close`/`write`), `Log.cpp`, and the
    assertion's debugger check by `/proc/self/status` (`Assert.cpp`; `IsDebuggerPresent` there);
  - the cook's signal handling (`source/tools/cook/main.cpp`), and the build ID its record names it
    by, read from the program's ELF notes by `dl_iterate_phdr` (`CookTree.cpp`, `CookIdentity`);
  - dav1d's build (`source/external/CMakeLists.txt`): Meson and NASM run through `ExternalProject`, the
    compiler handed over by `CC`, the library imported as `libdav1d.a` and linked with `dl` and `m`;
    Windows names it `dav1d.lib` (or `libdav1d.a` under MinGW) and needs neither library.
- **Gamepads' motors** (`app/src/PadMotors.cpp`): the kernel's force feedback on the event device (`linux/input.h`), whose path a file compiled into
  GLFW reads out of its Linux joysticks (`source/external/glfw/JoystickPath.c`, nothing on another platform, so a pad there has no path and is not
  shaken). Windows has `XInputSetState` and GameInput; that they go still when a game is killed is the kernel's doing here, and
  is to be checked there. The app suite's `Pad device` cases make their gamepad with `/dev/uinput`.
- **The way in to a running game** (`app/src/ConsoleSocket.cpp`, development builds only): a Unix socket whose mode is set by `fchmod` before
  `bind`, which only Linux carries to the file, and whose caller's user is asked by `SO_PEERCRED`. Windows has Unix sockets and neither of
  these; a named pipe with its owner's security descriptor is the like. `scripts/console.py`, `scripts/model_server.py` and `ConsoleSocketTests.cpp` go with it.
- **MIDI** (`input/src/MidiClient.cpp`, `MidiSequencer.cpp`, `MidiSender.cpp`): the kernel's sequencer by its own header, and an `eventfd`. `Midi.h` and `MidiOutput.h` above them are portable. Windows has
  WinMM and Windows MIDI Services, or libremidi over them. Sending wants a queue that sends by itself and gives back what has not gone, which Windows MIDI Services is to be looked at for. The input suite's cases that plug an instrument in make it with the sequencer, and say so and check nothing where there is none.
- **JACK** (`audio/src/JackClient.cpp`): `libjack.so.0` by `dlopen`. JACK is there for Windows too, as `libjack64.dll`, but few machines have it, so live input there wants WASAPI's own.
  The audio suite's JACK (`tests/FakeJack.cpp`) stands in by its `soname`.
- **The frame limit's sleep** (`app/src/Application.cpp`, `Tick`): portable code that relies on Linux waking
  a thread within a tenth of a millisecond or so. Windows' timer ticks every 15.6 ms unless a program asks for
  finer, which would hold a 144 a second limit to about 64: it wants a high-resolution waitable timer there.
- **Recording** (`app/src/Recorder.cpp`, `scripts/record-video.py`): `fopen` takes a path as Linux has it, a
  pipe's closing is `SIGPIPE` ignored and a write that fails, and the script gives the engine its pipe as
  `/dev/fd/<n>`. Windows wants `_wfopen` and a named pipe. The app suite's recorder cases use `pipe` and `/dev/full`.
- **A terrain's cooked collision** (`physics/src/BuiltShapes.cpp`): Jolt's own bytes, numbers of fixed width with the least
  significant byte first. Clusters cooked on Linux should read on Windows as they are, which has not been tried: cook one
  on each and compare them. A machine of the other byte order would have to cook its own, and the file does not say which it was.
- **Tests:** suites that make FIFOs, set POSIX permissions or name temporary directories by
  `getpid`; `devtools_alone`'s check by `/proc/self/maps`; the log and crash suites' unwritable
  paths under `/proc`; the render suite's refused and shortened Vulkan calls
  (`InjectedResultTests.cpp`, `PipelineCacheTests.cpp`), whose own Vulkan calls stand in front of the loader's and find it
  by `dlsym`'s `RTLD_NEXT`.
- **Tools:** the gate, captures and reference frames run in bash under Xvfb on lavapipe
  ([build and gates](../../../build-and-gates.md)).

## Why

Windows is built near the end of this phase, with no compromise for it before; each entry is kept
current as Linux-only code lands, so nothing is found late.

**Feature doc:** [build and gates](../../../build-and-gates.md).
