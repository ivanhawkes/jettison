# Review: serialise

Reviewed at `c5ac8795`, 2026-12-31, by Astra 6.3 at medium effort.

Both archives have good round-trip coverage and all three earlier fixes hold. The most useful change
is to keep list positions stable during a YAML check so one unreadable entity cannot hide faults
in the rest of a scene.

## Findings

### 10. [bug] [medium] A failed list element can stop checks on unrelated scene entities

- **Where:** `source/engine/serialise/src/YamlArchive.cpp:578-597,895-928` (`Part`, `Reader::Sequence`)
  and `source/engine/scene/src/Scene.cpp:634-655,1014-1019,1052` (`Checking`, `Validate`).
- **Now:** A check reports the original index but inserts only elements that read. After a scalar
  where an entity mapping belongs, all later entities move down one place. Scene therefore abandons
  validation for the whole document, hiding even a later entity that names itself as its parent.
  A fixed array instead loses all edits at the first unreadable element and skips the remaining ones.
- **Better:** In a check, recover at each slot. Keep the original array slot or insert a default list
  element on failure. Have Scene skip unread entities by index when checking IDs and parts, and defer
  checks that need a complete ID list. Keep ordinary loads strict.
- **Checked:** `build/reviews/modules/serialise/probe.cpp` lost the first of two list entries.
  Reading `[9, x, y]` kept the entire default array and reported only x. Traced the scene effect
  through `Scene::Check` and `Complete` in `source/engine/scene/src/Scene.cpp:2139-2146,1856-1863`.
  Extend `source/engine/scene/tests/SceneTests.cpp:381-416` with an unreadable entity before the lamp
  and require both independent faults as well as the read error.
- **Effort:** medium, in the YAML reader, scene checks and both suites.

### 11. [bug] [medium] JSON support for lists of optionals depends on unrelated registrations

- **Where:** `source/engine/serialise/include/jettison/serialise/Json.h:10-16` (`ToJson`),
  `source/engine/serialise/src/Json.cpp:29,52-57,102-114` (`JsonWriter`),
  `source/engine/serialise/src/Shape.cpp:53-58` (`ShapeOf`) and
  `source/engine/reflect/include/jettison/reflect/Reflect.h:246-249` (`TypeBuilder::Field`).
- **Now:** JSON promises null for an empty optional in a list or map. Reflect records traits only
  when the optional itself is a registered field. Removing an unrelated field can therefore turn
  a working report into an exception.
- **Better:** Discover optional traits recursively for container elements and mapped values during
  field registration. For standalone typed calls pass the traits from the template without changing
  global registration during a write. Test a distinct optional type used only in containers.
- **Checked:** The same probe passed a vector of optional integers to `ToJson`. It threw
  `UnsupportedTypeError` at index zero. Registering a separate class with an optional integer
  field made the unchanged vector print `[4, null]`.
- **Effort:** medium, in Reflect, JSON dispatch and tests.

### 12. [speed] [medium] YAML and JSON copy whole containers before writing them

- **Where:** `source/engine/serialise/src/YamlArchive.cpp:183` (`Writer::Fields`),
  `source/engine/serialise/src/Json.cpp:78` (`JsonWriter::Fields`) and
  `source/engine/serialise/src/Describe.cpp:57` (`Describer::ClassText`).
- **Now:** Each call to `field.get` copies the member, including the scene's entities and the shell's
  log lines. Nested container fields are copied again on descent. This happens even for records
  without optionals.
- **Better:** Share the const field view from `source/engine/serialise/src/BinaryArchive.cpp:126-138`
  (`Writer::Class`) in the private shape helpers. Use `Reflect::AddressOf` and `from_void` while the
  owner lives. Keep the YAML reader's editable copies separate.
- **Checked:** The probe counted 100 element copies for a vector of 100 records in each text
  writer and zero in binary. Traced `source/engine/scene/src/Scene.cpp:609,2826` and
  `source/engine/app/src/TellCommands.cpp:82-85,157`. No wall time measured.
- **Effort:** small, confined to serialise and its tests.

## Looked at and sound

- The clang-debug build at `-j 5` and serialise suite at `-j 4` passed through `scripts/heavy.sh`.
- Keyed additions now patch an empty mapping, matched records rebind their own handle and duplicate
  patch keys fail before merging. The layer tests cover all three paths.
- A current binary save opens its name table once. The migration tests cover older layouts and
  preserve the bytes after an edited record. Binary ignores YAML limits as decided.
