---
title: 'Instruments by JACK and MIDI'
description: 'Live audio in through JACK, and MIDI both ways'
date: '2026-12-30'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: null
    references: null
---

What is played on a real instrument, reaching the game with little delay and with the time it was played: notes by MIDI, and sound by JACK.

<!--more-->

Asked for by Oddkind (its cards K10 and K08), a game that hears people play and judges their timing. ASIO is not wanted: JACK serves (the user's, 2026-12-30). What is a
right note, a late one or a chord is the game's.

## Built

MIDI's part, first, since Oddkind starts with a piano.

- **[MIDI input](../../../ui.md#midi)**, `Input::MidiInput`: ports by name, kept through being unplugged and put back; notes, pedals and all else as bytes, each with
  the kernel's time for it; none lost between frames. By the kernel's sequencer, neither JACK nor a library ([why](../../../decisions.md#ui-input-and-localisation)). Its Linux code is on
  [J84's list](../../01-to-do/runtime-and-platform/p3-dl-j84-linux-only-code-for-the-windows-port.md).
- **[One clock](../../../audio.md#the-time-of-a-note)** for a note and the music's place, `AudioSystem::PlayPositionAt`, for a time gone by or to come, with what it is exact to.
- **Tempo**, `Time::MusicClock`: where the music is in crotchets and when it will be at a place, set by whoever leads, the engine or another. A follower sets it, and as yet no leader but the suite.
- **Input that is fed**: messages by `MidiInput::Feed`, and a mixer with no device whose clock is the seconds it has mixed.
- **[Following another's clock](../../../ui.md#following-anothers-clock)**, `Input::MidiFollower`: one port's MIDI clock, with start, stop, continue and song position, into a `MusicClock`; on or stopped as the clock falls silent, by the game's choice.
- **The sound lab** shows notes and pedals as they come, by M, and each clock that comes, with its tempo, whether it is locked, and its beat.

**Met by test**, by the suites `input`, `audio`, `time` and `sample-sound-lab`, an instrument being a port the suite makes:

- 5000 messages far faster than a cable brings them, with nobody taking them, came whole and in order, stamped 0.6 µs after they were sent or less (median) and 64 at worst, in nine runs.
- A port was waited for, and pulled out and put back three times.
- On the user's machine the ports are listed by their names, and `MidiSport 4x4 MIDI 1` opened and was listened to for three seconds, with nothing played on it.

## What remains

### The user's instruments

Nothing has yet been played on a real instrument. The Roland FP-30X by its USB cable, and the Korg Triton's MIDI out into any input of the MidiSport, then, with each:

1. `scripts/sound-lab.sh`, and press M. The line at the top left names the ports. *Midi Through* is the kernel's own, and stays silent.
2. Play a note, let it go, press the pedal and let it go. Each is a line: its time in seconds, how hard, and *Shown after*, how old it was when the frame took it, which should be
   under two frames' time. *After last* is the milliseconds since the note struck before.
3. Play a run as fast as you can, and a chord. No note is missing, and a chord's are a millisecond or so apart, the cable bringing one at a time.
4. Pull the Roland's USB out, and then the MidiSport's: *(unplugged)* comes beside its ports. Put it back: that goes within a second or two, and notes come again.
5. Press M again: music plays, and *In the music* says where in it each note was struck. Leave it for ten seconds, and read how near their time the sound card's blocks come. Tell us that number: it is the one
   that could not be measured here.
6. Press M again: it is off. With both out, M says there is no port, or names *Midi Through* alone.

### JACK, for playing and for listening

JACK asked for by name as the output, where today miniaudio picks; the interface's inputs opened by channel; and their samples given in blocks to a listener on the audio thread, which neither
allocates nor waits. What comes in is also played out through the mixer in the block it came in, on a bus of its own, with a place on the way for a game's effects. What is listened
to is taken before them, so a game judges the clean signal and the player hears the treated one (the user's, 2026-12-30). Samples are fed as messages are. A piano may send MIDI and sound at once, so the two are set
against each other too.

Learnt for it on 2026-12-30, in the sources of miniaudio 0.11.26 (the pinned copy), PipeWire 1.6.12 and Linux 6.18:

- **miniaudio's JACK has one device**, the default, and refuses any other. It makes a port for each physical one there is as it opens, and joins them in order as it starts, so no interface or channel can be chosen.
  It counts the ports once to make its own and walks them again to join them: an interface plugged in between is past the end of its list.
- **Its duplex is late by two blocks.** What is captured goes through a buffer begun two periods ahead (`ma_duplex_rb_init`), though JACK gives input and output in one call. So hearing an input as it is
  played wants a JACK client of ours, loaded with `dlopen`, which calls `ma_engine_read_pcm_frames` in its own callback. That is what the mixer's device callback does now (`AudioState::OnDevice`), its clock with it.
- **The time of a block** is `jack_get_cycle_times`, in microseconds of the steady clock (`jack_get_time` is `CLOCK_MONOTONIC`), which is a note's clock too. What a sample was caught at is that less the port's
  capture latency (`jack_port_get_latency_range`), and what is heard is later by the playback's: that would tell a game what it now has to have the player tap for.
- **The block is PipeWire's to choose**: 1024 frames here, 21.3 ms, from 32 to 2048 as programs ask. `PIPEWIRE_LATENCY` in the environment or `jack_set_buffer_size` asks for fewer.
- **The user's Scarlett** is two ports each way, `capture_FL` and `capture_FR`, `playback_FL` and `playback_FR`, all at 48 kHz.
- **The user's instruments** are a Roland FP-30X, whose one USB port carries MIDI and sound
  ([Roland](https://www.roland.com/global/products/fp-30x/specifications/)), and a Korg Triton, which goes through the MidiSport. The Roland's sound over USB is untried on Linux.
- **PipeWire's JACK library leaks at exit**, 34 allocations a client, which is why `devenv.nix` keeps miniaudio from falling through to it. A sanitised run that opens JACK needs an answer; the suites, which are fed, do not.

### MIDI output

For backing parts and to keep other gear in time (the user's, 2026-12-30). A port is opened to send as one is to listen, and a message given with the time at which it is to go.
The kernel sends it then, whatever the frame is doing ([how](../../../decisions.md#ui-input-and-localisation)).

- **Backing parts**, which the Triton, a synthesiser, could play: notes, releases, controllers and programme changes on any channel, given ahead against the music's place (`MusicClock::TimeOf`), and taken back if the music stops, jumps or changes tempo.
- **Keeping gear in time**: MIDI clock, 24 a crotchet, with start, stop, continue and song position, led by the music's clock. Its steadiness matters more than its delay, so each tick has its time from the
  clock and never from a frame. The kernel's timer is asked for 6250 a second, its most: at the 1000 it has unasked a tick is out by up to 0.84 ms, and then by 0.16.
- **What is heard from the engine and from an instrument** playing its MIDI are late by different amounts, so the offset between the two is a setting a player can turn.
- **No note is left sounding**, since a real instrument would go on. As a port is closed or the game ends, what waits is taken back and each note that sounds is let go. A client that dies takes its queue with it and the
  kernel lets nothing go for it, so a crash's handler has to write the releases itself, which a signal's handler may. `kill -9` can only be answered by another process that watches: to settle.
- Nothing is sent to the user's own instruments before they say so. The suite sends to a port it makes itself.

### Following another's clock: what goes by it

The clock is followed. What is left is to have what the engine plays go by it as by its own: its music, the sounds it has set times for, and MIDI out to other gear, which is
to refuse a port that is followed, so that nothing follows itself. The engine leads or follows by a setting (the user's, 2026-12-30).

**To settle:** a recording changes its speed by resampling, which the mixer has (`SetPitch`) and which moves its pitch, a semitone for 6 % and 17 cents for 1 %; or by stretching,
which keeps the pitch, softens what is struck, and needs a stretcher we have not got.

### The user's drum machine

No real gear's clock has been followed yet. Its MIDI out goes into any input of the MidiSport, and it is set to send MIDI clock (*clock out*, *sync out* or *master* in its MIDI settings). Then:

1. `scripts/sound-lab.sh`, and press M. A line with a small lamp comes for the port as soon as it ticks, which for some gear is only once it plays: its tempo, *not locked*, and *locked* within half a crotchet.
   The tempo should be the one set on the machine, and hold still to the tenth, or nearly.
2. Press start on it. The beat counts from 1, and the lamp lights on each beat, with the machine's own.
3. Turn its tempo slowly, then make it jump, by tap or by another pattern. The number follows, *not locked* for a moment at a jump, and the lamp is still on the beat after it.
4. Stop: *waiting for its start*. Continue, if it has that: the beat goes on from where it was, and with start from 1.
5. Pull its MIDI cable as it plays: within half a second *not locked*, a warning in the terminal, and the beat goes on. Put it back: *locked*, and still on the beat.
6. Leave it for five minutes: the lamp is still with it.

Tell us what the machine is, how far the tempo shown is from its own, and whether the lamp was ever off the beat.

**Done when**

- on the user's machine, the Roland's notes, releases and pedal arrive with their times by USB, through being unplugged and put back, and the Triton's through the MidiSport, and the Scarlett's input arrives with no block dropped in ten minutes;
- the Scarlett's input is heard through the mixer, with a plain gain in the effects' place, while the listener gets the samples without it;
- the delay from input to output is measured by a cable from one to the other, and written here with the device, the rate and the buffer;
- a note sent at a given time leaves within what is measured, the jitter of a MIDI clock is measured and written, and every note still sounding is ended when the port is closed, the game ends, or it crashes as far as can be;
- a fed clock with real jitter is followed, and one whose tempo changes, with the error in milliseconds measured and written (met), and the user's own gear is;
- with no JACK and no MIDI device the shell starts as it does now, with a warning only if one was asked for;
- the suites cover all of it by what is fed, and the [sound lab](../../../../source/samples/sound-lab) shows notes and an input's level, as the consumer that is not a game's;
- [audio](../../../audio.md) and [scope](../../../scope.md#audio) say so.
