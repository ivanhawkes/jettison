---
title: 'Mods'' scripts run in the session'
description: 'The script host''s limits in the session'
date: '2026-11-27'
author: Ivan Hawkes
params:
    completionDate: '2026-11-27'
    due: null
    dependencies: null
    references: null
---

Mods' scripts run in the session, J62.

<!--more-->

`Host::Options::scripts` (the script host's limits) has the session load the scripts' definitions
after the game's content and, in a scripts phase between the world and the initial state, own the
`Script::ScriptHost`, its commands sent into the world's queue as the game's
`Host::Game::ScriptSender` says, destroyed before the world; `host` depends on `script`, and the
shell takes the session's host in place of its own. The script suite starts a session with a
both-side mod's script, as a client and as a server (`Options::server`), and the world applies the
command it sends from the game's sender, with no shell; the reference views and the smoke test
unchanged on lavapipe ([scripts](../../../scripts.md#host-scripts-in-a-game))
