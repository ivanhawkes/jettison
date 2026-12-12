---
title: 'A model with no rig is warned of'
description: 'A built model with no rig is named in the log'
date: '2026-12-13'
author: Ivan Hawkes
params:
    completionDate: '2026-12-13'
    due: null
    dependencies: null
    references: null
---

An entity a game builds with a model but no `RigComponent` is never drawn, and nothing said so: Manifest's flown ship
went unseen that way until its L95. The user's request, 2026-12-13.

<!--more-->

**Built.** `SceneUpdateSystem` warns, once a model file, of an entity that draws a model with neither a `RigComponent`
nor a `SkeletonComponent`, naming both ([scene](../../../scene.md)). The workers that compose the transforms look for
one, so a scene with none costs the caller nothing.

**Decided.** A warning, not a rig loaded for the entity: the scene releases the rigs it holds, and a game that builds an
entity owns what it gives it.

**Met.** The `scene` suite counts one warning for two entities of one model over two frames, one more for a second
model, and none for a rigged model or a mesh with no model.
