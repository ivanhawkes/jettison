---
title: 'Closed documents run no data views'
description: 'A closed data-for left aliases by address'
date: '2026-12-24'
author: Ivan Hawkes
params:
    completionDate: '2026-12-24'
    due: null
    dependencies: null
    references: null
---

A closed document's data views no longer run, a third patch to the pinned RmlUi 6.3.

<!--more-->

RmlUi moves a removed element's views aside but runs them once more in the next update, and a closed
document lives until that update ends. A `data-for` in one whose list had grown inserted rows into
it, leaving their aliases, kept by element address, for whatever element was next made there, which
then showed or acted on another row.

Built: `rmlui-closed-views.patch` (`source/external/patches`), which skips a view whose element no
longer has the data model. A tree fetched before takes it at its next configure, with no clean fetch.
Decided: patched in RmlUi rather than updating the context after each close, which every caller of
`Close` would have to know; nothing was sent to RmlUi's project.

Exit criterion as met: the ui suite's *a closed document's views are not run again* closes a
document, grows its list and counts no element made by the next update; without the patch it made 7.
The whole Debug CTest passed, 41 of 41.
