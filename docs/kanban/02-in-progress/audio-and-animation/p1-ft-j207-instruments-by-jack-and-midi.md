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
- **Tempo**, `Time::MusicClock`: where the music is in crotchets and when it will be at a place, set by whoever leads, the engine or another.
- **Input that is fed**: messages by `MidiInput::Feed`, and a mixer with no device whose clock is the seconds it has mixed.
- **[Following another's clock](../../../ui.md#following-anothers-clock)**, `Input::MidiFollower`: one port's MIDI clock, with start, stop, continue and song position, into a `MusicClock`; on or stopped as the clock falls silent, by the game's choice.
- **The sound lab** shows notes and pedals as they come, by M, and each clock that comes, with its tempo, whether it is locked, and its beat.

Then sound, by JACK.

- **[JACK as the output](../../../audio.md#by-jack)**, `Output::Jack`, asked for by `--jack` or `audio.output: jack` and by nothing else. A client of our own, out and in by one callback, and neither miniaudio's nor two devices ([why](../../../decisions.md#audio)).
- **[Live input](../../../audio.md#live-input)**, `AudioSystem::OpenLive`: inputs chosen by their ports' names, waited for and taken up again as their card comes back. A listener on the mixing thread has the clean samples, then treats what the player hears, in the block they came in, on a bus of its own that starts silent.
- **When it was played**: a block has the time it was caught at, by the clock of a note's, with the input's delay as JACK reports it taken off, and `OutputDelay` says the output's. `AudioCounters::dropped` counts the blocks JACK ran without us.
- **Input that is fed**, by `FeedLive`, and a JACK of the suite's own that covers the client with no server.
- **The sound lab** listens to an input by I, hears it by O, has a gain in the effects' place, says JACK's delays, and measures them by a cable by K.
- **Hearing an input is made safe to try** (the user's, 2026-12-30): the first O warns of a howl and plays nothing, the second comes up from 20 dB down in a second, [a howl is cut](../../../sample-game.md#the-sound-lab), and K tells by a quiet click whether the output comes back to the input, how loud, and from what gain on it would howl.

Then MIDI sent, for backing parts and to keep other gear in time (the user's, 2026-12-30).

- **[MIDI output](../../../ui.md#midi-output)**, `Input::MidiOutput`: parts by their places in the music, on any channel, and a clock with start, stop, continue and song position, by a `MusicClock` the engine leads or one that is followed; taken back and given again as that stops, jumps or changes tempo ([why so](../../../decisions.md#ui-input-and-localisation)).
- **A delay for each port**, early or late. **Both ways on one port**, a piano heard and played on at once; but its clock is either followed or led, and the reason is said.
- **No note left sounding** as a port or the game ends or it crashes, by `Platform::AtSuddenEnd`. `kill -9` leaves what was struck sounding.
- **The sound lab** sends to a port chosen by N: a pattern by B, a clock by C, earlier and later by the comma and the full stop.
- **MIDI seen at a glance** (the user's, 2026-12-30): in [the sound lab](../../../sample-game.md#the-sound-lab) the keys held, channels, pedals, bend and modulation, and the last other message in words, what is received apart from what is sent.

Then recorded music by whichever clock (the user's, 2026-12-30).

- **[Music by a clock](../../../audio.md#music-by-a-clock)**, `AudioSystem::SetMusicClock`: a piece that says its tempo and first beat, by `defs/music`, is played at the clock's tempo and place, whether the engine leads or a `MidiFollower` does. Resampled, so its pitch goes with it ([why](../../../decisions.md#audio)); small errors taken up slowly, and a jump only where the clock has one.
- **[A game's own stretcher](../../../audio.md#a-games-own-stretcher)**, `Audio::MusicStretcher`: a game that wants the pitch kept gives `PlayMusic` one, which is handed the piece's frames and says its delay, and the engine keeps it on the clock. The engine has none itself, being one sort of game's want (the user's question, 2026-12-30). A worked example with a library is on the branch `j207-music-stretched`, which is not to be merged.
- **[Sounds at a set time](../../../audio.md#sounds-at-a-set-time)**, `Audio::Due`: a tick, a count-in or a drum given ahead by a time or a place in the music, heard to the sample, moved as the clock's tempo is, and taken back by `Stop`.
- **The sound lab**'s own music goes by its clock, or by one that comes; L plays drums over a chord, U a metronome's tick on the beat, and [ and ] turn the tempo.

**Met by test**, by the suites `input`, `audio`, `time`, `platform` and `sample-sound-lab`, an instrument being a port the suite makes:

- 5000 messages far faster than a cable brings them, with nobody taking them, came whole and in order, stamped 0.6 µs after they were sent or less (median) and 64 at worst, in nine runs.
- A port was waited for, and pulled out and put back three times.
- What JACK is given is what is mixed with no device, to the bit, by cycles of 1 to 3000 frames, and what comes in is heard in the same cycle, a frame late by master's resampler. With no input open, or one that is open and unheard, the mix is the same to the bit.
- By PipeWire's own JACK, against a server of ours with a card that is not real, the lab's click came back after 1025 frames at blocks of 1024: the server's one block and the mixer's one frame. No block was dropped in the seven minutes, on a busy machine.
- With no JACK to reach the lab starts as it does without, and says so in a warning only if JACK was asked for.
- An input was opened and closed 200 times as another thread ran JACK's cycles, and none was heard from after it was closed.
- 14,400 ticks given ahead in five minutes went at most 0.24 ms late, and following another's clock that jitters by 1 ms, 0.86 ([the figures](../../../ui.md#midi-output)).
- Every note of a part went once and was let go, by 30 random runs of stops, jumps, tempos, delays and long frames, and at a port's closing, a crash, an abort, SIGINT, SIGTERM and SIGHUP.
- An input whose own sound was fed back to it, 11 to 200 ms later and 1.2 to 6 times as loud, by one pitch or all, was cut in each of 18 ways and let nothing out over 3 dB under full scale. It had come to that for 0.4 s or less by then, but for the slowest, 1.2 times as loud each 200 ms: 1.3 s. A held chord and a struck one, a note with a tremolo, drums and a swelling roll, their peaks at full scale, were not cut in 12 s of each.
- Music by a clock had its beats within 0.01 ms of a steady one's at 0.8 to 1.25 of its tempo, 0.32 of one that jitters by 1 ms, and 2.0 through steps and ramps between 100 and 140 a minute, [and was back on it after](../../../audio.md#music-by-a-clock); by the suite's JACK as each beat left the card, 200 ms of delay counted. With no clock it is its file, to the bit. A plain stretcher of the suite's was within 0.1 ms, at four delays up to 8192 frames and 0.8 to 2 times the tempo.
- A sound at a set time was at its sample, by blocks of 1 to 4096 frames and by the suite's JACK with 200 ms of delay; on the beat to 0.08 ms at worst through the same steps and ramps, and 1.8 of a clock that jitters by 1. The lab's metronome was on every crotchet to the sample as the tempo was turned.
- On the user's machine the ports are listed by their names, and `MidiSport 4x4 MIDI 1` opened and was listened to for three seconds, with nothing played on it.

## What remains

The user's own steps, and nothing else: a quarter of an hour in one sitting. No real instrument, input or gear has been met yet. What is to be written down is marked **Tell us**.

**Set up first.** The Roland FP-30X by its USB. The Triton's MIDI out into an input of the MidiSport, and the MidiSport's output of the same number into the Triton's MIDI in: by another number its clock could come back and be followed. The guitar in the Scarlett's input 1, set to *INST*, its *direct monitor* off. Every volume low.

### 1. Start

1. `PIPEWIRE_LATENCY=128/48000 scripts/sound-lab.sh --jack`. The terminal says *Playing through JACK at 48000 Hz*. **Tell us** the words after it if it says *No JACK*.
2. Press I, time after time, to go through the inputs, and stop at the guitar's, `Scarlett 2i2 USB:capture_FL` or the like. Do not press O yet. **Tell us** whether the Roland is among the inputs.
3. Leave that input open: the last line at the foot of the screen counts the *blocks dropped* since it was opened, and is read in part 4.

### 2. The Roland

1. Press M. The ports are named at the top left. Play a note, a run as fast as you can, a chord, and the pedals. Each is a line, and the piano at the foot of the screen, on the left, shows it. **Tell us** the largest *Shown after*, and anything that is missing.
2. Press M again: music. Play to it for ten seconds. **Tell us** how near their time the sound card's blocks come, at the top left.
3. Press N until the line names the Roland, and B: it plays a note each half second, shown on the right. Press the comma or the full stop until it is in time with the music. **Tell us** that number.
4. Play along with it, then take your hands off. **Tell us** whether the left lights by itself, and, of a key that both of you hold, whether its release cuts your note short.
5. Pull its USB out as it plays, and put it back: *(unplugged)* comes and goes, and it plays on in time.
6. Press B as a note sounds: it stops at once.

### 3. The Triton

1. Play a note, turn the joystick and change the programme: the left piano shows all three. **Tell us** what does not show.
2. Set its clock to external MIDI in its global settings, choose a pattern or a song, and press N until the line names its port. Press L for the drums, U for a metronome on them, and C: the Triton starts, at 120 or nearly.
3. Listen to the drums and the metronome. **Tell us** whether the tick sits on the drums. Then to the Triton: press the comma or the full stop until it does too. **Tell us** that number.
4. Press ] up to 1.25 and [ down to 0.8. The drums, the tick and the Triton go together, with no click and no beat lost. **Tell us** from which number on the drums' pitch, which goes with the tempo, is wrong to you. Come back to 1.
5. Press C twice: it stops, and starts again with the music. Press C once more, so that it is off.
6. Now it leads: set its clock to internal and to send MIDI clock, and start it; or put the drum machine's MIDI out in its place, and start that. Its line at the top left says its tempo and *locked*, a lamp lights on its beat, and the drums of L go by it. Turn its tempo slowly, then at once; stop it, and continue.
   **Tell us** which machine it was, how far the tempo shown is from its own, and whether the lamp or the drums were ever off its beat.
7. Pull that MIDI cable as it plays, for a second: *not locked*, and the beat goes on; put back, it is *locked* and still on the beat.
8. Stop it, and press L and U so that nothing plays.

### 4. The desk, before anything is heard of an input

1. Read *blocks dropped*, ten minutes or more after the input was opened. **Tell us** the number.
2. The desk as you mean to use it, and the monitors turned low. Press K. *The click did not come back* is what is wanted. If it says *What goes out comes back to this input at -6 dB*, it would howl from a gain of about +6 dB on: on the Mackie turn down the AUX send of the channel the computer comes in by, and press K again.
3. The same for the input the desk's send comes in by, and the microphone's, by I. **Tell us** the line of each.

### 5. The guitar

1. Headphones on and the monitors off. Press I until the guitar's input is named, and play: the meter moves, and does not reach its end.
2. Press O, read what it warns of, and press O again: you hear yourself, whole after a second. Press = and -: you are louder and softer, and the meter stays as it was. **Tell us** whether it feels at once, and if it says *Howling: cut* as you only play loud, what you played.
3. Pull the Scarlett's USB out and put it back. **Tell us** if you do not hear yourself again.
4. Last, the delay. A cable from one of the Scarlett's line outputs into input 1, now set to *LINE*, its volume and gain half way up, and press K three times. **Tell us** the line, and whether it was the same each time to a frame or two. JACK says 16.00 ms.
5. Press B with the Roland named by N, and close the lab as a note sounds: the note ends.
6. `scripts/sound-lab.sh --jack`, without the rest, I to the same input, and K three times. **Tell us** the line. JACK says 53.33 ms.

**Done when**

- on the user's machine, the Roland's notes, releases and pedal arrive with their times by USB, through being unplugged and put back, and the Triton's through the MidiSport, and the Scarlett's input arrives with no block dropped in ten minutes;
- the Scarlett's input is heard through the mixer, with a plain gain in the effects' place, while the listener gets the samples without it;
- the delay from input to output is measured by a cable from one to the other, and written here with the device, the rate and the buffer;
- a note sent at a given time leaves within what is measured, the jitter of a MIDI clock is measured and written, and every note still sounding is ended when the port is closed, the game ends, or it crashes as far as can be (met, to the suite's own port), and the user's instruments do as above;
- a fed clock with real jitter is followed, and one whose tempo changes, with the error in milliseconds measured and written (met), and the user's own gear is;
- with no JACK and no MIDI device the shell starts as it does now, with a warning only if one was asked for;
- the suites cover all of it by what is fed, and the [sound lab](../../../../source/samples/sound-lab) shows notes and an input's level, as the consumer that is not a game's;
- [audio](../../../audio.md) and [scope](../../../scope.md#audio) say so.
