---
title: 'A script''s sender'
description: 'The game names it per event'
date: '2026-11-26'
author: Ivan Hawkes
params:
    completionDate: '2026-11-26'
    due: null
    dependencies: null
    references: null
---

A script's sender, J02: the game names it per event, and every controller in a command is stamped
(neutral SDK)

<!--more-->

## As provisioned for Manifest

Who a script commands as, the roadmap's J02, fixed before players rely on it, since the sender is
part of every saved and replayed command:

**Manifest task (stage):** L39, policy scripts, and any game whose scripts act for players

**Exit criterion:** The server decides, call by call, whose authority a script's command carries,
and stamps a controller nested in a command's fields as well as a top-level one. **Done**
2026-11-26: `ScriptHost::SendCommandsTo` takes the game's `Sender`, asked once an event before its
first handler for the controller the event is for, or none; a single sender is still given as
before. Every `Sim::Controller` a command holds, in its fields, the classes they nest and the
elements of its arrays, is replaced by it, and with none such a command traps
([scripts](../../../scripts.md#who-a-scripts-commands-are-from)).

**Met:** the `script` suite, in C and in Rust, sends as the player and the NPC the game names for
two pings, every sender nested in the command's order and orders replaced too, and traps for a ping
the game names no one for, the sender asked once an event and not for one no script handles.
