---
title: 'A texture''s coarsest levels first'
description: 'Finer levels read by range as draws near'
date: '2026-12-03'
author: Ivan Hawkes
params:
    completionDate: '2026-12-03'
    due: null
    dependencies: null
    references:
        - p6-ep-j79-texture-streaming
---

A texture's coarsest levels loaded first and its finer ones read as draws near, J79a, J79's first
step.

<!--more-->

**Loading:** a cooked KTX 2 file larger than 128 a side, of UASTC or uncompressed levels laid out
smallest first, its level of 128 its largest halved exactly, is read by range
(`Resource::Loader::load`, a loader reading its file itself): its header, its index and descriptors,
then its levels of 128 and smaller, decoded as a KTX 2 file of those levels alone
(`Render::Ktx2HeadBytes`, `ReadKtx2Levels`, `Ktx2LevelRange`, `DecodeKtx2Levels`); any other texture
is read whole.

**Wanting:** each draw in the view, by its named or library material, wants of each streamed texture
the level it samples at its finest, less one (`WantedTextureLevel`), from the most pixels a unit of
the model covers in its bounds (`Renderer::WriteMaterials`) over the fewest coordinates a unit spans
as a device reads them (`Model::m_texCoordDensity`), for a program that says it reads its textures
through the mesh's sets (`ProgramDefinition::streams`: `mesh`, `unlit`, `glass`), every level for
any other.

**Reading:** `MaterialCache::BeginFrame` reads a texture's wanted levels and all coarser by one
range on the I/O worker, four at once, and replaces its image and element with them; the renderer is
streaming while any are read or wanted (`IRenderer::Streaming`). `FrameStats::textureBytes` in
`GetFrameStats`, the Renderer panel and `--benchmark`.

**Decided:** the level a draw samples bounded on the CPU, not read back from the fragment stage,
whose writes to a buffer would cost every opaque program its early depth test; a texture's levels
read again whole from the finest wanted, not copied on the device from its last image, a third more
read for no copy and no layout change of an image a frame in flight reads. Exit criterion as met:
the render suite decodes the panels' and the floor grid's levels from their ranges alone to the
bytes of the whole file's, for BC7 and RGBA8, refuses a short range, reads BasisLZ and small files
whole, holds the wanted level and the density of a quad, a line and a point, and on lavapipe loads
the 2048 floor grid from level 4 and, drawn at 4096 pixels a unit, reads the rest, the textures then
holding the whole chain; the resource suite loads through a loader that reads its file itself; all
49 reference frames unchanged to the pixel on lavapipe, the planets' 4K maps, whose program reads
them by longitude and latitude, streamed whole ([streaming
textures](../../../rendering.md#streaming-textures))
