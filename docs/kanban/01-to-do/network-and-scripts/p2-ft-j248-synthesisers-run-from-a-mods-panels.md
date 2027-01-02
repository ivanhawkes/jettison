---
title: 'Synthesisers run from a mod''s panels'
description: 'System exclusive MIDI both ways, for mods'' scripts'
date: '2027-01-02'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: null
    references: null
---

A mod opens panels that run a synthesiser or a sampler by MIDI: its modes, its patches, and all else that its maker's specification lets be read or set.

<!--more-->

The user's, 2 January 2027: "I want comprehensive support for it. I want to be able to send and receive SysEx data to and from synthesisers and samplers. I have a Kurzweil K2000S and a Korg Triton 61 and they both would be far more useful to me if I could control them from a couple of panels and scripts running in Oddkind instead of running over to the screens every time." And: "I want to be able to implement comprehensive control of the K2000 using a mod that Oddkind loads, which can open up panels with tabs and let me edit patches, select the mode, basically anything that can be done from the MIDI specifications."

**Whose is what.** The engine has the means, and knows no synthesiser. Each instrument is a mod, the K2000RS's first. Oddkind says which ports a mod may have, and shows its panels.

## What is built

All of it is the engine's, and says nothing of any maker's instrument. What a mod's author needs is in [a mod for an instrument](../../../midi-mods.md).

- **System exclusive messages are sent,** of any length, whole and in order, at a pace set for each port, with the clock going between their pieces; stopped, or left by a program that ends, they are ended as they should be ([how](../../../ui.md#system-exclusive-messages)).
- **Asking and being answered** ([how](../../../ui.md#asking-an-instrument)): one question at a time to a port, one answer or many, a time limit that runs from the last byte heard, and nothing heard told apart from a port that went. The Triton's bank of 79,004 bytes takes 25 seconds to come (the user's own, 2 January 2027), so a limit from the question on would have cut it short.
- **Scripts have it**, in C and in Rust, with the makers' packings, checksums and hexadecimal in their library, and files of an instrument's sounds in the player's own folder. It is an area a player can turn off for a mod; the simulation's scripts do not have it.
- **Tabs and faders** have the engine's look, by mouse and by keyboard. A fader that a script moved was told to it as if the player had: mended.
- **The [sound lab](../../../sample-game.md#the-sound-lab) shows every byte** that comes and goes, by `midi watch on`, and sends one typed, by `send message`, to a port that has been chosen. It gives its mods MIDI as well.
- **The made-up instrument** of the tests, `source/test/mods/synth`, is fetched, edited by faders, stored, copied to a file and put back through a port of the kernel's, with a refusal, an answer that never comes, and a cable pulled half way.

**What was decided** is in [decisions](../../../decisions.md#ui-input-and-localisation).

**Done when,** so far: the made-up instrument's mod does all that, and 256 KiB go and come back the same to the byte with the frames undisturbed and the clock in time. The user has not yet read anything from the K2000RS by a panel.

## What remains

1. **The K2000RS's mod,** then the Triton's, by the user's manuals. Each a card of its own, in the game's repository or one of the mod's own.
2. **A picture that a script draws**, if the K2000RS's own screen, 240 by 64 dots, is to stand in a tab. A mod can show its text, and no picture that changes. The least way is a function that gives a script's pixels to a named picture, which a document then shows as any other. Not to be built until it is asked for.

## What is known of the two

To be settled by the manuals, which the user has and will give. What follows is from the web, and nothing of it has been tried.

- **Kurzweil.** The user's is the K2000RS: the rack, with the sampling option and no keys of its own, so notes reach it by MIDI alone (the user's, 2 January 2027).
  The [K2600's manual](https://www.manualslib.com/manual/288851/Kurzweil-K2600.html?page=72), a later one of the family, has: the frame `F0 07 <device> 78 <type> ... F7`, where device 127 is any; objects, as programs, asked for (`00`), written (`01`), accepted or refused with a reason (`02`, `03`) and listed (`04`, `05`); data by nibbles or packed bits, with a checksum.
  **Its whole screen can be read:** `15` asks for the text, 8 rows of 40 letters, `18` for the graphics, 2560 bytes, 6 dots in each, and `16` and `17` for the value and the name that the cursor is on. It lists codes for the buttons too, so they can perhaps be pressed from afar. If the K2000RS has both, **its front panel can stand in a tab as it is**, and everything can be reached from the first day, before any page of our own is made.
  The K2000RS's programs are laid out otherwise than the K2600's. Its own protocol is from [page 451 of its guide](https://www.manualslib.com/manual/399250/Kurzweil-K2000-Musicians-Guide.html?page=451), not yet read.
- **Korg Triton.** Korg has its [MIDI implementation](https://www.korg.com/us/support/download/manual/1/214/2736/), not yet read. Its exclusive messages must be turned on in its Global mode.
- **How they are wired:** both by sockets, so through the MidiSport, in and out by the same number. An answer needs both cables.
