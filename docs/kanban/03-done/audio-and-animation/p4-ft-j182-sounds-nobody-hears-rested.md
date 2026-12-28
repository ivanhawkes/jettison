---
title: 'Sounds nobody hears, rested'
description: 'A thousand playing, and forty paid for'
date: '2026-12-28'
author: Ivan Hawkes
params:
    completionDate: '2026-12-28'
    due: null
    dependencies: null
    references:
        - p4-ep-j180-environmental-audio-of-our-own
---

A sound too far off to be heard costs next to nothing, and is where it would have been when it is heard again.

<!--more-->

## Built

- **[Sounds nobody hears](../../../audio.md#sounds-nobody-hears)**: one more than 60 dB under full scale, at its loudest from there on, is eased to silence and taken out of the mix, its place in the file kept by the clock. That holds for
  one far off, muted, or decayed. A one-shot's end and a line's marks and words come at their time.
- **A resampler of our own**, giving miniaudio's samples to the bit, and a patch to its loop of gains: 40 sounds mix in 34 µs for each 10 ms, not 137, and pitched, in 77, not 152.
- **Past its `maxDistance` a sound goes to nothing** over a quarter as far again. It was held there for ever, which left nearly everything to be heard anywhere. The rover's and the truck's engine is now heard to 800 m, not 300, a best guess.

**Done when** 1,000 sounds with 40 heard mix within 1.5 times 40's time, and one that comes back is where it would have been, to 10 ms. By ear: nothing is heard to change.

**Met**, for 10 ms of mix in Release: 1,000 sounds with 40 heard take 34 µs, as 40 alone do. One that comes back is within 1 ms of its place with no device, and within a buffer of the device's, some 10 ms, with one.
What is heard is mixed to the same bits as before, so nobody was asked to listen; what changed is that far sounds end, by the falloff. An update of 1,000 sounds at rest takes the main thread 20 µs.

What else was looked at: past 34 µs no one part of the mix is over 10 µs for 40 sounds. An early way out for sounds past their distance saved some 10 µs an update at 1,000 of them, and cost 3 where they are nearer: left out.

## Why

A thousand sounds take over 3 ms of each 10 ms mixed, a third of a core, with forty of them heard: 3.1 µs each for nothing.
The research, with its sources and what was tried: [environmental audio](../../../environmental-audio.md#tiers-and-what-really-costs). How to judge by ear is [there too](../../../environmental-audio.md#how-to-judge).
