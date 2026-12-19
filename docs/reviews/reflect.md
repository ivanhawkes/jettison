# Review: reflect

Reviewed at `f6642c96`, 2026-12-20, by Astra 6.3 at medium effort.

The registration guard now covers retained builders, and callers share the registered-type lookup.
The most useful change is to make the enum check catch an omitted value even when the author also
forgets to update the count.

## Findings

### 5. [resilience] [medium] The enum coverage check and its test can both miss a new value

**Fixed 2026-12-20.**

- **Where:** `source/engine/reflect/include/jettison/reflect/Reflect.h:243-256` (`EnumBuilder`) and
  `source/engine/reflect/src/Reflect.cpp:207-216` (`CheckEnumeratorCount`). For Manifest's `Result`,
  see `../manifest/source/game/command/include/manifest/command/Request.h:94-99`,
  `../manifest/source/game/command/src/Request.cpp:17-65` and
  `../manifest/source/game/command/tests/CommandTests.cpp:658-674`.
- **Now:** Append a result after `InService` and forget its registration. Unless the author also
  raises the literal 47, the 47 names still pass. The ledger test stops at `InService` too. Even
  with a correct count, two names for the same value count twice. A missing result first fails
  when saved, the failure that prompted this check (`docs/reviews/dry-yagni.md:20-32`).
- **Better:** For contiguous enums such as `Result`, derive the count from a trailing count
  enumerator and use it as the test bound too. Have `ExpectCount` count distinct values, keeping
  support for sparse enums. Test two different names for one value with a declared count of two.
- **Checked:** Today's 47 results include `NotForSale`. Traced the missed addition on paper through
  `EnumName` at `Reflect.cpp:310-320` and `source/engine/serialise/src/BinaryArchive.cpp:233-240`.
  The test at `source/engine/reflect/tests/ReflectTests.cpp:340-349` supplies the right count by hand.
- **Done here:** the count is of distinct values. Where Manifest's `Result` gets its count from is
  Manifest's, with its command module.
- **Effort:** medium, in Reflect and the Manifest declarations and tests that supply the counts.

### 6. [speed] [medium] Writing a sequence rebuilds the same field vector for every record

**Fixed 2026-12-20.**

- **Where:** `source/engine/reflect/src/Reflect.cpp:291-300` (`Fields`),
  `source/engine/serialise/src/BinaryArchive.cpp:114-126,243-259` (`Writer::Class` and `Value`)
  and `source/engine/serialise/src/YamlArchive.cpp:149`.
- **Now:** The binary writer works out the element shape once per sequence. Each class element then
  allocates a fresh vector for its saved fields, grows it by appending handles and discards it after
  one pass. A thousand records with saved fields require at least a thousand such allocations.
  `source/engine/script/src/ScriptHost.cpp:94` also builds the whole vector just to test emptiness.
- **Better:** Walk EnTT's `type.data()` directly for unfiltered loops. Share a filtered traversal
  for the archive and console loops that tests the attributes and visits each matching field
  in order. Keep the order and filtering assertions, collecting handles only where tests index them.
- **Checked:** Read the pinned `build/clang-debug/_deps/entt-src/src/entt/meta/meta.hpp:1302-1305`.
  It returns iterators over existing storage. Traced the allocations from source, without timing
  a save. Compare allocation counts and identical output bytes on a sequence of records.
- **Effort:** medium, across Reflect, serialise, script, UI, console and the field tests.

### 7. [structure] [medium] Reflect exports an unused dependency on core

**Fixed 2026-12-20.**

- **Where:** `source/engine/reflect/CMakeLists.txt:1-3` (`jettison_add_module`),
  `cmake/JettisonModule.cmake:63-79` and `docs/architecture.md:241`.
- **Now:** The public dependency makes even the standalone Reflect suite build and link against
  core, spdlog and yaml-cpp. Nothing in the module or its tests uses core.
- **Better:** Remove the dependency and the diagram edge. Build the suite from a clean tree and
  check SDK consumers for any that need to declare their own use of core.
- **Checked:** `rg 'jettison/core|Core::|JETTISON_' source/engine/reflect` found no uses.
  `build/clang-debug/build.ninja:20448,20482` lists all three targets for the test executable.
- **Effort:** small, in the module's CMake and the architecture diagram.

## Looked at and sound

- The clang-debug build and `ctest -j 24 -R '^reflect$'` passed through `scripts/heavy.sh`.
  All 13 cases and 95 assertions passed.
- Retained builders check closure before changing optional traits or EnTT data. The suite checks
  the original field handle and enumerator survive refusal. Colliding names fail both ways.
- `RegisteredType` recovers a name from a handle taken before registration. Both repositories
  have dropped the unused attributes. The archives and script bindings share the leaf table.
