# Review: host

Reviewed at `8f4b41d4`, 2026-12-09, by Sol at high effort.

The session gives games a small CPU start-up path, with good coverage of hook order and teardown.
The most important change is to describe the content from the mounts that actually feed the world.
A pack replaced on disk can currently make a server advertise a different release from the one it loaded.

## Findings

### 1. [bug] [high] A server can advertise a pack revision its world never loaded

**Fixed 2026-12-10.** In Jettison: `Vfs::FileSystem::EnumerateInMount` and `ReadInMount`; a package's description, side
check and world digest read from the open mount; `DescribeWorldContent` leaves out the writable mount. Not done here:
a server session's filtering still mounts the kept sources again (the opens are vfs finding 1), and Manifest's client
should describe its session's files rather than `Shell::Assets()`, a Manifest change.

- **Where:** `source/engine/host/src/WorldContent.cpp:24` and `:69`, `Describe` and `DescribeWorldContent`.
  The same reopen is in `source/engine/host/src/Session.cpp:67` and `:176`, and
  `source/engine/host/src/Package.cpp:67` and `:99`. Manifest sends the result from
  `../manifest/source/game/remote/src/Server.cpp:93`, `WorldContentOf`.
- **Now:** Host uses the passed file system's paths to mount new copies of the sources. When the packer
  replaces a pack between world load and welcome construction, the session still reads the open pack it
  mounted. The welcome reports the replacement's release and digest. An up-to-date client passes the
  check against the older world. This breaks the as-mounted pack decision in `docs/decisions.md:336`
  and the content check's contract in `docs/files-and-mods.md:154`. Reopening also repeats full-pack
  signature checks, measured in finding 1 of `docs/reviews/vfs.md`.
  The graphical client has a related source mismatch. It describes `Shell::Assets()`
  (`../manifest/source/apps/client/ClientGame.cpp:155`), so loose definitions in the writable user
  directory can cause a refusal even though `App::SessionMounts` excludes them from the world
  (`source/engine/app/src/Mounts.cpp:307` and `:316`).
- **Better:** Give VFS a way to enumerate one open mount and use it with that mount's reads for the
  description, side check and digest. Keep the already-open sources when filtering a server's mounts.
  Capture the session's start-up content from that same view and use it for both welcomes and the
  graphical client's check. A test can replace the pack by rename after mounting it and show that the
  session's description still agrees with its reads. Also cover a writable shell mount with loose defs.
- **Checked:** `build/reviews/modules/host/package_probe.cpp` mounted release 1.0.0, then wrote 2.0.0
  over its path. The session still read wheat yield 7, while both descriptions reported 2.0.0 and the
  content check accepted the newly mounted revision. After unlink, mounted reads still worked and
  describing the world threw. The probe also reproduced the extra `user` package in the shell's check.
- **Effort:** medium, across VFS, host and the shell's Manifest integration. The welcome format can stay.

### 2. [structure] [medium] The shell and CPU host disagree on a package's requirements

**Fixed 2026-12-10.**

- **Where:** `source/engine/host/src/Session.cpp:67`, `Describe`;
  `source/engine/app/src/Mounts.cpp:126`, `:176` and `:245`, `Describe` and `MountAssets`.
- **Now:** The session checks requirements against the preceding mounts with `Host::Fulfils`. The shell
  checks against its content name and its list of mounted mods, so it leaves out a mod that says
  `requires: [engine]` even with `engine` mounted first. That is an allowed package name in
  `docs/files-and-mods.md:129`. The shell also repeats the engine and side checks. The file can pass the
  CPU path and lose the mod on the graphical path, which defeats the shared package rules.
- **Better:** Put the validation of one package against the accepted mount prefix in host. Use it in
  `DescribePackages` and when the shell considers a candidate. Keep each caller's handling of a refusal.
  Test an engine requirement and a preceding mod requirement from both entry points.
- **Checked:** `package_probe.cpp` started an engine, farm and copper session. `App::MountAssets` left
  out the same copper mod and reported that its engine requirement was missing.
- **Effort:** small, in the host package check, the shell's mount loop and the mount tests.

### 3. [bug] [medium] Manifest's dedicated server starts with the host's client package rules

**Fixed in Manifest 2026-12-10** (its dedicated server starts with `Options::server`, Manifest `8569f2c`).

