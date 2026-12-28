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
- **What it costs** (3900X, Release, the least of 1,000, on a machine that others used, so rough), with 1,000 sounds that could all be heard: an update 47 µs of the main thread, where it was 71 with none ranked, since what rests is not placed; and 10 ms of mix 25 µs, where it was some 1,100.
- **The test content has no ranks**, as its hall changed with them: five and more sound at once as its tube strikes, and the mix differed by up to 40 dB under full scale. The suite has its own.

## What remains

- **By ear**, the user's: the same fight with the ranks off and on, in the lane's `build/show/j191-the-sounds-that-matter`. By figures the one who threatens is 4 to 6 dB further out of the rest. Its numbers, 4, 8 and 20 places at 0, 4 and 10 dB down, are best guesses.
- **The cost on a quiet machine**, by the suite's [benchmark](../../../build-and-gates.md#benchmark).

**Done when** of 200 sounds that could all be heard, no more hold places than the ranks have, the one a game puts first always holds one, and none changes rank more than twice a second. One that has lost its place may be mixed as it eases out: it is gone within `easeSeconds`, to a frame or two,
and no more are easing out at once than there are places. By ear: in a fight, the one who threatens the listener is heard through it, and nothing is noticed to go.

**Met by measure**, by the suite, over 10 s of 200 sounds that come, go and move: 32 places, at most 16 easing out besides. The words on easing out are new since the card was written, which had no more *mixed* than there are places: a sound cut off at once clicks, and a shot that waits for one to fade comes late.

## Why

The user named it (2026-12-28). [Resting](../../03-done/audio-and-animation/p4-ft-j182-sounds-nobody-hears-rested.md) leaves out what nobody could hear; this chooses among what could be, so that the mix is not mud.
Overwatch does it, as its sound team told GDC in 2016 (*The Elusive Goal: Play by Sound*). What is written here is from others' notes of that talk, not the talk: a sound's importance is worked out and puts it in one of about four ranks, the lowest left out, and the notes [differ](http://heyizhou.net/notes/overwatch-sound-design) [on](https://igordallavanzi.wixsite.com/gamenoise/single-post/2016/10/04/mastery-through-sounds-the-challenge-of-overwatch) the ranks' sizes.
