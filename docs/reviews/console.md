# Review: console

Reviewed at `f6642c96`, 2026-12-20, by Astra 6.3 at medium effort.

The text console stands on its own in the CPU engine, and log capture and error reporting hold up.
The first change I would make is to split a recalled line before growing the history that owns it.

## Findings

### 1. [bug] [medium] Replaying an earlier history entry can invalidate the line being parsed

**Fixed 2026-12-20.**

- **Where:** `source/engine/console/include/jettison/console/Console.h:105-109` (`History`) and
  `source/engine/console/src/Console.cpp:325-339` (`Execute`).
- **Now:** After `help` and `vars`, a caller can run `console.Execute(console.History().front())`.
  If appending the repeat grows the vector beyond its capacity, the old strings are destroyed.
  For a short word stored inside its string, `SplitLine` then reads a dangling view. The echo
  and history can both say `help` even though dispatch read different bytes.
- **Better:** Call `SplitLine` before appending to history. Keep the error check after the append
  so an unfinished quote can still be recalled and corrected. Use only the owned words thereafter.
- **Checked:** Traced the view through vector reallocation. ImGui uses a separate buffer at
  `source/engine/ui/imgui/src/Views.cpp:196`. To exercise the direct API under ASan, fill history
  to capacity with alternating short commands, replay an older distinct entry and check its output.
  I did not run ASan.
- **Effort:** small, in `Execute` and its tests.

### 2. [bug] [medium] Dispatch discards changes to a command's own state

**Fixed 2026-12-20.**

- **Where:** `source/engine/console/src/Console.cpp:238-244,297-301,341-348` (`RegisterCommand`,
  `Clear` and `Execute`) and `source/engine/console/include/jettison/console/Console.h:159` (`m_commands`).
- **Now:** Every invocation runs a fresh copy of the stored function. A mutable lambda that captures
  a counter by value and prints its incremented value prints 1 on every call. Manifest also pays
  to copy the captured help string and nested handler on each invocation.
- **Better:** Call `command->second.run(*this, arguments)` inside the existing try block. Inserting
  into the map preserves references, and `Clear` empties only the lines. Test a counter command
  that registers another command on its first call and prints 2 on its second.
- **Checked:** Traced the copy through `../manifest/source/tools/console/ManifestConsole.cpp:582-593`.
  The test at `source/engine/console/tests/ConsoleTests.cpp:100-117` captures by reference, so its
  writes survive a copy. The counter example was traced by inspection.
- **Effort:** small, confined to dispatch and its test.

### 3. [bug] [medium] Tab loses the candidate list after completing an indented command

**Fixed 2026-12-20.**

- **Where:** `source/engine/console/src/Console.cpp:431-456` (`CompleteLine` and `Tab`) and
  `../manifest/source/tools/tui/ManifestTui.cpp:196-208` (`ManifestTui::Run`).
- **Now:** With the suite's variables, Tab extends `  ren` to `  render.`. The next Tab looks up
  the whole line including the spaces, finds nothing and prints nothing. Both paths also scan
  the names twice when the common prefix cannot grow.
- **Better:** Find the first word and its matches once, using the same spaces and tabs as
  `SplitLine`. Preserve indentation only in the returned line. Use those matches for listing too.
  Keep empty-line listing and skip arguments. When Manifest takes the change, use `Tab` there
  and keep the printed candidates in its session log.
- **Checked:** Traced both presses through ImGui at `source/engine/ui/imgui/src/Views.cpp:102-107`
  and the terminal's own fallback. Repeat the check at `source/engine/console/tests/ConsoleTests.cpp:229-231`
  with leading spaces and assert the same six names appear.
- **Effort:** small in console and its tests. The terminal change follows Manifest's engine pin.

### 4. [tests] [medium] The whole-object refusal test would pass with partial bindings

**Fixed 2026-12-20.**

- **Where:** `source/engine/console/tests/ConsoleTests.cpp:40-43,62-63,177-198` (`Unbindable`) and
  `source/engine/console/src/Console.cpp:254-267` (`BindReference`).
- **Now:** The only field is unsupported. The duplicate-name case also fails on its first field.
  Both tests would pass if the loop installed each valid field immediately, leaving references
  to an object the caller could discard after the exception.
- **Better:** Register a valid integer before the vector. After refusal, check that the integer
  cannot be read and register a command under its full name to prove the name is free.
- **Checked:** Read the two passes and the fixture. The current implementation stages every field
  before insertion, as promised in `docs/ui.md` under “The console”.
- **Effort:** small, tests only.

## Looked at and sound

- The clang-debug build and console suite passed through `scripts/heavy.sh` with CTest at `-j 24`.
  All 7 cases and 75 assertions passed.
- Core serialises callback removal with delivery. The console takes its line lock inside the log
  lock during capture and releases it before callers work with the copied lines.
- The shell can still detect a refused command after output eviction or clearing. Numeric overflow
  leaves the bound field alone, and the shell's theme outlives the references the console keeps.
