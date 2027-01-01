# Review: vfs

Reviewed at `c5ac8795`, 2026-12-31, by Astra 6.3 at medium effort.

Range reads now check the file they actually read, and the tests cover replacement well. The first
priority is to stop the packer shipping the author's private signing key with the mod it signs.

## Findings

### 11. [bug] [high] A signed pack can include its own private signing key

**Fixed 2026-12-31.**

- **Where:** `source/tools/pack/main.cpp:128,145` (`main`) and
  `source/engine/vfs/src/Pack.cpp:681-723,765-767` (`WritePack`).
- **Now:** The tool reads the seed and passes only the key pair to VFS. If the author keeps the
  key in the mod directory, the packer includes it like any other file. Anyone receiving that
  release can sign updates under the key players have pinned. The warning in `docs/guide.md:153`
  is the only safeguard.
- **Better:** Carry the signing file's path from the tool to the packer's selection check. Refuse
  publication if a selected file is equivalent to the key, including through a link, or the output
  would replace it. Name the path and tell the author to move the key outside the content tree.
- **Checked:** Generated a disposable key with the built tool under a directory containing one note.
  Signing that directory to a sibling pack reported two files. A byte search confirmed the complete
  seed text in the pack. Add a tool test for this case and a selected subtree excluding the key.
- **Effort:** medium, in the packer, `PackOptions` and tool tests.

### 12. [resilience] [medium] A temporary open failure can leave a rebuilt pack stale indefinitely

- **Where:** `source/engine/vfs/src/Pack.cpp:137-152,490-531` (`Signature`, `ReopeningPackSource::Refresh`).
- **Now:** A failed stat returns silently even on an I/O error. When stat succeeds but opening a
  replacement fails, every later poll skips that file by its stamp. Restoring read permission
  leaves the stamp unchanged, so the old assets stay in use until another rebuild or restart.
- **Better:** Keep the old pack. Distinguish a rejected layout or signer from an I/O failure.
  Cache the former by stamp, retry the latter on the next poll and suppress repeated warnings
  separately. Keep a missing path quiet.
- **Checked:** Removing and restoring read permission on a scratch pack changed only the inode
  change time among the relevant fields. Traced the skip at line 499. Add a non-root test that
  replaces the pack with an unreadable one, refreshes, restores access and refreshes again.
- **Effort:** medium, in pack opening, refresh and its tests.

### 9. [bug] [medium] The first pack can still be written inside its input tree

- **Where:** `source/engine/vfs/src/Pack.cpp:704-723` (`WritePack`) and
  `source/engine/core/src/File.cpp:400-404` (`IsWithin`).
- **Now:** The previous fix stops a rebuild including the previous release. On this toolchain,
  weakly canonicalising a new relative output with no existing prefix can still give a relative
  path. The absolute input root then fails the containment comparison. The first build leaves
  a pack among the assets and the same command fails next time.
- **Better:** Make the output absolute before weakly canonicalising its parent, then append the
  filename that rename will install. Test the tool from inside its source directory with both a
  bare output name and a new subdirectory. Neither should create anything.
- **Checked:** Ran the built `jettison_pack . self.pack` twice in scratch. It wrote 66 bytes, then
  refused the second run. `new/out.pack` also succeeded on first use. An absolute output inside
  the same directory was refused. `source/engine/vfs/tests/PackTests.cpp:325-350` uses scratch paths.
- **Effort:** small, in the output check and packer tests.

### 13. [yagni] [medium] Only tests still use the range read without file identity

- **Where:** `source/engine/vfs/src/FileSystem.cpp:84-88,167-171,506-515` (`ReadRangeInMount`),
  `source/engine/vfs/src/Source.h:32-34` and `source/engine/vfs/src/Pack.cpp:236-266,468-472` (`ReadRange`).
- **Now:** A second public range API and virtual dispatch path let a caller look up one version
  and read another. The resource example still teaches that sequence. Production readers already
  pass the file identity, including textures and audio.
- **Better:** Keep `ReadRangeOf` with `Find` or `FindInMount`. Move the range boundary and byte-count
  assertions to that API. Keep the pack's range slicing private and remove the unused forwarding
  methods. Update the file guide and loader example.
- **Checked:** `rg -n ReadRangeInMount source ../manifest/source` finds calls only in the two VFS
  suites and `source/engine/resource/tests/ResourceTests.cpp:1042`. Neither open queue asks for it.
  Read `source/engine/render/src/vulkan/MaterialCache.cpp:127` and
  `source/engine/audio/src/AudioSystem.cpp:333` for the production pattern.
- **Effort:** medium, across VFS, resource tests and documentation.

## Looked at and sound

- Exclusive temporary creation precedes cleanup. Concurrent writers leave a complete pack.
- Loose lookup and enumeration report inaccessible entries. A replacement definition reads no
  hidden layers. Manifest's name filter uses the shared patch reader.
- Readers retain the open pack across a rename. A refresh with a different signer keeps the old pack.
- The clang-debug build at `-j 5` and VFS suite at `-j 4` passed through `scripts/heavy.sh`.
  All twelve repeat runs passed too.