- **Where:** `source/engine/host/include/jettison/host/Session.h:138`, `Options::server`;
  `source/engine/host/src/Session.cpp:136`, the filtering call;
  `../manifest/source/apps/manifest/main.cpp:457` and `:462`, `main`;
  `../manifest/source/game/host/src/Start.cpp:219`, `Start`.
- **Now:** Manifest parses `--serve` before starting a session, then uses the same start call as its
  other modes. `Start` leaves `Options::server` false. A cosmetic overlay supplied to the dedicated
  server can therefore stop start-up if its presentation dependency is absent. The settled rule is
  for a server to leave these packages out before dependency checks (`docs/decisions.md:358` and
  `docs/files-and-mods.md:144`).
- **Better:** Pass the server mode explicitly from the dedicated server entry point, and make the
  start-up check used for dedicated server bundles exercise that mode. Keep the host's filtering in
  one place. Add a Manifest start-up test with a cosmetic overlay whose dependency is absent.
- **Checked:** Traced the production call. `package_probe.cpp` confirmed that the default options
  refused a cosmetic overlay with a missing dependency and server mode started without the overlay.
  The Manifest executable was not run.
- **Effort:** small, in Manifest's start-up call and its tests.

### 4. [resilience] [medium] A script definition error stops the session before scripts can be skipped

**Fixed 2026-12-10.** The documented recovery was kept: an optional script's bad definition is left out.

- **Where:** `source/engine/host/src/Session.cpp:140` and `:157`, the content and scripts phases;
  `source/engine/script/src/ScriptDefinition.cpp:49`, `LoadDefinitions`;
  `source/engine/script/src/ScriptHost.cpp:1213`, `LoadAll`.
- **Now:** The host loads all script definitions through the transactional definition registry.
  One misspelt field in an enabled mod's script definition ends start-up in the content phase.
  A missing module for a valid definition is logged and left out. The start-up account in
  `docs/scripts.md:460` promises a script that cannot load is left out, and the shell enables scripts
  on every normal start (`source/engine/app/src/Application.cpp:1309`).
- **Better:** Decide whether an optional script with a bad definition should stop the game. To follow
  the documented recovery, use the registry's existing layered reader with an explicit per-definition
  error policy for optional script definitions. Report the file and layer and skip that script.
  Keep the strict policy for world definitions. If strict script definitions are required too,
  document where start-up fails and cover both kinds of failure in a session test.
- **Checked:** `package_probe.cpp` started with a missing module. Changing `module` to `moduel` in the
  same mod's YAML produced a content-phase `StartupError` naming the file and field.
- **Effort:** small for the strict contract and test. Medium for recovery in the shared definition
  reader and a test with one good and one bad layered script definition.

### 5. [bug] [medium] The packer can report success for a server pack with no world files

**Fixed 2026-12-10.**

- **Where:** `source/engine/host/src/Package.cpp:99` and `:109`, `HoldsWorld` and `WriteServerPack`;
  `source/tools/pack/main.cpp:142`, the `--server` call.
- **Now:** `HoldsWorld` requires a listed file. `WriteServerPack` checks for a directory, so a tree with
  only an empty `defs/` and a description makes a metadata-only server pack. The packer reports
  success and the world content check omits the package. This breaks the refusal promised in
  `docs/files-and-mods.md:562`, which also leaves `collision/` out of its list of packed directories.
- **Better:** Build the pack's file list and decide whether it holds a world using the same VFS
  enumeration. Refuse an empty world list before writing, and cover both an empty scaffolding tree
  and a collision-only tree. Include `collision/` in both packer examples in the document.
- **Checked:** `package_probe.cpp` got false from `HoldsWorld` and one file from `WriteServerPack` for
  the same empty `defs/` tree. The existing server-pack test checks a tree without any world
  directory (`source/engine/host/tests/HostTests.cpp:580`).
- **Effort:** small, in the package helper, pack tests and the packer document.

## Looked at and sound

- The Clang debug build and all ten host cases passed through `scripts/heavy.sh`.
- Failed game hooks stop later hooks and destroy the world before the game. Member order also holds
  when construction fails after the script host has been created. The independent consumer, ground
  sample and Manifest all compose a world through the same hooks.
- The directory, a full pack and its server-only pack produced the same world digest in the probe,
  including collision content. The suite pins release, byte and mount-order differences, checks codec
  round trips and covers the agreed identifier spelling for mod dependencies.
