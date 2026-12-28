---
title: 'The sounds that matter, first'
description: 'Too many at once, and the least give way'
date: '2026-12-28'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: null
    references:
        - p4-ep-j180-environmental-audio-of-our-own
---

When too much sounds at once, what matters most to play is heard, and the rest is lowered or left out.

<!--more-->

## Built

- **[Ranks](../../../audio.md#the-sounds-that-matter-first)** (`Audio::SoundRanks`), a definition beside the [duck rules](../../../audio.md#giving-way): so many places in each, how far each goes down, and past the last a sound rests. With no definition nothing changes, to the bit.
- **How much a sound matters** is how loud it is where the listener is, and the decibels a game says over that: `matters` in a sound's definition, and an `Audio::MattersComponent` on an entity for all that is heard from it.
- **Eased, and slow to change its mind**: one with a place counts for 3 dB more, and none changes more than twice a second but one the game raises.
- **What cannot be heard is weighed together** where there are ranks, and asks for places if there is enough of it to be heard.
- **`ranks`** in the console says who has which place, and why.
- **What it costs** (3900X, Release, the least of 1,000, the machine quiet, by the suite's [benchmark](../../../build-and-gates.md#benchmark)), with 1,000 sounds that could all be heard: an update 47 µs of the main thread, where it was 64 with none ranked, since what rests is not placed; and 10 ms of mix 25 µs, where it was some 720.
- **The test content has no ranks**, as its hall changed with them: five and more sound at once as its tube strikes, and the mix differed by up to 40 dB under full scale. The suite has its own.
- **Sets that an author picks** (2026-12-28), since by the user's ear the sounds that matter are clearer, which a tight firefight needs, where what is heard decides who lives, but a large battle lost a fair part of its chaos:
  - **Many sets and not one:** each definition under `defs/sound-ranks` is a set with a name, and none is in force unless something asks.
  - **Who asks:** in the user's words, "make it have a default per level and ability to change it for sections of gameplay, and then default back if desired". So [a level names its default](../../../audio.md#which-set-is-in-force) in its scene's file, and the game, or the console, asks for another over it, or for none, and lets go of it. A new level drops what was asked for. Scripts have no door to the sound, so they cannot ask.
  - **One gives over to another** eased, with no step above what the sounds make themselves, and each keeps its place where there is one for it.
  - **Two to begin from,** in the audio suite and the documents: `tight`, as before, and `battle`, 20 places as they are and 44 lowered 4 dB. In the fight of the listening take the crowd is 1.0 dB quieter by the battle's and 4.0 by the tight one, and the enemy stands out by 1.1 dB more and 4.5.

## What remains

- **By ear:** the take in the primary's `build/show/sound-ranks-tight-and-battle`: the same fight with no set, with each, and from the battle's to the tight one and back.
- **To choose, if the battle still sounds smaller than it is:** some 0.8 dB of its 1.0 is short sounds that rise a rank and fall again within a second, which the rule of two changes leaves out though there are places. Letting them fall one rank where there is a place would give most of it back, and would change the tight set too.

**Done when** of 200 sounds that could all be heard, no more hold places than the ranks have, the one a game puts first always holds one, and none changes rank more than twice a second. One that has lost its place may be mixed as it eases out: it is gone within `easeSeconds`, to a frame or two,
and no more are easing out at once than there are places. By ear: in a fight, the one who threatens the listener is heard through it, and nothing is noticed to go.

**Met by measure**, by the suite, over 10 s of 200 sounds that come, go and move: 32 places, at most 16 easing out besides. The words on easing out are new since the card was written, which had no more *mixed* than there are places: a sound cut off at once clicks, and a shot that waits for one to fade comes late.

## Why

The user named it (2026-12-28). [Resting](../../03-done/audio-and-animation/p4-ft-j182-sounds-nobody-hears-rested.md) leaves out what nobody could hear; this chooses among what could be, so that the mix is not mud.
Overwatch does it, as its sound team told GDC in 2016 (*The Elusive Goal: Play by Sound*). What is written here is from others' notes of that talk, not the talk: a sound's importance is worked out and puts it in one of about four ranks, the lowest left out, and the notes [differ](http://heyizhou.net/notes/overwatch-sound-design) [on](https://igordallavanzi.wixsite.com/gamenoise/single-post/2016/10/04/mastery-through-sounds-the-challenge-of-overwatch) the ranks' sizes.
