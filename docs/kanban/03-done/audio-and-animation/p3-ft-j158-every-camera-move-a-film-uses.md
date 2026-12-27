---
title: 'Every camera move a film uses'
description: 'Pans, tilts, dolly zooms, handheld and the rest'
date: '2026-12-27'
author: Ivan Hawkes
params:
    completionDate: '2026-12-27'
    due: null
    dependencies: null
    references:
        - p4-ft-j22-cinematics-and-grading-leftovers
        - p6-ft-j140-motion-blur-and-lens-flares
---

A sequence's camera can make any move a film crew's can: turned where it stands, carried on a track or a crane, held
in the hand, or animated in Blender.

<!--more-->

The user's (2026-12-27): "it should be capable of every modern filmmaking camera movement (within reason)". Manifest's
room for developer videos (its L134) is the first to need them.

Built on 2026-12-27.

## What was built

- **One kind of key track** (`Scene::SequenceTrack`: a time, a value, an easing), read by one function, serves a shot's
  rail, aim, pan, tilt, zoom, roll and focus, and the sequence's fade. The two values a shot had before are the short way of
  writing two keys, in the same fields: `fov: [40, 30]`, `fov: 40` and `fov: [{time: 1, value: 40}, ...]` are all read, by
  a mark a reflected class may put on one field (`Reflect::Attribute::Alone`).
- **The moves**, each a field of a shot, in [camera moves](../../../animation.md#camera-moves): `pan` and `tilt`; keys of
  `lookAt` and of `focus` in roles' frames; `dollyZoom`; `follow` with `lag`; `framing`; `handheld`; and `camera`.
- **`loop`**, `back` or `round`, in the file, and on the player, where it stands over the file's.
- **[A camera from Blender](../../../animation.md#a-camera-from-blender)**: the rig loader reads a glTF's cameras, with or
  without a mesh beside them, and its clip's zoom. Blender 5.3.1 writes an animated lens only with its pointer option on, as
  `KHR_animation_pointer`, which fastgltf does not read: such a file was refused as having a path glTF does not define. The reader now
  finds the pointers in the JSON itself and leaves out those that move anything else. The cook copies a glTF
  under `cinematics/`.
- **The ground sample's** `sequence moves`, seven shots of every row below, and `sequence moves-back`. Its walker and its
  lander have ids, so that a sequence finds them. `drawn.glb` is made by `scripts/make-test-models.py`.

## What was decided

Best guesses, open to change, in [decisions](../../../decisions.md#animation-and-cinematics): a dolly zoom given as the metres the
frame takes in; a loop's events heard on the way there alone and its tags held both ways; a camera's file of one camera and one
clip. Besides those: a shot is aimed by points or turned by angles, not both, and what cannot go together is refused; a key's
easing is the shot's where it says none; a hand's sway is whole turns of its shot, so a loop has no step in it; a dolly zoom
opens to 150 degrees at the most.

Nothing in the simulation changed: no save, snapshot or hash. No Linux-only code was added. Manifest has no sequence, so nothing there
changes.

## Exit criterion, as met

The scene suite reads the ground sample's own files and holds each row to its numbers:

| Move | Held to |
| --- | --- |
| Travelling | The camera where the walker was 0.3 s before, however he turns; at a steady speed the same to a nanometre at 24, 30, 60, 144 and 240 frames a second, and within a millimetre as he speeds up |
| Pan and tilt | Each eighth of a second's angle within a ten-thousandth of a degree of an even turn, held before and after it, the horizon level |
| Zoom, roll, focus by distance | Their values at their times |
| The aim and the focus from one subject to another | On the first until its key and the second from its own, the focus at the subject's depth as it moves, while the rail waits |
| Dolly zoom | The lander within a hundredth of a pixel of its size on 2,160 lines while both move and the zoom nearly doubles |
| Off the centre | Within a millionth of the frame of where it is asked, at three shapes of frame, zoomed and rolled |
| Handheld | The same each time, another for another seed, under a degree and 3 cm, its end its start |
| There and back, round | Each frame where the file has it at that time, two and a half times round; no step longer than the rail's own; events once a round |
| Drawn in Blender | Its place, aim and lens at each of its keys |

Each of five faults put in on purpose failed its case: a lag that takes the role's last place, a dolly zoom that forgets its framing, waves of
part turns, a round that blends from the game's camera, and a turn that loses the rest of its frame.

**Every sequence there was plays the same to the byte**: the seven there are, and one of the suite's, were sampled 240 times a second by the
old code and the new, over moving, turning and scaled roles, 24,200 samples of 15 values each, and the two files compared equal.

## Left as it is

- A lag, and a role that jumps, are as the frames have them: a role that is moved elsewhere at once is followed from there.
- `dollyZoom` and `framing` are one value for a shot, without keys.
- `sequence stop` on a loop cuts to the game's camera; a game that wants it handed back sets the player's `loop` to `Once`.
- Motion blur, which a whip pan wants, is [J140](../../01-to-do/rendering/p6-ft-j140-motion-blur-and-lens-flares.md).

**Feature doc:** [sequences](../../../animation.md#sequences).
