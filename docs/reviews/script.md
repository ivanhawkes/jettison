# Review: script

Reviewed at `f6642c96`, 2026-12-20, by Astra 6.3 at medium effort.

The earlier fixes hold for the cases they cover. The first change to make is to check every copy
of a used type's layout in a linked module. One up-to-date object can hide an older handler that
reads the wrong field and sends a command with the wrong value.

## Findings

### 7. [bug] [high] A C module built with two binding versions can silently misread an event

**Fixed 2026-12-20.**

- **Where:** `source/engine/script/src/Bindings.cpp:930-941` (`Header`),
  `source/engine/script/src/ScriptHost.cpp:938-940,1233-1244` (`ReadSections`, `ScriptHost::Load`)
  and `source/CMakeLists.txt:181-201` (`jettison_add_script`).
- **Now:** Each C file including the header contributes a layout table. If the handler and a helper
  include different copies of the bindings, any matching line wins, even alongside a conflicting
  one. That breaks the load rule in `docs/decisions.md:433-439`. Both files pass their own static
  assertions and the handler still takes one pointer.
- **Better:** Compute the expected line once per used type. Require at least one line for that name
  and reject any differing one. Allow identical repeats and keep the warning for older modules
  without a table. Test two objects in both link orders and two built against the same header.
- **Checked:** In `build/reviews/modules/script/` I linked the suite's C handler with the count
  and value offsets exchanged and a changed identifier, plus a helper with the current header.
  Both identifiers survived linking. The host loaded it and a ping with count 42 and value 1.0
  queued a total of 4607182418800017408.
- **Effort:** small, in the loader and the C fixtures.

### 8. [bug] [medium] Array sizing can refuse an event that fits in the handler heap

**Fixed 2026-12-20.**

- **Where:** `source/engine/script/src/Bindings.cpp:145-150,215-225,448-467` (`Extra`, `Writer::Value`,
  `SizeOf` and `Write`) and `source/engine/script/src/ScriptHost.cpp:1380-1392` (`Dispatch`).
- **Now:** The writer aligns the array once and packs its elements at their declared stride.
  The size calculation also adds a full alignment per element. This doubles the space charged
  for scalar arrays. The handler loses the event, and snapshot reads use the same calculation
  at `source/engine/script/src/ScriptHost.cpp:1554-1562` (`Impl::Read`).
- **Better:** Keep the single alignment allowance for the block and add only each element's
  out-of-line bytes. Skip the element walk for scalar arrays. Add a dispatch test that checks
  the sum of 9,000 ones and retain a round trip with nested strings and arrays.
- **Checked:** The probe's 80-byte ping with 9,000 32-bit integers requested 72,083 bytes and
  trapped before the call. The array starts immediately after the aligned struct and ends at
  byte 36,080. A ping carrying the same 36,000 bytes as text reached the handler and queued a pong.
- **Effort:** small, in the binding size calculation and tests.

### 9. [bug] [medium] A failed reload can mark the next good build as refused

**Fixed 2026-12-20.**

- **Where:** `source/engine/script/src/ScriptHost.cpp:1159-1160,1315-1327,1333-1338`
  (`ScriptHost::Load` and `ReloadChanged`).
- **Now:** A poll can read a partly written module. If the build finishes between that read and
  the catch block, the second lookup records the finished file as the one that failed. Every
  following poll skips it and the old behaviour stays live until another edit.
- **Better:** Carry the file information observed before the read with the reload attempt. On
  failure remember that observation alone. If the file has changed since, the next poll retries.
- **Checked:** Traced the two lookups and the skip condition. The reload case in
  `source/engine/script/tests/ScriptTests.cpp:783-850` changes the file between calls. I did
  not force the race. Test by replacing the file after the failed read but before recording the
  refusal, then poll again with no further write.
- **Effort:** small, in reload bookkeeping and its test.

## Looked at and sound

- The clang-debug build and both `script` and `script_read_kept` passed through `scripts/heavy.sh`
  with CTest at `-j 24`. The scratch builds and runs used the same wrapper.
- Both languages reject a lone stale layout. Fieldless types have a one-byte stride, and the
  marshaller is private. Nested deadlines, growth at the page cap and throttled NaN reports pass.
- Checked sender replacement through nested orders, snapshot reads and key restoration against
  the shell, host session and Manifest's server and journal callers. Manifest's scoring hook is
  planned in L39.
