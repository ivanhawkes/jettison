---
title: 'A model file read once'
description: 'glTF read and parsed once on the I/O worker'
date: '2026-11-28'
author: Ivan Hawkes
params:
    completionDate: '2026-11-28'
    due: null
    dependencies: null
    references: null
---

A model file read once, J27's row: a glTF file is read and parsed once on the I/O worker
(`Animation::ModelFile`, in animation, which render depends on), and its rig and its geometry are
each a resource made from that parse by the resource manager's new `DerivedLoader`, with their own
handles and reloads; a change on the disk, or `ReloadAll`, makes both again from one read, and the
parse is not kept once they have it (`Loader::keep`). The resource suite counts a source's reads for
two types made from it, the render suite the arm's and the crate's reads for rig and geometry, once
and once more on a change; the reference views and the smoke test unchanged on lavapipe, no pin
moved ([rendering](../../../rendering.md#models-and-textures),
[resources](../../../files-and-mods.md#resources))

<!--more-->
