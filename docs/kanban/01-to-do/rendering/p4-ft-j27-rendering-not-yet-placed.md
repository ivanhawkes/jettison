---
title: 'Rendering not yet placed'
description: 'Shadows, cube maps, air, bands and more'
date: '2026-11-25'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: null
    references: null
---

Rendering work not yet placed by a scene that needs it.

<!--more-->

## What remains

| Item | Note |
| --- | --- |
| Shadow tuning | The sun's shadow distance and split blend tuned by measurement. |
| Spot and point light shadows | Only by rays ([J45](../../03-done/geometry-and-ray-tracing/p6-ft-j45-ray-traced-local-shadows.md)), so none on a device without ray queries; this row is the fallback's. |
| Planets' own shadows | Past the shadow distance (an object in eclipse), by an analytic test against the bodies: 400 m by the cascades. By rays ([J44](../../03-done/geometry-and-ray-tracing/p6-ft-j44-ray-traced-sun-shadows.md)) the test is there, within 2 km. |
| Cube maps and texture arrays in files | |
| A transparent surface's tinted shadow | The sun's depth-only cascades cannot hold one; with ray queries it would be the first any-hit work ([dense geometry and ray tracing](../../../dense-geometry-and-ray-tracing.md)). Moved from [J24](../../03-done/rendering/p4-ft-j24-sorted-and-soft-particles.md) when its particles were done, 2026-12-12. |
| Two bodies' air | Two bodies' air and rings are not sorted where they overlap on the screen. Air over a mesh or a transparent draw is [J134a](p4-ft-j134a-haze-over-everything.md)'s since 2026-12-27. |
| The environment capture's planets | The capture draws a body as a sphere of its mesh's colour, without its maps or clouds. |
| A gas giant's bands | The test content's Corva is one colour under its air. |
| Pinched edges in the meshlet hierarchy | The cooked small asteroid's hierarchy ([J39](../../03-done/geometry-and-ray-tracing/p2-ft-j39-the-meshlet-hierarchy-and-page-file.md)) pinches one or two edges into four triangles at 3 of its 25 cuts, judged by its stored errors alone, with no view. No edge is left with one triangle (no crack), the triangle counts fall at every step, no group's sphere leaves its parent's and no error falls below a finer group's, so it comes from the simplifier, not the cut, and no frame shows it yet. It is not the sloppy simplifier: this model never fell back on it, and [J165](../../03-done/rendering/p3-is-j165-levels-of-detail-ignore-normals.md) took it out. Open: whether other models do it, whether it is an attribute seam or a locked border, and whether a cook option removes it. Until then the render suite holds a cut to even edge counts with at most two pinched ([culling meshlets](../../../rendering.md#culling-meshlets)). |
| A swapchain whose format changes when it is recreated | `Renderer::RecreateSwapchain` throws; surviving it rebuilds the output and overlay pipelines and re-initialises ImGui's Vulkan backend, whose fragment stage follows the format. lavapipe cannot change format, so it is tested on a GPU. |

**Feature doc:** [rendering](../../../rendering.md).
