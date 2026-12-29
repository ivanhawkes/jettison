---
title: 'Instruments by JACK and MIDI'
description: 'Live audio in through JACK, and MIDI input'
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

Asked for by Oddkind (its cards K10 and K08), a game that hears people play and judges their timing. The engine only plays sound now, and has no MIDI. ASIO is not
wanted: JACK serves (the user's, 2026-12-30).

## What to build

MIDI first, since Oddkind starts with a piano. Either part is of use without the other.

1. **MIDI input.** The ports there are, by name; one opened, and kept through being unplugged and put back. Notes on and off with their strength, the pedals, and any
   other message as its bytes, each with its time. None is lost between frames, however long a frame takes.
2. **JACK, for playing and for listening.** JACK asked for by name as the output, where today miniaudio picks; the interface's inputs opened by channel; and their samples given in blocks to a listener on the
   audio thread, which neither allocates nor waits.
3. **What comes in, heard.** An input played out through the mixer in the block it came in, on a bus of its own, with a place on the way for a game's effects. What is listened to is taken before
   them, so a game judges the clean signal and the player hears the treated one (the user's, 2026-12-30).
4. **One clock.** A note, a block of input and a place in the music (`AudioSystem::PlayPosition`) can be set against each other, in samples. A game that judges
   timing rests on this, so what it is exact to is measured and documented. A piano may send MIDI and sound at once, so both are open together and are set against each other too.
5. **Input that is fed.** MIDI messages and samples given by a test or a game in place of a device, so that suites need no hardware and a recorded performance can be put through again.

What is a right note, a late one or a chord is the game's.

## Facts checked

On 2026-12-30, in the sources named.

- **miniaudio 0.11.26** (`miniaudio.h`, the pinned copy) has a JACK backend with capture and duplex, and loads `libjack.so` at run time. It registers audio ports alone, so MIDI needs a client of its own or a library.
- **Its JACK capture asks for every physical port**, and makes a channel of each. How one interface's inputs are chosen from several has to be found out.
- **JACK gives each MIDI event a sample index** in its block (`jack_midi_event_t::time`, `midiport.h` of jackaudio/headers), which is what the one clock wants.
- **libremidi** (v5.4.3, January 2026) is C++20, for JACK, ALSA and PipeWire among others, under BSD 2-clause and MIT. **RtMidi** (6.1.0, October 2026) is MIT.
- **The user's machine** has PipeWire with its JACK layer on, a Focusrite Scarlett 2i2 and an M-Audio MidiSport 4x4. The instruments are a Roland FP-30X, whose one USB port carries MIDI and sound
  ([Roland](https://www.roland.com/global/products/fp-30x/specifications/)), and a Korg Triton, which goes through the MidiSport. The Roland's sound over USB is untried on Linux.

## To settle

- **The MIDI library.** libremidi looks the best fit by the [dependency rules](../../../coding-standards.md#dependencies); whether it hands on JACK's own sample index is to be read in its source first. Otherwise, a
  small JACK client of our own.
- **PipeWire's JACK library leaks at exit**, 34 allocations a client, which is why `devenv.nix` keeps miniaudio from falling through to it. A sanitised run that opens JACK needs an answer.
- **One duplex device, or two devices.** One keeps input and output in step, which hearing an input as it is played asks for; the mixer opens its own playback device now.
- **MIDI out.** Not asked for yet, but the Triton is a synthesiser, and could play a song's other parts if it were sent them. A library chosen now should not rule it out.
- **Where MIDI lives:** in `audio`, whose clock it needs, or in `input`.

**Done when**

- on the user's machine, the Roland's notes, releases and pedal arrive with their times by USB, through being unplugged and put back, and the Triton's through the MidiSport, and the Scarlett's input arrives with no block dropped in ten minutes;
- the Scarlett's input is heard through the mixer, with a plain gain in the effects' place, while the listener gets the samples without it;
- the delay from input to output is measured by a cable from one to the other, and written here with the device, the rate and the buffer;
- with no JACK and no MIDI device the shell starts as it does now, with a warning only if one was asked for;
- the suites cover both by what is fed, and the [sound lab](../../../../source/samples/sound-lab) shows notes and an input's level, as the consumer that is not a game's;
- [audio](../../../audio.md) and [scope](../../../scope.md#audio) say so.
