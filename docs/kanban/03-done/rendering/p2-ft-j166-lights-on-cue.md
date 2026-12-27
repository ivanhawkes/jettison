---
title: 'Lights on cue'
description: 'Flicker, and lights that come on with a sound'
date: '2026-12-27'
author: Ivan Hawkes
params:
    completionDate: '2026-12-27'
    due: null
    dependencies: null
    references:
        - p4-ft-j22-cinematics-and-grading-leftovers
        - p4-ep-j133-decorated-station-interiors
        - p3-ft-j159-a-run-written-out-as-video
---

A sequence plays lights as it plays the camera: flickering, or a hall's lamps coming on bank by bank, each with its
clunk (asked for by the user, 2026-12-27).

<!--more-->

The user's (2026-12-27): "we will want to be able to animate lights for effects like flickering on and off, or dramatically
coming on timed to a loud sound like seen in so many films"; and for the last lamp, a buzz "like a fluorescent that is
dying", and sparks "timed to the stray crackles or zap sounds".

Built on 2026-12-27.

## What was built

- **[Light tracks](../../../animation.md#lights)** in a sequence: brightness as a share of the lamp's lumens, and colour, by the keys and easings of the
  camera's own tracks; one line for a bank, a `delay` between its lamps; `hold`. A new easing, `step`.
- **[Flicker](../../../rendering.md#lights-that-flicker)**, in a scene or in a sequence: a tube, a flame, a bad contact, a function of a seed and the time
  (`Math::Flicker`).
- **The glass goes with its light** by one line, `glowsWith`.
- **[A light's sound](../../../audio.md#a-lights-sound)**: a light names one, whose loop follows its brightness and whose zap and crackle are cues sent as it
  arcs. The cues, the event sounds and the driven sounds there were covered all of it but two things: something to set the drive and send
  the cues, and a loop loudest on the way to full (`midVolume`).
- **A sequence's event may name a role**, and is heard from it.
- **[Sparks](../../../rendering-effects.md#particles)**: an emitter bursts on a cue by a line in the scene, and its particles may be pulled, two parts of
  [J145c](../../01-to-do/rendering/p4-ft-j145c-particles-pushed-and-stopped.md). They light nothing: the strike's own flash does. A lamp of theirs would have been more than a line.
- **[Flashing held down](../../../rendering.md#flashing-held-down)**, the setting `render.reduceFlashing`, off by default.
- **The hall:** `scene/hall.yaml` and `sequence hall` in the test content, its sounds from `scripts/make-sample-sounds.py`, a reference view, `hall`, and a
  suite of the same name that records it and holds its pictures to its sound.

## What was decided

Best guesses, open to change, in [decisions](../../../decisions.md#rendering): one function for light, sound and sparks; what a held lamp does and when
it ends; one clock for all that is calmed. Besides those: a written pattern of a flicker is not a kind of its own, since brightness
keys with `step` are that; and a track's keys are linear unless they say otherwise, where a camera's are eased.

Nothing in the simulation changed: no save, snapshot or hash. No Linux-only code was added, and Manifest is not touched.

## Exit criterion, as met

| Asked | Held to |
| --- | --- |
| Light and sound together | In a recording at 60 a second, the first bank is lit in the picture after the one its clunk begins in, by its first key's tenth of a second; two strikes of the tube within a picture of their zaps |
| The buzz follows the light | Over twenty times as loud lit as dark in the recording; to 2% at four levels in the mix |
| Sparks | The first in the picture of its strike; the same count, to a third, in a recording begun later; the same places to 2 mm at 30 and at 480 frames a second |
| On and off at once | The first frame of a lamp at full, and none of it a frame after, on rods a pixel wide too (170 of 255 were left before the change to temporal anti-aliasing), and through a soft shadow |
| Flashing held down | A failing tube turns from brighter to darker or back at most six times a second; its zaps and sparks come when they did, in a picture with no flash |

With every costly setting on, the glossy floor keeps one or two levels of 255 in the first picture after a flash of eighteen. An adapting exposure moves at its own
pace; the hall's shot holds its own.

## Lights keyed in Blender

Not built. Blender's exporter writes a lamp by `KHR_lights_punctual` and its keyed power and colour by `KHR_animation_pointer`. The rig loader
already finds such pointers in the JSON for a camera's lens, so it would take a light's in the same place, a light in a cooked model or a file of
its own under `cinematics/` as a camera's is, and a track of a sequence that names it in place of keys. Blender's watts would need a rule to be lumens, which a
share of the lamp's own avoids.
