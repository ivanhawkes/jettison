---
title: 'Animation'
description: 'Phase 10d'
date: '2026-11-13'
author: Ivan Hawkes
params:
    completionDate: '2026-11-13'
    due: null
    dependencies: null
    references:
        - p2-ep-ph10-presentation-polish
---

Phase 10d, animation.

<!--more-->

## Work

Done 2026-11-13. Catalogue entry 27. Keyframed TRS tracks on the scene's own entities
([animation](../../../animation.md)): a clip file (`animations/<name>.clip.yaml`,
`animation/ClipFile.h`) of named clips, each of tracks on named nodes (translation, rotation in
radians about X then Y then Z, or scale; linear, step, or cubic for translation and scale) and
events, checked as it is read, loaded as a resource whose YAML is parsed on the main thread. A
clip's types out of `Rig.h` into `Clip.h`, its sampling (`Sample`) shared by a rig's clips and a
file's. Clip events (`Animation::ClipEvent`), crossed by `AdvanceClip` forwards, backwards, round a
loop and over more than a lap, each once, and a time set past a clip's end showing the rig there
without them. `Scene::ClipPlayerComponent` plays a file's clip on the entities its nodes are bound
to, several to a node moving alike; the scene's update loads and holds the files, checks a player's
bindings once a revision and a clip, poses each bound entity path by path over its authored
transform (`NodePoseComponent`, runtime, never saved), and returns the events crossed
(`ClipEventFired`); a scene file's `clip` binds nodes by entity id. A rig's glTF clip now plays
without a skin, moving where its mesh is drawn, and the renderer neither draws nor shadows a mesh
scaled to nothing. A clip's event sounds by data (`Audio::EventSound::clip`, `PlayClipEvent`), from
its player's entity. The docks show each ship's `Docking` and `Hull` in the snapshots. In the shell,
four docking clamps on every pad (`App::PadClamps`, `animations/pad-clamp.clip.yaml`): a post
telescoping out of the deck beside the hull, an arm rising with it and swinging over onto the hull's
side, a jaw sliding out along it to bite, all four played by one player on the pad; fitted to the
hull held, two a side a quarter of its length fore and aft and two fifths of its height tall; closed
while the pad's ship is docked and opened as it is let go, shown as they are when first seen; a
display pad's holding its ship; put away at no size once stowed. The shipped docking sounds are the
clamps' events, `clamp.closed` and `clamp.released`, heard from the pad for every ship, where they
were the docks' `Landed` and `Left` for the player's ship, from the station
([decided](../../../decisions.md)).

## Exit criterion

Met: in the animation suite, a clip's events crossed forwards, backwards, round a loop and over more
than a lap, each once and in order, and none for a time set past its end; a clip file's rotations as
turns about X then Y then Z, its step and cubic tracks, and nine kinds of file refused naming it;
the pad clamp's clips through the resource manager. In the scene suite, two clamps bound to one
player on a pad: as authored until the file is in, half out of the deck at 0.4 s, closed at 2 s with
each jaw where the clip puts it in its own clamp's frame, `clamp.closed` heard once from the pad
however long it is held, `clamp.released` at once as they open, put away at no size at the end, and
the scene saved as authored throughout; a clip the file lacks and a binding to a node it does not
name leaving the rig as authored; a clip's file, name and bindings checked as a scene loads. In the
app suite, Highport's eighteen pads each with its clamps, the parked transports held from the first
snapshot without a sound and fitted to their hull, a shuttle clamped to pad 1 closing on it from the
start and fitted to it, the same snapshot starting nothing again, and its clamps opening as it is
let go while the pad is still its; the shipped sounds of the clamps heard from the pad's side, and
the docks' own events silent. In the audio suite, a clip's sound placed and flat, and a definition
naming both kinds of event, neither, or a clip's at a field, refused. On lavapipe, the shuttle in
its clamps from the chase camera an eighth reference view, the eight captured twice with no pixel
differing, in 31 s, the orbit and refinery views changed by the parked ships' clamps alone (5 and 6
pixels); and in the shell, the clamps seen part-way open on the shuttle as it lifts from its pad. On
the RTX 5060 Ti at 1243 × 1338 the orbit scene's frame takes 0.639 ms (10c: 0.64 ms), and on
lavapipe at 640 × 480 43.4 to 43.6 ms (10c: 44.2 ms).
