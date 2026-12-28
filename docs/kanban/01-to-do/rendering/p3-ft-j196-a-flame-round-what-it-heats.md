---
title: 'A flame round what it heats'
description: 'A wok that stands in its fire'
date: '2026-12-28'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies:
        - p3-ft-j194-fire-of-any-colour
    references:
        - p4-ep-j145-richer-particles
---

The flames under a wok strike it, spread along its underside, climb its sides and curl over its rim (asked for by the user, 2026-12-28).

<!--more-->

## What remains

In [J194](../../03-done/rendering/p3-ft-j194-fire-of-any-colour.md)'s scene each flame is a flat picture of one that burned in open air, which stands still and is cut off where it meets the pan. A body for
the pan would change nothing: no particle moves there to be stopped, and the flame's shape is in the picture.

- **All the way round:** by the user's eye, J194's orange shows only at the back and comes through the pan a little. So it does: its licks stand at half the pan's radius or less, from its middle to its back and none before it, and
  their pictures begin inside it. The fire is to be seen at the front, at both edges and behind, coming from under the rim and never out of the iron.
- **Burnt round the pan:** `scripts/make-particle-sheets.py` simulates the burner with the pan in it as an obstacle, and bakes what is seen with the pan cut out of it.
- **In two halves,** what is before the pan and what is behind it, so that the pan stands in its fire. A pan is round, so one side does for all, from about level; how far up the camera
  may go before it shows is to be found and written down.
- **The blue and the orange** by heat as now, from the one sheet.
- **For things of any shape or that move,** particles that go round a body are [J145c](p4-ft-j145c-particles-pushed-and-stopped.md)'s, and not this.

**What it is for,** in the user's words (2026-12-28): "seeing how it affects the engine and changes needed to accommodate it. If the costs are low there is some value in providing that functionality." So it is a
trial first. What the engine lacked is written down with what each change costs, and one that is cheap is built for any flame round any thing, with the sheet script taking the thing's mesh as its obstacle.

**Done when** what the engine needed and what it costs are in this card, and the wok is filmed by night from three heights with the camera going round it, its flames spread under it and climb to its rim at the front, the edges and the back, with no straight cut where they meet it, and
it costs no more than the ring of jets it takes the place of.
