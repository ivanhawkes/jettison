# Review: vfs

Reviewed at `f6642c96`, 2026-12-20, by Astra 6.3 at medium effort.

The earlier fixes are in place, including the separation of pack refresh from readers. The first
change I would make is to give each pack writer its own temporary file. The current cleanup can
delete a path the writer never created.

## Findings

### 7. [bug] [medium] A pack writer can truncate or remove another writer's work

**Fixed 2026-12-20.**

- **Where:** `source/engine/vfs/src/Pack.cpp:730-751,809-818` (`WritePack`, `Discard`).
- **Now:** Every build of the same output truncates the same `.partial`. Two overlapping builds can
  write the same inode even after one renames it into place. A reader can then see a published pack
  change underneath it. Even a failed open runs the guard that removes whatever was at that path.
- **Better:** Share core's unique name and exclusive creation with the packer. Arm cleanup only
  after creation succeeds. Keep the packer's streaming writes, header rewrite and signing on its
  own temporary file, then rename it. Check directory creation before opening the file.
- **Checked:** With an existing empty directory at `out.pack.partial`, the built `jettison_pack`
  reported a write failure and deleted the directory. Traced the two writers on paper. Core already
  handles ownership in `source/engine/core/src/File.cpp:89-93,276-301` (`UniquePartial`, `WriteDurably`).
- **Effort:** medium, in core, the pack writer and tests for failed opens and concurrent publication.

### 8. [resilience] [medium] A failed lookup can silently omit content or select a lower mount

**Fixed 2026-12-20.**

- **Where:** `source/engine/vfs/src/FileSystem.cpp:56-61,86-107,231-240` (`DirectorySource::Find`,
  `List`, `File::Open`) and `source/engine/vfs/src/Pack.cpp:699-718` (`WritePack`).
- **Now:** A failed stat counts as absence even for a permission or I/O error. With an unsearchable
  mod directory, `Find` can select the base file while `Read` throws. A texture then reads the base
  directly through `ReadRangeInMount` in `source/engine/render/src/vulkan/MaterialCache.cpp:95-101`.
  Both directory walks also skip entries they cannot inspect, so a release can lack files without
  even a warning in the packer's summary.
- **Better:** Treat missing paths, dangling links and non-files as misses. Report other failures with
  the path and cause. Share the walk between listing and packing, letting the packer collect invalid
  names. Catch lookup failures inside the resource load and at each hot reload check so a failed
  poll keeps the last good resource.
- **Checked:** Packed a tree containing a link to a file under a directory without search permission.
  The tool succeeded with two files and no warning. Restoring permission gave three. The permission
  case in `source/engine/vfs/tests/VfsTests.cpp:106-122` checks only reads. Traced the stamp calls in
  `source/engine/resource/src/ResourceManager.cpp:211-212,612-623` outside the load's error handler.
- **Effort:** medium, including callers of `Find` and tests for failed lookup and enumeration.

### 9. [bug] [medium] Repacking inside the source tree bundles the previous release

**Fixed 2026-12-20.**

- **Where:** `source/engine/vfs/src/Pack.cpp:696-714,762-765` (`WritePack`).
- **Now:** A mod author running `jettison_pack . ships.pack` a second time ships the previous pack
  as an asset. Each rebuild carries the history of earlier releases and can retain removed content.
- **Better:** Refuse an output inside a selected input tree before the first write, naming the output
  and suggesting a sibling path. Resolve directory aliases and check explicitly selected files too.
  Keep allowing outputs beside selected subdirectories under an otherwise shared root.
- **Checked:** Ran the built packer three times with the same two source files and output
  `src/self.pack`. The outputs were 110, 226 and 332 bytes. The second and third listed three files.
- **Effort:** small, in `WritePack`, its tests and the packer instructions.

### 10. [simplify] [medium] Reading a patched file loads every layer it will discard

**Fixed 2026-12-20.**

- **Where:** `source/engine/vfs/src/FileSystem.cpp:473-483,505-535` (`ReadLayers`, `ReadPatched`).
- **Now:** Two complete reads of the stack collect all whole files and all patches. A sort then
  puts them in mount order and drops everything below the winning whole file. An unreadable lower
  file can therefore prevent a complete replacement from loading. Every hidden compressed layer
  also costs a full decode.
- **Better:** Walk mounts from the top, collecting each patch before trying its whole file. Stop
  reading bytes at the first whole file and reverse the collected layers. Use metadata alone below
  that mount to set `replaced`, counting a lower patch too. Keep the orphan patch error.
- **Checked:** Traced the ore case in `source/engine/vfs/tests/VfsTests.cpp:361-385`. It checks the
  returned layers alone. Check the `BytesRead` difference against the mod's bytes and repeat with
  a base file that can be listed but cannot be opened.
- **Effort:** small, confined to VFS and its layering tests.

## Looked at and sound

- The clang-debug build and VFS suite passed through `scripts/heavy.sh` with CTest at `-j 24` (0.82 s).
- Host now lists and reads individual mounts. Manifest's validation passes the mounted file system
  to package discovery. File systems are move-only and keep their byte counter across a move.
- Loose and packed reads share the descriptor and positional read code. The suite exercises ranges
  across replacements, simultaneous readers, signer changes and a failed refresh followed by recovery.
- KTX 2 files are stored by default. The texture loader reads a compressed texture whole once.
  Whole-pack signature checks and the lack of a separate checksum for stored entries are documented.
