---
title: 'A screen in the world'
description: 'A UI document drawn on a model''s surface'
date: '2026-12-13'
author: Ivan Hawkes
params:
    completionDate: '2026-12-13'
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
[J123](../../01-to-do/rendering/p3-ft-j123-video-on-a-screen.md) plays video on it. Until then RmlUi's documents were drawn over the finished frame alone, and a material's textures came from files.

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

**Built.** How it works and is used is in [rendering](../../../rendering.md#a-screen-in-the-world) and [the UI](../../../ui.md#a-document-on-a-screen).

- A material's `screen:` in place of a `path:`, and `Scene::ScreensComponent`, which says what an entity shows there.
- `UiSystem::CreateScreen`, with documents and data models of its own.
- `ScreenRenderer` and the `screens` pass, a material block for each draw that shows a screen.
- The console's `display`, the test content's `scene/screens.yaml` and the `screens` reference view.
- A patch to RmlUi 6.3, which the bench found wanting: it shared box shadows and decorators between contexts of different
  render interfaces, so the second screen with one shadow drew it into the first.

**Decided.**

- **An RmlUi context for each screen**, with a render interface and an overlay of its own.
- **One image a screen**, not several in turn as this card first had it: the frames in flight go to one queue, and a barrier
  orders the rewrite after their reads.
- **"Can be seen" is in the view** and not behind a horizon; a screen behind a wall may be drawn again.
- **One material to a model file's mesh that shows a screen.** With more it is off, and logged once.
- **No resize:** a screen of another size is another screen.
- **Not in it:** pressing a screen's buttons by pointing at it, a further card once Manifest's cabin asks; and video,
  [J123](../../01-to-do/rendering/p3-ft-j123-video-on-a-screen.md).

**Met**, on lavapipe and the RTX 5070 Ti, the same scene drawn on each:

1. The `screens` view shows documents face on and at an angle. From 40 m, where a display is 45 pixels wide, six frames
   2 cm apart differ by at most 4 of 255 in a channel.
2. A display in shadow is as bright as one in the sun, one at a quarter brightness is dim, one given nothing is black, and
   amber glass tints another; a lit panel blooms.
3. The `ui` suite moves a data model, the language, the theme, a `<key>`'s binding and a file on a screen, has an image
   arrive late, and holds one document drawn on two screens and the frame to the same draws.
4. The `render` suite counts the screens drawn: two at once, none at rest or out of view, one when changed and seen,
   and one whose box shadow is saved though unseen; a screen destroyed in flight goes off, and the next in its slot is not
   shown for it.
5. All 63 reference views from before, made on lavapipe by this machine before the change and after it, are the same files
   to the byte.
