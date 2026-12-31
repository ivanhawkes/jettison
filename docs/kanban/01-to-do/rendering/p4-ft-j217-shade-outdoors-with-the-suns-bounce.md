---
title: 'Shade outdoors with the sun''s bounce'
description: 'What the sunlit ground throws back into the shade'
date: '2026-12-31'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: null
    references:
        - p4-ep-j135-bounced-light
        - p6-ft-j179-a-volume-of-light
        - p0-ft-j204c-cloth-layers-wind-and-two-levels
---

Out of doors, what is in shade has about half the light it should: nothing gives it what the sun throws back off the ground.

<!--more-->

## What was found

One frozen frame of someone running in an open coat, on a grey floor in the sun, drawn by the engine (rays for shadows, reflections and occlusion) and by Blender's Cycles with the same sun, 3400 lux, and the same
sky (2026-12-31). The engine's light over Cycles', as it is and with a probe volume of 0.4 m cells put about him:

| | As it is | With probes |
| --- | --- | --- |
| Floor in the sun, sunlit coat and sleeve | 0.93 to 1.04 | 0.98 to 1.05 |
| Floor in his shadow | 1.01 | 0.99 |
| Shin in shade | 0.46 | 0.80 |
| Trousers in the coat's gap | 0.56 | 1.53 |
| Lining by its open side | 0.34 | 0.95 |
| Lining, low | 0.47 | 0.69 |
| Lining, middle and deep | 0.45 to 0.49 | 0.51 to 0.58 |

- **What is missing is the bounce.** In the middle of the lining Cycles has 3 nits of the sky and the sun direct, 27 with one bounce and 35 with all.
- **The sky fills in for it, wrongly.** The engine has 16 there, all of it the sky's, five times what comes straight from it: ambient occlusion lets more in than the coat does, and what it lets in is blue where the bounce is the ground's colour.
  So a bounce laid on top of what there is would overshoot; the sky has to be cut by as much.
- **Probes** mend what is open. A coat is narrower than their cells, so inside it they are too dark and in its gap too bright.

The picture, the engine without and with probes beside Cycles, was shown as `2026-12-31-coat-lining-beside-cycles`.

## What remains

- **The ground's bounce for any scene with a sun,** with no volume placed by hand: from the sun, the ground's colour and which way a surface faces, or from [a volume of light round the camera](p6-ft-j179-a-volume-of-light.md), or both by
  the two levels. Which is to be weighed first.
- **The sky's share** cut by what stands over a place, so that both together come to the reference.
- **Small hollows,** as the inside of a coat, are for the occlusion's own rays: what they hit, and not only that they hit.

**Done when** the frame above is within 20 % of Cycles in every row, a yard with a wall and a wood's edge are no worse than they were, and what it costs at 2560x1440 on the RTX 5060 Ti is known.
