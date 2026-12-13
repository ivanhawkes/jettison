---
title: 'A screen in the world'
description: 'A UI document drawn on a model''s surface'
date: '2026-12-13'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: null
    references:
        - p3-ft-j123-video-on-a-screen
---

A picture that changes as the game runs, drawn on a surface of a model: a cockpit's instrument, a departure board, an
advertisement on a station's wall.

<!--more-->

Approved by the user on 2026-12-13. Manifest needs it for the instruments in a ship's cabin
([L106](../../../../../manifest/docs/kanban/01-to-do/graphical-client/p9-ft-l106-instruments-in-the-cabin.md)), and
[J123](p3-ft-j123-video-on-a-screen.md) plays video on it. Today RmlUi's documents are drawn over the finished frame
alone (`Render::Overlay`), and a material's textures come from files.

**Done when**, in an independent engine scene and in a capture on lavapipe and the GPU:

1. A model's material names a screen where it would name a texture, and shows the UI document or the picture put on it, in
   perspective, at any angle, with no shimmer in the distance.
2. The screen is lit as a screen is: it gives its own light, dims with a brightness the game sets, and can be off. Glass
   over it, bloom and the tonemap treat it as any other surface.
3. A document on a screen is the same RmlUi as any other: its data model, language, theme, `<key>` elements and hot reload
   work on it.
4. Several screens are shown at once, each drawn only when what is on it changed and only while it can be seen. A screen
   at rest costs nothing a frame.
5. With no screen in a scene, a frame is unchanged to the byte.

## Plan

- A screen is an image the renderer owns, in the texture table as any texture is, with mip levels made as it changes. A
  source fills it: a UI document, or pixels handed over each frame, which J123 uses.
- Decide whether a screen has an RmlUi context of its own or a document drawn aside, by what input, focus and the
  dev tools' debugger need.
- Synchronisation: a screen is written before any pass samples it, and is not rewritten while a frame in flight reads it.
- Bounds: the number of screens and their size are limited, and a size out of bounds is refused with a reason.
- Tests: a drawn-once count for a screen at rest, a screen changed, hidden, resized and destroyed while in flight, with the
  validation layer clean; a reference view of a screen seen at an angle.

**Not in it:** pressing a screen's buttons by pointing at it in the world, which is a further card once Manifest's cabin
asks for it.
