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

Then sound, by JACK.

- **[JACK as the output](../../../audio.md#by-jack)**, `Output::Jack`, asked for by `--jack` or `audio.output: jack` and by nothing else. A client of our own, out and in by one callback, and neither miniaudio's nor two devices ([why](../../../decisions.md#audio)).
- **[Live input](../../../audio.md#live-input)**, `AudioSystem::OpenLive`: inputs chosen by their ports' names, waited for and taken up again as their card comes back. A listener on the mixing thread has the clean samples, then treats what the player hears, in the block they came in, on a bus of its own that starts silent.
- **When it was played**: a block has the time it was caught at, by the clock of a note's, with the input's delay as JACK reports it taken off, and `OutputDelay` says the output's. `AudioCounters::dropped` counts the blocks JACK ran without us.
- **Input that is fed**, by `FeedLive`, and a JACK of the suite's own that covers the client with no server.
- **The sound lab** listens to an input by I, hears it by O, has a gain in the effects' place, says JACK's delays, and measures them by a cable by K.

**Met by test**, by the suites `input`, `audio`, `time` and `sample-sound-lab`, an instrument being a port the suite makes:

- 5000 messages far faster than a cable brings them, with nobody taking them, came whole and in order, stamped 0.6 µs after they were sent or less (median) and 64 at worst, in nine runs.
- A port was waited for, and pulled out and put back three times.
- What JACK is given is what is mixed with no device, to the bit, by cycles of 1 to 3000 frames, and what comes in is heard in the same cycle, a frame late by master's resampler. With no input open, or one that is open and unheard, the mix is the same to the bit.
- By PipeWire's own JACK, against a server of ours with a card that is not real, the lab's click came back after 1025 frames at blocks of 1024: the server's one block and the mixer's one frame. No block was dropped in the seven minutes, on a busy machine.
- With no JACK to reach the lab starts as it does without, and says so in a warning only if JACK was asked for.
- An input was opened and closed 200 times as another thread ran JACK's cycles, and none was heard from after it was closed.
- On the user's machine the ports are listed by their names, and `MidiSport 4x4 MIDI 1` opened and was listened to for three seconds, with nothing played on it.

## What remains

### The user's instruments

Nothing has yet been played on a real instrument. They are a Roland FP-30X, whose one USB port carries MIDI and sound ([Roland](https://www.roland.com/global/products/fp-30x/specifications/)), and a Korg Triton. The Roland by its USB, and the Triton's MIDI out into any input of the MidiSport, then:

1. `scripts/sound-lab.sh`, and press M. The line at the top left names the ports. *Midi Through* is the kernel's own, and stays silent.
2. Play a note, let it go, press the pedal and let it go. Each is a line: its time in seconds, how hard, and *Shown after*, how old it was when the frame took it, which should be
   under two frames' time. *After last* is the milliseconds since the note struck before.
3. Play a run as fast as you can, and a chord. No note is missing, and a chord's are a millisecond or so apart, the cable bringing one at a time.
4. Pull the Roland's USB out, and then the MidiSport's: *(unplugged)* comes beside its ports. Put it back: that goes within a second or two, and notes come again.
5. Press M again: music plays, and *In the music* says where in it each note was struck. Leave it for ten seconds, and read how near their time the sound card's blocks come. Tell us that number: it is the one
   that could not be measured here.
6. Press M again: it is off. With both out, M says there is no port, or names *Midi Through* alone.

### The user's guitar, microphone and a cable

Nothing has yet come in by a real card. The Scarlett first: its *direct monitor* off, or all is heard twice.

**The delay**, by a cable from one line output at the back to input 1 at the front, that input set to *LINE*, and the monitors off or unplugged:

1. `scripts/sound-lab.sh --jack`. The terminal says *Playing through JACK at 48000 Hz*. If it says *No JACK* instead, tell us the words after it.
2. Press I until the line at the foot of the screen names the input the cable is in, `Scarlett 2i2 USB:capture_FL` for the first.
3. Turn the Scarlett's volume and that input's gain half way up, and press K. A click goes out, and half a second later the last line says how long it was coming back, and what JACK says it should be. Press K three times: it should be the same each time to a frame or two.
   If it says the click did not come back, turn both up.
4. Quit, and do it again as `PIPEWIRE_LATENCY=128/48000 scripts/sound-lab.sh --jack`, which asks PipeWire for shorter blocks for as long as the lab runs.
5. Tell us both lines of each. JACK says 53.33 ms for the first and 16.00 for the second, if nothing else asks for another block.

**Ten minutes without a drop.** With the input still open, read the number of *blocks dropped*, which may have gone up by one or two as the input was opened. Leave the lab for ten minutes, walking about in it for some of them, and read it again: it is the same. Once with the 128 frames too.

**Hearing yourself, with headphones on and the monitors off**, since a microphone heard by speakers howls:

1. The guitar in input 1, set to *INST*, or a microphone in it. Press I until that input is named, and play: the meter moves, and the loudest does not reach its end.
2. Press O. You hear yourself through the mix. Press = and - for the gain: the meter stays as it was, since it is of what came in and the gain is where a game's effects would be.
3. With 1024 frames it is heard late, some 53 ms, and with the 128 it should feel at once, or nearly. Tell us whether it does.
4. Pull the Scarlett's USB out and put it back: *(unplugged)* comes and goes, and you hear yourself again. Tell us if the sound itself does not come back.
5. Press I until nothing is named. Each input starts unheard, whatever the last was.

**The Roland by USB**, whose one cable carries its sound too: if Linux has it as a card, its two channels are among the inputs that I goes through. That is untried.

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
