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

With `render.reduceFlashing` on, nothing the engine moves should flash more than three times a second: it keeps people safe who are harmed by
flashing. In three places it still can. A card of its own by the user's word (2026-12-31).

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

## What remains

- **A test that sees it first:** opposed square waves, a third of a second long, in each of the three, drawn over a second or more with the setting on. No render
  case covers the setting at all today. Count the flashes in the picture as WCAG 2.2 does: a pair of opposing changes in luminance of a tenth or more, where the darker is below 0.8.
- **The least that is safe, tried first:** with the setting on, only one of the two moves. A glass whose lamp moves keeps its own wave at its mean, and so does the density of a haze.
  Nothing is then multiplied, and nothing more goes to a shader. Weigh what a scene loses by it.
- **The fade** cannot be left out. See whether one as slow as a cut's needs anything, and where a quick one does, let it take no less than a third of a second.
- **Else both moments** go to the shader, which eases the product; dearer, and only if the first looks wrong.
- **Look for a fourth:** whatever else multiplies two things that move, such as a game's own change of a light on top of its animation, or a screen's picture on a panel that flickers.

**Done when** the test finds no more than three flashes a second in any of them with the setting on, nothing changes by a bit with it off, and the documentation names no exception but what is
a game's own, a cut, or a film.
