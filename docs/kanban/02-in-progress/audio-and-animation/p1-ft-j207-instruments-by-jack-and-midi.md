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
- **The sound lab**'s own music goes by its clock, or by one that comes; L plays drums over a chord, and [ and ] turn the tempo.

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
- On the user's machine the ports are listed by their names, and `MidiSport 4x4 MIDI 1` opened and was listened to for three seconds, with nothing played on it.

## What remains

### The user's instruments

Nothing has yet been played on a real instrument. They are a Roland FP-30X, whose one USB port carries MIDI and sound ([Roland](https://www.roland.com/global/products/fp-30x/specifications/)), and a Korg Triton. The Roland by its USB, and the Triton's MIDI out into any input of the MidiSport, then:

1. `scripts/sound-lab.sh`, and press M. The line at the top left names the ports. *Midi Through* is the kernel's own, and stays silent.
2. Play a note, let it go, press the pedal and let it go. Each is a line: its time in seconds, how hard, and *Shown after*, how old it was when the frame took it, which should be
   under two frames' time. *After last* is the milliseconds since the note struck before.
3. Look at the piano at the foot of the screen, on the left, as you play: each key is lit while you hold it, brighter for one struck harder, and the pedals' lamps with your feet. On the Triton turn the joystick and change the programme: the bars move, and the programme is named. Tell us what does not show.
4. Play a run as fast as you can, and a chord. No note is missing, and a chord's are a millisecond or so apart, the cable bringing one at a time.
5. Pull the Roland's USB out, and then the MidiSport's: *(unplugged)* comes beside its ports. Put it back: that goes within a second or two, and notes come again.
6. Press M again: music plays, and *In the music* says where in it each note was struck. Leave it for ten seconds, and read how near their time the sound card's blocks come. Tell us that number: it is the one
   that could not be measured here.
7. Press M again: it is off. With both out, M says there is no port, or names *Midi Through* alone.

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

**Whether the desk would howl**, before anything is heard. A desk that sends the computer's sound back to the input goes round and round, louder each time. All as you mean to use it, monitors turned low, and nothing playing:

1. Press I until the input is named that the desk's send comes in by, and press K. A quiet click goes out.
2. *The click did not come back* is what is wanted: nothing sends the output to this input. If it says *What goes out comes back to this input at -6 dB*, it will howl from a gain of about +6 dB on. On the Mackie turn down the AUX send of the channel that the computer comes in by, and press K again, until it does not come back.
   With *Too much else comes in to tell*, stop what plays.
3. Do it with the microphone's own input too, the speakers as loud as you mean to have them. Tell us the lines.

**Hearing yourself, with headphones on and the monitors off**, since a microphone heard by speakers howls:

1. The guitar in input 1, set to *INST*, or a microphone in it. Press I until that input is named, and play: the meter moves, and the loudest does not reach its end.
2. Press O, and read what it warns of. Nothing plays yet. Press O again: you hear yourself through the mix, quiet at first and whole after a second. If it says *Howling: cut*, do as it says; if you were only playing loud, tell us what. Press = and - for the gain: the meter stays as it was, since it is of what came in and the gain is where a game's effects would be.
3. With 1024 frames it is heard late, some 53 ms, and with the 128 it should feel at once, or nearly. Tell us whether it does.
4. Pull the Scarlett's USB out and put it back: *(unplugged)* comes and goes, and you hear yourself again. Tell us if the sound itself does not come back.
5. Press I until nothing is named. Each input starts unheard, whatever the last was.

**The Roland by USB**, whose one cable carries its sound too: if Linux has it as a card, its two channels are among the inputs that I goes through. That is untried.

### The user's Triton and piano, sent to

Nothing has yet been sent to a real instrument. The lab sends to none until N chooses it, and then nothing until B or C. Turn each instrument's volume down first.

**The Triton following the clock.** A MIDI out of the MidiSport into the Triton's MIDI in, and the Triton's MIDI out into the MidiSport's input of the same number, or unplugged: by another number its clock could come back and be followed. In its global MIDI settings its clock is set to external MIDI.

1. `scripts/sound-lab.sh`, and press N until the line at the top left names that port of the MidiSport. The line says pattern off, clock off. If C is refused later, since the Triton's own clock is followed, set that to external and press M until it is off.
2. Choose a pattern, a song or an arpeggio on the Triton, and press C. The lab's music begins. The Triton shows 120, or nearly, and starts by itself; an arpeggio wants keys held.
3. Listen for a minute to the two together. If the Triton is behind, press the comma until it is not, and if it is ahead, the full stop. Tell us the number.
4. Press C: the Triton stops. Press it again: the music begins again, and the Triton with it.
5. Close the lab with the clock on: the Triton stops.

**The piano playing the pattern.** The Roland by its USB.

1. Press N until the line names the Roland, and press B. It plays a note each half second, up and down four chords, in time with the lab's music, and the keys on the right of the screen show each as it goes.
2. Turn the delay as above, and tell us its number.
3. Press B as a note sounds: it stops at once. Again, and close the lab as one sounds: that stops too.
4. Again, and pull the USB out, and put it back: within a second or two it plays on, in time.
5. Heard and played on at once: press M, and play along with the pattern. What you play is on the left at the foot of the screen and what is sent on the right, and none of yours is missing. Take your hands off: if the left lights by itself, the piano sends back what it is sent. Tell us whether it does.
6. With both on, press the key that the pattern holds, and tell us whether its release cuts your note short.

### Music at another tempo, by the user's ear

1. `scripts/sound-lab.sh`, and press L: drums over a held chord, at their own tempo.
2. Press ] once and again, up to 1.25, and [ down to 0.8. Each press bends it to the new tempo with no click, a beat lost or a beat doubled, and its pitch goes with it. Tell us from which number on the pitch is wrong to you: it is from there that a game would want a stretcher.
3. With N and C the Triton follows it as it is turned.
4. With the drum machine leading, as below, and M pressed, the drums of L go by it: on its beat, silent when it stops, and on from where it was at a continue. Tell us whether the two are ever apart to the ear, with `--jack`, since any other output's own delay is not known.

The engine has no way to give a sound a time of its own yet (a click on a beat to come), so there is nothing else of it that could go by a clock.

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
- a note sent at a given time leaves within what is measured, the jitter of a MIDI clock is measured and written, and every note still sounding is ended when the port is closed, the game ends, or it crashes as far as can be (met, to the suite's own port), and the user's instruments do as above;
- a fed clock with real jitter is followed, and one whose tempo changes, with the error in milliseconds measured and written (met), and the user's own gear is;
- with no JACK and no MIDI device the shell starts as it does now, with a warning only if one was asked for;
- the suites cover all of it by what is fed, and the [sound lab](../../../../source/samples/sound-lab) shows notes and an input's level, as the consumer that is not a game's;
- [audio](../../../audio.md) and [scope](../../../scope.md#audio) say so.
