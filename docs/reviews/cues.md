# Review: cues

Reviewed at `c5ac8795`, 2026-12-31, by Astra 6.3 at medium effort.

The queue keeps cue text alive across nested sends and preserves delivery order. The first fix is to
keep a tag's name alive until its last release has updated the parent counts and queued the cue.

## Findings

### 1. [bug] [medium] Releasing a tag by its stored name can leave it held

- **Where:** `source/engine/cues/src/Tags.cpp:64-79` (`ReleaseTag`) and
  `source/engine/cues/include/jettison/cues/Tags.h:30-34` (`TagsComponent`).
- **Now:** A caller can pass a key from `tags.tags` straight to `ReleaseTag`. On the last hold,
  erasing the key invalidates the view before `ForEachLevel` hashes it and `Send` copies it.
  The exact tag disappears from the list while queries can still see it and its parents.
- **Better:** Move the erase after `Send` inside the last-hold branch. Test releasing a long dotted
  key directly from the map, checking each level and the full name of the release cue.
- **Checked:** A scratch programme linked to clang-debug held `character.movement.walking` once.
  Releasing by the map key returned true with three entries left in `held`. Passing the original
  string left zero. Existing callers in both trees do not pass the map key.
- **Effort:** small, in `Tags.cpp` and the cues suite.

### 2. [bug] [medium] The ground sample reads an absent position for an entity cue

- **Where:** `source/samples/ground/src/PadLamp.cpp:30-46` (`PadLamp::Listen`) and
  `source/engine/app/src/Application.cpp:3387-3399` (`Application::SendCue`).
- **Now:** The documented command `cue lander.landed <entity>` sets only the entity. The lamp
  listener unconditionally dereferences the empty `cue.place`, which is undefined behaviour.
  The sample's own sender always supplies a position, hiding this in ordinary landings.
- **Better:** Resolve the position before creating the lamp. Use the supplied place or the live
  entity's world position, and skip the lamp if neither exists. Show that check in the listener
  example in `docs/cues.md:81` too.
- **Checked:** Traced the command through `source/engine/cues/src/CueQueue.cpp:38-46,79-85`.
  `source/samples/ground/tests/GroundTests.cpp:2522-2565` covers a real landing. Add an entity-only
  send to that fixture and check where the light appears. No interactive run.
- **Effort:** small, in the ground sample, its test and the example.

### 3. [dry] [medium] Animation and audio build the same tag condition separately

- **Where:** `source/engine/animation/src/ControlFile.cpp:211-225,259-260,546-548` (`Tags`, ways
  and rules), `source/engine/audio/src/EventSounds.cpp:52-55,72-79,205-214` (`ProblemOf`, `Ids`
  and `EventSounds`) and `source/engine/cues/include/jettison/cues/Tags.h:63-68` (`TagCondition`).
- **Now:** Both loaders validate dotted names and convert three lists to string IDs. Audio walks
  the lists twice. Three sites must keep the same mapping of all, any and none.
- **Better:** Give cues one function taking the three spans of names and returning a condition or
  the offending name. Keep file context, error types and the rule for loops in the loaders.
- **Checked:** Searched both source trees for `TagCondition`, `Tags(` and `Ids(`. These are the
  three production conversions. Both already use `Cues::Holds` to evaluate the result.
- **Effort:** medium, across cues and the two loaders. Test an invalid name in each list and
  retain the loaders' checks for diagnostic context.

## Looked at and sound

- The delivery loop copies the current cue before an answer can grow the vector. The text arena
  survives until all answers finish. The suite checks ordering, the per-delivery cap and one warning.
- Overlapping holds preserve shared parents. Entity and world tags can satisfy one condition together.
  The scene takes the next sequence holds before releasing the previous ones.
- Manifest's only direct queue use is its client test shell. The clang-debug build at `-j 5` and
  the cues suite at `-j 4` passed through `scripts/heavy.sh`.
