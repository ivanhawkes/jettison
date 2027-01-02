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

**Whose is what.** The engine has the means, and knows no synthesiser. Each instrument is a mod, the K2000's first. Oddkind says which ports a mod may have, and shows its panels.

## Where it stands

- **Received already:** a system exclusive message is put together from its pieces, up to 1 MiB, and given whole ([MIDI](../../../ui.md#midi)).
- **Never sent:** `MidiOutput` refuses one, by [a decision](../../../decisions.md#ui-input-and-localisation) of 30 December: it can change what an instrument has stored, and nothing needed it. This does, so that decision goes.
- **No script has MIDI** at all, neither notes nor anything else.

## What remains

1. **System exclusive sent,** of any length, whole and in order, and every other message as now. A cable carries 3125 bytes a second, so 64 KiB take 21 seconds: it goes in pieces as there is room, never holds up a frame, tells how far it is, and can be stopped, which ends the message properly.
   Old gear loses what comes too fast, so each port has a size of piece and a pause after it. Notes, controllers and the clock for the same port: what may go between the pieces by MIDI's own rules (the clock) does, and the rest waits its turn.
2. **MIDI for scripts:** the ports there are, one opened by the player's choice, whole messages sent and received with their times, and told as a port goes and comes back. Asking and being answered is what nearly all of this is, so it is easy to do right: ask, wait for the answer that fits, give up after a while, try again, one at a time to a port.
   It is an area a player can turn off for a mod, as the others are, and on by default as they are.
3. **Helpers in the scripts' library** for what every maker's format has: 8-bit data in 7-bit bytes, by nibbles and packed; the usual checksums; bytes written and read as text in hexadecimal.
4. **Files of what an instrument holds,** `.syx`, written to the player's own folder and read back by the virtual file system. **A mod that writes over what is stored in an instrument can take a copy first:** that is the one thing here that cannot be undone.
5. **A watcher of it,** in the sound lab: what goes and comes, in hexadecimal and named where it can be, and a line to type a message and send it. Half the work of a new instrument is looking at that.
6. **A mod in the tests that has all of it:** an instrument made up for it, played by the suite at a port of its own, with a panel with tabs, a patch fetched, edited by sliders, sent back and stored, and an answer that never comes.
7. **The K2000S's mod,** then the Triton's, by the user's manuals. Each a card of its own, in the game's repository or one of the mod's own, once 1 to 6 are built.

**Done when** the mod of step 6 does all that through a real port of the kernel's; a message of 256 KiB goes and comes back the same to the byte with the frames undisturbed and a clock on the same port in time; and the user has read something from the K2000S by a panel.

## What is known of the two

To be settled by the manuals, which the user has and will give. What follows is from the web, and nothing of it has been tried.

- **Kurzweil.** The [K2600's manual](https://www.manualslib.com/manual/288851/Kurzweil-K2600.html?page=72), a later one of the family, has: the frame `F0 07 <device> 78 <type> ... F7`, where device 127 is any; objects, as programs, asked for (`00`), written (`01`), accepted or refused with a reason (`02`, `03`) and listed (`04`, `05`); data by nibbles or packed bits, with a checksum.
  **Its whole screen can be read:** `15` asks for the text, 8 rows of 40 letters, `18` for the graphics, 2560 bytes, 6 dots in each, and `16` and `17` for the value and the name that the cursor is on. It lists codes for the buttons too, so they can perhaps be pressed from afar. If the K2000 has both, **its front panel can stand in a tab as it is**, and everything can be reached from the first day, before any page of our own is made.
  The K2000's programs are laid out otherwise than the K2600's. Its own protocol is from [page 451 of its guide](https://www.manualslib.com/manual/399250/Kurzweil-K2000-Musicians-Guide.html?page=451), not yet read.
- **Korg Triton.** Korg has its [MIDI implementation](https://www.korg.com/us/support/download/manual/1/214/2736/), not yet read. Its exclusive messages must be turned on in its Global mode.
- **How they are wired:** both by sockets, so through the MidiSport, in and out by the same number. An answer needs both cables.
