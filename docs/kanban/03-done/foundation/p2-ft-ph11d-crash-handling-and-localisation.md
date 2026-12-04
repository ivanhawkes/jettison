---
title: 'Crash handling and localisation'
description: 'Phase 11d'
date: '2026-11-13'
author: Ivan Hawkes
params:
    completionDate: '2026-11-13'
    due: null
    dependencies: null
    references:
        - p2-ep-ph11-scripting-and-shipping
---

Phase 11d, crash handling and localisation.

<!--more-->

## Work

Done 2026-11-13. Catalogue entry 30. A crash report on a fatal signal (`platform/Crash.h`,
`Platform::InstallCrashHandler`): SIGSEGV, SIGBUS, SIGFPE, SIGILL and SIGABRT, which a failed
assertion and `std::terminate` end in, write `crash-<UTC time>-<process id>.txt` into the state
directory's `crashes/`, with the signal and its cause and address, the thread, the build and its
command line, the frames as module and offset, the same frames named by `addr2line` in a child
process (`vfork` and `exec`, after the rest is on the disk), and the log's tail; the head and the
frames to stderr, then the signal raised again under its default action. Async-signal-safe until the
symboliser: buffers made at installation, glibc's `backtrace` primed there, modules from
`/proc/self/maps`, a stack of its own on the main thread, and SIGALRM after 30 s
([decided](../../../decisions.md)). A `std::terminate` handler logs the uncaught exception at Fatal;
nothing installed under the address sanitiser; Tracy's own handler compiled out. The log's tail in
core (`Core::LogTail`, `WriteLogTail`), its last 64 KiB as the file has its lines, read without the
log's lock. `scripts/symbolise-crash.sh` names a report's frames written where there was no
symboliser. The shell installs it as its user directories are resolved; the console's `crash fault |
assert | exception`. String tables (`ui/StringTable.h`): YAML under `strings/<language>/`, nested
keys joined by dots, a language read over its primary language and that over English, the base,
which has every key; the same file in several mounts merged key by key, so a mod changes the strings
it names or adds a language; std::format's positional arguments and plural forms by the CLDR's rules
for whole numbers (`Format`, `Plural`); a translation that names an argument or a data expression
its base text does not refused as it is read; a key no table has reads as itself and is counted with
the UI's problems; numbers grouped by the table's separator (`Number`, and the documents'
`thousands`). Documents name keys as `[[market.buy]]`, replaced as RmlUi reads their text
(`TranslateString`), before its markup and data expressions; `UiSystem::SetLanguage` reads open
documents again, each keeping its handle. The language is the player's setting (`ui.language`), not
the environment's ([decided](../../../decisions.md)); the console's `language [tag]`. The market and
saves screens, the market's status, the goods' names and crates and the trade's answers come from
the sample's tables, in English and German ([crashes](../../../runtime.md#crash-reports),
[localisation](../../../ui.md#string-tables)).

## Exit criterion

Met: in the shell on Xvfb, the console's `crash fault` ended the run with SIGSEGV (status 139) and
wrote its report in the run's `state/crashes/`, its frames named from `Crash`'s write through
`Console::Execute`, `Application::RunFrameLoop` and `RunRenderApplication` to `main` with their
files and lines, and the log's tail ending in the console's warning; `crash assert` and `crash
exception` ended it with SIGABRT, the assertion and the uncaught exception at Fatal in their tails.
In the platform suite, the same three in a child each: the signal and its cause, the thread, the
build, the frames in the suite's executable and named (`WriteThroughNull`, `Core::AssertionFailed`),
the tail with the line logged before the crash, stderr with the head and the frames and not the
tail; and a directory that cannot be made refused. In the core suite, the tail past its size
beginning at a whole line, and written to a descriptor the same. In the ui suite, tables read,
merged across mounts and refused (a key in two files, a file not a table, a brace that is neither, a
language that is not one, a base with none), a regional language over its primary over the base,
arguments reordered, plural forms in English, Russian, Polish, Czech, French and Japanese, four
kinds of translation refused with the base standing, and a document's keys read in English then
German, its handle and showing kept and its data expression inside a translation bound. In the app
suite, the market screen built in English and German from the sample's tables. The packed smoke test
reads 51 strings and no key is missing. A tenth reference frame, `market-de`, the orbit scene with
the market screen in German, captured twice with no pixel differing, every other reference
unchanged.
