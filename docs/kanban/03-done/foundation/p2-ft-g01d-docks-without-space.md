---
title: 'Docks without space'
description: 'G01''s third sub-phase'
date: '2026-11-18'
author: Ivan Hawkes
params:
    completionDate: '2026-11-18'
    due: null
    dependencies: null
    references:
        - p2-ep-g01-the-generic-shell
---

Docks without space, a sub-phase of Manifest's G01, the generic shell.

<!--more-->

## Work and exit criterion as met

**Done** 2026-11-18. A hull's cruise drive is no field of `Dock::HullDefinition`: the sample's
drives are their own definitions (`Ai.CruiseDrive`, `defs/drives/<hull>.yaml`), read once as the
docks' hulls are (`Sample::ReadDrives`) and given to each ship it makes, and their check is
`space`'s (`Space::CheckCruiseDrive`). Hull files are of version 2; one of version 1, which may give
a drive, loads through `Dock::HullMigrations` with it left out. `dock` dropped `space` and
`celestial`, which it did not use; its suite links `space` for the star system it flies in.
