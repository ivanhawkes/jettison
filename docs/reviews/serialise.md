# Review: serialise

Reviewed at `e8a0a628`, 2026-12-10, by Sol at high effort.

The binary archive now walks reflected fields in place and builds error paths only when needed. The most
valuable remaining change is to give YAML patches their own changed branches so a patch to one field
cannot silently change another field that shares its anchor.

## Findings

### 4. [bug] [high] A YAML patch silently changes unmentioned fields that share an anchor

**Fixed 2026-12-10.**

- **Where:** `source/engine/serialise/src/YamlArchive.cpp:351` (`Reader::Patch`), its replacement at
  `:377`, in-place append at `:395` and recursive merge at `:403`. Manifest registers the affected
  fields in `../manifest/source/game/content/src/Definitions.cpp:346` and loads tuning through the
  definition registry at `:564` and `:599`.
- **Now:** yaml-cpp handles for an anchor and its aliases share the same node. A patch mutates that
  node or redirects its reference, so an edit under one key also takes effect under sibling keys
  that the patch never names. Manifest's Agriculture and Irrigation item lists share `&food`
  (`../manifest/data/tuning/balance.yaml:456` and `:467`). Removing rice from Agriculture also
  removes it from Irrigation. This breaks the patch decision in `docs/decisions.md:329`.
- **Better:** Build a fresh map or sequence along each edited path, inserting the patched child into
  its new parent by key or index. Reuse untouched nodes and retain authored key and value nodes for
  error lines. Carry each layer's result into the next. Test `!append` and `!remove` against two
  paths with the same anchor and check that only the named path changes.
- **Checked:** `build/reviews/modules/serialise/recheck.cpp` loaded the two skill records from the
  cooked Manifest file and applied an Agriculture-only `!remove=itemId` patch. Both lists shrank
  from eight items to seven. A separate `!append` comparison changed both shared lists and only one
  of two independent lists. Read yaml-cpp's `Node::AssignNode` in `node/impl.h:256`.
- **Effort:** medium, in the merge and layer tests, with a Manifest tuning fixture to pin the effect.

### 5. [bug] [medium] A mapping introduced by a patch skips the rules for its nested keys

**Fixed 2026-12-10.**

- **Where:** `source/engine/serialise/src/YamlArchive.cpp:400` (`Reader::Patch`). The layer rules
  are in `source/engine/serialise/include/jettison/serialise/Archive.h:127` and
  `docs/files-and-mods.md:344`. `source/engine/scene/src/Scene.cpp:927` uses them for scenes.
- **Now:** A mapping is walked only when a mapping already exists below it. When a mod supplies an
  optional record for the first time, its mapping is installed whole. A nested null then reaches
  the field reader and can fail instead of leaving the default. A nested `!remove` under a new map
  can even add the listed entries, since the sequence reader ignores its tag. The same patch uses
  the documented rules when its parent mapping already exists.
- **Better:** Merge a mapping recursively over an empty mapping when no mapping lies below it.
  Apply null and sequence operations at the same point in either case. Test a nested null over
  both a present and an absent parent and a nested removal with no sequence below it.
- **Checked:** `recheck.cpp` applies `fees: {docking: ~, trade: 30}` over both kinds of base. The
  first reads the default docking fee and the second fails at `fees.docking`. A `!remove [food]`
  under a new `supplies` map reads back as a one-item list.
- **Effort:** small in `Patch` and `LayerTests.cpp`, or part of the merge change in finding 4.

### 6. [bug] [medium] The binary reader refuses the non-empty `std::vector<bool>` values its writer produces

**Fixed 2026-12-10.**

- **Where:** `source/engine/serialise/src/BinaryArchive.cpp:244` (`Writer::Value`) and `:548`
  (`Reader::Value`). `source/engine/serialise/include/jettison/serialise/Archive.h:83` lists bool
  sequences among the field types.
