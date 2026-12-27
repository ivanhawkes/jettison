---
title: 'Authored things known by name'
description: 'So a save and a changed level can agree'
date: '2026-12-27'
author: Ivan Hawkes
params:
    completionDate: '2026-12-27'
    due: null
    dependencies: null
    references:
        - p2-dl-j154-streaming-a-world-designed
        - p2-ft-j144-groups-placed-as-one
---

A wall, a door or a crate made from content remembers which content made it, so a level can be mended without
spoiling the saves made in it.

<!--more-->

`Sim::AuthoredThings` ([persistence](../../../persistence.md#a-save-and-a-changed-level)) is a service a world attaches,
with one component, `Sim::Authored`: the piece of content and the thing's name in it. A game makes its named things with
`Reconcile`, giving each one's name, whether it is still, and how to make it; and calls it again after a load, on a
server as in the shell. Then what is still is the content's, what has a state is the save's, what is new is made, what
play destroyed stays gone, and what the content dropped goes, logged by name, unless the game keeps it. `Find` gives the
entity of a name by lookup, after a load too. A world that does not attach it saves and hashes as before.

**Decided** ([decisions](../../../decisions.md#persistence)):

- One call makes things at the start and mends them after a load, so there is one way to make a thing.
- A still thing keeps its entity, and has exactly the components the content gives it. With the same content no byte
  changes.
- What play destroyed is a name whose entity is gone, however it went, found as the save is written. The save keeps
  the names by piece, in the service and not on an entity of the piece's.
- The component does not say whether a thing is still, since the content may change that. So the game's `keep` is asked
  of a dropped wall as of a dropped crate, and is given its entity to tell by.
- A name the content drops and has again, as a mod turned off and on, is made anew, unless play had destroyed it.
- A reference to what was taken away is an identifier that is not valid and names no other, as after anything
  destroyed in play.
- A load takes the body of a named thing whose shape is not defined, since a step taken away takes its shape too. The next
  step refuses it if the game kept it.
- The engine never makes the call. It is no command, so a replay starts from a save taken after it, and a client that
  predicts makes it only as it starts.

**Met:**

- `sample-ground`: a save from a level with one step elsewhere, one more and one fewer loads with the steps as they are
  now, the rover where it was left and a landing destroyed in play still gone. Two loads give one hash, there and a second on.
  The game's own `Loaded` puts a moved step back.
- `sim`: the five rules, `keep`, references, a mod off and on, a prediction taken back, and edited saves refused by
  name. `physics`: a slab dropped with its shape, a crate on it and a joint to it.
- No pinned hash moved, in `sim`, `physics`, `dock`, `transit` or `ai`. The sample's state differs, by its four
  names and an empty list of what is destroyed, and no suite pins it.

**Manifest** does not need it yet. Its entities have IDs of its own (`World::Identities`, a service with a lookup made from
the entities, as this is), its decks and piers are a station's layout, which the world names and the content defines, and its
journal refuses a world made with other content. Were it to accept one, the call would come after the journal is replayed,
and a snapshot be written before anything is added to it.

**Left:** a named thing is one entity. A crate whose mass or shape the content changes keeps the save's. The sample
names the walker's steps alone.
