# Review: serialise

Reviewed at `f6642c96`, 2026-12-20, by Astra 6.3 at medium effort.

Both archives have strong round-trip coverage and the previous fixes hold. The first change to make
is to apply nested patch rules when a keyed merge introduces a record. A removal can currently add
the very item it asks to remove.

## Findings

### 7. [bug] [medium] A new record in a keyed YAML merge skips nested patch operations

**Fixed 2026-12-20.**

- **Where:** `source/engine/serialise/src/YamlArchive.cpp:412-419,485-501` (`Patched`, `MergeBy`).
  See `docs/files-and-mods.md:351-361` and `../manifest/source/game/content/src/Definitions.cpp:204-210`
  (`NeedDefinition`).
- **Now:** A match goes through `Patch`, but an unmatched record goes straight into the sequence.
  If a lower mod stops supplying a need, a higher mod's `!merge=needId` can now create it with
  `items: !remove [rice]` read as a list containing rice. A nested null can also fail instead of
  restoring the default. The earlier fix for a new mapping under a key works there.
- **Better:** Append the result of patching an empty mapping on a miss. On a hit, use
  `match->reset(Patch(*match, element, false))` to rebind just that handle and drop the full vector
  rebuild. Test both cases with a nested removal and a null, keeping an alias of the matched record.
- **Checked:** In `build/reviews/modules/serialise/check.cpp`, the same removal emptied an existing
  list and populated a new one. A null restored 12 on a match and threw on a miss. Read
  `build/clang-debug/_deps/yaml-cpp-src/include/yaml-cpp/node/impl.h:218-223` for handle rebinding.
- **Effort:** small, in the YAML merge and layer tests.

### 8. [bug] [medium] A patch silently drops the second edit to an existing key

**Fixed 2026-12-20.**

- **Where:** `source/engine/serialise/src/YamlArchive.cpp:349-364,539-556` (`Patch`, `Fields`).
- **Now:** For a key present below, the first pass looks up the first patch entry by text. The
  second pass skips every occurrence of that key. Two edits pasted into one mapping therefore
  take the first value without warning. The usual duplicate check sees only one field.
- **Better:** Check the patch's keys for repeats by scalar text before merging each mapping.
  Report the second key with its line, path and layer. Cover the same repeated override with
  and without the key below, including a null that would otherwise disappear during the merge.
- **Checked:** The scratch probe gave a matched record `cost: 5, cost: 6` over 9 and read back 5.
  A new record raised the duplicate error on line 3. The pinned yaml-cpp lookup returns the first
  match in `build/clang-debug/_deps/yaml-cpp-src/include/yaml-cpp/node/detail/impl.h:133-138`.
- **Effort:** small, in `Patch` and `LayerTests.cpp`.

### 9. [simplify] [medium] The migration reader builds the name table twice for every current save

**Fixed 2026-12-20.**

- **Where:** `source/engine/serialise/src/BinaryArchive.cpp:330-351,709-715,1018-1033`
  (`Reader::Open`, `BinaryReader`, `PeekVersion`, `Migrate`).
- **Now:** Peeking decodes every name into a temporary reader. The constructor discards it and
  calls `Header` on another reader, repeating the allocations and string copies. This happens even
  when listing saves by their info alone. An old save also repeats the peek inside `Migrate`.
- **Better:** Construct the borrowing reader first and call `Open` once. Keep that reader at the
  payload for a current version. For an older version, build the document from the opened reader's
  names and remaining bytes, run the chain and open the emitted bytes in the owning reader.
  Share that conversion with `Migrate`.
- **Checked:** Traced the calls from `source/engine/sim/src/SaveGame.cpp:134,158` and
  `source/engine/sim/src/SimWorld.cpp:368`. Both chains have no steps. The duplicate passes are
  visible in source. No loading time was measured.
- **Effort:** small, confined to the binary implementation and migration tests.

## Looked at and sound

- The clang-debug build and serialise suite passed through `scripts/heavy.sh` with CTest at
  `-j 24`. All 41 cases and 1,203 assertions passed.
- The layer tests cover shared anchors and new mappings under keys. The packed bool test checks
  both the binary bytes and the values read back. Both binary emitters use `WriteHeader`.
- Core supplies text and byte operations and VFS supplies the layers viewed by `LayersOf`.
  The migration machinery stays by decision even while formats change in place.