- **Now:** The new sequence reader inserts a default element and expects to decode into a reference
  to it. `std::vector<bool>` packs bits, so the iterator offers a proxy instead of a mutable bool
  reference. A non-empty vector still writes successfully, then the reader throws on its first
  element. The YAML reader still round-trips the same type.
- **Better:** Decode each bool into a plain value before inserting it for the proxy container. Keep
  the in-place path for containers with addressable elements. Test a non-empty vector containing
  both values and pin its existing bytes.
- **Checked:** `recheck.cpp` wrote and read `{true, false, true}` with the debug libraries. Binary
  failed at `flags[0]` and YAML passed. The same probe linked against serialise at `4a13ecb2`
  passed both reads.
- **Effort:** small, in the binary sequence reader and the container round-trip test.

### 2. [simplify] [medium] The binary layout has two writers and the public header gives the wrong order

**Fixed 2026-12-10.** One emitter (`WriteHeader`) and core's little-endian store came with the DRY
audit (H4); the public header now gives the layout in its order.

- **Where:** `source/engine/serialise/src/BinaryArchive.cpp:76` (`Writer::Finish`), `:325`
  (`Reader::Open`), `:813` (`PutUnsigned`) and `:965` (`BinaryDocument::Emit`). The account is at
  `source/engine/serialise/include/jettison/serialise/Archive.h:173`.
- **Now:** The normal writer and migration emitter each write the complete layout. The file has
  three little-endian byte loops, including `Writer::Store` at `:119`. The tests keep both emitters
  in step. The header puts the format version and root name before the table. The actual archive
  puts the table after the magic and revision, then the root's table index and the version. An
  inspector written from the header would read the table count as the version.
- **Better:** Let each caller choose the table and root index, then call one emitter for the layout.
  Share its little-endian store with the payload writer and its length patches. Document the byte
  order and retain the parse and emit equality test.
- **Checked:** Read both emitters against `Reader::Open`. The suite passes the migration equivalence
  and byte-for-byte re-emission checks at `source/engine/serialise/tests/MigrationTests.cpp:142`
  and `:226`.
- **Effort:** small, in `BinaryArchive.cpp` and its public layout comment.

### 3. [structure] [medium] The archive's public dependencies include unused `core` and `vfs` edges

**No longer holds 2026-12-10:** both edges carry uses now: `LayersOf` in `Archive.h` takes a
`Vfs::PatchedFile`, and the archives use `core/Bytes.h` and `core/Text.h`.

- **Where:** `source/engine/serialise/CMakeLists.txt:2`, `cmake/JettisonModule.cmake:64` and
  `docs/architecture.md:219`.
- **Now:** The module takes text and bytes from its callers. Its source, public headers and tests
  use neither module. The public link to `vfs` reaches consumers like `net`, whose only archive
  dependency is for wire framing (`source/engine/net/CMakeLists.txt:7` and `src/Wire.cpp:9`).
  `core` is already public through `reflect`.
- **Better:** Keep `reflect` as the sole engine dependency and remove the `serialise` to `vfs` edge
  from the architecture graph. Keep file access at callers, which can link `vfs` themselves.
- **Checked:** Relinked and ran all 36 module tests against serialise, reflect, yaml-cpp and doctest.
  Read the callers' include and target dependencies in both trees. A CMake build of both trees
  with the edges removed would verify the consumer graph.
- **Effort:** small, in the module's CMake list and the graph.

## Looked at and sound

- The locked `clang-debug` build and serialise suite passed. The suite ran 36 cases and 1,180 assertions.
- The previous performance finding is fixed for addressable fields and elements. The writer keeps the
  table in first-use order, map keys still sort by text, and both archives now format paths on demand.
  The round trips cover nested records, optional fields and the exact bits of signed zero.
- The migration suite checks the chain before running any step and verifies that a failed record edit
  leaves the document intact. Production format changes still follow the decision to defer migration
  steps until player testing.
