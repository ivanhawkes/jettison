---
title: 'The sample extraction'
description: 'Sample code and assets out of the engine'
date: '2026-11-18'
author: Ivan Hawkes
params:
    completionDate: '2026-11-18'
    due: null
    dependencies: null
    references:
        - p2-ep-j97-neutral-sdk-and-manifest-integration
---

Sample extraction, for Manifest's H05 (1).

<!--more-->

**Exit criterion:** Sample trading/UI/assets reside in sample/test targets outside engine code;
renderer resources and example content have separate targets/manifests; Jetsam selects the example
explicitly and Flotsam does not by default; neutral start-up registers no traders, markets or fleet;
existing sample checks still pass. **Done** 2026-11-18: `App::Game` (`app/Game.h`) is the
composition seam `RunRenderApplication` takes, its hooks the shell's points from registration to the
render test's game UI stage, reading the shell through `App::Shell`; Trading, Traders, the fleet's
shipyard, the market screen and the parked ships are `Sample::SpaceGame` in `source/samples/space`,
with their suite (`space` then, `sample-space` since W01), linked by Jetsam and the render test;
Flotsam composes none, and `GameTests` holds a shell of no game to no market, trader or fleet type.
The assets split: `assets/` is the engine's alone (shaders, fonts, the saves screen, the engine
modules' strings), and the sample's content is `source/samples/space/assets` with its `mod.yaml`,
each staged by `jettison_add_assets` and packed (`jettison_assets_pack`,
`jettison_sample_space_pack`); the shell mounts the content as `base` over the engine's `engine`,
refusing content for a newer engine, Jetsam and the render test taking the sample's by default
(`jettison_use_content`) and Flotsam none (`--content` names some). Run with none, Flotsam started
on an empty scene and drew it, with no warning. The app suite's `Game` cases hold the engine's
assets to their four directories with none of the sample's paths in them, and the packed smoke test
runs from both packs and checks the content's description. The traders' pinned hash is unchanged,
and every suite, the smoke tests and the reference frames pass.
