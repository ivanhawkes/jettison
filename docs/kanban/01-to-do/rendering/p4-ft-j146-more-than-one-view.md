---
title: 'More than one view'
description: 'Screens, previews and split screen'
date: '2026-12-27'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: null
    references: null
---

The world drawn from a second camera: onto a screen in the scene, into a panel, or beside the first.

<!--more-->

## What exists

One active camera a scene, and one set of everything made for its view: the light clusters, the depth pyramid, the
histories, the exposure. A screen in the world shows [a document](../../../rendering.md#a-screen-in-the-world) or a
film.

## What remains

- **A view** as a thing the renderer is asked for: a camera, a size, what it draws to, which effects it has, and how
  often it is drawn.
- **Its own state:** a history belongs to a view, so what is kept from frame to frame is held by view. This is the
  dear part, and grows with each effect that keeps a history.
- **Onto a texture** a material reads, so a security screen, a mirror on a card with no rays, and an item turning in a
  panel are all one thing.
- **Side by side** for two players at one machine. Input and sound for two are the game's and the shell's.
- **Shared by all views:** the deformed vertices, the ray structures, the particles' step and the textures.
- **A cheap view** by default: no reflections, no soft shadows, drawn every few frames.

**Done when** a screen in the lounge shows the corridor, a figure turns in a panel, two views fill halves of the
window, one view alone costs what it did, and a second's cost is measured.
