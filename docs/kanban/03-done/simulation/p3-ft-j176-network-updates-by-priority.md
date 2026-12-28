---
title: 'Network updates by priority'
description: 'What a player can notice is sent first'
date: '2026-12-28'
author: Ivan Hawkes
params:
    completionDate: '2026-12-28'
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

## What was built

How it works and how a game uses it is in [networking](../../../networking.md#records).

- **`Net::Server::SendRecords`**, beside `SendSnapshots`, which is unchanged to the byte on the wire. The game lists
  every thing a session knows, with its rate, its longest time unsent, its weight and a revision, and encodes only
  those chosen. An update holds as many as a budget of 1,200 bytes, twenty times a second.
- **Late first:** what is new, changed, lost, gone or past its longest; then what is due, by weight and waiting.
  A revision changed sends a thing at once.
- **A receipt** in place of an acknowledgement a record: the newest update had and which of the 64 before it. A lost
  record goes again as it is by then, a thing that left is told of until it is heard, and the server keeps no bodies.
- **`Net::UnseenFor`**, an interval by how far a thing could get from where the client carries it.
- **`Net::Course`**, a thing carried on by its velocity, acceleration and spin at the client, and an error eased
  out with no jump in its place or speed.
- **Simulated conditions put right.** The client acknowledged a message before the simulated line lost it, so
  nothing lost there would have been sent again. The line now holds each message before it is read, and the
  acknowledgements with the rest, for views too.

## What was decided

- **Beside the whole view, not in its place** ([decisions](../../../decisions.md#networking)): a slow game's view costs
  less as a difference, and Manifest changes nothing.
- **This card first asked for distance, size on the screen and speed across the view** as measures the engine would
  offer. One took their place, `UnseenFor`: the client carries a thing's speed, so speed puts nothing out of place, and
  nor does size; what does is how hard it can turn and how far off it is, against the angle an eye or a sensor can
  tell. A thing too small to see, or hidden, is not listed as seen, and goes at its sensor's rate alone.
- **A record longer than an update is refused**, with one warning a session, not sent alone: at every update it would
  starve the rest.
- **Time a server is held is not counted**, past a second: ten minutes' waiting made everything late together and put
  the seldom ahead of the urgent, as the first test of it found.
- **Not built:** records as differences, a budget for each session or one that follows the connection, more than one
  message an update, threads, and an estimate of the server's time.

## What it costs

A server's turn for 64 sessions of 1,000 things, listed, chosen, encoded, packed and sealed, on one core of the
3900X in Release: 2.1 to 3.3 ms, and 5.2 to 7.8 ms for the one turn on which all 64 join. The machine was not
quiet (a load of 11 to 18), so these are to be taken again (`Records benchmark` in the `net` suite).

80 bytes a thing at the server, so 80 KB a session of 1,000 and about 6 MB for 64.

## Exit criterion met

- **The `net` suite**, on a line of 40 ms, 10 ms of jitter and 5% loss, the same every run: among 1,000 things for a
  minute no update passes the budget; one wanted at every update, one tracked and one near are no older than their
  longest and the line's delay for 99% of the time; a far one costs under a tenth of a near one; one not listed is
  never encoded, and the client is told it left. A thing passing from 50 km to 300 m through every rate, pushed to and
  fro with nobody told, never moves in a frame by what an eye makes out, and without the easing it does.
- **The independent consumer**, over loopback with the same loss, for six seconds with a thousand lanterns: the same,
  with one watched for a while and let go, and one screened and seen again.
- **Manifest's test** is a card of Manifest's, where it waits: the user wants Manifest's work done only where the
  engine's needs it (2026-12-28).

**Feature doc:** [networking](../../../networking.md#records).
