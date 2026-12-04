---
title: 'The dev tools'' palette exact'
description: 'ImGui is given the palette''s own bytes'
date: '2026-11-28'
author: Ivan Hawkes
params:
    completionDate: '2026-11-28'
    due: null
    dependencies: null
    references: null
---

The dev tools' palette exact on the frame, two of J26's bullets: the style hands ImGui the palette's
own bytes and the UI's fragment stage (`assets/shaders/imgui.frag`, ImGui's with a decode) turns
them into linear light after the 8-bit packing on an sRGB attachment, so Mocha's `#1e1e2e` no longer
lands as `#1c1c2e`; the theme no longer depends on the attachment (`IRenderer::UiColoursLinearised`
gone), so a swap of it leaves nothing to re-apply, and a swapchain whose format changes is J27's.
ThemeTests lands 264 of 264 channels on the palette; a lavapipe frame reads `#1e1e2e`, `#181825` and
`#11111b`; the reference views and the smoke test unchanged ([UI](../../../ui.md))

<!--more-->
