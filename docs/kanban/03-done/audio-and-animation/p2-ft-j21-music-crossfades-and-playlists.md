---
title: 'Music crossfades and playlists'
description: 'J21''s first row'
date: '2026-11-29'
author: Ivan Hawkes
params:
    completionDate: '2026-11-29'
    due: null
    dependencies: null
    references: null
---

Music that crossfades, and a playlist, J21's first row.

<!--more-->

`AudioSystem::PlayMusic` takes a fade: the new piece rises from silence over it while the one
playing falls to silence over the same time, then stops and is released by `Update`; a fade of 0,
the default, cuts as before. `StopMusic` takes the same fade, and the shell's `music on` and `music
off` fade over a second. `PlayPlaylist(pieces, crossfadeSeconds)` plays a list in turn, looping it,
`Update` starting the next piece as a crossfade once the one playing is within the crossfade of its
end, and dropping a piece that cannot be played. The fades are miniaudio's on each sound, in seconds
of output rather than of frames; `Music` names the piece playing and `FadeVolume` how far a sound is
into its fade. No shuffle and no playlist file. Exit criterion as met: the audio suite mixes, with
no device, a two-second crossfade with both pieces playing, the old at 0.75 and the new at 0.25 a
quarter of the way through and both at 0.5 half way and the old one released after it, a fade out on
`StopMusic`, and a three-piece playlist whose missing piece is dropped, whose next piece starts
under the one ending at its crossfade, and which starts again from the first; the audio and app
suites pass ([audio](../../../audio.md#music))
