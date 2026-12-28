---
title: 'Bounced light'
description: 'Light probes for rooms, then kept up by rays'
date: '2026-12-27'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: null
    references:
        - p4-ep-j133-decorated-station-interiors
---

Light that comes off walls, floors and glowing panels, for rooms first.

<!--more-->

## What it is

All the indirect light of a scene is one capture of its sky, taken where the camera is ([the
environment](../../../rendering.md#the-environment)). Aboard a station that is starlight, dimmed by ambient occlusion,
in a room no star shines into, so artists put in lamps to stand for the bounce. Two steps: probes that hold a room's
own light, then probes that follow what changes.

It was out of [scope](../../../scope.md#rendering) as a sky and a sun served the games' scenes. The rooms change that;
a full solution as Unreal's Lumen is, for any scene at any scale, is still not planned.

## Cards

- [ ] [Rooms lit by probes](../../01-to-do/rendering/p4-ft-j135a-rooms-lit-by-probes.md)
- [ ] [Probes kept up by rays](../../01-to-do/rendering/p4-ft-j135b-probes-kept-up-by-rays.md)
- [ ] [A wood's own light](../../01-to-do/rendering/p4-ft-j177-a-woods-own-light.md)
- [ ] [A volume of light round the camera](../../01-to-do/rendering/p6-ft-j179-a-volume-of-light.md)
