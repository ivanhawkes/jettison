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

## What the code has, and what it lacks

Read on 2026-12-13 at `7d055262`, so that it need not be looked up again. Nothing here is built or tried.

**The UI.** `UiSystem` is one to a process and makes one context, "main".

- **A context for each screen** is the plan: size, density, layout, theme, focus and data models are all a context's. The
  theme, the language and a reload must then reach every context, and `UiSystem::CreateDataModel` must say which it is
  for: two screens that show one reading each register it.
- **A `RenderInterface` and an `Overlay` for each screen.** Ours writes to the one `Overlay` it is given, which holds the
  draws and the textures. `Rml::CreateContext` takes a render interface, and RmlUi keeps a render manager for each, so
  each screen has glyph atlases of its own: some memory, and no sharing to get wrong. The interface outlives its context
  until `Rml::ReleaseRenderManagers`.
- **What changed:** compare the new `Overlay`'s draws, vertices, indices and the rest with the last one drawn, and the
  arrival of an image. `Context::GetNextUpdateDelay` says when an animation needs the next update.
- **Input** for the further card is a ray to the panel, the UV it hits, and `ProcessMouseMove` in the document's pixels.

**The drawing.** `OverlayRenderer` draws an `Overlay` of any size, but is made for the frame.

- Its targets (`EnsureTargets`) are the frame's size and let go only with the device idle, its slots are one a frame in
  flight, and it draws in the output pass, after the scene. A screen is drawn before the first pass that samples it, with
  targets and slots of its own.
- It draws into an sRGB attachment, decoding its colours first (`overlay.glsl`'s `decodeSrgb`). A screen's image in an
  sRGB format keeps the pipelines as they are, and a material then samples it in linear light with nothing more to do.
- Mip levels: `vkCmdBlitImage` level by level, as `Environment.cpp` and the opaque copy in `Renderer.cpp` do.

**The material.**

- `mesh.frag` adds the `emissive` slot's texel times the `emissive` parameter (colour, and intensity in `a`) times the
  mesh's `emissiveScale`. A screen is that slot, over a black base colour. Exposure is applied after it, so the
  brightness must be tried in sun and in shadow.
- `emissiveScale` and `MeshComponent::material` are for a whole mesh entity. Screens that dim, or go off, apart need a
  parameter of their own or an entity each.
- A material's textures are paths, loaded by the resource manager (`MaterialCache::Refresh`). A screen needs a name there
  that is not a file. **A material is shared by every model that names it,** so two ships of one kind would show the same
  picture: decide how an entity says which screen it shows.
- The texture table has 4,096 elements. An element is written only when no frame in flight reads it, so a screen that
  changes takes a few images in turn, each with its own element; one let go waits as
  `MaterialCache::Retire` has it.
- The sampler is trilinear, 16x anisotropic on a GPU, and repeats: keep a document's edge pixels plain, or its far edge
  bleeds in.

**The model.** A panel needs `TEXCOORD_0` from 0 to 1 across the screen, the top left at (0, 0), and a material of its own.

**Legibility.** Anti-aliasing is MSAA, which does nothing for a texture's inside: the mip levels and the anisotropic filter
do that. [J49](../geometry-and-ray-tracing/p6-ft-j49-temporal-foundation-glossy-reflections.md)'s temporal anti-aliasing
may smear digits that change, so a screen is one of the things to try it on.

**The first trial** in a game is the left screen of Manifest's starter
([L109](../../../../../manifest/docs/kanban/01-to-do/graphical-client/p9-ft-l109-the-left-screen.md)), which tries legibility,
colour and the cost of redrawing together.

**Not in it:** pressing a screen's buttons by pointing at it in the world, which is a further card once Manifest's cabin
asks for it.
