---
title: 'A rover that grips'
description: 'The ground sample''s rover as a vehicle'
date: '2026-11-25'
author: Ivan Hawkes
params:
    completionDate: '2026-12-26'
    due: null
    dependencies: null
    references: null
---

The ground sample's rover as a vehicle that grips, not a box sliding on friction.

<!--more-->

The rover was a box sliding on the ground's friction, turned by 8 rad/s² of the flight model's.

## Built

**Done 2026-12-26.** Four [wheels as rays](../../../sample-game.md#the-rovers-wheels) down from the hull, in a system of
the sample's before physics: a spring each, a drive, a brake, a steer, and a hold against sliding, none past its
grip. The hull and wheels are drawn, the front pair turning.

The box and the wheels, both measured in the engine; slip is how far the middle of the rear axle moves aside from
the way the rover faces:

| | The box | The wheels |
| --- | --- | --- |
| A full turn at 12 m/s, 4 s | 130 degrees of slip: sideways, then backwards | 0.8 degrees, leaning 1.3 |
| Parked 10 s across a slope of 15, of 20 degrees | Slid 45 m, 106 m | Under a micrometre, at 30 degrees too |
| Driven across a slope of 15, of 20 degrees | 12, 28 m/s sideways | 0.001 m/s; 0.09 at 30 degrees |

## Decided

- **In the sample, not the engine.** No other game has wheels, so nothing public was added. Jolt's vehicle
  constraint keeps wheel, engine and warm-start state, which a save may not hold.
- **Braking is shared by each wheel's load.** Shared alike, it took all the rear pair's grip and spun the rover out of a
  turn.
- **A load is to the same bits**, which took two things. Touching nothing in Jolt, a rover standing is put to sleep for
  an instant every half second, by a timer no save holds, so it stops dead once all but still. And a load makes a body's
  rotation of unit length again, which may move its last bit, so the rover's is written so each step.
- **The chase camera is left leaning with the rover**: by measure 1.1 degrees of roll in full turns from side to side,
  0.7 over a kerb of 12 cm under one side, and a nod of 1.3 over one under both.
- It no longer turns on the spot, and in reverse it steers as a car does.

**Met:** the `sample-ground` suite holds the wheels to bounds on each row of the table, and tries a wheel over a hole, the
air, the roof and a planet of 200 m radius. 178 saves taken all through two drives, ten with a wheel over the hole,
each carry on to the same bits for 90 steps or to the drive's end, and a client's prediction is the server's to the bit. No
engine code changed. Of the reference views `ground` alone moved; `ground-steps` and `ground-ramp` are the same to the
byte.

**Not checked:** how it drives in the hand, and the camera's lean seen in motion.

**Feature doc:** [samples](../../../sample-game.md#the-rovers-wheels).
