---
title: 'Plants that shine'
description: 'Sun and sky mirrored by leaves and grass, so that a wood has highlights to see'
date: '2026-12-31'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: null
    references:
        - p4-ft-j177-a-woods-own-light
        - p6-ft-j136d-far-stand-ins-for-plants
---

An artist who saw the wood with fog in it found its plants to have no highlights. They have, too weak to notice. Not urgent
(the user's, 2026-12-31).

<!--more-->

## What was found

- **Leaves are dull.** A beech leaf's roughness is 0.6, and 0.7 on its ribs and veins (`scripts/make-tree-models.py`), so the sun's highlight is a haze over
  the whole leaf, about as bright at its best as the leaf's own colour. Both its sides are alike, where a beech's upper one is waxy.
- **Grass is duller:** 0.95, and what it mirrors is then cut to 0.3 for the blades round it (`kLeafMirrors`, `plant.frag`).
- **In the shade there is little to mirror.** Much of a real wood's shine is the sky's. What [stands over a leaf](../../../rendering.md#light-under-trees) seems to
  take most of it; not measured.
- **Fog** lays its own light over what is left. The view the artist saw was dim before that.

**A trial of roughness alone** (2026-12-31, not kept): leaves at 0.6 of theirs, so 0.36 to 0.42, and grass at 0.5, in `sequence wood`, `wood-edge`, `wood-corner` and
`grass-sun` at noon. The sunny crowns seen from outside sparkle a little more; within the wood and in the grass next to nothing changes. So numbers alone will not do.

## What remains

- **Measure** what the sun and the sky each give a leaf by its mirroring, in the sun, in the shade and in fog, before anything is changed.
- **Leaves** with a waxy upper side and a duller lower one, by measured leaves.
- **The sky mirrored in the shade:** what a leaf's mirrored way sees through the crowns, and not only how much of the sky is over it.
- **Grass:** what the blades round one hide, by where on it and from where it is seen, in place of one number.
- **Far trees** to match, whose pictures have a roughness of their own (`picture.program.yaml`'s `leaf`), with no step where they take over.
- **No shimmer.** Glints smaller than a pixel go to roughness, as water's fine waves do; judged on film, the camera moving and the wind blowing.

**Done when** the artist sees the shine in the wood, with fog and without, and in the grass, beside a photograph they choose; a film of it does not sparkle; and what it costs at
2560x1440 on the RTX 5060 Ti is known, with a target of 0.1 ms.
