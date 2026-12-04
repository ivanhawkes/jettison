---
title: 'Library materials drawn as modelled'
description: 'A model''s library materials as it has them'
date: '2026-11-29'
author: Ivan Hawkes
params:
    completionDate: '2026-11-29'
    due: null
    dependencies: null
    references: null
---

A model's library materials drawn as it has them, J70, placed by the user the same day.

<!--more-->

**Transparent parts:** a primitive whose library material is transparent draws it, no longer the
default with a warning; a draw of its model's own materials whose level has primitives of both
passes has a batch in each, `BatchKey::primitives` (`Render::BatchPrimitives`) saying which it
records, so its transparent primitives are sorted with the other transparent draws by the draw's
centre and its opaque ones go through the prepass, the cascades and the opaque pass, the transparent
ones casting no shadow and writing no stencil; a draw of one pass's primitives keeps one batch, as
before.

**Loaded with the model:** `ModelCache::Prefetch` asks, once a model file is in, for the library
materials its primitives bind and their textures (`MaterialCache::Prefetch`), so
`IRenderer::PrefetchScene` is settled once those have loaded or failed. The generated window
(`models/props/window.glb`: a frame bound to `window-frame`, opaque, and a pane bound to the clear
`glass`, one mesh) stands on the transparent pass's bench, whose `effects` reference is recorded
again; the eighteen other reference frames are unchanged to the pixel. Exit criterion as met: the
`effects` frame shows the window's frame and its shadow, and the stripe behind its pane darkened by
the glass's tint (79, 104, 194 to 57, 86, 175 in sRGB at one pixel) with no shadow of the pane; the
render, geometry, cook and app suites pass. Not covered by a test: the wait for the library
materials, since the captures hold the clock while anything loads ([the material
library](../../../rendering.md#the-material-library), [models and
textures](../../../rendering.md#models-and-textures))
