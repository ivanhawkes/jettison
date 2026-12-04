---
title: 'Blend spaces'
description: 'Clips blended by speed and direction'
date: '2026-12-01'
author: Ivan Hawkes
params:
    completionDate: '2026-12-01'
    due: null
    dependencies: null
    references: null
---

Blend spaces, J55, the characters track's, taking J52d's walker.

<!--more-->

**The file:** `animations/<name>.blendspace.yaml` (`Animation::BlendSpace`, `ReadBlendSpace`,
`RegisterBlendSpaceLoader`) names one or two axes of the locomotion velocity (`speed`, `x`, `y`,
`z`, on the model's axes) and samples, clips at points; refused naming the file for no axes or
three, an unknown or repeated axis, too few samples or more than 32 (`kMostBlendSamples`), a sample
of no clip or no finite point, two at one point, and two axes' on one line.

**Weights:** `BlendPoint` and `BlendWeights`, one axis linear between the samples either side, two
by the Delaunay triangle's barycentric weights, the triangles made at load and samples sharing a
circle settled in the order of their corners, a point past the hull taken to its nearest point.

**Played:** `AnimationPlayerComponent::blendSpace` in place of its clip, faded as a clip change is;
`MakeSyncGroup` and `SyncTime` map the player's `phase`, in segments between the foot contacts the
cook finds, onto each clip, one without markers in normalised time; the phase moves at the rate that
matches the blend's travel to the velocity (`PhaseRate` in `Playback.cpp`), at once below 5 cm/s;
events are the heaviest clip's, crossed by `AdvanceClip` in the phase. `PoseRig` takes `BlendInputs`
(the blend spaces by path, and the velocity); a control rule plays one by `blend`, a virtual path,
refused with a clip or on no layer.

**Scene:** `SceneUpdateSystem` loads each blend space a player, a layer or a loaded control file
names before the rigs are posed on the workers, at the entity's `Animation::LocomotionComponent`;
the console's `locomotion <entity> <x> <y> <z> | off`. **Decided**
([decisions](../../../decisions.md#animation-and-cinematics)): axes of the locomotion velocity, no
model or ranges; Delaunay and barycentric weights over gradient bands; the phase in marker segments
and the rate after sync; events from the heaviest clip alone.

**Ground sample:** a walker, a character, behind the rover and out of the opening view, on a stroll
the game sends (`Sample::StrollAt`), drawn from the Blender walker by a control file (Sit while
`body.seated` is held, else the blend of idle, walk and run), its locomotion and its tag set by the
frame system `ground.walker`; the sample's content staged and cooked.

**Test content:** `models/walker.glb` gains Run (contacts at frames 2 and 10 of 16, 3.5 m/s, an
event `push`), Idle and Sit, by `scripts/make-test-models.py`, which writes the ground sample's copy
too. Exit criterion as met: the animation suite reads a 1D and two 2D spaces, refuses thirteen
broken files, weighs one axis at seven points and two at each sample, an edge's middle, a centroid,
inside and past the hull, and across a 3 by 3 grid sums to one with three weights at most, giving
back the point to 1e-4, the same every time; plays the walker's walk and run, their contacts found
as the cook finds them, every contact of each in the same frame over a sweep from 1.2 to 3.5 m/s (11
each), a planted foot sliding at most 1e-5 m/s at five speeds (2% allowed), the same pose every run,
the walk's events once a lap through the wrap and the run's `push` never at no weight, then, the run
leading from mid-step, the right foot's contact once and the run's events alone; the scene suite
plays a blend from a control file at a velocity set and sits the walker the frame its tag is held;
the sample's suite walks the ground's walker through its stroll, led by idle, walk and run, then
seated; the cook suite finds Walk by name; the 41 reference views are unchanged to the pixel,
`ground` among them. **Left**
([roadmap](../../01-to-do/characters/p6-ft-j55-blend-spaces-diagonal-and-views.md)): strafe clips
and a diagonal's slide; reference views of the walker; its idle on a turning platform ([blend
spaces](../../../characters.md#blend-spaces), [sync markers and clip
speed](../../../characters.md#sync-markers-and-clip-speed))
