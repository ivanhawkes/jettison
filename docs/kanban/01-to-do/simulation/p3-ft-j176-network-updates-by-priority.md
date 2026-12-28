---
title: 'Network updates by priority'
description: 'What a player can notice is sent first'
date: '2026-12-28'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: null
    references:
        - p2-ft-j109-snapshot-deltas
        - p2-ft-ph06c-spatial-index
---

A server sends each player the changes that player could notice, the most telling first and most often.

<!--more-->

Asked for by the user on 2026-12-28: a ship tens of kilometres off changes little on the screen or on an instrument, so it can be sent seldom; but a space
game has long-range sensors, so how often must go by what kind of thing it is and what watches it, and not by distance alone.

## What exists

- **A view a player,** which the game encodes whole ([snapshots](../../../networking.md#snapshots)) and the engine sends as its difference from one the client holds. All of it
  goes at one rate, the server's `snapshotInterval`.
- **Who is near** a place is a query of the [spatial index](../../../scene.md).
- **Manifest** sends once a second, and an idle player's difference is 37 to 65 bytes, so it does not need this yet. A game flown together in real time, or a crowded station, does.

## What remains

- **Things sent one by one.** A view is made of records, an entity's each, that go and are acknowledged apart, so that one left out of an update is not
  taken for one that is gone. A thing that leaves the view is said to have left.
- **A priority from the game, for each kind of thing and each way it is known.** The engine knows no ships. The game gives a kind its class, and for a player and a thing the rate wanted
  and the longest it may go unsent. The engine offers what is common to all: distance, size on the screen, speed across the view, and time since it was last sent.
- **Known by eye or by sensor.** A thing past sight but held by a sensor is sent at the sensor's rate and with the sensor's own knowledge: a bearing, a class, a place as good as it
  can tell. The best of what watches it sets its rate. Some examples, the numbers best guesses:

  | What | How often |
  | --- | --- |
  | The player's own ship, what it docks with, what is on a collision course | Every update |
  | A ship near by, or one targeted or tracked by fire control at any distance | 10 to 20 a second |
  | A missile or anything else that threatens, at any distance | Every update |
  | A ship on long-range sensors, tens of kilometres off | One a second |
  | A freighter on its lane, beyond that | One in 5 to 10 seconds, and at once if it turns |
  | A station or a gate | When it changes |

- **At once when it matters.** A change of course, a shot, a target taken or a threat raises a thing's priority there and then, whatever its rate.
- **A budget a player,** in bytes an update. The highest go until it is full, and what is left gains priority by waiting, so nothing is starved.
- **The client fills in between,** carrying a thing on by its speed and thrust, or along its lane, and easing out the error when the next update comes. A thing sent seldom must
  not jump, on the screen or on a sensor's display.
- **Only what is known is sent.** What no sensor holds is never sent, so a cheat has nothing to read.
- **The world is not touched.** What is sent never changes what the simulation does, so no hash moves.

**To settle first:** whether records by priority replace the whole view or stand beside it. A whole view against an acknowledged one is very small for a slow game, and Manifest should keep
it if records cost it more.

**Done when,** over a simulated connection with loss, a player among 1,000 ships stays within a set budget; a missile from 50 km and a targeted ship are as fresh as set, and a far freighter
costs under a tenth of a near ship; no ship is seen to jump as its rate changes; a client is never sent what its sensors do not hold; and the independent consumer and Manifest each have a test of it.

**Feature doc:** [networking](../../../networking.md).
