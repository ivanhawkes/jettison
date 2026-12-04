---
title: 'A shared environment'
description: 'devenv''s files match Manifest''s'
date: '2026-11-18'
author: Ivan Hawkes
params:
    completionDate: '2026-11-18'
    due: null
    dependencies: null
    references:
        - p2-ep-j97-neutral-sdk-and-manifest-integration
---

Maintenance: shared environment, for Manifest's M03 (0).

<!--more-->

**Exit criterion:** Done: `devenv.nix`, `devenv.yaml` and `devenv.lock` match Manifest's. `lazygit`
joined the SDK shell (5ebfc9b) and left it on 2026-11-18: it is on the desktop, not in either
project's shell. The pin-based parity check (T5, M04) is Manifest's.
