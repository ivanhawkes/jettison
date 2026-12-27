# Terrain

How ground would be drawn, painted, stood on and streamed here
([J136a](kanban/01-to-do/rendering/p0-ft-j136a-terrain.md) and the steps after it). It is a design
from research: none of it is built. Read [rendering](rendering.md), [physics](physics.md) and
[streaming a world](streaming-a-world.md) first.

A sentence with a link to a [source](#sources) says what that source says. What is worked out here
is marked *ours*. No figure in it was measured on this engine unless it says so.

## The answers

| Question | Recommended |
| --- | --- |
| Shape | The [cook](glossary.md#cook) turns each tile of heights into an ordinary model with meshlets. No new way of drawing |
| Cracks and popping | The vertices on a tile's edge are kept at every level; the rest is as for any model |
| Paint | Weights in images, eight materials a tile at most, the three strongest at a pixel, blended by their relief |
| Cliffs, caves, overhangs | Models set into the ground, drawn with the ground's own materials; a hole where one goes in |
| Far off | One small colour image a tile, which rays and plants read as well |
| Collision | A height field in Jolt, from the same heights at the same spacing |
| Tracks, snow, wetness | A map round the camera, seen and not felt |
| A cache of blended ground (virtual texture) | Not now. Measure the blend first |
| Two levels | Everyday: about 1 to 1.5 ms. Costly: about 2.5 to 3.5 ms. Estimates, at 1440p |

**Paint stays off the vertices, and the research agrees.** No shipped system read keeps it on the
vertices of the mesh it draws: each has a map, of its own resolution or the heights'.

## What others shipped

| Game or engine, and the source | Shape | Materials | Cost, as stated |
| --- | --- | --- | --- |
| Battlefield 3 ([GDC 2012](#s-bf3)) | Patches of 16 by 16 squares, edges stitched | Painted masks, blended into a virtual texture at 32 texels a metre | PS3: 2.5 to 3 ms full screen, where blending each pixel took 10 to 20 |
| The Witcher 3 ([GDC 2014](#s-witcher), before release) | Clipmap of 5 levels, tessellated; about 0.37 m between vertices (printed as cm) | Two materials a point, 16 bits: which two, scale, slope | About 53 MB of maps, 10 MB more for shadows |
| Far Cry 4 ([GDC 2015](#s-fc4)) | Height map near, baked meshes past 300 m | 4 blended layers and many decals, cached at 10 texels a cm | PS4, the cache alone: 0.1 ms at rest, 0.5 to 1 ms moving; 220 MB |
| Ghost Recon Wildlands ([GDC 2017](#s-wild)) | Quadtree, tessellated | An index a point into 143 materials, 32 loaded; cached | Xbox One: under 8 ms, mostly; cache of 200 MB at 1080p, 1 GB at 4K |
| Far Cry 5 ([GDC 2018](#s-fc5)) | Quadtree chosen and culled on the GPU, half a metre a sample | An index a metre into about 150 materials, 32 loaded; cached; cliffs by three projections | 1.5 to 2 ms, console not named; choosing and culling 0.1 ms |
| Call of Duty ([SIGGRAPH 2023](#s-cod)) | Quadtree of *simplified* meshes, 8 bytes a vertex | Masks a layer, then an index map with 4 materials a pixel at most; cached | 27 MB of meshes on the big map; page work bounded a frame |
| Unreal 5 ([documentation](#s-nanite)) | Landscape as Nanite geometry; optional displacement | Weights, a component paying for the layers it uses | Both forms of the ground are kept in memory; no times given |

- **Tessellation is used sparingly.** Far Cry 5 built it and [rejected it for its cost](#s-fc5),
  using small meshes for stones and ruts. Ragnarök has it [only where snow is disturbed](#s-gow).
- **Large palettes went from a mask a layer to an index map.** Call of Duty's reasons were the limit
  of 32 layers, their memory and an [unpredictable cost](#s-cod).
- **Most cache the blend.** Of the games, all but The Witcher 3 do; in Unreal it is an option.

## Shape

- **Quadtree patches** ([CDLOD](#s-cdlod)): one small grid drawn many times, its vertices sliding to
  the coarser grid before the change, so nothing pops and nothing needs stitching. The triangles go
  where the camera is and not where the ground is rough.
- **Clipmaps** ([Losasso and Hoppe](#s-clip)): rings of grid that move with the camera, as in
  Godot's [Terrain3D](#s-t3d). The paper packed a 40 GB height map a hundredfold.
- **Concurrent binary trees** ([Benyoub and Dupuy, 2024](#s-cbt)): triangles split on the GPU until
  each is small enough, with no cracks by construction. On a Radeon 6800 XT the update takes 0.1 ms
  and 7 MiB, and drawing a planet 1.7 to 1.9 ms. Unity showed [ground 2 km square](#s-unity) with
  it, as work in progress.
- **Virtual geometry:** the ground cooked to clusters, as any dense model. Unreal does it, and warns
  that seams between its parts [show as tiny holes](#s-nanite) far off, which it hides with skirts.
  Its 5.8 adds an [experimental ground of meshes](#s-mesh), overhangs included.

### Recommended: a tile is a model

The cook reads the heights and writes, for each tile, a model like any other. *Ours*, from the code:

- **All of it is there:** [culling](rendering.md#culling-meshlets) by view, cone and what is hidden,
  levels by a pixel of error, [streaming by pages](rendering.md#streaming-meshlets) under the
  [budget](rendering.md#the-geometry-budget), the [ray structures](rendering.md#ray-tracing), motion
  for [temporal anti-aliasing](rendering-effects.md#temporal-anti-aliasing), and the indexed path
  for devices without mesh shaders. Every other way needs each of these made again. And its
  triangles go where the ground is rough.
- **No cracks.** The cook already locks a vertex where two materials of one model meet
  (`Meshlets.cpp`). Locking those on a tile's edge is the same step, and the indexed levels already
  keep their borders. Normals come from the whole field, or light shows each join.
- **The far view is free.** A tile's coarsest meshlets are always loaded, which is the coarse ground
  the [streaming design](streaming-a-world.md#the-far-view) asks for.

What it costs, *ours*:

- **Disk.** A tile 256 m across at a sample a metre is 131,072 triangles. At the 33 bytes a triangle
  our cooked asteroid takes, that is 4.3 MB, or 1.1 GB for 4 km by 4 km, where the heights alone are
  34 MB. The cook therefore simplifies the finest level by a set error, 2 cm to begin with. How much
  that saves depends on the ground, and is the first thing to measure.
- **A floor of triangles.** A tile's 1,024 edge vertices stay however far it is, so 256 tiles are
  never under about a quarter of a million triangles. Each holds a page of 128 KiB at least, a
  quarter of the pool. Should either show, skirts come instead of kept edges.

*Rejected:* patches from height maps, made by mesh shaders: the second choice, whose small data and
live relief do not yet repay a second path through every pass. Binary trees, for the same reason,
until a planet is landed on, which would change the tiles and the collision too. Voxels, which only
ground dug in play needs.

### Holes, cliffs and overhangs

A height field has one height a place, so it cannot overhang. The shipped answer is a hole and a
mesh. Far Cry 5 marks [holes of a metre](#s-fc5) and adds cliff meshes that hold only position and
normal, shaded by the ground's own shader. Call of Duty has a [map of one bit](#s-cod) for the same.

Here a hole is a mask: the cook leaves out those squares, and Jolt has a [value for no
collision](#s-jolt). A cave or a cliff is a model from Blender, with a collision shape of its own,
that may use the ground's materials.

## Materials

An index map says which one material is at each point, and a pixel blends the four points round it.
It allows any number of materials at a byte a point. It cannot be filtered or shrunk like a picture,
its blends are a square wide, and Call of Duty had to [hide the squares](#s-cod) with noise and
transition materials made by hand. It is for tiles of more than eight.

Weights are filtered and compressed as pictures are, and blend as softly as they are painted. Their
fault was cost without a bound. **We bound it twice** (*ours*):

1. **Eight materials a tile at most,** listed by the tile, from as many in the world as wanted.
   Unreal does much the same: a component [drops the layers it does not use](#s-ue-mat), and four
   weights are an image.
2. **The three strongest at a pixel.** The fourth's weight is taken from each before they are scaled
   to one, so a material fades out as it loses its place and never jumps.

This fits what is built. A material may have 48 textures (`kMaterialTextureSlots`): eight materials
of colour, normal and roughness are 24, and the weights and the far colour 3 more. So a tile's
ground is one material file for one new program. Its textures stream once the [level
wanted](rendering.md#streaming-textures) is worked out from metres a repeat, since today a projected
texture is held whole.

The masks have half a metre a texel to begin with, twice as fine as the heights. **At a join** both
tiles must agree: the cook makes their edge texels the same at every level, and refuses a material
that crosses an edge into a tile that does not list it.

### At a pixel

- **Blended by relief.** Each material's colour has its height in its alpha, and the higher shows
  through, by [Mishkinis's method](#s-height). It costs no texture more.
- **Slopes.** A flat projection smears on a cliff. Three projections of four materials took Far Cry
  5 [48 samples](#s-fc5), and it had to cheat. We use the [two nearest](#s-biplanar) of the three,
  only where the slope needs them, and one on the flat, as [Wildlands](#s-wild) and [The Witcher
  3](#s-witcher) did.
- **No repeats seen from afar.** The far colour tints the near, and by some 200 m has taken over.
  For close to, [hex tiling](#s-hex) hides a repeat with three samples in place of one, so it is for
  the costly level.
- **Decals and roads.** A road is painted and its bed is in the heights. Its lines and patches are
  [decals](kanban/01-to-do/rendering/p4-ft-j133d-decals.md), which need nothing of the ground.

So the everyday level reads 12 textures a pixel on the flat, 21 on a slope and one to three far off
(*ours*: three materials of three maps, two weights and the far colour).

### Why no virtual texture yet

It pays where pixels are shaded more than once, where decals are many, and where memory is spare.
Here the [depth prepass](rendering.md#the-depth-prepass) means a pixel is shaded once. Against it:

- it is worst when driving or turning fast: Far Cry 4 [spread its pages over frames](#s-fc4), and
  Call of Duty shows [low pages](#s-cod) after a quick turn;
- compressing the pages is where Call of Duty sees its [greatest loss of quality](#s-cod);
- it holds 200 MB or more, nothing in it may depend on the camera, and it is a large system.

It comes back if the blend costs more than its target, or with hundreds of decals in view.

## Objects that meet the ground

Far Cry 5 lets any shader ask the ground's [height and colour](#s-fc5), to bend roots and rubble to
it. The Witcher 3 [tints its grass](#s-witcher) from a picture of the ground. Our far colour gives
[plants](kanban/01-to-do/rendering/p6-ft-j136b-plants-by-the-thousand.md) that tint.

### Tracks, snow and wet ground

- **Batman: Arkham Origins** drew prints into [height maps of 512 at most](#s-batman), about 2 MB,
  in under 1 ms on PS3 and Xbox 360. Consoles faked the depth in the pixel shader; PCs tessellated.
- **Red Dead Redemption 2,** by [another's study of a frame](#s-rdr2), gathers prints and wheel
  tracks in one map, 2048 square, and shades them with parallax.
- **God of War Ragnarök** went from parallax to [real displacement](#s-gow), on PS4 too,
  tessellating only ground that is disturbed.

**Recommended:** one map round the camera, into which wheels and feet press. The ground's program
reads it to darken, flatten and tilt the surface, and with parallax on the costly level. It is
[presentation](glossary.md#presentation) only: no save holds it, no machine need agree on it, and a
wheel does not sink. Call of Duty keeps its displacement small for [the same reason](#s-cod):
collision does not know of it.

Ground that gives way for real changes the simulation's heights. Jolt can [set them in
play](#s-jolt), but then they are saved, hashed and sent, so a game has to ask.

**Wetness** is one number for the weather, and a mask where water gathers: darker, smoother, and
first in the low places.

## Light

- **Shadows** near by are the [sun's rays](rendering.md#sun-shadows-by-rays), which end at 2 km. For
  hills further off, The Witcher 3 kept a map of the [height below which ground is in
  shadow](#s-witcher), made again as the sun moves, in 10 MB. We take that, as one coarse map of the
  whole field.
- **In the ray structures** a tile is a model at its ray-tracing level, which exists. What is new is
  its colour at a hit: a ray reads the far colour, one texture, and never the blend. Assassin's
  Creed Shadows does [likewise](#s-acs): coarse ground near the player, with an atlas of its own.
  [Probes](kanban/00-epics/rendering/p4-ep-j135-bounced-light.md) see the ground by the same hits.

## Collision

**The same heights at the same spacing, so what is seen is what is stood on.** A coarser field saves
memory we do not need yet, and sinks wheels or floats them. *Ours*, from Jolt's source:

- Jolt cuts each square along one fixed diagonal, from (x, y) to (x + 1, y + 1). The cook must cut
  the same way, or a wheel is off by centimetres on every bump.
- The drawn ground then differs only by the simplification, 2 cm, and by a pixel of level of detail.
- Eight bits a sample are counted within each small block, so the error is millimetres.
  `CalculateBitsPerSampleForError` says what a wanted error takes, and the cook asks it.
- It pads the samples to a whole number of blocks, with no collision there. A tile of 256 squares
  has 257 samples and becomes 258.
- **Each tile is a body,** so Jolt's check for false bumps, which works [within one
  shape](#s-jolt-docs), does not see across a join. A wheel that is a ray is not troubled. A crate
  that slides over a join has to be tried early.

The strongest material of each square goes into the shape, a byte a square, so a
[footstep](kanban/01-to-do/audio-and-animation/p4-ft-j142-footsteps-by-surface.md) or a
[wheel](kanban/01-to-do/simulation/p3-ft-j152-wheeled-vehicles.md) learns its surface from the cast
it makes already, on a server too. Paint therefore counts as the [world's
content](files-and-mods.md#the-servers-world-content), and a mod that repaints a road changes its
grip for all.

## Making it

**Blender paints and places; the cook does the rest.** A terrain is a small file and some images:

| Input | Form |
| --- | --- |
| Heights | PNG of 16 bits, with the lowest and highest in the file. The cook reads such images already |
| Weights, holes | PNG of 8 bits, four materials an image, painted in Blender or written by a tool |
| Far colour | Made by the cook from the weights and the materials; painted over if wanted |
| The file | Spacing, size of a tile, the materials of each tile, first weights by slope and height |

Sixteen bits over 1,000 m of height are steps of 1.5 cm. Gaea's guide prefers [32-bit
files](#s-gaea) for fine heights; the cook would need a reader for them, so that waits. Hills may
come from Blender or from an erosion tool, whose masks of flow and deposit make good first weights.
Wildlands set most of its materials [by rule](#s-wild), as painting a world by hand was "a terrible
idea". So should we: slope and height first, then paint over them.

**Mods** replace a tile, or a material for all tiles at once. Of two that paint one tile, the later
wins.

## What it costs

**Estimates, all of them,** for an RTX 5060 Ti at 2560 by 1440 with ground over most of the screen.
They lean on Far Cry 5's 2 ms and on counting textures read, so either may be out by half.

| Work | Everyday | Costly |
| --- | --- | --- |
| Culling, depth and motion | 0.3 ms | 0.4 ms |
| Materials | 0.6 to 0.9 ms | 1.8 to 2.7 ms |
| Tracks | 0.1 ms | 0.2 ms |
| Ray structures, and far shadows as the sun moves | 0.2 ms | 0.2 ms |
| **Target** | **1.5 ms** | **3.5 ms** |

The costly level adds a fourth material, hex tiling, and parallax within some 15 m. It is a setting
for the player and changes nothing in the simulation. The [whole
frame's](rendering.md#measuring-the-frame) budget is 4 ms, measured at 1080p, so the costly level is
for good hardware or for a still.

Memory, for 4 km by 4 km: 45 MB for collision, on the processor ([worked
out](streaming-a-world.md#the-simulation)); a share of the 128 MiB pool there is, for meshlets; 270
MB for weights and far colour were every level held, perhaps 50 as streamed; and 270 MB at most for
sixteen materials of three maps, 2048 square, of the 2 GiB for textures.

## What to measure first

1. **Triangles and megabytes a tile** at 1, 2 and 5 cm of error, on smooth, rough and eroded ground.
2. **The blend** at 1440p with three materials and with four, on the flat and on a slope. It decides
   whether a virtual texture is ever wanted. If it is dear, try one material a pixel at random
   first, as Far Cry 5 did on [cliffs](#s-fc5): temporal anti-aliasing would smooth it.
3. **The simplifier's edges:** that two tiles meet with no gap at any pair of levels.
4. **A fast drive:** pages and textures arriving at 50 m/s.

## The order to build in

| Step | What it gives |
| --- | --- |
| [J136a](kanban/01-to-do/rendering/p0-ft-j136a-terrain.md) | Hills in the ground sample, driven on, with the grid over them. No new shader |
| [J136f](kanban/01-to-do/rendering/p6-ft-j136f-ground-painted-and-blended.md) | Paint: weights, blending by relief, slopes, the surface's name |
| [J136g](kanban/01-to-do/rendering/p6-ft-j136g-ground-in-many-tiles.md) | Kilometres of it, streamed |
| [J136h](kanban/01-to-do/rendering/p6-ft-j136h-ground-seen-from-far-off.md) | The far colour, for distance, rays and plants |
| [J136i](kanban/01-to-do/rendering/p6-ft-j136i-cliffs-holes-and-caves.md) | Holes, and models in the ground's materials |
| [J136j](kanban/01-to-do/rendering/p6-ft-j136j-tracks-and-wet-ground.md) | Tracks and wetness |
| [J136k](kanban/01-to-do/rendering/p6-ft-j136k-ground-close-to-the-camera.md) | The costly level |
| [J136l](kanban/01-to-do/rendering/p6-ft-j136l-shadows-of-far-hills.md) | Shadows past 2 km |

## Sources

Read on 2026-12-27. The talks and papers were read as slides or text; web pages marked * were read
through a summary of the page.

- <a id="s-bf3"></a>Widmark, [Terrain in Battlefield 3](https://media.contentapi.ea.com/content/dam/eacom/frostbite/files/gdc12-terrain-in-battlefield3.pdf), GDC 2012
- <a id="s-witcher"></a>Gollent, [Landscape creation and rendering in REDengine 3](https://media.gdcvault.com/GDC2014/Presentations/Gollent_Marcin_Landscape_Creation_and.pdf), GDC 2014
- <a id="s-fc4"></a>Chen, [Adaptive virtual texture rendering in Far Cry 4](https://media.gdcvault.com/gdc2015/presentations/Chen_Ka_AdaptiveVirtualTexture.pdf), GDC 2015
- <a id="s-wild"></a>Werlé and Martinez, [Ghost Recon Wildlands: terrain tools and technology](https://666uille.files.wordpress.com/2017/03/gdc2017_ghostreconwildlands_terrainandtechnologytools-onlinevideos1.pdf), GDC 2017
- <a id="s-fc5"></a>Moore, [Terrain rendering in Far Cry 5](https://media.gdcvault.com/gdc2018/presentations/TerrainRenderingFarCry5.pdf), GDC 2018
- <a id="s-cod"></a>Etienne, [Large scale terrain rendering](https://advances.realtimerendering.com/s2023/Etienne%28ATVI%29-Large%20Scale%20Terrain%20Rendering%20with%20notes%20%28Advances%202023%29.pdf), SIGGRAPH 2023
- <a id="s-acs"></a>[Raytracing the world of Assassin's Creed Shadows](https://advances.realtimerendering.com/s2025/content/Advances%202025%20-%20Raytracing%20the%20world%20of%20Assassin's%20Creed%20Shadows.pdf), SIGGRAPH 2025, read in part
- <a id="s-cbt"></a>Benyoub and Dupuy, [Concurrent binary trees for large-scale game components](https://arxiv.org/pdf/2407.02215), 2024; <a id="s-unity"></a>Deliot and others, [the same for terrain](https://www.advances.realtimerendering.com/s2021/Siggraph21%20Terrain%20Tessellation.pdf), SIGGRAPH 2021
- <a id="s-cdlod"></a>Strugar, [CDLOD](https://github.com/fstrugar/CDLOD); <a id="s-clip"></a>Losasso and Hoppe, [Geometry clipmaps](https://hhoppe.com/geomclipmap.pdf), SIGGRAPH 2004; <a id="s-t3d"></a>[Terrain3D](https://terrain3d.readthedocs.io/en/latest/docs/system_architecture.html) *
- <a id="s-hex"></a>Mikkelsen, [Practical real-time hex-tiling](https://jcgt.org/published/0011/03/05/paper.pdf), JCGT 2022; <a id="s-height"></a>Mishkinis, [Advanced terrain texture splatting](https://www.gamedeveloper.com/programming/advanced-terrain-texture-splatting) *; <a id="s-biplanar"></a>Quilez, [Biplanar mapping](https://iquilezles.org/articles/biplanar/) *
- Epic: <a id="s-nanite"></a>[Nanite with landscapes](https://dev.epicgames.com/documentation/en-us/unreal-engine/using-nanite-with-landscapes-in-unreal-engine) *, <a id="s-ue-mat"></a>[landscape materials](https://dev.epicgames.com/documentation/en-us/unreal-engine/landscape-materials-in-unreal-engine) *, <a id="s-mesh"></a>[Mesh Terrain](https://forums.unrealengine.com/t/knowledge-base-introduction-to-mesh-terrain/2707493) *
- Snow and mud: <a id="s-batman"></a>[Batman: Arkham Origins](https://www.slideshare.net/colinbb/gdc2014-deformable-snow-rendering-in-batman-arkham-origins), GDC 2014 *; <a id="s-gow"></a>[God of War Ragnarök](https://80.lv/articles/santa-monica-s-senior-programmer-on-how-god-of-war-ragnar-k-s-snow-system-was-made), an interview *; <a id="s-rdr2"></a>[a frame of Red Dead Redemption 2](https://imgeself.github.io/posts/2020-06-19-graphics-study-rdr2), not Rockstar's *
- <a id="s-jolt"></a>Jolt's `HeightFieldShape.h` and `.cpp`, at the version we build, and <a id="s-jolt-docs"></a>[its documentation](https://jrouwe.github.io/JoltPhysics/index.html) *; <a id="s-gaea"></a>[Gaea's file formats](https://docs.quadspinner.com/Guide/Using-Gaea/FileFormats.html) *
