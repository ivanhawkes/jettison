---
title: 'UI reloaded, and RmlUi''s debugger'
description: 'Two of J14''s bullets'
date: '2026-11-28'
author: Ivan Hawkes
params:
    completionDate: '2026-11-28'
    due: null
    dependencies: null
    references: null
---

UI reloaded as its files change, and RmlUi's debugger, two of J14's bullets: a document, a
stylesheet, its `.patch.rcss` or a template changed on the disk reads every open document again in
development (`UiSystem::ReloadChanged`, on the resources' 500 ms poll, `FileInfo` compared, RmlUi's
stylesheet and template caches cleared), each keeping its handle, whether it is shown and its data
model, a document that no longer loads keeping the last; RmlUi's debugger is the dev tools' *Game UI
debugger* checkbox (`UiSystem::ShowDebugger`, made when first shown). The ui suite restyles a
changed stylesheet and keeps a reloaded document's model and events; the smoke test and the
reference views unchanged on lavapipe ([UI](../../../ui.md))

<!--more-->
