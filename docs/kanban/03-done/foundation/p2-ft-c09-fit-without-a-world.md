---
title: 'Fit without a world'
description: 'Dock::Fits with no world to hold docks'
date: '2026-11-19'
author: Ivan Hawkes
params:
    completionDate: '2026-11-19'
    due: null
    dependencies: null
    references:
        - p2-ep-j97-neutral-sdk-and-manifest-integration
---

Content pipeline: fit without a world, for Manifest's C09 (2).

<!--more-->

**Exit criterion:** Manifest's content validation asks whether a hull lands on a pad class with no
world to hold a `Docks`. **Done** 2026-11-19: `Dock::Fits` (`dock/Definitions.h`) is the rule over a
`PadClasses`, beside `CheckHull`, and `Docks::Fits` asks it over the classes defined, so the two
cannot disagree.

**Met:** the dock suite asks it of the sample's classes with a game's skiff ranked below, a 9.8 x
6.4 x 1.8 m skiff fitting its own class and a corvette pad, a frigate transport refused both and
given a destroyer's, and a class not given, as the pad or the hull's own, fitting nothing; every
existing fit case is unchanged.
