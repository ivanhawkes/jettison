---
title: 'The save''s shape'
description: 'Phase 12a'
date: '2026-11-13'
author: Ivan Hawkes
params:
    completionDate: '2026-11-13'
    due: null
    dependencies: null
    references:
        - p2-ep-ph12-saves-and-the-steps-interface
---

Phase 12a, the save's shape.

<!--more-->

## Work

Done 2026-11-13. Catalogue entries 25, 29 and 10 ([decided](../../../decisions.md): a component's
chain, a script's keys, a player's mods). A version per component storage: the world's save, at
version 3, begins with each storage's version, the step from 2 writing an empty table so every
storage of an older save is at 1, and a version past a component's chain is refused by the
component's name before anything else is read. A component's chain (`Sim::ComponentMigrations`,
`SimWorld::RegisterComponent<T>(chain)`) runs over each value's record (`Serialise::BinaryRecord`,
`BinaryReader::ReadRecord`): its fields' names and bytes, sharing the archive's table of names, read
with the reader's primitives (`Open`) or as a type (`Get`), set, removed and renamed, then read as
the type is now (`ReadInto`). A script's keys: the imports `store` and `load`, granted by `store`,
bytes under keys of 1 to 64 bytes, 256 keys and 64 KiB a script (`HostLimits`), refused while it
answers an input; kept by the host whether the script is loaded or not (`ScriptStore`), a section of
the save game (`Script.Store`, `WriteStore`, `ReadStore`), a load's `SetStore` making each handler's
instance again; in the C header and the Rust module. Mods: `mods.yaml` beside the settings, in mount
order, each enabled or not, a mod's identifier its directory's name or its pack's without `.pack`, a
mod found and not listed added at the end and the list written again, one listed and missing keeping
its place; `mod.yaml` at a mod's root (`App::ModDescription`: a name, its `release`, the engine it
was written for, `requires`), a mod for a newer engine or whose requirement is not mounted before it
left out; the mods mounted and their releases in `SaveInfo::mods`, and `Sim::ModDifferences`, which
the shell's load logs and goes on. The smoke mod describes itself, and its script counts the trades
it hears under a key. The world's six pinned hashes moved with the layout, each checked to be its
old value when the old layout is written ([persistence](../../../persistence.md), [files, packs and
mods](../../../files-and-mods.md), [scripts](../../../scripts.md)).

## Exit criterion

Met: in the sim suite, `world-v2.save`, written by commit `cfb86e9`, loads through the world's step
into the state this build saves at step 15, and steps on to the same hash; a component's chain reads
a save of its earlier layout, a field removed (a grade, a fine one counted into the tonnes) and a
field retyped (a float of credits read by its bits and made whole), and saves it at version 2;
without the chain the removed field is refused by name, a later build's version by the component's,
and a step missing by its version. In the app suite, the smoke mod's script, mounted from a user's
mods, counts two trades, a save game holds its keys and the mods (`smoke` 1.0.0), and a new host
loaded from it hears the next as its third; a load under none or other mods names each difference;
the player's list orders, disables and adds mods, keeps a missing one's place, is not written when
nothing is added, and when it does not read is kept as it is; a mod for engine 0.2.0, one requiring
it, one requiring a mod after it and one whose description is misspelt are left out, each with its
reason. In the script suite, under the sanitisers too, the keys from C and from Rust kept past an
unload and through a section, a fifth key past four and 1,000 bytes past 1,024 refused with what was
kept left as it was, a 65-byte key, a store in an input and a module storing ungranted refused; in
the serialise suite, a record's enumerator new to the table and a nested struct set, and a field the
type does not save refused. The packed smoke test, both scenes, mounts `smoke.pack` as `mod:smoke`
("The mod smoke is Smoke test 1.0.0"), adds it to the run's `mods.yaml`, and saves and loads with
the script's keys and the mod named in the save, with no difference said; its script, counting under
its key, heard 4 trades.
