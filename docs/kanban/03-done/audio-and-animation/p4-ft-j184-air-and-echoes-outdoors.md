---
title: 'Air and echoes outdoors'
description: 'Far sounds dull, and a cliff that answers'
date: '2026-12-28'
author: Ivan Hawkes
params:
    completionDate: '2026-12-28'
    due: null
    dependencies: null
    references:
        - p4-ep-j180-environmental-audio-of-our-own
---

A clap across a valley is dull with distance, and comes back off the cliff.

<!--more-->

## Built

- **[Air](../../../audio.md#outdoors)** (`Acoustics::AirFilter`): a scene's `air` is so warm, so damp and so dense, and takes from each placed sound what ISO 9613-1 says it does over the distance. A scene with none is a vacuum.
- **Two echoes** (`Audio::Echoes`): two rays a frame, in turn all round the listener, find the largest and nearest that stand upright; a sound loud enough comes back from each by its longer way, from its side, through the air.
- **The ground sample** has a mild day's air. Its cliff answers, and the edge of its wood once the wood stands.
- **What they cost** (3900X, 10 ms of mix, 40 sounds, the least, on a machine that others used): the air 17 µs with all of them 30 m off, 29 at 100 m and 63 at 300 m, nothing within 8 m; two echoes 6 µs with four sounds loud enough and 16 with all forty.
  Two rays a frame take some 17 µs of the main thread in the sample, and where each sound's echoes come 1 µs for forty.

## What remains

- **Not yet tried:** an echo in the running game, by ear, and the costs on a quiet machine.

**Done when** the loss is within 1 dB of ISO 9613-1's at 50, 100 and 300 m from 1 to 8 kHz, and a clap 85 m from a cliff comes back after 0.5 s, from its side. By ear: near and far are told apart with their volume alike.

**Met by measure:** within 1 dB in mild, cold and dry air, where less than 40 dB is lost, by the suite; the formula agrees with ISO 9613-2's table to 2 %. The clap comes back after 0.495 s, in the right speaker alone.

## Decided

- **Taps, not a filter that feeds itself**: a few multiplications worked out once a distance changes by 2 %, four to nine up to 100 m, of the least delay there can be. So a change is a cross-fade, and nothing can ring.
- **No loss within 8 m**, so a cabin, a cave's chamber and a cockpit are as they were to the bit, and pay nothing.
- **An echo is twice what its face sends back** (`kEchoLevel`), by the user's ear, 2026-12-28: "i prefer c, and it's still not particularly strong", c being the cliff's answer doubled.
- **An echo is of the rooms' volume**, with the rings: one setting for how much the place is heard.
- **A face is judged by how many rays about it come back to where they were sent from.** So a wood's edge is one, by its trunks, and a mast is not; level ground meets the rays aslant.

## Why

Air is the cheapest thing on the list, and the ground sample's hills have no answer to a shot.
The research, with its sources and what was tried: [environmental audio](../../../environmental-audio.md#outdoors). How to judge by ear is [there too](../../../environmental-audio.md#how-to-judge).
