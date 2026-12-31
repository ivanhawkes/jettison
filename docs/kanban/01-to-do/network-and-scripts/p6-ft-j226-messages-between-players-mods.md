---
title: 'Messages between players'' mods'
description: 'By the server, the sender certain, within limits'
date: '2027-01-01'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: 
        - p0-ft-j224-screens-of-a-mods-own
    references: 
        - p2-ft-j225-what-mods-need-every-day
---

One player's copy of a mod speaks to another's, or to the server's. Sharing out a raid's loot by points needs it: a window opens for all, each bids, and one list is right. Waits for a game of several players that wants it.

<!--more-->

## What remains

- **`tell`,** a capability: a script sends bytes to the same mod's script elsewhere, and hears them as an event with who sent them. No mod hears another's.
- **By the server always,** which stamps the sender as it does a [command's](../../../scripts.md#who-a-scripts-commands-are-from), so no one speaks as another.
- **To whom** is the game's to say: a hook names the groups there are (a company, a party, all near by) and who is in each. A server may refuse any mod, or all.
- **To the server's own copy.** A mod's script on the server may hold the one list that counts, in its `store`, and answer the players' copies. So they need not trust one another.
- **Limits** on a message's bytes, on messages a second and on what waits, a script's own, so that no mod slows the game's own traffic. Over them a message is refused, and the sender is told.
- **Two versions of a mod** do not hear each other: the mod's version goes with the message, and the script is told that one differs.
- **Outside the step:** nothing here changes the world, is in a replay, or is in a hash. What is to change the world is a command.

## Why

Points for loot, a shared map, a vote, a company's ledger: none can be made by a mod that is alone on its machine (the user's, 2027-01-01).

**Done when** three clients and a server share out a thing by bids in a window of a test mod, the server's copy holds the points over a restart, and a client that floods or lies about who it is gets nowhere.

**Feature doc:** [networking](../../../networking.md).
