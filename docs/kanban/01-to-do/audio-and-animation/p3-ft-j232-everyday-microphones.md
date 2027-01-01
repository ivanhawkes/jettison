---
title: 'Everyday microphones'
description: 'Any sound card heard, and low delay left alone'
date: '2027-01-01'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: null
    references:
        - p1-ft-j207-instruments-by-jack-and-midi
        - p6-ft-j231-speaking-to-a-model
---

A microphone heard on any player's machine, with no JACK and nothing to set up: for speaking, and not for playing along. Sound out is so already, by miniaudio. The user's word (2027-01-01) is that [low delay comes first](../../../decisions.md#audio): this may cause that path no grief.

<!--more-->

## What remains

- **Capture by miniaudio,** which the engine has: PulseAudio on Linux, which PipeWire answers, else ALSA; on Windows WASAPI shared with other programs, with the port ([J84](../runtime-and-platform/p3-dl-j84-linux-only-code-for-the-windows-port.md)). Never miniaudio's own JACK.
- **Asked for as what it is:** a game asks for a microphone to speak into, or for an [instrument](../../../audio.md#live-input). The first is this. The second is JACK, and where there is no JACK the game is told so, and is never given this in its place without a word.
- **The devices by name,** the system's default first, and which one is a setting of the player's. One pulled out is silence, with a word, until it is back.
- **What it gives** is the sound in blocks, one channel, at the rate asked for (16 kHz for speech), by a ring to the game's thread. It is not in the mix and not heard: hearing oneself is the other path's. So the two clocks of a microphone and a speaker never have to agree.
- **Open only while it listens,** as the system shows the player that a microphone is in use.
- **Nothing special for Bluetooth:** its delay is long and its sound drops to a telephone's while its microphone is open. Whoever uses it does not mind, so it only has to work (the user's, 2027-01-01).
- **Opened and closed off the frame's thread,** since a device may take a second to answer.

## What keeps low delay whole

- It has a device, a thread and a context of its own, and shares with the mixer no lock, no buffer and no callback. Its thread is never a real-time one.
- It asks for large blocks, so that it never has the sound server change the block that JACK's programs run by. To be seen on PipeWire and not assumed, with a capture on the same card and on another.
- **Tested:** the mix is the same to the bit with it open and without; and on the user's machine, by JACK at 128 frames, `AudioCounters::dropped` and the server's own count of late blocks stand still while it is opened and closed a hundred times, and the delay that JACK reports is the same after as before.
- Unused, it costs nothing and opens nothing.

**Done when** a player with an ordinary sound card and no JACK is heard, by a name picked from a list; and the tests above hold while an instrument is played by JACK beside it.

**Feature doc:** [audio](../../../audio.md#live-input).
