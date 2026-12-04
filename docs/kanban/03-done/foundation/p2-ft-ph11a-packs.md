---
title: 'Packs'
description: 'Phase 11a'
date: '2026-11-13'
author: Ivan Hawkes
params:
    completionDate: '2026-11-13'
    due: null
    dependencies: null
    references:
        - p2-ep-ph11-scripting-and-shipping
---

Phase 11a, packs.

<!--more-->

## Work

Done 2026-11-13. Catalogue entry 30. Pack files behind the VFS (`vfs/Pack.h`): a directory's files
in one, each stored or one zstd frame with its checksum, the index checked whole as it is mounted,
read by `pread` from a file held open; a mount of a regular file is a pack. `FileSystem::Find` (a
file's mount, time and size, which the resource manager's hot reload stamps by) in place of
`Resolve`, and `ReadLayers`, every mount's file at a path. zstd 1.5.7, one copy, which `ktx_read` is
built against in place of its own ([decided](../../../decisions.md)). `jettison_pack` and
`jettison_add_pack`; the sample assets as `jettison_assets_pack`. Definitions in layers: a whole
file replaces, a `.patch.yaml` beside it merges over the layers below (`YamlArchive::ReadLayered`:
mappings key by key, a null removing, `!append`, `!merge=<field>`), each layer migrated on its own,
and every change a mod makes logged ([files, packs and mods](../../../files-and-mods.md)). The
shell's mounts (`App::MountAssets`): the base, the user's mods under `mods/` in the order of their
names, the user's data directory; the assets' pack found beside the executable where there is no
directory; the default scene and ImGui's fonts read through the mounts. The headless smoke test runs
packed, with a data mod in its user's mods (`--packed`).

## Exit criterion

Met: the headless smoke test, both scenes, from `assets.pack` with validation on and a pack of the
test's mod in its user directory, the shell saying it mounted the base and the mod as packs and that
beer is patched by the mod, once a scene; in the app suite, a mod in the user's mods over the sample
game's definitions packed patching beer's price and Highport's market by `!merge=good` and adding
wine. In the vfs suite, a packed directory read as the directory does, every prefix of a pack and
four kinds of damage refused as it is mounted, a damaged file caught as read, and a pack replaced on
the disk read as mounted, under the sanitisers too. The sample assets, 136 files and 90.3 MB, pack
in 1.2 s to 88.6 MB.
