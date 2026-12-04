---
title: 'RmlUi''s clip masks'
description: 'A stencil of the output pass for the UI'
date: '2026-12-03'
author: Ivan Hawkes
params:
    completionDate: '2026-12-03'
    due: null
    dependencies: null
    references: null
---

RmlUi's clip masks, J23's first row.

<!--more-->

The output pass holds a stencil for the UI alone (`ui-stencil`, single-sampled at the swapchain's
size, `DeviceContext::FindStencilFormat`: `S8_UINT`, else `D24_UNORM_S8_UINT` or
`D32_SFLOAT_S8_UINT`), cleared to 0 as the pass begins and never stored; the output program declares
it, and the dev tools are drawn in a second rendering without it. `RenderInterface::EnableClipMask`
and `RenderToClipMask` record into the overlay (`Overlay::EnableClipMask`, `DrawClipMask`): each
draw carries a `Render::OverlayMask` and a reference, `Set` clearing the stencil and writing 1,
`SetInverse` clearing it to 1 and writing 0, `Intersect` raising by one, clamped, what holds the
current value, and a draw under the mask testing for the value the last mask draw left.
`OverlayRenderer` draws them through four pipelines of the overlay program, the mask's writing no
colour (`RenderState::colorWrite`), clearing the stencil with `vkCmdClearAttachments` for a `Set` or
`SetInverse`. The console's `document <path> [on|off]` shows a UI document. Exit criterion as met:
the render suite holds the overlay's mask state through set, intersect, inverse, disable and clear;
the ui suite draws a rounded overflow-hidden element and a rotated one with a rounded one inside
into the expected mask sequence (set, clipped at 1; set, set, intersect, clipped at 2, unscissored
and transformed); a new reference view, `clip-masks` (`ui/clip-masks.rml` in the test content),
captured on lavapipe and checked by eye: the rounded corners and the rotated square clip their
fills, and the nested circle is cut by the square; the same frame to the pixel with the stencil
forced to `D24_UNORM_S8_UINT`, validation clean; every other reference frame unchanged to the pixel.
**Corrected by the J21–J23 cross-review**, 2026-12-03: the dev tools are drawn inside the output
pass's one rendering with the stencil test off, not in a second rendering (`f6cfd7a3`); the
stencil's format is forced with `--ui-stencil s8|d24|d32`, and two reference views, `clip-masks-d24`
and `clip-masks-d32`, draw the fallbacks in every gate, where the D24 frame had been one local run
(`37a598a6`) ([the game UI](../../../ui.md#the-game-ui))
