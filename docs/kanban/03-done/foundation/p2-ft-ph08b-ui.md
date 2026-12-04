---
title: 'UI'
description: 'Phase 8b'
date: '2026-11-12'
author: Ivan Hawkes
params:
    completionDate: '2026-11-12'
    due: null
    dependencies: null
    references:
        - p2-ep-ph08-ui-audio-and-persistence
---

Phase 8b, ui.

<!--more-->

## Work

Done 2026-11-12. RmlUi behind `ui/UiSystem.h`, with no RmlUi type in its interface: documents,
stylesheets, templates, fonts and images read through the VFS, its messages through the log under
`ui`, counted. It draws into `Render::Overlay` (`render/Overlay.h`), a plain draw list the renderer
draws in the output pass after the tonemap and under the dev tools, with the `overlay` program,
uploading a texture as a draw first names it and releasing it once the overlay lets it go
(`vulkan/OverlayRenderer.h`; the texture upload shared with materials, `vulkan/TextureUpload.h`).
FreeType in every tree, linked by RmlUi's font engine and by ImGui's rasteriser (`imgui_freetype`).
Data models (`ui/DataModel.h`) bind any type registered with Reflect, read in place through the
field addresses `Reflect::TypeBuilder::Field` now records (`Reflect::AddressOf`), and events that
become commands; snapshots carry the components a world shows (`SimWorld::ShowInSnapshots`,
`Snapshot::Components`, `Snapshot::Get`). The shell feeds the UI the window's events in order, from
GLFW callbacks chained over ImGui's, and a click on a panel is not a pick. The sample game's first
slice, from the Civilisation Simulation's plan ([sample game](../../../sample-game.md)): eight goods
and two markets as definitions, prices by scarcity and a listing fee, market ticks, the ship's hold
and credits, and trading when docked (`app/src/Trading.h`); the market screen (M) and the
saved-games screen (L, the load screen carried from 8a); the smoke sequence gains a trade stage.

## Exit criterion

Met: the market screen shows the market of the station the ship is at, made from the simulation's
snapshot and never from the world, and its Buy sends a trade the step answers, which the screen
shows: in the app suite, through `ui/market.rml` itself, with a mouse click a single trade; in the
render test's orbit scene under validation, its station and stock checked against the snapshot and
the refusal of an undocked ship shown; and in the shell on Xvfb, flown into Ostra Highport's port,
docked, and bought from by mouse. The UI suite holds RmlUi to the VFS (a mod's stylesheet shadows
the base's), to the overlay, and to the data model; the render test fails on any warning RmlUi logs.
