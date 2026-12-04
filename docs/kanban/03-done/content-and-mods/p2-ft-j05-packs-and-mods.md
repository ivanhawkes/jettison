---
title: 'Packs and mods'
description: 'Patches remove, packs reopen, scenes layer'
date: '2026-11-26'
author: Ivan Hawkes
params:
    completionDate: '2026-11-26'
    due: null
    dependencies: null
    references: null
---

Packs and mods, J05: a patch takes elements out of a list, a pack is reopened when its file changes,
and scenes and stylesheets layer (neutral SDK)

<!--more-->

## As provisioned for Manifest

Packs and mods, the roadmap's J05: what a mod could not do without one undoing another's change or a
restart. No Manifest task consumes them yet:

**Manifest task (stage):** None yet; Manifest's mods are the first consumer

**Exit criterion:** A patch could only replace a list, a pack was read as it was mounted, and only
definitions and string tables layered, so a mod replaced a scene or a stylesheet whole. **Done**
2026-11-26: a sequence tagged `!remove` (scalars) or `!remove=<field>` (records) takes elements out
of the one below, refused with the layer and the value when one is not there; `FileSystem::Refresh`
opens a pack again when its time, size or inode changed, called by the resource manager before each
hot-reload check, a pack that does not open keeping the old one with a warning, tried again on the
next change; `FileSystem::ReadPatched` holds the layering rules the definition registry had, shared
now by `Scene::Load(files, path)` and `SceneFile::Read(files, path)`, which the shell's scene uses,
and by the UI's file interface, which appends a `<name>.patch.rcss` after the stylesheet below it.
The engine reads no YAML star or static "system" of its own, so none was layered; a game's are its
content. A patch with no whole file under it now says "patches a file that no mount has a whole file
for". No format changed ([files, packs and mods](../../../files-and-mods.md)).

**Met:** the `serialise` suite removes scalars and records by field, composes a removal over an
append, and refuses a value not below, naming the layer, the element and the value; the `vfs` suite
rewrites a pack, sees the old content until `Refresh` and the new after, keeps the old pack for a
file that is not a pack until it changes again, and orders a whole file and its patches over mounts;
the `resource` suite reloads a loaded file when its pack is rewritten and keeps it when the new pack
is broken; the `scene` suite patches a scene by merging an element and removing another, replaces
one whole, and refuses a patch of nothing; the `ui` suite draws a stylesheet's width as a mod's
patch sets it; the definition cases pass unchanged.
