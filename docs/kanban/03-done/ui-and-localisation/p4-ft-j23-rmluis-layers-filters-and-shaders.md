---
title: 'RmlUi''s layers, filters and shaders'
description: 'And the UI stencil''s fallbacks on a GPU'
date: '2026-11-25'
author: Ivan Hawkes
params:
    completionDate: '2026-12-12'
    due: null
    dependencies: null
    references: null
---

RmlUi's layers, filters and shaders, J23's last rows, and the UI stencil's fallbacks.

<!--more-->

RmlUi's advanced render interface records into the overlay: `PushLayer`, `CompositeLayers`,
`PopLayer`, `SaveLayerAsTexture` and `SaveLayerAsMaskImage` as operations of its draw list
(`Render::OverlayOperation`), the filters as `Render::OverlayFilter` (opacity, blur, drop-shadow,
and the Filter Effects spec's colour matrices for brightness, contrast, invert, grayscale, sepia,
hue-rotate and saturate), and the gradients, linear, radial and conic, repeating or not, as
`Render::OverlayGradient`. `OverlayRenderer` draws a frame whose overlay has layers through targets
of its own, the frame's size in the swapchain's format, as the post chain's are: the output pass draws
the scene into a base target, each layer is a target, a composite copies its source within the
scissor and runs its filters between three more (`overlay_filter.frag`: a separable Gaussian, a
shadow blurred the same way, a colour matrix on the encoded colour), and the base is copied into the
swapchain image for the dev tools. A gradient is `overlay.frag` built with `GRADIENT`, its stops
in a buffer of the slot's.

Decided: the overlay orders its own targets inside the output pass, a memory barrier between each
rendering and the next and the targets in the general layout, since the pass list orders a pass as a
whole and the renderings a document needs are known only as it draws; a frame with no layers is drawn
as before, byte for byte. A saved layer is kept in the swapchain's format undecoded, so it is read as
a document's texture is. At most eight layers at once; a blur's reach is cut at 96 pixels, where the
GL3 backend halves the frame first. A decorator's own `shader(...)` is logged and draws nothing.

The stencil's fallbacks had been done already, by the J21–J23 cross-review (2026-12-03): the
`--ui-stencil` flag forces `D24_UNORM_S8_UINT` or `D32_SFLOAT_S8_UINT` on lavapipe, drawn in every
gate by the `clip-masks-d24` and `clip-masks-d32` reference views, and the render suite tests the
choice on a device without `S8_UINT`.

Exit criterion as met: the render suite holds the overlay's layers (numbered as pushed, refused past
the limit, a composite between pushed layers only, clipped to the scissor and mask in force), a layer
saved as a texture of the scissor's size, and a gradient's draw; the ui suite draws a document's
filters, mask image, blurred box shadow and repeating gradient into the expected operations, and logs
a shader it does not draw. A new reference view, `ui-effects` (`ui/effects.rml` in the test
content), captured on lavapipe and checked by eye: the seven gradients, each filter on its tile, a
chain of three, a mask fading to the scene, box shadows outside and inset, and a blurred and a grey
backdrop over the planet; the same to the byte twice, validation (synchronization included) clean;
orbit, orbit-offscreen, ground, saves-de and the three clip-masks views unchanged to the pixel
([the game UI](../../../ui.md#the-game-ui)).
