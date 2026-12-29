---
title: 'Blotches crawl on shiny metal'
description: 'Noise in the glossy reflections of thin metal'
date: '2026-12-29'
author: Ivan Hawkes
params:
    completionDate: '2026-12-29'
    due: null
    dependencies: null
    references:
        - p6-ft-j49c-glossy-reflections-denoised
        - p4-ft-j135a-rooms-lit-by-probes
        - p2-is-j202-a-films-dither-is-a-grid
---

[Glossy reflections](../../../rendering.md#glossy-reflections) leave blotches that crawl along thin, bright metal.

<!--more-->

## What is wrong

The user saw it in the corridor's film (2026-12-29): the handrail most, the inside of the door's frame, and a switch. A few leaves of the pot plants glint and flicker, perhaps for the same reason.

The rail at 2 s of `sequence two-rooms`, 3840 x 2160, `--best`, RTX 5070 Ti. Crawl is how far a picture is from the mean of the two beside it, in levels of 255, over a box about the rail:

| Glossy reflections | Left rail | Right rail |
| --- | --- | --- |
| Off | 0.66 | 0.88 |
| `on`, 8 samples a picture | 3.36 | 3.66 |
| `high`, 8 samples a picture, as the film | 2.20 | 2.31 |
| `high`, 1 sample a picture, as in play | 1.09 | 1.72 |

**Eight samples a picture are worse than one,** where their mean should be better: a fault of its own. The blotches have a weave in them that is not there with one.

**What is met by few rays:** a rail is a thin bright line, so in rough metal beside it one ray in many finds it. The limit was known ([what is left of the noise](../../../rendering.md#glossy-reflections)), at three to five levels on a wall; on metal it is more, as nothing hides it.

## What it was

Three faults, each mended with a test that fails without (2026-12-29). None was the noise of few rays that the card took it for.

- **A lamp was in a mirror twice** (`GlowPastLamps`): by its highlight, and by its fitting's glow, which a few of a lobe's rays met. It was a fault of light too, 1.97 times what it should be, by the sharp ray as by a lobe's.
  What glows and is no lamp's is mirrored as it was, and so is the part of a fitting that is seen where its middle is hidden, for the highlight is shadowed there.
- **A film of eight samples a picture had no history** for these reflections: eight rays a pixel, where a frame in play has those of up to thirty-two frames. It is [kept now](../../../recording.md#many-drawn-for-each-written).
- **A leaf seen from behind mirrored itself,** or did not, as rounding had it, a triangle at a time (`kOwnTriangle`): the leaves that flashed.

Crawl as above, with a box each for the door's frame at 6.3 s, the switch, and the fig close up:

| | Left rail | Right rail | Door frame | Switch | Fig | Fig, parts in a million over 10 |
| --- | --- | --- | --- | --- | --- | --- |
| Play, off | 0.50 | 0.64 | 0.62 | 0.60 | 0.15 | 402 |
| Play, `high`, before | 1.13 | 1.70 | 0.72 | 0.53 | 0.18 | 1,139 |
| Play, `high`, now | 0.71 | 0.92 | 0.70 | 0.54 | 0.15 | 280 |
| Play, `on`, now | 0.87 | 1.05 | 0.72 | 0.53 | 0.15 | 288 |
| Film, off | 0.71 | 0.82 | 1.08 | 0.69 | 1.09 | 13,363 |
| Film, `high`, before | 2.22 | 2.27 | 1.65 | 0.65 | 1.45 | 20,774 |
| Film, `high`, now | 0.88 | 0.99 | 1.28 | 0.62 | 1.04 | 12,238 |

The groove's glow is kept, less the lamp that was in it twice. `reflections-glossy` and `reflections-high` are the same to the byte. `glossy-rays` at 2560 x 1440 on the RTX 5070 Ti is 4.56 ms in the corridor where it was
4.60, and 4.95 at the door where it was 4.91: rough figures, on a machine with other work.

## What was left

- **Not needed, and not built:** the probes in place of the rays, which would cost the groove its glow. With all of the fittings' glow out the rail is 0.61 and 0.77, so 0.1 to 0.15 is the most there is to gain. A lower bound on a ray's light,
  two whites for sixteen, gave 0.06 and 0.08 before the third fault was mended, and loses the light of what is small and bright.
- **Leaves crawl in a film of eight samples** with these reflections off as well: it is soft shadows, whose history is dropped from eight. Kept, the fig is 0.42, and the walk's frames are a little further
  from the truth. Accepted as it is (2026-12-29): the user compared the leaves before and after and is happy with the result.

**Done when** the rail's crawl at `high` is within a half of a level of the setting off, in a film and in play, the `reflections-glossy` and `reflections-high` benches look as they did or better, the cost is no more, and the user finds the corridor clean. Met: the rail is within 0.28 of it in play and 0.17 in a film, and the user has seen the clips and found them "looking pretty good now" (2026-12-29).
