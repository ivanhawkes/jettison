---
title: 'Sequence events heard and a shot''s roll'
description: 'Two rows of J22'
date: '2026-11-29'
author: Ivan Hawkes
params:
    completionDate: '2026-11-29'
    due: null
    dependencies: null
    references: null
---

A sequence's events heard and a shot's roll, two rows of J22, placed by the user the same day.

<!--more-->

**Events heard:** an event sound under `defs/sounds/` may name a sequence's event with `sequence:`
in place of a simulation event's type or a clip's event (`Audio::EventSound::sequence`), refused,
naming the definition, beside either or placed `at` a field; the shell collects `SequenceEventFired`
from `camera.sequence` and `audio.update` plays each flat (`EventSounds::PlaySequenceEvent`), as the
cinematic's own sound.

**Roll:** a shot's `roll`, one or two angles in degrees from -180 to 180, turns the camera
anticlockwise about its view, as it sees it, from the shot's start to its end, eased as its rail is
(`SequenceShot::rollFrom`, `rollTo`); a blend carries it, since it slerps the up. Exit criterion as
met: the audio suite plays a sequence's event flat and not a clip's of the same name, and refuses
the new bad definitions; the scene suite turns a camera's up from +Y to −X over a shot rolled 90
degrees, holds one angle, and blends from a rolled shot to an unrolled one through 45 degrees, and
refuses a roll of three angles or past a half turn; the app suite passes ([event
sounds](../../../audio.md#event-sounds), [sequences](../../../animation.md#sequences))
