---
title: 'Cloth on characters'
description: 'Coats, skirts and capes that hang and swing'
date: '2026-12-29'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: null
    references:
        - p3-dl-j141-what-scope-leaves-out-revisited
        - p2-ft-j56-the-character-controller
        - p6-ft-j136b-plants-by-the-thousand
---

Coats, skirts, capes, scarves and loose sleeves that hang from a moving body, swing and come to rest.

<!--more-->

## Why

The user asked for it (2026-12-29). A person's clothes are skinned to the bones now, so a coat bends with the legs like rubber and never lags or settles.

## What exists

- **Jolt has it**, in the version the engine builds: soft bodies (`Jolt/Physics/SoftBody`), with edges, shear and bending, long-range attachments that stop a cape stretching, and `Skinned` constraints, which hold each vertex within a distance of where the bones would put it and keep it out of the body behind it. No new library.
- **The renderer** draws meshes deformed each frame, in the depth, the shadows and the ray structures ([characters](../../../characters.md)).

## What remains

To settle first, by a trial of one coat on the walker:

- **For the picture alone.** The simulation does not know of it, so no save, no hash and no other player's machine depends on it, and a game may leave it out. It is stepped beside the animation, on the worker pool.
- **Jolt's solver or one on the GPU:** measured with one person close up and with twenty about.

Then:

- **Authored in Blender:** the garment is its own mesh, and a painted layer says how free each vertex is, from held to the skin to hanging. How stiff, how heavy and how airy it is are a few plain numbers in a file, with some cloths to start from: wool, silk, leather, canvas.
- **A coarse mesh is simulated** and the fine one follows it, as the detail of a garment is far more than a solver needs.
- **The body in its way** by capsules on the bones, and by the backstop behind each vertex. Two layers of one outfit do not pass through one another where it shows.
- **Wind** from the scene's [fields](../../../rendering-effects.md#fields), as plants and particles have it.
- **Two levels:** full for whoever is close, and skinned as now for the rest, with no step on going from one to the other. Off by a setting.
- **What breaks cloth:** a teleport, a camera's cut, a long frame, a pause and a clip that starts elsewhere each leave it hanging right, and none makes it burst.
- **Flags and curtains** are the same work with no body, if they come nearly free.

**Done when** a person in a long coat walks, runs, turns sharply, sits and stops, and the coat follows with no leg through it that a viewer would notice; a teleport leaves it still; a run with no such garment is the same to the byte and costs nothing; and one close up and twenty about are measured, with a mark of 0.5 ms for the one, a best guess.
