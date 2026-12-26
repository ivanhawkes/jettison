---
title: 'HDR monitors'
description: 'Output brighter than a standard screen shows'
date: '2026-12-27'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies:
        - p2-ft-j133b-exposure-and-light-units
    references: null
---

A picture for monitors that show more than a standard one's white.

<!--more-->

## What remains

- **The swapchain** in an HDR colour space where the monitor and the compositor offer one, chosen in the display
  settings.
- **The tonemapper** to the monitor's own peak, in place of 1. Khronos PBR Neutral is made for a standard screen.
- **The colour grade** is a table after the tonemap, so it holds nothing above white: it has to go before it, or have
  a second table.
- **The UI** at a brightness of its own that the player sets.
- **Screenshots** stay standard, and so do the reference views.

**Done when** a sun and a lamp stand out from white paper on an HDR monitor, the UI is comfortable beside them, and a
standard monitor's picture is the same to the byte.
