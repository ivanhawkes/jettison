# Review: vfs

Reviewed at `a8256ae1`, 2026-12-08, by Fable at high effort.

The module is in good order: paths, a pack's index, ranges and signatures are checked where its documents say,
and the one wrong answer I found is a loose file that cannot be reached being read as absent (finding 2).
What is left is shape. The one thing most worth doing is to let a mounted source be asked about on its own,
so that `host` stops mounting every source again, and checking a signed pack's signature again, each time it
has a question of one.

## Findings

### 1. [structure] [medium] One mount cannot be listed, so `host` mounts each source again to ask about it

**No longer holds 2026-12-10:** `65938176` gave vfs `EnumerateInMount` and `ReadInMount`, and `host` describes a package, its world and its digest from the mount it is given, mounting a candidate alone once.

- **Where:** `source/engine/vfs/include/jettison/vfs/FileSystem.h:125-140`: the calls in one mount are
  `FindInMount`, `ReadInMount` and `ReadRangeInMount`, with no `Enumerate`. The callers that go round it:
  `host/src/Package.cpp:70-71` (`DescribePackage`) and `:101-102` (`HoldsWorld`),
  `host/src/WorldContent.cpp:26-27` and `:39`, `host/src/Session.cpp:69` and `:182-188`.
- **Now:** A question of one package (its `mod.yaml`, whether it holds world content, its world's digest) is
  asked by mounting its source in a file system of its own, `alone`, even where the caller holds the file
  system it is mounted in: `DescribeWorldContent(const Vfs::FileSystem &files)` uses only `files.Mounts()`.
  Each such mount opens the pack, reads and checks its index, and for a signed pack reads every byte to check
  the signature. A client's session opens each pack twice and a server's four times; the shell's
  `MountAssets` twice before that (`app/src/Mounts.cpp:129`, `:258`); `DescribeWorldContent` twice
  after, for a pack that holds world content. Manifest's client does all three
  (`apps/client/ClientGame.cpp:152`), so it opens such a pack six times and checks a signed one six times,
  where `docs/files-and-mods.md:275-278` says twice. `ReadInMount`, the call written for a file of one
  mount, has no caller outside the module's tests.
- **Better:** Add the missing call over `Source::List`, which is one source's already:
  `std::vector<std::string> EnumerateInMount(std::size_t mount, std::string_view virtualDirectory) const`.
  `host` then asks the file system it is given: `DescribePackage(files, mount)` reads
  `files.ReadInMount(mount, "mod.yaml")`, and `HoldsWorld(files, mount)` and the world's digest list with
  `EnumerateInMount`. The overloads that take a path mount it alone and call those with mount 0, for the
  shell's check before it mounts and for the packer. Manifest's client then opens a pack three times, not six.
  Going further is the developer's choice: a session could take the shell's open sources in place of their
  paths, which `m_sources` being shared already allows (`FileSystem.h:200`, "a file system copied reads the
  same open packs"), and a pack would be opened once.
- **Checked:** `strace -e trace=openat` on host's test "a server pack holds a package's description and
  world": `server.pack` is opened six times, two by the test and four by its one server session
  (`build/reviews/modules/vfs/strace-host.txt`). The shell's and `DescribeWorldContent`'s opens are read
  from the code. `build/reviews/modules/vfs/refresh_probe.cpp`, against the built library: the test
  content as a 96 MiB pack mounts in 0.05 ms not signed and in 210 ms signed, so six opens of it signed are
  1.3 s of a start and three are 0.6 s.
- **Effort:** small in vfs (one call, and a test beside `ReadInMount`'s); medium with `host`'s three sources,
  Manifest's `game/host/src/Start.cpp:245-258`, which mounts and describes again, and the documents.

### 2. [simplify] [medium] A file is opened and read three ways, and two of them disagree on a failure

**Fixed 2026-12-10.**

- **Where:** `source/engine/vfs/src/FileSystem.cpp:69-90` (`Descriptor`), `:109-116`
  (`DirectorySource::Read`), `:163-193` (`ReadRangeIf`), `:284-302` (`ReadAt`);
  `source/engine/vfs/src/Pack.cpp:71-88` (`Digest`), `:199-227` (`PackSource`'s descriptor), `:213`,
  `:616-634` (`AppendSignature`'s `Closer`), `:705-717` (`ReadWhole`).
- **Now:** A descriptor has three owners (a struct, a raw member closed in a `catch` and in a destructor, a
  local `Closer`). "Open without blocking, `fstat`, refuse what is not a regular file" is written three
  times and the `pread` loop twice. A whole file is read two ways: `Read` of a loose file goes through
  `ReadWhole` and `std::ifstream`, a range through `ReadAt`. The two ways disagree: `Read` asks
  `is_regular_file` first and takes its error for absence, so a file under a directory the process may not
  search is read from the mount below without a word, and `Find` names the mount below, while `ReadRange`
  of the same path throws. A pack's time is taken by `last_write_time` of its path (`Pack.cpp:213`), its
  error ignored, straight after `fstat` of the descriptor gave the same time, though `TimeOf`
  (`FileSystem.cpp:39-53`) is there to convert it.
- **Better:** One private type in `src/`, a file open for reading, which both sources use:

  ```cpp
  class File
  {
    public:
      // Nothing for a path that names no regular file; throws naming the path for any other failure.
      static std::optional<File> Open(const std::filesystem::path &path);

      struct stat Status() const;

      void ReadAt(std::span<std::byte> into, std::uint64_t offset, std::string_view what) const;
  };
  ```

  `DirectorySource::Read` becomes open, status and a read of its size, as `ReadRangeIf` is; `PackSource`
  holds a `File` and loses its `catch` and its destructor; `Digest` reads its chunks through `ReadAt`;
  `ReadWhole`, `Closer` and the `last_write_time` go. `Read` then throws where its header says it does
  ("if the file is there and cannot be read"). Whether `Find` and `Exists` should throw there too is the
  developer's call, as hot reload calls `Find` for every loaded file. The Windows port, whose card (J84)
  lists both sources, then has one type to write.
- **Checked:** `build/reviews/modules/vfs/read_probe.cpp`, against the built library: with `mod/defs` made
  unsearchable over `base/defs`, `Read("defs/a.txt")` returned the base's bytes, `Find` gave mount 0, and
  `ReadRange` threw "could not be opened: Permission denied".
- **Effort:** small to medium: the two sources and `Source.h`, some 50 lines fewer, and a test of the
  directory that cannot be searched.

### 3. [resilience] [medium] A pack's readers wait while `Refresh` opens and checks its replacement

**Fixed 2026-12-10.**

- **Where:** `source/engine/vfs/src/Pack.cpp:525-563` (`ReopeningPackSource::Refresh`) and `:566-570`
  (`Current`).
- **Now:** `Refresh` takes `m_mutex` and, holding it, makes the new `PackSource`: the open, the index, and
  for a signed pack a read of every byte. Every `Find`, `Read` and `ReadRangeOf` of that pack takes the
  same mutex in `Current()`, so the I/O worker and miniaudio's job thread, which reads a streamed sound
  (`audio/src/AudioSystem.cpp:100-105`), stop for as long as that takes. The class's comment promises that a
  read already begun finishes on the old pack, and one that begins a moment later waits. It is development
  only, since hot reload alone calls `Refresh`, but a mod rebuilt as the game runs is what the class is for.
- **Better:** Hold the readers' mutex only to swap the pointer; a second mutex lets one `Refresh` run at a
  time and guards `m_refused` and `m_revision`:

  ```cpp
  const std::scoped_lock refreshing{m_refreshMutex};
  if (onDisk == Current()->Stamp() || onDisk == m_refused)
      return;
  auto next = std::make_shared<const PackSource>(m_path, ++m_revision); // the readers run on
  // ... the signer's check, then:
  const std::scoped_lock lock{m_mutex};
  m_current = std::move(next);
  ```
- **Checked:** `refresh_probe.cpp`: a thread calling `Find` on a signed 96 MiB pack waited at most 0.19 ms
  before the pack was written again, and 215 ms across the `Refresh` that opened it, which took 215 ms.
- **Effort:** small: one function and one member.

### 4. [tests] [medium] No test reads from a second thread, so the promise of thread safety is not checked

**Fixed 2026-12-10.**

- **Where:** `source/engine/vfs/tests/PackTests.cpp` and `VfsTests.cpp`; the promise is at
  `FileSystem.h:86-87` and `:167`, and `src/Source.h:16-17`.
- **Now:** The suite starts no thread. The mutex in `Current()`, the shared pointer that keeps a replaced pack
  open under a read in flight, and the atomic count could each be taken out and every test would pass, and
  a `clang-tsan` run has nothing in this suite to watch.
- **Better:** One test: two threads read a file of a pack with `Read`, `Find` and `ReadRangeOf`, and check
  that each result is one version of it, whole, while the test writes the pack again and calls `Refresh` a
  few hundred times. The last part of `refresh_probe.cpp` is that loop.
- **Checked:** `rg -n thread source/engine/vfs` finds comments alone. The probe's loop on the code as it
  is: 7,965 reads across 200 calls of `Refresh`, each one version and whole, so the test would pass today.
- **Effort:** small: one test case.

### 5. [speed] [medium] A `.ktx2` can be packed compressed, and a texture's ranges then decompress it whole

**Fixed 2026-12-10.**

- **Where:** `source/engine/vfs/include/jettison/vfs/Pack.h:70-74` (`PackOptions::storedSuffixes`) and
  `source/engine/vfs/src/Pack.cpp:292-299` (`PackSource::ReadRange`); the reader is
  `render/src/vulkan/MaterialCache.cpp:107-127` and `:1148-1150`.
- **Now:** The list of files stored as they are, because they are read in ranges, holds the meshlet page
  files and the sounds and not the textures, which are read so too: a header, a head, the coarsest levels,
  then a level at a time, each a `ReadRangeInMount`. Each of those on a compressed file decompresses all of
  it. Audio guards against that with `FileInfo::compressed` (`audio/src/AudioSystem.cpp:136-139`); render
  does not look. The cook's textures are zstd inside already, so today only small ones pass the packer's
  test: 11 of the test content's 22, the largest 9 KB. A KTX 2 file with no supercompression, which the
  loader takes (`docs/dense-geometry-and-ray-tracing.md:336`), would compress well, and would be
  decompressed whole for each of the three reads of its load and again for each level streamed in.
- **Better:** Add `".ktx2"` to `storedSuffixes`, with a row in the test "a file read in ranges is stored as
  it is". In render, read a texture whole when `info->compressed`, as audio does, for a pack made with other
  options.
- **Checked:** `jettison_pack` over `build/clang-debug/source/test/content`, its index listed by
  `build/reviews/modules/vfs/pack_index.py`: 11 `.ktx2` files are compressed, saving 3,677 bytes of a
  100 MB pack, which is all that storing them would cost. The reads are read from `MaterialCache.cpp`; no
  texture without supercompression was packed and timed.
- **Effort:** small: one string, the test's row and a line of `docs/files-and-mods.md`; one condition in
  `MaterialCache.cpp`.

### 6. [structure] [medium] `ReadRange` and `ReadInMount` have no caller, and nothing copies a file system

**Fixed 2026-12-10.** `ReadRange` went in `176a1d18`, and `ReadInMount` has `host`'s callers since `65938176`; what was left, the copy, is deleted here.

- **Where:** `source/engine/vfs/include/jettison/vfs/FileSystem.h:122-123`, `:134-135` and `:200-205`.
- **Now:** Every ranged read outside the module's tests names its mount (`ReadRangeInMount`, five sites in
  render) or its file (`ReadRangeOf`, audio). A range of whatever is topmost at each call is what a reader
  of ranges must not ask for, since a mod's file may be over the base's by the next call, and nothing asks.
  `ReadInMount` has no caller either: `docs/files-and-mods.md:47` gives it a use, the meshlet page file,
  which is read with `FindInMount` and `ReadRangeInMount`. And the sources and the byte count are held by
  `shared_ptr` so that a copy of a file system shares them, though the copy's mounts part from the
  original's at the next `AddMount`; nothing in either repository copies one.
- **Better:** Take `ReadRange` out of `FileSystem`; its tests move to the two calls the engine uses.
  `ReadInMount` gets its callers from finding 1, or goes. Say what a copy is: delete the copy, keep the move
  and hold the sources by `unique_ptr`, unless finding 1's further step takes the sharing up.
- **Checked:** `rg` for each name over `source` and `../manifest/source`. For copies, `rg` finds only
  returns by value; not confirmed, and a build with the copy deleted would settle it.
- **Effort:** small: the header, `FileSystem.cpp`, some twenty lines of the two test files and two rows of
  the table in `docs/files-and-mods.md`.

## Looked at and sound

- **The suite:** builds and passes (`ctest -R '^vfs$'`, 0.89 s).
- **Paths and ranges:** `IsValidPath` against every segment form its test lists, `PatchPath` at a name
  with no extension or a dot only in a directory, and `CheckRange`'s arithmetic at offsets and sizes near
  2^64; each refuses before anything is opened or allocated.
- **A pack's index:** every offset, size and count is bounded by the file before it is followed, the paths
  are sorted and unique, and a claimed size is bounded by what its frame can hold; the suite cuts a pack at
  every length. `List`'s prefix walk leaves out `defs2` beside `defs`.
- **`ReadPatched`:** the order of whole files and patches, a patch in a mount under the topmost whole file,
  a patch with no whole file, and `replaced`; three readers share it (definitions, scenes and
  stylesheets). Manifest's `game/content/src/Content.cpp:124-129` rebuilds the list of
  layers by hand, for an error's text; since 2026-12-11 the registry keeps the layers it read
  (`DefinitionRegistry::Sources`), which Manifest can use in its place.
- **A pack replaced or written over:** a refused pack is tried once and again only when the file changes, the
  signer must stay the one mounted, a pack unlinked is still read, and one written over in place fails each
  read by the descriptor's own stamp. I found no way for a read to return one pack's bytes at another's
  offsets.
- **Signing:** the signature covers every byte before it, the key file's seed is all that is secret, and a
  mount that names a key refuses a directory, a pack not signed and another signer. Checking it whole at the
  mount, and stored files having no checksum of their own, are decisions (`docs/decisions.md:340-346`);
  `Pack.h:16-17` says a damaged file "is caught as it is read", which holds for a compressed one alone, as
  `docs/files-and-mods.md:213` has it.
- **`WritePack`:** the same files give the same bytes, a failure leaves no partial file and the old pack as
  it was, and a path named twice is packed once. `Write` is `Core::WriteFileDurably`, whose partial files
  no virtual path can name.
