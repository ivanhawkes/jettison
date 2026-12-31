---
title: 'Reduced flashing where light is layered'
description: 'Three places left that can flash too often'
date: '2026-12-31'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: null
    references:
        - p2-ft-j166-lights-on-cue
---

With `render.reduceFlashing` on, three layered lights can still flash more than three times a second. Artists hold to the guidelines, and the engine forces no
rule on them here: it only shows them what flashes (the user's, 2026-12-31).

<!--more-->

## What was found

Everything that is held down is eased by one clock's moments, six a second ([flashing held down](../../../rendering.md#flashing-held-down)). That holds for
light that is added together. Two eased things that are **multiplied** can pulse six times a second: one falls while the other rises, dark at both moments and
lit between them. Codex's review found it (math 7, 2026-12-31). A light's level, colour and animation, and a glow's colour, nits and strength, are now eased
as the one light they make. These are not, as their two parts meet in different places:

| What | Its two parts | Where they meet |
|---|---|---|
| A lamp's glass | Its lamp's light (`glowsWith`), and its own material's wave | The shader, by the instance's scale on its glow |
| Haze | Its density's wave, and a lamp that flickers in it | The haze's march |
| The whole picture | A sequence's fade, and any light in it | The last pass |

## What was decided

- **The artist decides** (the user's, 2026-12-31). Rules are not to be applied with a heavy hand: a flame in a lamp looks wrong if its light and its glass cannot
  pulse at different speeds. So the three stay as they are, each part eased by itself, and neither is held still for the other's sake.
- **With the setting off nothing is touched,** as now.

## What remains

- **A count for whoever lights a scene,** if they want one: how often a second the picture, or a part of it, flashes as [WCAG 2.2](https://www.w3.org/TR/WCAG22/#three-flashes-or-below-threshold)
  counts it, over a sequence or a stretch of play, said on the console. It tells and changes nothing.
- **A line for artists** in [flashing held down](../../../rendering.md#flashing-held-down) on what to look out for: two things that pulse, one over the other.

**Done when** an artist can ask how much a sequence flashes and be told where and when it does so most.
