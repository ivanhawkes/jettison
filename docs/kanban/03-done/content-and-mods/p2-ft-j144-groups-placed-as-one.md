---
title: 'Groups placed as one'
description: 'A thing made once and placed many times'
date: '2026-12-27'
author: Ivan Hawkes
params:
    completionDate: '2026-12-27'
    due: null
    dependencies: null
    references:
        - p4-ep-j133-decorated-station-interiors
---

A lamp with its light, its sound and its collision, authored once in a file of its own and placed as often as wanted.

<!--more-->

Built on 2026-12-27. A scene was one flat list of entities, so a lamp of four parts used forty times was a hundred and
sixty records, each edited by hand.

## What was built

[Groups](../../../scene.md#groups): a scene file under `groups/` with one root, and in a scene an entity that names it
(`group`), with what it changes of it (`changes`).

- **One reader.** A group is read, layered and checked by what reads a scene. `changes` is a list of patches, the form a
  mod's `.patch.yaml` has, merged after the mods' own. To hold them the archive has one new field type,
  `Serialise::YamlTree`: YAML kept as it was given, tags and all, and written back so. The merging did not change.
- **Ids** are `lamp-2/bulb`. A `/` in an authored id is refused; no scene of either repository had one. Whatever takes an
  entity's id takes a part's, and names inside a group are kept inside.
- **Groups in groups**, a loop named, and the limits a mod's file is held to.
- **Coming and going**: `Scene::AddGroup` and `Scene::DestroyTree`. The scene's generation stays.
- **Hot reload**: `Scene::ReloadChangedGroups`, from the frame system `scene.reload`.
- **Aliases bounded.** A YAML document that says more than 4 million values, as anchors and aliases let a small file do,
  is refused, for every file the archive reads.

**Decided** ([decisions](../../../decisions.md#scenes)):

- What a game adds as the scene runs is its own and never saved.
- A reload keeps each part's entity, so what names one or was put on one holds. A part whose record did not change is not
  touched; one a game had destroyed is made again.
- A reload is refused whole, for every group, if the scene could not load as it would be, another entity naming a part no longer
  there included.

**Met:**

- `scene/lamps-all.yaml`'s twelve lamps are one group placed twelve times, eight in another colour. Its picture is the same to the byte.
  The card asked it of the lounge, which is not made yet:
  [J133a](../../01-to-do/rendering/p4-ft-j133a-two-rooms-to-light-and-dress.md) places its lamps so.
- An edit to the group's file as `render_test` ran changed all twelve, and a bad one was refused and logged, the picture staying.
- The `scene` suite: a mod's patch of a group and of one placement, saving, nesting, each refusal, adding and taking away with
  a sequence playing, and reloading. `serialise`: patches held and written back. `audio`: a tree's sounds stop as it goes, and no
  others.
- The other 45 scenes of the test content save and draw the same to the byte as before.

**Left:**

- A scene file has no field for a sound, so a group has none either: the game puts one on the part it is heard from.
- `AddGroup` reads and makes the group on the caller's thread. A large piece will want that beside the frame
  ([J136g](../../01-to-do/rendering/p6-ft-j136g-ground-in-many-tiles.md)).
- A scene's own file is not hot reloaded, as before.

**Manifest** builds its stations and cabins in code (`MakePart`, `MakeNode`) and keeps one small scene file, which has nothing to
group. Its rooms can be group files, a room placing its lamps and desks, and the game adding the room as the player comes near.
What moves by the simulation stays the game's.
