# Review: script

Reviewed at `250788ef`, 2026-12-09, by Sol at high effort.

The C and Rust fixtures cover event delivery, fresh AI calls and save restoration well. The first change
worth making is to check that a compiled mod and the running host agree on the layouts they exchange.
The current loader accepts an old module even when it will silently read the wrong fields.

## Findings

### 1. [bug] [high] An older mod can load and silently read the wrong event fields

**Fixed 2026-12-10.** Each type's identifier, not one for the whole binding set: a game's bindings
hold every type it shows scripts, and one for all of them would refuse every mod at any new event.

- **Where:** `source/engine/script/src/ScriptHost.cpp:1140`, `Load`'s import and export checks, and
  `source/engine/script/src/ScriptHost.cpp:1328`, `Dispatch`. The generated assertions are in
  `source/engine/script/src/Bindings.cpp:616` and `:845`. The promise is in `docs/scripts.md:58`.
- **Now:** The compiler checks a generated struct against the offsets in the same binding file. A compiled
  mod keeps those offsets, while the host marshals values using its current reflection tables. Reorder two
  entity IDs in a docking event, for example, and the Wasm export still takes one pointer. The host
  accepts it and the handler can act on the wrong entity. The same gap applies to sent commands, component
  reads and task contexts. Manifest's history already tells authors to stage the bindings and modules
  together (`../manifest/docs/history/host-script-boundary.md:191`). The engine's document promises a
  compile-time refusal.
- **Better:** Generate a layout identifier with the C and Rust bindings and carry it in the module.
  Compare it at load before installing any handlers. Cover field meaning and order, nested layouts and
  enum values as well as size and alignment. Report which bindings the mod needs to rebuild against.
  Add a fixture where two versions have identical Wasm signatures and a different field order.
- **Checked:** In `build/reviews/modules/script/probe.cpp`, a Wasm handler built for the old field order
  loaded without complaint. It reported 22 from the first field of an event whose first value was 11.
- **Effort:** medium. Binding generation, the C and Rust build paths, module loading and the mod guide.
  Decide how to handle existing modules built without a layout identifier.

### 2. [bug] [medium] A nested input can leave its caller running past the watchdog deadline

**Fixed 2026-12-10.**

- **Where:** `source/engine/script/src/ScriptHost.cpp:319`, `Watchdog::Arm`, `:330`, `Disarm`,
  `:347`, `Watch`, and `:939`, `Run`. The settled stop rule is in `docs/decisions.md:387`.
- **Now:** The nested call inherits the earlier deadline, and expiry is recorded only on the innermost
  frame. When that frame returns, the outer frame can resume and finish before the next watchdog poll.
  `Run` accepts the outer result. A scripted task can therefore continue from the nested input's fallback
  value even though the task's own deadline expired. A call that races termination on return can also
  take the success path despite the watchdog having fired.
- **Better:** Keep each call's own deadline and record which active deadlines expired. Cancel the
  interpreter currently running and carry expiry back to the frame that owns the deadline before it
  resumes Wasm. Settle expiry at call completion under the same lock and let it take precedence over
  success. A native input callback still has to return before Wasm can unwind.
- **Checked:** With the suite's normal `doubled` export in both scripts, the probe used an 80 ms native
  callback under a 30 ms limit. The inner script stopped. The outer returned 14 and stayed enabled.
  The suite's watchdog case at `source/engine/script/tests/ScriptTests.cpp:227` runs a single call.
- **Effort:** medium. Watchdog state, the native input return path and a nested timeout test.

### 3. [bug] [medium] The host heap can push a script past its configured page limit

**Fixed 2026-12-10.**

- **Where:** `source/engine/script/src/ScriptHost.cpp:901`, `Instantiate`, and `:1130`, `Load`.
  The contract is in `source/engine/script/include/jettison/script/ScriptDefinition.h:91`.
- **Now:** The host checks the module's declared initial pages and passes a cap to WAMR. The pinned
  interpreter adds pages for its host heap after applying that cap. For a fixed one-page instance it
  can enlarge the page itself. The documented limit includes that heap. The suite only checks a large
  growth that would fail even with a spare page.
- **Better:** Enforce the byte ceiling after choosing the host heap placement, including the growth
  ceiling. Have WAMR keep the cap while placing the heap and return a named load error if it cannot fit.
  Test growth at the exact bound and a one-page instantiation. An input's heap-free instance can use the
  full allowance for its own memory.
