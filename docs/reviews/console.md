# Review: console

Reviewed at `c5ac8795`, 2026-12-31, by Astra 6.3 at medium effort.

All four earlier fixes are in place. The priority is to take the start of a reply from the actual
command echo, as a worker logging at the same time can put the echo in the reply.

## Findings

### 5. [bug] [medium] A worker logging before the echo can put the command in its own reply

- **Where:** `source/engine/console/src/Console.cpp:250-256,302-314,366-383` (`CaptureLog`, `Add`,
  `Ask` and `Execute`) and `source/engine/app/src/Application.cpp:2576-2580` (`ServeLines`).
- **Now:** `Ask` reads the next line number under the lock, releases it and skips one line.
  If a worker logs before `Execute` adds the echo, the skipped line is the worker's. The socket
  sends the echo as part of the answer. Even a command with no output can appear to have printed.
- **Better:** Return the next line number from `Add` while still holding the lock. Share a private
  function between `Execute` and `Ask` that adds the echo, saves that number, dispatches the line
  and returns the saved number. Start `LinesFrom` there. Release the lock before dispatch, as a
  command can itself log or print.
- **Checked:** In `build/reviews/modules/console/probe.cpp` a worker called `Core::Log` while the
  main thread asked for `vars` with no bindings. In one run 200 of 10,000 replies included
  `> vars`. The test at `source/engine/console/tests/ConsoleTests.cpp:336-359` has no log capture.
  A concurrent regression test can allow any number of log lines and reject every input line.
- **Effort:** small, in console and its tests. The socket interface stays the same.

### 6. [dry] [medium] Manifest repeats the console's line editing and loses the draft

- **Where:** `source/engine/console/src/Console.cpp:25-29,493-516` (`OnlyWord`, `Tab` and `Recall`)
  and `../manifest/source/tools/tui/ManifestTui.cpp:196-211,225-245` (`ManifestTui::Run`).
- **Now:** After Up then Down the terminal replaces a partly typed command with an empty string.
  It also tries to reconstruct what Tab printed. With a space after `s`, Tab sees the start of
  the arguments and prints nothing. The terminal trims the space and writes seven candidates
  to the session log.
- **Better:** Use a `HistoryWalk` and `Recall`, resetting the walk on submission. Have `Tab` return
  the completed line and the optional listing it printed, so the terminal can append that exact
  text. ImGui needs only the line. Test the draft round trip and both `s` and `s ` in Manifest.
- **Checked:** Traced both paths against `source/engine/ui/imgui/src/Views.cpp:113-125,211-213`,
  `source/engine/core/src/Text.cpp:41-46` and the seven matches in
  `../manifest/source/tools/console/tests/ManifestConsoleTests.cpp:64-65`. No terminal run.
- **Effort:** medium, across console, ImGui, Manifest's engine pin, terminal and tests.

### 7. [yagni] [medium] Only tests use the public splitter and the second completion path

- **Where:** `source/engine/console/include/jettison/console/Console.h:129-135,182-183` and
  `source/engine/console/src/Console.cpp:163-203,486-503` (`SplitLine`, `CompleteLine` and `Tab`).
- **Now:** The header exposes the parser for a single internal caller. Both front ends use `Tab`,
  but the tests for unique matches, common prefixes and arguments also exercise a separate
  implementation of the steps that choose the word and extend it.
- **Better:** Keep `SplitLine` private to the translation unit. Pass the quoted, escaped and empty
  arguments through the existing `say` fixture and check what its handler receives. Move the
  completion cases to `Tab` and remove `CompleteLine`.
- **Checked:** `rg -n '\b(SplitLine|CompleteLine)\b' source ../manifest/source` found only `Execute`
  and tests calling either function. The tests are at
  `source/engine/console/tests/ConsoleTests.cpp:90-99,259-263` and
  `../manifest/source/tools/console/tests/ManifestConsoleTests.cpp:66-67`. Neither open queue
  calls for a separate parser or completion API.
- **Effort:** small, in console and both suites when Manifest updates its engine pin.

## Looked at and sound

- The clang-debug build at `-j 5` and console suite at `-j 4` passed through `scripts/heavy.sh`.
  All 11 cases and 104 assertions passed.
- Dispatch splits recalled text before history grows and runs the stored handler in place.
  Indented completion keeps its candidates. Refusing a later field leaves the earlier name free.
- Clearing or evicting lines preserves the error count and last refusal for `--run`. Numbered reads
  retain their position across a clear. Core serialises callback removal with log delivery.
