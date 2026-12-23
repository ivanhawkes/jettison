---
title: 'Blend shapes, in four steps'
description: 'Authored in Blender and replayed'
date: '2026-11-25'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: null
    references: null
---

Blend shapes in four steps planned on 2026-12-01: animation authored in Blender and replayed.

<!--more-->

## The plan

Animation is authored outside the engine, in Blender, and replayed. **J52c:** lip sync made in Unreal first and
Blender second (the user's, 2026-12-24), replayed in step with the voice (J57 folded in). J52a, J52b and J52d are done
([J52a](../../03-done/characters/p2-ft-j52a-blend-shapes.md),
[J52b](../../03-done/characters/p2-ft-j52b-wrinkle-maps.md),
[J52d](../../03-done/characters/p2-ft-j52d-tag-based-control.md)). **Left of J52d:** tags set by
scripts (no script API reaches presentation's components) and by a voice (with J52c).

**Needs:** J51, [J53](../../03-done/characters/p2-ft-j53-poses-cross-fades-and-layers.md)

**Touches:** J52d's tags are set by
[J22](../../01-to-do/rendering/p4-ft-j22-cinematics-and-grading-leftovers.md)'s sequences

## Cards

- [x] [Blend shapes](../../03-done/characters/p2-ft-j52a-blend-shapes.md)
- [x] [Wrinkle maps](../../03-done/characters/p2-ft-j52b-wrinkle-maps.md)
- [ ] [Lip sync replayed with the voice](../../02-in-progress/characters/p0-ft-j52c-lip-sync-replayed-with-the-voice.md)
- [x] [Tag-based control](../../03-done/characters/p2-ft-j52d-tag-based-control.md)
- [ ] [Tags set by scripts and by a voice](../../01-to-do/characters/p6-ft-j52d-tags-set-by-scripts-and-by-a-voice.md)
