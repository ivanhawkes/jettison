---
title: 'The server''s pack and client mods'
description: 'And the content check'
date: '2026-11-27'
author: Ivan Hawkes
params:
    completionDate: '2026-11-27'
    due: null
    dependencies: null
    references: null
---

The server's pack, client-side mods and the content check, J63.

<!--more-->

`side: client` packages a server leaves out, `Host::WriteServerPack` (the packer's `--server`) for a
dedicated server's bundle, and `Host::WorldContent`, which a client checks against its server's,
naming the package that differs ([files, packs and
mods](../../../files-and-mods.md#the-servers-world-content))
