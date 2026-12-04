---
title: 'Flight'
description: 'Phase 7b'
date: '2026-11-11'
author: Ivan Hawkes
params:
    completionDate: '2026-11-11'
    due: null
    dependencies: null
    references:
        - p2-ep-ph07-physics-and-flight
---

Phase 7b, flight.

<!--more-->

## Work

Done 2026-11-11. Joysticks' raw axes and buttons as input devices, each by its GLFW slot
(`Joystick2.Axis2`), so a HOTAS's stick, throttle and pedals bind apart, and the mouse wheel through
the one callback, chained to ImGui's. Physics in frames: a Jolt world per frame of each system, the
system's own or a station's or planet's on rails (`Physics::LocalFrame`), since in the star's frame
Jolt never sweeps a ship against a station sharing its 30 km/s ([decided](../../../decisions.md));
star systems defined in physics, for rails (`Physics::OnRails`, a station's kinematic body on its
orbit) and gravity on dynamic bodies; `continuous` bodies swept against what they meet; kinematic
bodies' velocities written. The flight model (`physics/Flight.h`): `Thrusters` as accelerations,
`FlightControls` set by the `SetFlightControls` command, with assist (speeds and rates held,
relative to a reference) or without (accelerations); a system `flight` before `physics`. The scene's
`PilotCameraComponent` puts the chase and cockpit rigs on the ship's interpolated proxy. The shell
flies a ship beside Highport, with a collision mesh made from the shapes the station is drawn with,
through a `flight` input context bound for keyboard, gamepad and HOTAS; the smoke test pilots it
from behind and from the seat.

## Exit criterion

Met: the physics suite flies a ship at 60 m/s into Highport's hub, both in the station's frame as it
goes round its orbit: the ship meets the hub's end and comes no nearer than its own half-width,
slides across it pushing ahead, and is brought to rest by its assist when let go; the run is pinned
to state hash `0xce15aba2a75c5a79` in Debug, Release and under ASan and UBSan, carries on to the
same bytes saved in contact and loaded, and its four recorded commands replay it. A ball fired at
240 m/s at a panel 15 cm thick passes through it placed and stops swept, and a ship let drift beside
the station for a minute stays within 5 mm (1.8 m in the star's frame, as a float velocity rounds).
The app suite flies the same controls from keys, gamepad axes and buttons, and a HOTAS's stick and
throttle; the shell, flown headless with xdotool, put its ship against Highport's dock and held it
there. The bay's run in the 7a row is re-pinned to `0xa3a1ff1e793d1be1`, since a save now holds
frames and the new components.
