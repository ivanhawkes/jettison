---
title: 'Every camera move a film uses'
description: 'Pans, tilts, dolly zooms, handheld and the rest'
date: '2026-12-27'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: null
    references:
        - p4-ft-j22-cinematics-and-grading-leftovers
        - p6-ft-j140-motion-blur-and-lens-flares
---

A sequence's camera can make any move a film crew's can: turned where it stands, carried on a track or a crane, held
in the hand, or animated in Blender.

<!--more-->

The user's (2026-12-27): "it should be capable of every modern filmmaking camera movement (within reason)". Manifest's
room for developer videos (its L134) is the first to need them.

## The moves

| Move | Today |
| --- | --- |
| Dolly, truck, pedestal, crane, arc | Yes: a shot's [rail](../../../animation.md#sequences) |
| Zoom, roll, a pull of focus by distance | Yes, from one value to another |
| Travelling with a subject | In part: the rail is in a role's frame, so it turns as the subject turns |
| Pan and tilt, slow or whipped | **No**: a shot looks at one point throughout |
| A pull of focus from one subject to another | **No**: by distances worked out by hand |
| Dolly zoom | **No**: the zoom does not follow the distance |
| Handheld | **No** |
| A subject held off the centre of the frame | **No**: only by looking beside it, which drifts as the camera nears |
| There and back, for as long as wanted | **No** |

## What remains

- **The aim moves.** What a shot looks at may be several points, each in a role's frame, passed through as the rail's
  are; or the camera is turned by angles from where it stands, which is a pan or a tilt proper.
- **Each thing keeps its own time.** The rail, the aim, the zoom, the roll and the focus each take keys with times and
  an easing, as the fade has, so a pan can start after the dolly and end before it, and a rail can wait at a point.
  From one value to another stays, as the short way.
- **Focus on a role**, and from one role to another, whichever way they or the camera move.
- **A dolly zoom**: the field of view that keeps a role the same size in the frame as the camera nears or leaves it.
- **Following without turning**: a rail that takes a role's place and not its rotation, with a lag if asked.
- **Framing**: where in the frame the subject is held, as shares of its width and height.
- **Handheld**: a little drift and sway, by a strength and a speed, from a seed, so that it is the same in every run.
  Small by default.
- **There and back**: a sequence that runs to its end and back, or round again, until it is stopped, with no jump
  where it turns.
- **A camera animated in Blender**, read from a glTF's camera and its clip as a shot of its own, for any move that is
  easier drawn than written.

A game may still place the camera by its own code, as now. Motion blur, which a whip pan wants, is
[J140](../rendering/p6-ft-j140-motion-blur-and-lens-flares.md).

**Done when** the ground sample has a short sequence of each row of the table, each held to its numbers by the scene
suite (a dolly zoom's subject within a pixel of its size, a pan's turn even, a loop with no step at its turn), and
every sequence there was plays the same to the byte.
