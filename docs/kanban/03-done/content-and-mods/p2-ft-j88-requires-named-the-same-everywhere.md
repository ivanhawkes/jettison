---
title: 'requires named the same everywhere'
description: 'A mod''s requires names its identifier'
date: '2026-11-28'
author: Ivan Hawkes
params:
    completionDate: '2026-11-28'
    due: null
    dependencies: null
    references: null
---

A mod's `requires` named the same on every end (the user's decision).

<!--more-->

`requires` names a mod by its identifier, `Host::Fulfils` finding it as `mod:<identifier>`
(`Host::kModMountPrefix`) in the host's package checks; the shell's session keeps the shell's mount
names (`App::SessionMounts`), so a mod is `mod:<identifier>` to the shell, its session, a server and
the world content's check; `requires: [mod:copper]` is refused as its description is read, naming
`copper`. The host and app suites ([files, packs and mods](../../../files-and-mods.md))
