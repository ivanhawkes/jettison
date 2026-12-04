---
title: 'Ranged reads in the VFS'
description: 'J43''s first delivery, ahead of its stage'
date: '2026-11-29'
author: Ivan Hawkes
params:
    completionDate: '2026-11-29'
    due: null
    dependencies: null
    references:
        - p6-ep-j43-geometry-streaming
---

Ranged reads in the VFS, J43's first delivery taken ahead of its stage, placed by the user the same
day.

<!--more-->

`Vfs::FileSystem::ReadRange` reads a size from an offset of the topmost file at a path, a loose file
from the disk and a file stored in a pack in place by `pread`, a compressed one decompressed whole
and cut; a range not within the file is refused before anything is allocated, naming the file, its
size and the range, in arithmetic that cannot overflow (`Detail::CheckRange`). Exit criterion as
met: the vfs suite reads ranges of the topmost loose file, an empty one at its end, and refuses four
past it, the overflowing ones among them; and reads ranges of a stored and a compressed file in a
pack as the loose files' read, refusing one that runs a byte past a file's end while still within
the pack ([the file system](../../../files-and-mods.md#the-file-system),
[packs](../../../files-and-mods.md#packs))