- **Checked:** The existing `limits.wasm` under `memoryPages: 2` started at two pages, accepted a one-page
  growth and reported three. Read WAMR's `core/iwasm/interpreter/wasm_runtime.c:334`, `:397` and `:567`
  under `build/clang-debug/_deps/wamr-src`, and the growth test in
  `source/engine/script/tests/ScriptTests.cpp:248`.
- **Effort:** medium. WAMR's heap configuration or integration patch, instantiation tests and the guide.

### 4. [bug] [medium] A fieldless reflected value has different sizes in the host and the generated bindings

**Fixed 2026-12-10.**

- **Where:** `source/engine/script/src/Bindings.cpp:543`, `Bindings::Layout`, `:611`, `HeaderWriter::Type`,
  and `:840`, `RustWriter::Type`.
- **Now:** A marker struct, or one whose fields are all omitted, has size zero on the host. Both generators
  emit a one-byte placeholder and skip that struct's size assertion. A nested marker shifts following
  fields in C and Rust, so the generated bindings can fail to compile. An array of markers also has a
  different stride in the host and the script.
- **Better:** Give an empty layout size and alignment one, and let both generators assert it as they do
  other layouts. Test a marker nested before a scalar and a vector of markers using the generated
  bindings.
- **Checked:** The probe generated both bindings for a marker followed by a `uint32_t`. Clang and rustc
  rejected the generated assertions. The host put the scalar at offset 0 in a four-byte struct, and
  Clang laid it out at offset 4 in an eight-byte struct.
- **Effort:** small. The layout builder, both generators and the bindings tests.

### 5. [resilience] [medium] A non-finite score logs on every evaluation

**Fixed 2026-12-10.**

- **Where:** `source/engine/script/src/ScriptHost.cpp:974`, `Run`'s trap accounting, and `:1404`,
  `Input`'s non-finite result path. The ten-trap rule is in `docs/scripts.md:341`.
- **Now:** A normal scoring formula can produce NaN, for example when it divides by a candidate's zero
  volume. The host returns zero and logs an error on every evaluation. An AI that scores many candidates
  can fill the log with the same fault and pay the logging cost inside each step. Task marshalling
  failures and handlers that run out of event heap have their own unthrottled paths too.
- **Better:** Record traps through one path that sets the last reason, counts every occurrence and logs
  only the first ten. Route interpreter traps and rejected results through it. Check both the count and
  the number of log lines after more than ten calls to the existing non-finite fixture.
- **Checked:** The probe ran the suite's `not_a_number` 25 times and counted 25 error messages. The
  single-call test at `source/engine/script/tests/ScriptTests.cpp:962` passes.
- **Effort:** small. The host's outcome reporting and the script suite.

### 6. [structure] [medium] The SDK exposes the marshaller and the host's private types

**Fixed 2026-12-10.** The script record stays declared in `ScriptHost.h`, opaque: the module's
free functions name it, and a declaration exposes nothing of it.

- **Where:** `source/engine/script/CMakeLists.txt:10`, `Bindings.h` in the public headers, and
  `source/engine/script/include/jettison/script/ScriptHost.h:271`, `ScriptTypes`, `Script` and the
  private layout cache.
- **Now:** Every host caller sees the reflection layout types, the low-level byte readers and writers,
  and the generator functions, even when it only dispatches events or saves keys. Neither checkout
  uses those APIs outside the script module. The shell already generates bindings through
  `ScriptHost::WriteHeader` and `WriteRustModule`.
- **Better:** Make `Bindings.h` private and put the layout cache and script record in the existing
  `Impl`. Keep the generator entry points on the host and have the module's tests include the private
  layout header. Make script-type discovery local to the implementation.
- **Checked:** Read the shell, session and Manifest's server and journal callers. A tracked-source
  search in both checkouts found no external use of the marshaller or `ScriptTypes`.
- **Effort:** small. The module's public header, CMake source list and internal tests.

## Looked at and sound

- The `clang-debug` build, all 27 `script` cases and `script_read_kept` passed through `scripts/heavy.sh`.
- C and Rust agree on the exercised event and command layouts, including nested senders. The snapshot
  read fixture distinguishes live state from stepped state and checks permissions after a nested input.
- A handler retains state between calls. A trap remakes its instance, and a refused reload keeps the
  preceding module. The save fixture restores keys and resets instance state.
- The shell and Manifest's server run scripts beside their world. Manifest's journal saves the keys,
  and its trade scoring hook remains planned in L39. The Manifest callers were checked by reading.
