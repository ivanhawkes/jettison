---
title: 'Generic module boundaries'
description: 'Non-space consumers need no celestial data'
date: '2026-11-18'
author: Ivan Hawkes
params:
    completionDate: '2026-11-18'
    due: null
    dependencies: null
    references:
        - p2-ep-j97-neutral-sdk-and-manifest-integration
---

Generic module boundaries, for Manifest's W01 (4).

<!--more-->

**Exit criterion:** Non-space physics and scene consumers require no celestial definitions; generic
AI is independent of space transit; the docking/berth seams Manifest needs (pad classes as data,
Manifest's D-044) are provisioned. **Done** 2026-11-18 ([decided](../../../decisions.md)), in five
commits: physics, AI, scene, the dock's pad classes, the dependency checks. Physics done 2026-11-18:
a frame's rails, local frames and gravity are the game's `Physics::FrameModel`
(`PhysicsWorld::DefineFrame`), physics depends on no celestial, and a star system is the new `space`
module's model (`Space::DefineStarSystem`), with the flight and contact suites that fly in one; the
physics suite's room stacks crates in its own gravity and carries one on a lift's rails, and saves
and loads, with no star system. The sample's suite is `sample-space`, the module's `space`, which
the sanitised run takes. The pinned hashes are unchanged. AI done 2026-11-18: cruise, gates, lanes,
transit and galaxy routes are `space`'s (namespace `Space`), courses round spheres stay the AI's
(`ai/Courses.h`, which the dock flies by), and `ai` depends on no celestial or space module; their
types keep their `Ai.*` names, and `Ai::Reason` keeps the transit's reasons, whose `reason.ai.*`
keys are authored text and saved in events. Steering's suite flies round Halcyon's station through a
test-only link to `space`. Every pinned hash and the script bindings are unchanged. Scene done
2026-11-18: the system scene and the jump transition are the new `spacescene` module's (namespace
`SpaceScene`), with their suite, and the scene's proxies of the simulation's entities stay the
scene's (`scene/SimProxies.h`); the scene depends on no celestial module. Its file keeps its
optional `system` and `celestial` fields, authored data a scene without them never reads. Pad
classes done 2026-11-18: a pad class is a definition (`Dock::PadClassDefinition`, `defs/pads`: its
largest hull, its pad's size and its rank, checked by `CheckPadClass`), loaded before the hulls and
layouts that name it; a hull, a layout's pad and the `Dock.Pad` component name their class, and a
hull lands on a pad of its class or one ranked above (`Docks::Fits`), the shell's dressing and its
free pad asking the docks. The sample's S, M, L and XL are its data at their old sizes. `Dock.Pad`'s
chain (version 2) turns version 1's enumerator into its name, with a test of it; the dock suite
gives a game's own compact berth and bay by rank, a pod the berth and a second tug queued for the
bay, and refuses a hull or a pad of a class not defined. Three pinned hashes moved, the dock's
approach and deck and the sample's traders: every world the old build's dock and sample suites
hashed, saved by it, loads through the chain into this build and saves to the same bytes as this
build's own. The dependency checks done 2026-11-18: every configure, once every target is added
(`jettison_check_optional`, `source/CMakeLists.txt`), refuses an engine module with a sample's
target in its link closure, and holds each module but `celestial`, `space`, `spacescene` and their
users, the dock and the shell, to having none of the three in its closure or its public headers, a
new module held to it unless it is listed; the sample linked by the dock, a celestial dependency
given to `spatial`, and a space header included in physics' public one each stopped the configure.
Met: physics' room and the scene need no celestial definition, the AI no space transit, and Manifest
authors its compact berth as a pad class.
