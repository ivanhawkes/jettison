---
title: 'Smooth edges for the UI'
description: 'Round shapes blend with what is behind them'
date: '2027-01-02'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: null
    references:
        - p2-ft-j228-hud-displays-that-react
---

A round button, a ring and a border blend with whatever is behind them, and a bar's end moves smoothly. Seen by the user in the first [HUD that reacts](../../03-done/ui-and-localisation/p2-ft-j228-hud-displays-that-react.md): "Beautiful round buttons is a must for a UI" (2027-01-02).

<!--more-->

## What was seen, and why

- **Round shapes are jagged.** RmlUi makes a rounded box, its border and the mask it clips by of triangles, and the overlay draws them with no smoothing: a pixel is in or out. Pictures with an alpha of their own are smooth already, as the wings' feathers are.
- **The line where a wing is cut flickers.** The sample's drill shakes its values by up to a point each frame, to try the rules' two marks, and the fill shows each step as it comes.

## What remains

- **Edges that are not straight blend** with what is behind them: round and rounded boxes, borders and rings, what is clipped to them, arcs, sweeps, and anything turned or mirrored. Straight edges along the pixels, text and pictures stay as sharp as they are (the user's rule).
- **A border round any element,** a frame's or a button's, of any width and colour, itself see-through if it is asked to be, with no seam between it and what it holds, nor the picture showing past its outside.
- **An icon is a picture with an alpha channel or without,** and both look right: one without is cut to the button's shape, and one with lets what is behind it through.
- **A fill's end moves by parts of a pixel,** and glides to a new value over a time the author gives, while the rules go on reading the true one.
- **The drill plays as a fight does,** in hits and heals; the shaking stays for the test that wants it.

**Done when** round buttons at 24, 48 and 96 pixels, with both kinds of icon and with solid and see-through borders, look right enlarged over a light and a dark ground at 1080p and 1440p, a wing's edge in a film of a fight does not flicker, a test holds each, and what it costs is written down.

**Feature docs:** [UI](../../../ui.md), [making a HUD mod](../../../hud-mods.md).
