# Review: host

Reviewed at `c5ac8795`, 2026-12-31, by Astra 6.3 at medium effort.

All three earlier fixes hold. The main remaining risk is that a session can advertise a newer
loose definition than the one its world uses. Keep the description with the content it describes.

## Findings

### 9. [bug] [medium] Two sessions running different loose definitions can pass the world check

- **Where:** `source/engine/host/src/WorldContent.cpp:20-40,69-77` (`Describe`, `DescribeWorldContent`),
  `source/engine/host/src/Session.cpp:138-168` (`Session`) and
  `../manifest/source/game/remote/src/Server.cpp:118-123,269-272` (`WorldContentOf`, `Server`).
- **Now:** The game loads definitions during start-up. When Manifest later constructs the server,
  it hashes the files then on disk and keeps that answer for every welcome. Rebuilding a loose
  overlay in between lets a client with the new rules join a world still using the old ones.
  The graphical client also reads its description later, in
  `../manifest/source/apps/client/ClientGame.cpp:424-432` (`OpenUi`).
- **Better:** For sessions that need the check, capture the loose world files and package descriptions
  before loading content. Serve the hooks and digest from that same read-only snapshot. Keep open
  packs as they are. Give Manifest the session's description and keep the live file system query
  for tools. Test an edit between starting the world and constructing its welcome.
- **Checked:** In `build/reviews/modules/host/dec31.cpp` the first session still had wheat yield 7
  and the next had 9. Describing the first again changed its digest and `ContentDifference` returned
  no difference. I ran the host comparison directly. The replacement tests at
  `source/engine/host/tests/HostTests.cpp:472-490` and
  `../manifest/source/game/host/tests/HostTests.cpp:513-539` cover packs.
- **Effort:** medium, across host, VFS and Manifest's two hosted callers.

### 10. [bug] [medium] A trailing dot changes a directory overlay's identity

- **Where:** `source/engine/host/src/Package.cpp:90-94` (`PackageIdentifier`),
  `source/engine/vfs/src/FileSystem.cpp:366-384` (`AddMount`) and
  `../manifest/source/game/host/src/Start.cpp:215-228` (`Mounts`).
- **Now:** With `--overlay copper/.` Manifest names the mount `mod:.`. VFS normalises the path and
  opens copper. A later overlay requiring copper fails, and a client mounting the same directory
  as `mod:copper` cannot match the server. The duplicate check also treats the two as distinct.
- **Better:** Derive the name from the same absolute, lexically normal path VFS mounts. Remove the
  trailing separator before taking the filename. Keep the pack suffix rule and avoid resolving
  symlinks. Test `.` from inside the mod and both spellings together in Manifest's duplicate check.
- **Checked:** The same probe returned `content` for `content/` and `.` for `content/.` and
  `content/../content/.`. Traced requirement matching at `source/engine/host/src/Package.cpp:115-119`
  and the shell's naming at `source/engine/app/src/Mounts.cpp:194,233`.
- **Effort:** small, in the identifier helper and the two projects' tests.

### 11. [yagni] [medium] Three public package checks have no external production caller

- **Where:** `source/engine/host/include/jettison/host/Package.h:87-96` and
  `source/engine/host/src/Package.cpp:115-131,155-171` (`Fulfils`, `EngineAtLeast`, `HoldsWorld`).
- **Now:** Only `CheckPackage` needs these individual rules in production. The header exposes all
  three separately, and the boolean world check builds a list of every occupied directory just to
  discard it. Only the packer needs that list.
- **Better:** Keep the matching and version rules private. Use an early exit for the first occupied
  directory in the cosmetic check, sharing the directory predicate with `HeldWorld`. Exercise the
  numeric comparisons and near misses through `CheckPackage` and the existing session fixtures.
- **Checked:** `rg -n 'Fulfils|EngineAtLeast|HoldsWorld' source ../manifest/source` found only
  `Package.cpp`, its header and `source/engine/host/tests/HostTests.cpp:195-200,384-387,538-540,667,763-768`.
  Neither open queue calls for the separate checks. The shell uses the combined rule at
  `source/engine/app/src/Mounts.cpp:120`.
- **Effort:** small, confined to package declarations, implementation and host tests.

### 12. [docs] [medium] The packing guide wrongly rules out a navigation-only server pack

- **Where:** `docs/files-and-mods.md:580,598-601` (server packs) and
  `source/engine/host/include/jettison/host/Package.h:33-38` (`kWorldDirectories`).
- **Now:** The packing instructions list three directories and say a package without files there
  has no server pack. A mod supplying only baked navigation meshes qualifies and changes the digest.
  The package guide at `docs/files-and-mods.md:147-151` already gives all four directories.
- **Better:** Refer to that list from both packing instructions. Include a navigation-only fixture
  alongside the collision-only one in `source/engine/host/tests/HostTests.cpp:666-668`. Check that
  changing the mesh alone changes the digest and that the packed and loose descriptions agree.
- **Checked:** The probe packed just `navigation/yard.nav`, found it in the mounted pack and counted
  one world package. Traced selection at `source/engine/host/src/Package.cpp:49-56,144-151` and
  consumption at `source/samples/ground/src/GroundGame.cpp:306-316` (`GroundWorld::LoadContent`).
- **Effort:** small, in the guide and host suite.

## Looked at and sound

- The clang-debug build at `-j 5` and host suite at `-j 4` passed through `scripts/heavy.sh`.
  All 15 cases and 178 assertions passed. The scratch build and run used the same wrapper.
- Server filtering removes mounts in place and checks requirements against the retained prefix.
  A pack removed after mounting stays readable. A missing loose file during hashing now throws.
- The session passes the world directories to script loading, which checks the final layered path.
  A failed hook stops later hooks and releases the world before the game. Shutdown is idempotent.
