# Terrain

How ground is drawn and stood on here, and how it would be painted and streamed. It is a design from
research, agreed by the user on 2026-12-27. Its first steps are built,
[J136a](kanban/03-done/rendering/p0-ft-j136a-terrain.md), hills from heights, drawn, driven on and all
loaded, J136f, their paint, J136q, the add-on that makes both in Blender, J136m, roads, J168, their bridges and what stands beside them, J136h, their look from far off, J136l, [their shadows](rendering.md#shadows-of-far-hills) from there, and J136i, [holes](#holes-and-what-is-set-into-the-ground) ([what is built](#what-is-built);
[how to use it](painting-ground.md)). The rest is not. Read
[rendering](rendering.md), [physics](physics.md) and [streaming a world](streaming-a-world.md)
first.

A sentence with a link to a [source](#sources) says what that source says; *ours* marks what is
worked out here. A figure is an estimate unless it says it was measured.

## The answers

| Question | Recommended |
| --- | --- |
| Shape | The [cook](glossary.md#cook) turns each tile of heights into an ordinary model with meshlets. No new way of drawing |
| A large world | Tiles are loaded and let go in clusters of 1 km, each with one far model |
| Paint | Masks in images, eight materials a tile at most, the three strongest at a pixel, blended by their relief |
| Cliffs, caves, overhangs | Models set into the ground, drawn with the ground's own materials; a hole where one goes in |
| Collision | A height field in Jolt, one a cluster, from the same heights at the same spacing |
| Roads | A curve drawn in Blender. The cook raises or cuts the ground to meet it, and paints it |
| Plants and clutter | Painted as density, or following a material by rule; the same places on every machine |
| Tracks, snow, wetness | A map round the camera, seen and not felt (the user's) |
| What else teams ask for | [Options](#options), off until a game or a player turns them on, and free until then |
| Making it | In Blender, with a view there that is near enough; the running game shows the rest a second or so later |

**Paint stays off the vertices.** Crysis gave [each vertex a material](#s-crysis), and drew a
triangle between three of them up to three times. The later systems read have a map instead, of its
own resolution or the heights'.

## What is built

**In the engine:** the cook turns `terrain/<name>.terrain.yaml` and the heights beside it into a model
a tile, a [height field](physics.md#height-fields) a cluster and an index of both. A game reads the
index, defines and places a static body a cluster (`Geometry::PlaceOf`), and draws the ground with
`Scene::AddTerrain`, whose tiles then come and go [by clusters](#clusters). The [ground sample's hills](sample-game.md#the-hills) are the example.

### The files

```yaml
# terrain/hills.terrain.yaml, in metres
version: 1
lowest: -16      # what an image's 0 stands for, and its 65535
highest: 49.535
spacing: 1       # between two samples
squares: 256     # along a tile's side
tiles: 4         # along a cluster's side
error: 0.02      # how far the ground drawn may be from the heights
materials:       # each laid over those before it; the first lies under all
  - {material: grass, surface: grass}
  - {material: rock, surface: rock, slope: [24, 31]}      # degrees
  - {material: snow, height: [40, 55]}                    # metres
  - {material: gravel, surface: gravel}                   # only where painted
over: {color: 1, normal: 1, green: up, edges: apart}   # the maps laid over it, if there are any
```

| File | What it is |
| --- | --- |
| `terrain/hills/r<row>-c<column>.png` | The source: a cluster's heights, a grey PNG of 16 bits with one more sample a side than it has squares. Rows go along +Z and columns along +X from the origin, and may be below nought: `r-1-c0.png` |
| `terrain/hills/<material>/r<row>-c<column>.png` | The source: a cluster's paint of one material, a grey PNG of two texels a square, white where it is whole. A cluster with none has no file |
| `terrain/hills/over/whole-color.png`, `over/clusters/r<row>-c<column>-color.png`, `over/tiles/r<row>-c<column>-color.png`, and each with `-normal` | The source: [a map laid over](#maps-laid-over-it) all of it, a cluster, or a tile by its row and column over the whole terrain |
| `defs/roads/hills/<name>.yaml` | The source: [a road](#roads-as-built), text |
| `defs/bridges/<name>.yaml`, `defs/tunnels/<name>.yaml`, `defs/roadside/<name>.yaml` | The source: a kind of [bridge or tunnel](#bridges-tunnels-and-what-stands-beside-a-road), and one of what stands beside a road |
| `models/terrain/hills/road-<road>-<node>.glb`, `.meshlets` | A bridge, by its road and the node it begins at |
| `materials/terrain/hills/deck-<strip>.material.yaml` | A road's strip for a bridge, whole where the ground's is broken away |
| `groups/terrain/hills/roads-r<row>-c<column>.yaml` | A cluster's bridges and all that stands beside its roads, as a group |
| `terrain/hills/holes/r<row>-c<column>.png` | The source: a cluster's [holes](#holes-and-what-is-set-into-the-ground), a grey PNG of a texel a square, open where it is over half |
| `defs/landforms/hills/<name>.yaml` | The source: a model set into the ground, a cave's, a cliff's or a boulder's |
| `materials/terrain/hills/r<row>-c<column>.material.yaml` | A tile's ground: its materials, of the program `ground` |
| `textures/terrain/hills/r<row>-c<column>-mask.ktx2`, `-mask-b.ktx2` | A tile's weights, a material a channel; the second for a fifth material and on, and neither for one alone |
| `textures/terrain/hills/r<row>-c<column>-road-mask.ktx2` | Where the road lies on a tile that has one |
| `terrain/hills/plants/<kind>/r<row>-c<column>.png`, `defs/plants/<kind>.yaml` | The source: where a kind of [plant](#plants) is painted, as a material is, and the kind |
| `textures/terrain/hills/r<row>-c<column>-plants.ktx2`, `-plants-b.ktx2`, `-plants-c.ktx2`, `-heights.ktx2` | How much of each kind grows on a tile, a kind a channel, and the ground it stands on |
| `terrain/hills/biomes/<biome>/r<row>-c<column>.png`, `defs/biomes/<biome>.yaml` | The source: where a [biome](#biomes) is painted, a grey PNG of a texel a square, and what grows in it |
| `textures/terrain/hills/r<row>-c<column>-far.ktx2` | A tile's [colour from far off](#far-off) |
| `textures/terrain/hills/r<row>-c<column>-over-color.ktx2`, `-over-normal.ktx2` | What of the maps lies over a tile |
| `textures/terrain/hills/far-r<row>-c<column>-over-normal.ktx2` | The normal maps over a cluster, 512 texels a side, for its far model |
| `textures/terrain/hills/far-r<row>-c<column>.ktx2`, `materials/terrain/hills/far-r<row>-c<column>.material.yaml` | A cluster's, 512 texels a side, and the ground it is for the cluster's far model |
| `models/terrain/hills/r<row>-c<column>.glb`, `.meshlets` | A tile, by its row and column over the whole terrain, from its corner of least X and Z |
| `models/terrain/hills/far-r<row>-c<column>.glb`, `.meshlets` | A cluster's [far model](#clusters), from the same corner |
| `groups/terrain/hills/r<row>-c<column>.yaml` | The source, if there is any: the [group](scene.md#groups) that comes and goes with a cluster, its root at the cluster's corner of least X and Z and at height 0 |
| `collision/terrain/hills/r<row>-c<column>.collision` | A cluster's height field, a [collision file](physics.md#a-models-collision-shape), and what is solid of its bridges and beside its roads, each [as Jolt built it](physics.md#parts-kept-as-jolt-built-them) |
| `defs/terrain/hills.yaml` | The index (`Geometry::TerrainIndex`): where the clusters start, the spacing, and each cluster's lowest and highest point, far model, groups, collision, coarse heights for [the shadows of far hills](rendering.md#shadows-of-far-hills), the box of all that is solid in it, and tiles. A definition, so a server has it, and a mod can add to it |

Two clusters that meet both hold the samples they share, and the cook refuses a pair that differ, naming
both files. It reads every cluster into one field, then cuts it, and never writes to the source. Each
tile has a key of its own, from its samples, those one round them and its settings, so a change inside a
tile cooks that tile and its cluster's collision; one beside an edge changes the slope there, and cooks
the neighbour too. A game sees a tile change as it runs, and stands on the change where it [watches for it](physics.md#keepers).

### The paint

- **Where a material lies unpainted** is its `slope` and `height`: nowhere at the first of the two values and whole
  from the second, whichever is the greater, and where it has both, by both. The rules are laid first, in the list's
  order, and then all the paint in the same order, so paint always wins.
- **A material** is any of the [library's](rendering.md#the-material-library) that is of `mesh`, with colour, normal and
  orm maps, and says how it is laid by one parameter, `ground: [metres a repeat, metres of relief]`. A repeat has to
  divide the tile's side. The cook warns of relief with no height in the colour's alpha, and of heights with no relief.
- **A tile lists the materials that lie on it,** worked out from the weights, its edges' texels included. So one that crosses a join is
  always in both tiles. More than eight is refused, naming the tile and all of them.
- **An edge's texels are of the line itself,** the mean of the paint either side, and each coarser level's edge is made
  along the edge alone. So two tiles have the same bytes there at every level.
- **The weights are not encoded in blocks.** They are RGBA8, 1.4 MB for four materials of a tile 256 m across, where BC7 would take
  0.35: UASTC put two tiles 67 of 255 apart on their join, where three materials met. On disk they are 1 to 190 KB.
- **The strongest material of each square** is in the collision, by its `surface`, or its own name if it has none
  ([surfaces](physics.md#surfaces)).
- **The blend** is `BlendGround` (`include/ground.glsl`). Each material is lifted by its share of the relief there, and
  what is within a fifth of that relief of the highest shows. Past 35 degrees a second projection fades in. The variant
  `fourth` blends four.

`scripts/make-ground-paint.py` paints the sample's, and `scripts/measure-ground.py` times the blend.

### Far off

A material's texture repeats every few metres, and a hillside of it shows that as a pattern. So the cook makes an image a tile of
the ground's colour, in which nothing repeats (`source/tools/cook/FarGround.cpp`, J136h).

- **Its colour** is what the blend makes, by the same source (`include/ground_blend.glsl`), of each material laid in patches a repeat
  across, each from a place of its own in the texture. So its mean is the near ground's, and there is nothing to match by hand. It has two texels a square, as
  the weights do, and is not encoded for the same reason: 1.4 MB a tile of 256 m, so 22 a cluster of 16, and the cluster's own 1.4. On disk each is some 0.5 MB.
- **Its alpha** is how much light from all round reaches the place: the mean occlusion of its materials, times the share of the sky seen over the
  slope it lies on, 16 ways and up to 256 m off, or a tile's side if that is less. It dims the ambient light near and far, so a valley is darker for nothing.
- **From 40 m to 200 m** it takes over (`GroundSeen`), with the materials' mean roughness and the ground's own normal.
- **Its texels are several pixels broad there,** so the materials' light and dark finer than a texel stay over it, from 400 m to 800 m going
  away. A repeat is seen by what is coarser, and that is left out. Past 800 m there is the image alone. The edges between
  materials are as sharp as its half metre, and look soft from 160 m to some 400.
- **A road's strip** is laid over it at every distance. The cluster's image has the road's tarmac, without its lines.
- **A ray's hit** reads it alone, so a mirror shows the ground in its colours.
- **A material whose maps are in another mount** than the terrain's cannot be read by the cook. A tile with one has no far image, nor has its cluster, and it is drawn
  by its materials at every distance.
- **A stroke of paint** makes the tile's image again and its cluster's; a change of height those of the tiles beside it too, for the sky they see.

### Maps laid over it

Pictures of the ground's colour and of its normal, made in World Machine, Gaea or the like, or painted: for the whole terrain, for a cluster of it, for a tile, or any of
them together, each finer one over the coarser (`source/tools/cook/GroundMaps.cpp`, J169). Each is a PNG, 2 to 8192 texels a side, its rows along +Z and its columns along +X.
Its alpha says how much it covers, and without one it covers all.

- **Colour**, sRGB, lies over the materials and does not replace them. Each material there is multiplied until its mean is the map's colour (`LaidTint`,
  `include/ground_blend.glsl`), so near by its grain and its stones are seen in that colour. The cook does the same to the far image, by the same source, so near and
  far agree. A material is made at most 8 times as light, or its grain would be all that is seen: the cook says when more than a little of a map is cut by that.
- **Normal**, of 8 bits a channel or better 16, is the way the whole ground faces, hills and all, and not detail to add to them: it takes the place of the ground's own normal, and
  the materials' lie on it. So ground of plain slopes is lit as if its gullies were there, near and from any distance; its outline and its shadows are the heights' still. Which
  material lies where it is steep goes by the heights too. Red is along +X, and green up the image, towards -Z, as World Machine, Blender and OpenGL have it; `green: down` is for DirectX's.
  The cook compares it with the heights and says when its green runs the other way, when it is mirrored, and when it is of the detail alone, which would light the hills as flat.
- **A texel that is the mean of normals far apart** is shorter for it, at every level, and the ground is made the rougher (Toksvig's). So a hill of gullies does not glint as it gets smaller.
- **A tile has one image of each,** as fine as the finest map over it, up to 4096 texels a side, in BC7: 5.6 MB for 2048 a side
  and 22 for 4096, loaded by levels as any texture is. A cluster with normals has one of them for its far model too, 1.4 MB. A tile with none has neither the images nor the variant, and is
  cooked and drawn as if there were no such thing.
- **Detail of colour finer than the far image's half metre** goes from 40 m to 200 m. A crack 18 cm wide is sharp at 100 m on a screen of 1440 lines, and faint at 150.
- **Joins.** The texels along the line two tiles meet on are of the line itself, the mean of every map that has it, at every level. So maps cut from one picture
  have no line between them, whether each has texels of its own up to the edge (`edges: apart`), or its outermost are the next one's too (`edges: shared`, and always for an odd
  side such as 1025). Two that differ there are both named by the cook, and laid.
- **Beside ground that has none** a cluster's or a tile's map fades out over its last 8 m. The terrain's own edge is no such line.
- **Roads** and their shoulders are left as they are, and the map fades in again as the shoulder ends. A model set into the ground takes the colour by how much sky it sees, so
  a cliff does and the inside of a cave does not, and never the normal, having its own.
- **The cook warns** also of a colour darker or lighter than ground is, and of one whose light and dark go by which way the ground faces, which has the sun in it.
- **A tile whose materials are in another mount** has no maps, as it has no far image, and the cook says so.
- **A ray's hit** has the colour, and is lit by the heights' normal.

`color` and `normal` are how much of each is laid, from nought to one.

### Plants

Grass and what grows low among it stands on the ground wherever a kind of it grows (J172). It is drawn only: nothing collides with it and
a server knows nothing of it. How it is drawn is [rendering's](rendering.md#plants); how it is painted, the [artists' guide's](painting-ground.md).

A terrain names its kinds, twelve at most, by `plants: [grass, clover]`, or by its [biomes](#biomes), which have more. Each is a file:

```yaml
# defs/plants/grass.yaml
version: 1
models: [models/plants/grass-tuft.glb, models/plants/grass-spread.glb]   # as many of each, 4 at most
levels: [6, 14, 30]    # metres off at which the next of a model's levels of detail is drawn
material: grass        # grows by itself on this material of the ground
grows: [1, 0]          # how much of it does amid the material, and besides where that gives way to another, 0 to 1
grouped: false         # true: it stands in groups with none between, on as much of the ground as it grows on
slope: [35, 25]        # degrees: none at the first, whole from the second; height the same, in metres
density: 36            # plants a square metre, before clumps thin them
scale: [0.75, 1.35]    # of the model, the least and the most
young: 0               # the share that is young growth, 0 to 1: many small and few tall, and low where it thins out
lean: 14               # degrees off upright at most
clumps: [2.5, 0.55]    # metres across, and how much thinner it is between them, 0 to 1
vary: [9, 0.35]        # metres across a patch of taller, lighter or drier ones, and how much they differ, 0 to 1
dry: [0.27, 0.22, 0.1, 0.07]   # a dry one's colour, linear, and the share of them
distance: 70           # metres to the last of them
sway: 0.05             # metres a plant's top gives for each metre of its height, to a metre a second of wind
tint: 0.7              # how much of the ground's colour its top takes; its root takes all of it
through: 0.45          # how much of the sun comes through it from behind
shade: 0.35            # how much darker the ground is beneath it, for the first eight of a terrain's kinds alone
living: true           # false for a pebble or a shell, which dead ground does not thin
```

- **Where a kind grows** is its paint, `terrain/<name>/plants/<kind>/r0-c0.png`, a grey image as a [material's](#the-paint) is. One with a
  `material` grows there by itself, and paint is over that: the middle grey, 128 of 255, leaves it as it is, white is all of it and black none. One with
  neither grows nowhere. Its slope, its height and [water](#water) limit it whatever is painted, and none stands on a road or its shoulder.
- **The cook** works that out, two texels a square, into an image a tile (`-plants.ktx2`, a kind a channel, and `-plants-b.ktx2` and `-plants-c.ktx2` for a fifth and a ninth and
  on), with one of the tile's heights and normals (`-heights.ktx2`), and the tile's ground's material names them. A tile where nothing grows has none.
  A stroke cooks that tile's paint again and no model, and a running debug game shows it.
- **Where each plant stands** comes by whole numbers from the kind, the tile and the plant's cell in a grid over the tile (`include/plants.glsl`):
  the same in every run and on every machine. They stand a little taller on the edge of where they grow, or lower if `young` says so. Nothing is kept for a plant, on the CPU or on disk.

`scripts/make-plant-models.py` makes the sample's models, in Blender.

### Biomes

A biome is a kind of country, a meadow or a desert, by a file of what grows there (J223a). It lists plants, pebbles and the like, and nothing else: the ground's
materials keep their own rules and paint, and a biome follows them.

```yaml
# defs/biomes/heath.yaml
version: 1
grows:
  - {plant: fern, share: 1}        # a kind of defs/plants, and how much of its own density it has here
  - {plant: pebble, share: 0.3}
```

```yaml
# terrain/hills.terrain.yaml
plants: [moss]         # grows in every biome, as it would without any; empty for none
biomes:                # each laid over those before it; the first is all that no other claims
  - {biome: meadow}
  - {biome: marsh, shore: [20, 8], water: [fresh]}   # metres from water: none at the first, whole from the second
  - {biome: heath, height: [30, 40], slope: [10, 15]}
  - {biome: steppe}                                  # only where painted
border: 16             # metres over which two whose paint meets are mixed
growByBiome: true      # false: cooked as if it named no biomes
```

- **Where a biome is** is settled as [where a material lies](#the-paint) is: the rules first, in the list's order, and then all the paint in the same order, so paint wins. `shore` is 50 m at most, under the
  water counts as at it, and `water` is the kinds it goes by, any but barren for none. The paint has one texel a square, half as fine as a material's.
- **What a kind's own file says still holds** inside its biome: its slope, height, water and `material`. One with no `material` grows all over its biome by itself, and its own paint is over that, the middle grey
  leaving it as it is. Paint of a kind outside its biomes does nothing.
- **A kind in no biome** grows in all of them, by its own rules, as it did before there were any.
- **Where two meet** each half metre is of one or the other, by chance, as often as there is of it. So plants of both stand among each other, and there is neither a line nor a gap. How dark the ground is under them is the mean of the two and no chance: laid by chance it was dark squares of half a metre. A rule's own two numbers are its width, and `border` is the paint's. Chance goes by the
  place alone, in whole numbers, so it is the same at every cook and on every machine, and two tiles have the same along their join.
- **The cover** of a tile (`-plants.ktx2` and the rest) then has, at each texel, its biome's number, how dark the ground is under all that grows there, and a channel for each of that biome's kinds. `plant_place.comp` reads the number,
  and by it the channel its kind has there. So the images go by the longest list in the tile, and not by how many biomes meet in it. All the kinds darken the ground, and not only the first eight.
- **For a game and a server,** `Geometry::BiomeAt(index, place)` gives the biome a place is in, by name and by what grows there: the strongest of each four squares, a digit each in the index, with no chance in it. For a sound of the place, its weather, or what lives there.
- **Refused,** by name: a biome with no file or twice in the list, a rule for the first, a seventeenth biome, and an eleventh kind in one, counting those that grow in all. A terrain's biomes have 120 kinds together at most.
- **To compare** with and without, give `growByBiome` as `true` and as `false`: with `false` the terrain's own `plants` grow as they always did, to the byte, and the biomes' paint is passed over.

`source/samples/ground/make_biome_ground.py` makes a small ground to look at and to time, where four biomes of five kinds meet, in the build tree and never committed. The build makes it too, for the reference views `ground-biomes`, `ground-biomes-high` and `ground-biomes-down`. The Blender add-on does not paint biomes [yet](kanban/01-to-do/rendering/p2-ft-j223e-biomes-painted-in-blender.md).

### Water

A terrain says where its water is, so that its plants keep to it or out of it (J222). It draws none: a game does that, from the index, as the
[ground sample's lake](sample-game.md#the-lake) is.

```yaml
# terrain/hills.terrain.yaml
water:
  - middle: [52, 98]   # by x and z, in metres
    size: [60, 60]     # its bounds, which go into the ground all round
    height: -3         # its surface's
    kind: barren       # fresh for none, brackish, salt or barren
    dead: 4            # metres of dead ground round it, of a barren one alone
    ground: dirt       # the terrain's material that its bed and its dead ground are laid of; as they were for none
```

All ground within the bounds that is lower than the surface is under it. Ground as low past them is dry, so lakes at several heights each have their own. What a [kind of plant](#plants) says of it:

| In its file | Is |
| --- | --- |
| Nothing | It grows on dry land alone |
| `depth: [-0.2, 0.6]` | The metres of water over its foot, least and greatest; below nought is ground above the surface. It thins out over a quarter of the range at each end, half a metre at most |
| `shore: 4` | How far from the shore it may be, on the level, on land or in the water, 50 m at most. It thins out over the last quarter. Whoever grows above the surface has to say it, or level ground far from any water would be marsh |
| `water: [fresh, brackish]` | The kinds it takes: any but barren for none |

- **The water that counts** at a place is what is over it, the highest of two; on dry land it is that whose shore is the nearest. It is never a barren one: there a fresh lake further off counts.
- **Barren water,** of acid or a hot spring, has nothing in it. The ground round it is dead: nothing grows in the inner half of it, and over the outer half it comes back to what it was. `dead` is the furthest it reaches: it is uneven, down to
  half of that, a patch every 4 m. 4 m for none said, and 0 for green up to the edge. That holds for every plant, another lake's marsh too. Ground as far above or below the surface as `dead` is wide is out of reach, so a cliff's top stays green.
  Its `ground` is laid as the rules by slope are, whole in the inner half and fading over the outer, so paint still wins. It adds a material to the tile and no image, unless it is the tile's fifth.
- **The cook** works it out with the rest of a plant's cover (`source/tools/cook/Plants.cpp`), by the shore as the ground's triangles have it, so a frame pays nothing. The cover has two texels a square: a plant may stand half a
  metre past where its rule ends. A swell, a tide or a lake drained as the game runs changes nothing of it.
- **Refused,** by name: a depth the wrong way round, a kind of water there is not, a plant for barren water, and dead ground round water that is not barren. A plant that wants a kind of water the terrain has none of is a warning.

### Clusters

Ground of kilometres is loaded a cluster at a time, by the camera the frame is seen from, a cinematic's included (`Scene::StreamTerrain`,
the frame system `terrain.stream`, J136g). 8 km square is the most it is made for.

| Distance to the cluster's box | What there is |
| --- | --- |
| Any | Its far model, always loaded |
| Within 1,250 m | Its tiles and its groups are loaded, the nearest cluster's first |
| Within 1,000 m | They are drawn, once every one of them is in, and the far model is not |
| 20 m past either | It goes back: the far model is drawn, or the tiles and the groups are let go. So a camera on the line does not make and drop them over and over |

- **The far model** (`Geometry::TerrainFarModel`) has 7,000 triangles at most, and 512 of skirt. Its edge keeps few of the
  ground's samples, the same for the two clusters that share it, so two far models meet. Tiles have every sample there, so the edge is raised until no part of it is under the ground, and a skirt
  hangs from it to below the ground: beside tiles there is no gap from either side.
- **The change** is a dither over `fade_in`'s time, in which each pixel has one or the other and never neither
  ([stand-ins](rendering.md#a-stand-in-and-what-it-stands-for)).
- **A cluster's groups are read beside the frame** and made 256 parts a frame at most (`kGroupStepsAFrame`), one cluster at a time in the order they were asked for, then
  its tiles ([how](scene.md#groups)). The far model stays until all of it is there. It is all placed at once, as it was before J192, in two cases:
  where loads are settled (`--frame-step`), so a capture's frames hang on no thread; and for a cluster first asked for when it is already near enough to be drawn, which a scene's
  first frame and a cut or a teleport nobody foresaw do, and a camera that travels does not.
- **A cut foreseen has its clusters ready** (J199). A sequence says where its camera will be in the next 10 s (`kSequenceAhead`), the game's camera after its end included, and a game about to move its player asks by `Scene::ReadyTerrain(scene, resources, place)`,
  each frame until it has moved: what is about the place is loaded as a traveller's is, a share a frame, under its far model, and the call returns whether it is all there. The models load as any do. What is asked for no longer is let go. A cut that comes sooner has the rest placed in its frame.
  Where loads are settled it is only read ahead, on the scene's thread, and placed as the camera is there, so a recording has the same frames and does not wait for the reading.
- **Its going** takes no share a frame but its models', of which 16 files are let go in each (`ModelCache::kFilesReleasedAFrame`): the far model is drawn long before. Its entities are few, as what stands still has none.
- **A group** is placed by a file and nothing else: put one where the table above says, and the index names it, before the one the cook makes of the cluster's roads. It may hold what any group may. It is
  only seen, so a house in it stops nobody; what does is the game's. What in it stands still [has no entity](scene.md#groups) until it is named.
- **A cluster with a broken file** keeps its far model, and the log says which file. A far model that is missing leaves a hole until the tiles are in.
- **Its [far colour](#far-off)** is J136h's image. A cluster without one, for a material of another mount, has a far model of one plain colour, which its tiles do not match.
- **Collision** is the simulation's, which never asks what a camera has loaded: all of it held from the start, or a cluster at a time by
  [keepers](physics.md#keepers), as the sample has it. The index has each cluster's collision file and its box, which is all a game needs to define its pieces.
- **Rays** meet the tiles that are loaded, and far models from there to their 2 km.

`scripts/make-wide-ground.py` makes a ground 8 km square to try it on, with two roads from edge to edge and six places of interest
in their clusters' groups, in the build tree and never committed; its header says how to fly over it.

### Roads, as built

A road is a file of text, which a server has too. A game may read it as a line to steer by; nothing in the engine does.

```yaml
# defs/roads/hills/ring.yaml: a road of the terrain hills. Metres and degrees, along the world's axes
version: 1
material: tarmac      # of the terrain's own, across the width
shoulder: gravel      # and beside it, thinning out over the shoulder; may be left out
strip: road-strip     # a library material laid along it, with its lines; may be left out
repeat: 16            # the metres a repeat of the strip covers
steepest: 8           # past these the cook warns, naming the node
mostBank: 8
closed: false         # true for a ring: from its last node it goes on to its first
nodes:                # two at least
  - {place: [84, 0, 37], out: [-1.2, 8.2], width: 8, bank: 0, shoulder: 8}
  - {place: [81, 0, 58], in: [1, -8.2], width: 8, bank: 5, shoulder: 12}
```

- **Its way** is a Bezier curve by x and z, `in` and `out` being its handles, from the node; without them it is straight. It is cut into pieces
  of half a metre, and everything goes by the nearest.
- **Between two nodes** its height, width, bank and shoulder each go evenly by the distance travelled, eased where that rate
  changes, and never pass the nodes' own (a monotone cubic).
- **The ground** is the road's, bank and all, as far as a square and a half past its edge, so that every triangle that touches it has all its corners
  on it. Over the shoulder it falls smoothly to its own. A `bank` above nought is lower on the right as the nodes go.
- **Where two roads overlap** the height is of both, each by how near its middle is, so they should agree there. Neither's strip is laid on the
  other, which leaves the crossing plain.
- **A ring** has no ends: its last node's way, height and lean go into its first's as into any other. Its strip's repeat is fitted, so that a whole number of them goes round.
- **All of it is done once, over the whole terrain and before it is cut** (`Roads`, `TerrainField::Meet`), so clusters and tiles have the same heights,
  paint and strip on their joins, to the byte. A terrain without a road cooks to the bytes it did before there were any.
- **The paint** goes over all other: the shoulders, and then the roads.
- **The strip** is laid by an image of half floats, a texel every half a square at the squares' own corners: how far across, the turn along
  its repeat as a cosine and a sine, and how much is left before it ends. `LayRoad` (`include/ground.glsl`) reads the strip's
  textures by it, at any level of detail, and which way the road runs from how the first of those changes. It is a variant of the program, so other tiles
  pay nothing. A tile has room for one strip and one repeat of it, or the cook refuses the two roads. The image is 2.1 MB for a tile 256 m
  across, and 0.1 to 0.26 on disk. A ray does not read it: in a reflection a road is its own material, without its lines.

`tests/data/road` in the cook has two roads and what they make of 291 places, and a ring with a bridge and 354, to which its suite and the add-on's are both held, to a
millimetre. The sample's two [roads](sample-game.md#the-road) are the example.

### Bridges, tunnels, and what stands beside a road

A node may say what there is from it to the next, each by the name of a file (`source/tools/cook/Roadside.cpp`, J168):

```yaml
  - {place: [22, 0.3, 87], width: 8, bridge: concrete}
  - {place: [10, 0, 64], width: 8, left: [barrier], right: [kerb, posts]}
```

```yaml
# defs/bridges/concrete.yaml: the outline of the right side, clockwise from the road's edge. The left is the same
version: 1
material: concrete                # of the library, for all but the road on it
outline:                          # metres out from the edge, and up from the road there
  - {out: 0.3, up: 0.9}
  - {out: 0.6, up: -0.35}
  - {out: -1, up: -1.1}
```

```yaml
# defs/roadside/posts.yaml
version: 1
model: models/road/post.glb       # its +X away from the road, and its -Z along it on the right
out: 1                            # metres from the edge to its origin
every: 12                         # metres from one to the next, fitted to whole ones
joined: false                     # true for lengths set end to end, that climb with the ground
solid: true
```

- **Under a bridge the ground is its own.** For the ground a road ends where a bridge begins, as it ends at its side: level for a square and a half, then falling over
  the shoulder. So there is a bank at each end for the deck to rest on. Stretches that follow on, of one kind, are one bridge.
- **The deck** has the road's height, width and bank at every half metre, and its strip. It is 3 cm above the ground's road, a rise made within its first metre, since the two lie over each other there.
  Upright sides stay upright where it is banked.
- **A model of the game's own** takes a deck's place where the file has `model` and nothing else: its origin at the bridge's first end and its -Z towards the
  other, level, with its own [collision](physics.md#a-models-collision-shape). It has to fit the road; nothing bends it.
- **A row** goes along its side of the road over all the stretches in turn that name it, on the ground there. It stops at a bridge, which has sides of its own, and leaves out what would
  stand on another road.
- **They come and go with their cluster,** by a group the cook makes, a bridge with the cluster its middle is on. So beyond a kilometre neither is seen (`shortcut:` a far model
  of a bridge, for a world where one is a landmark). Alike models are [drawn together](rendering.md), as any are. A cluster holds 5,000 of them at most.
- **What is solid of them** is in the cluster's own collision file, after its heights, so a game has it for nothing. A deck's surface is the road's and the rest of it its material's.
- **A change** cooks the cluster's group and its collision again, and the bridge that changed. Only a bridge put in or taken away changes the ground, at the tiles it reaches.
- **The cook warns** where the ground stands over a bridge's road. It refuses a bridge past the ground's edge, one all the way round a ring, and an outline that crosses itself.

**A tunnel** is a stretch marked with `tunnel: concrete`, of a kind in a file (J136i). A node has a bridge or a tunnel.

```yaml
# defs/tunnels/concrete.yaml: the outline of the right side of its room, from the road's edge up and in over the road. The
# left is the same
version: 1
material: concrete
outline:                          # metres out from the edge, at most 1, and up from the road there
  - {out: 0.8, up: 0.12}
  - {out: 0.8, up: 2.4}
  - {out: -2.3, up: 4.4}
parapet: 0.6                      # how far the wall at a mouth stands over the room, and over the ground behind it
```

- **The hill is its own over a tunnel.** The road's cutting ends at the mouth, and there a wall as wide as the road and 4 m more a side at a metre a square, as far as the cut ground can reach, holds the hill back.
- **The wall's top follows the ground,** a `parapet` over it: a line across from side to side and up the slope behind, so a hill that leans across the road has a wall that leans with it. It bends only over a hump, and is never lower than
  the room needs. Its foot goes a metre under the lowest ground beside it, and its back is closed round the lining.
- **The ground goes on into the mouth,** level, for three squares, and the last one and a half of them are cut away, so that no slope from there up to the hill stands in the room. The wall is four and a half
  squares deep, so it hides both. Nothing need be marked.
- **The lining** is swept along the road as a deck is, its faces inwards, and is solid. It is lit as round where two of its sides turn by less than 30 degrees, and has an edge elsewhere. It is dark inside by the [share of the sky](#the-grounds-materials-on-a-model) each corner sees, as a cave is: the cook gives it copies
  of its two materials that read their colour set so (`skySeen` in `mesh.program.yaml`). Materials of another program than `mesh` are lit by the whole sky.
- **It is one piece with its road:** the height, the bank and the bends are the road's, and rows beside the road stop at it.
- **The cook warns** where a tunnel comes out of the ground, with less than 0.3 m over its room. It refuses one no longer than its two mouths, nine squares.
- **Put a mouth where the hill is as high as the room,** or the wall stands up out of it.

### Holes, and what is set into the ground

A height field has one height at a place, so a cave or a cliff that overhangs is a model, set into the ground where a hole is cut for it (J136i).

- **A hole is marked by the square,** in an image beside the heights. **A sample has no ground where all four squares round it are marked,** and a triangle with
  such a corner is not there. So a hole's edge is the edge of its marks, except that at two of a rectangle's corners it cuts across the square, and it is never past
  them. Marks one square wide open nothing. The rule is Jolt's own, and is worked out in one place (`TerrainField::IsHole`).
- **All that is made of the ground has the same holes:** its tiles at every level of detail, its far model, its [height field](physics.md#height-fields), so a cast, a wheel and a picker, and
  what rays hit. The simplifier keeps every sample of a hole's rim. No plant grows within half a square of one, and a road's strip goes with the ground it is laid on.
  A row beside a road leaves out what would stand over one. A far model's holes are as coarse as its edge where they reach a cluster's, 16 m.
- **A landform** is what is set into the ground, each a file:

```yaml
# defs/landforms/hills/cave.yaml
version: 1
model: models/landforms/cave.glb
place: [-165, 0, 25]   # its origin's, in metres along the world's axes
turn: 0                # degrees about Y
surface: rock          # to a foot or a wheel; may be left out, for its model's own
```

- **It comes and goes with the cluster** its origin is on, in the group the cook makes of what [its roads have](#bridges-tunnels-and-what-stands-beside-a-road), and what is solid of it is in the cluster's
  collision file, so a game has it for nothing. Its shape is [its model's](physics.md#a-models-collision-shape): a cave needs a node named `collision-mesh-<name>`, since a hull has no inside.
- **Past a hole with nothing in it there is nothing:** what goes in falls for ever, and the game has to catch it. The cook warns of a hole that no landform or bridge is over, by their
  boxes, and knows nothing of what a game puts there itself.
- **A change** to the marks cooks the tiles they are on, their cluster's far model and its collision. A terrain with no marks is cooked to the bytes it was before there were any.
- **A model hides its own join:** the ground ends in the thickness of its rock, a metre or more, since a hole's edge is square by the metre. Where one drives in, its floor lies a little over the
  ground along the hole's edge and dips under it before that: lower, and the sky shows between them from inside.

#### The ground's materials on a model

So that rock runs on from the hill into the cliff, a landform may be laid of the ground itself (J136i). Name a material of its model:

| Name | What it is laid of |
| --- | --- |
| `ground` | What the tile its origin is on has: its paint, and the [rules by slope](#the-paint) |
| `ground-<material>`, such as `ground-dirt` | One of the terrain's materials, and over it the rules after that one: a cave's floor of dirt, with rock where it is steep |
| Any other | The library's of that name, as on any model |

- **The library needs one of each such name too,** what the model shows by itself: the sample's are in `materials/landforms`.
- **It is the ground's own program,** so the projection, the repeats, the relief blend and the distances are the ground's. The one difference is that the rules by slope are laid again by the
  model's own faces, for the paint knows how the ground leans and not how a cliff over it does.
- **For no line at its foot,** run the model into the ground in a curve that leaves along it, as the sample's cliff does: where the two lean alike they are laid alike. A sharp corner changes material
  where the slope does, as in life.
- **The cook makes the model again** in its tile's axes (`models/terrain/<terrain>/landform-<name>.glb`), with a material a kind.
- **How much of the sky each corner sees** is worked out as it does, by 256 rays from it among all that is solid of its cluster, each followed on for four turns with 0.4 of its light sent on each time. It
  dims the light from all round and nothing else, as a tile's [far image](#far-off) does for the ground, so a cave is dark inside and light at its mouth.
  A model that is not laid of the ground has none and is lit by the whole sky, as before.

**What it does not do.**

- It has its tile's paint only. Past the tile's edge it has the edge's.
- It has no far image: from afar it is drawn as it is near.
- A mirror shows it by its strongest paint, without the rules by slope.
- What goes into a cave or a tunnel, a rover, is still lit by the whole sky there, and so is the ground under an overhang. That needs a volume of
  [probes](rendering.md#rooms-lit-by-probes) there, which has not been tried.
- The light sent on takes no colour from what sends it, and none of the sun's.

### Ground made in Blender

`source/tools/blender/addons/jettison_ground.py` opens a cluster in Blender 5.3 to sculpt and paint, draws it nearly as
the game does, and saves it to the files above.

**How to use it** is in [painting ground](painting-ground.md), the guide for artists: setting up, painting, sculpting, seeing it in the
running game, and making a material. What follows is how it behaves inside.

- Its textures come out of their KTX2 files by the `ktx` tool, on the project's shell alone, and are kept in `~/.cache/jettison-ground`.
- **Show in Game** cooks the ground as it was saved, then starts the game's debug build, the only one that
  [reloads files](files-and-mods.md) as it runs, and a cook that watches; both through `direnv`, whose shell has the libraries the game needs. The cook
  goes when the game does, and both when Blender does. It finds them where this project's builds are, and for a game kept elsewhere it says so.
- **Live**, under *Folders*, is where the source that cook watches is a copy, as the sample's build has it: a save is copied there as well. Show in Game sets it.
  Paint showed in the game within 2 seconds of a save and heights within 4 (measured at a picture a second, 2026-12-27).

**What a save does.**

- Untouched ground is the same to the byte, for a file that would say the same is not written. A point nobody moved keeps
  its sample exactly.
- A sample on a join is written to every file that has it. A stroke still ends at the cluster's edge, so a bump over a join is
  finished from the other side.
- Every file is whole on the disk before any is replaced, so a full disk changes nothing, and the work stays in Blender.
- It asks before writing over a file that something else has changed since, and before closing work that is not saved.
- It refuses ground with points added or taken away (a remesh, dynamic topology), a modifier or a shape key. A point moved
  sideways keeps its height alone, and one outside `lowest` to `highest` is cut off there; it says so of both.
- A rule or an order changed by hand in the terrain's file is shown from the next save on.

**Roads** are curves, whose points keep a node's width, bank and shoulder as their radius, tilt and goal weight, so Blender's own tools
change them and go between them. A modifier raises the ground that is seen by what is worked out at each point, and the mesh
that is sculpted and saved is never touched. It is worked out again whenever a node has moved: some 50 ms for the sample's road of 500 m, and
110 over a cluster of a million points, before Blender draws it (on a machine in use). A road's file is written only when it says something else, keeps the
comment at its top, and goes when its curve does. A save refuses a curve in two parts, and two roads of one name. A closed curve is a ring. What there is between two nodes is
kept as whole turns of the first one's tilt, which says which of the road's marks are its own: a point has no room for more, and so undo, copying and deleting take them along. Bridges are
shown as they will be built, and what stands beside a road as stakes and lines.

**Plants** are painted as materials are, by a mask of their own that is made when a kind is first picked. The ground is tinted by the paint of the one kind picked,
green for more than would grow by itself and red for less, and not by where it would grow, which the cook works out. A kind the terrain's file does not list is added to it by
the save that has some painted, and paint that is all as it grows is no file.

**Import Tiles** takes in another program's tiles (J169): heights, a material's paint, and the [maps laid over it](#maps-laid-over-it), from one picture of the set, the others being those named as it is but for
their numbers. A tile is over one of the terrain's or over a cluster, and one picture with no numbers is over all of it. How they lie is told from the pictures: whether each is upside down by itself, by which of two rows meets the next
tile's; whether the samples along a join are shared, by whether they are the same where the picture changes across it; and which way a normal map's green runs, by the heights. The last two are written into the terrain's
file, for the cook to go by. Heights are fitted to a sample a corner, where a tile has another number, and those on a join are the mean of what meets there; beside ground that is not imported they are that ground's. A colour or a normal map in PNG
that is the right way up is copied to the byte. It asks for the terrain's file, which it does not make, and puts the first cluster in the middle of the world where there is no ground yet. It has met made tiles alone, no real export of either program.

**Colour** paints a map of the colour laid over it, with Blender's brush, its alpha being how much it covers: on the maps of the cluster's tiles where one has any, or else on the cluster's own, made at four texels a square when it is first painted.
The coarser ones stay as they are under it. The view has both kinds of map as the cook lays them, tint and all, but for their fading out beside ground without one; the normals are only shown.

**Holes** are painted as a mask of a texel a square, and the ground's material lets through each square with a sample that the [rule](#holes-and-what-is-set-into-the-ground) cuts, so the mesh keeps
all its points. It shows whole squares where the game cuts a corner across, and at a cluster's edge it does not know the neighbour's marks. A save with none marked leaves no file. The ground in a
[tunnel's](#bridges-tunnels-and-what-stands-beside-a-road) mouth goes the same way, by the cook's formula, and its lining and the walls at its mouths are drawn as a bridge is; the walls' tops
follow the ground as it is shown, and are worked out again when a road changes, not as the ground is sculpted. **Landforms** near the open cluster are shown where their files have them, by their own materials, and cannot be moved there.

**Library**, under *Folders*, is a second content root whose materials may be used: the engine's test content unless it is
changed. **Not there yet:** [boulders, logs and pebbles](#plants-and-clutter) (J136b), new
clusters, moving a landform, and rules set in the panel. The cook refuses more than eight materials on a tile, and Blender does not warn of it.

### Measured

On the sample's hills, tiles 256 m across at a sample a metre, 2026-12-27. Whole, a tile is 131,072
triangles and 2.4 MB.

| Error | Triangles a tile, smoothest to roughest | GLB and meshlets |
| --- | --- | --- |
| 1 cm | 37,400 to 58,394 | 0.82 to 1.27 MB |
| 2 cm, the default | 23,872 to 41,994 | 0.54 to 0.92 MB |
| 5 cm | 14,662 to 24,658 | 0.33 to 0.55 MB |

- **The error is a bound,** at every point of the ground and not only at its samples: the simplifier's own
  is a mean, and worked out in floats over 256 m it was off by up to 23 cm. So the cook measures what it
  made, locks the samples it strayed from and simplifies again, 10 to 20 times
  (`Geometry::TerrainTileModel`). Under the rover's wheels the drawn ground was 18 mm off at most.
- **So are its normals,** to 5 degrees at every sample. By the heights alone a flat slope beside a fold is two or three long
  triangles, right in shape, down which the fold's normal is drawn out in fingers of light metres long. The levels cut from a tile weigh
  its normals too, [as every model's do](rendering.md#light-on-the-levels). It costs no triangles at 2 cm.
- **Cooking a tile** takes some 1.3 s of one core in a release build, on a machine in use: more than the
  0.8 s first estimated, for that measuring.
- **Painting** a cluster cooks its tile and those it meets: 0.7 s for four with their collision, on a machine in use, and no model. Their far images make a
  stroke on one tile 1.6 s, and a change of height 2.5.
- **The blend** at 1440p on an RTX 5060 Ti, the whole opaque pass with nothing but ground in view, by `scripts/measure-ground.py` on a
  quiet machine, 2026-12-28, three runs of 600 frames within 0.01 ms of each other. The frame has 2.1 to 2.9 ms besides, most of it ambient occlusion by
  rays and temporal anti-aliasing:

  | | One material | Three blended | Four |
  | --- | --- | --- | --- |
  | Flat, from 1.7 m | 0.92 ms | 1.83 ms | 2.36 ms |
  | At 45 degrees | 1.33 ms | 2.64 ms | 3.32 ms |
  | Flat, from 230 m, by its far image | 0.78 ms | 1.14 ms | 1.31 ms |

- **Maps laid over it**, a colour and a normal both, cost the opaque pass 0.13 ms more over one material, 0.32 over three and 0.31 over four from 1.7 m, and
  0.1 from 230 m, measured the same way with `--maps`. At 45 degrees it is 0.05 at most.
- **Cooking them:** the sample's pair, 2048 texels a tile, makes a stroke of a material 1.1 s longer (5.1 for 4.0), since every map is read at each run of the cook. A stroke of colour on one tile takes 15.6 s, nearly all of it
  encoding: on a map of the 1024 a tile that Blender begins with, a quarter as many texels. On a machine in use, 2026-12-28.
- **A road** that fills much of the view costs 0.4 ms of the opaque pass and 0.5 of the frame, measured the same way in the sample with its roads and without. The
  bridge, with its rails, posts and kerbs, costs 0.1 to 0.15 more. Where neither is near, the difference is under 0.15 either way.

- **Collision** takes 4.1 bytes a sample in Jolt at the millimetre asked of it (11 bits a sample here),
  where its default of 8 bits would take 2.7. Physics keeps the shape's definition beside it, 2 bytes a
  sample more, and a client's [picker](physics.md#casts-and-picking) has a shape of its own.

- **Clusters,** on `scripts/make-wide-ground.py`'s 8 km square, flown over from edge to edge, 40 m up, and along its road, 14 m up, at a mean of 50 m/s, from rest to 150 half-way and back (they have kept an even 50 since). An RTX 5070 Ti at 1440p, on a quiet
  machine, 2026-12-27:

  | | |
  | --- | --- |
  | A frame, mean | 1.7 ms over the hills, 2.2 along the road |
  | The slowest work of the clusters' own in one frame | 8.4 ms, and 13.5 where the flight ends and the camera is 4 km away at once |
  | The slowest frame | 2.2 s, once: the first plain mesh of a group to be drawn had its pipelines made then. None waits for one [since](rendering.md#pipelines-made-off-the-frame) |
  | The slowest cluster from a cold disk | 0.17 s from asked for to whole, of the 5 s there are at 50 m/s and 1.7 at 150 |
  | What is always loaded, the far models | 75 pages and 3.5 MB of buffers, some 13 MiB, and 90 MB of far colour |
  | Pages | 753 of the pool's 1,019 at most, none evicted, with some 190 that are now let go |
  | Geometry, textures | 555 and 687 MiB at most, the same |
  | A far model | 0.2 MB, both files |
  | The change, one view with the tiles and with the far model, from 1,010 m | A mean of 0.006% of full scale. Moving the camera 1 m makes 0.55 |
  | Cooked | Some 4 minutes on 24 threads, 1.9 GB |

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

Tessellation is used sparingly: Far Cry 5 [rejected it for its cost](#s-fc5), and Ragnarök has it
[only where snow is disturbed](#s-gow). Of these games all but The Witcher 3 cache the blend.

### CRYENGINE, by version

| What | Version, and the source | Here |
| --- | --- | --- |
| A low colour image from afar; near, a tiling material that adds only fine detail, by a set distance | [3](#s-cry-paint); since [5.4](#s-cry54) any texture is filtered for it | The other way round: near is the blend, and its fine light and dark lie over the [far colour](#far-off): base |
| Paint by brush within a height and slope, 64 to 2048 texels a tile | [3](#s-cry-paint) | First weights by rule, paint over: base |
| Parallax: high settings on PC, a cheaper bump elsewhere | [V](#s-cry-pom) | An option, wanted |
| Roads along points, the ground aligned by a button; the texture a decal along the curve | [3](#s-cry-road) | Base, with no button to forget |
| Objects copied into the ground's mesh, and a soft edge where the ground meets one | [5.4](#s-cry54) | The ground's materials on any model: base. The soft edge: an option |
| Plants that take the ground's colour | [V](#s-cry-grass) | [Built](#plants) |
| Voxels for caves | Deprecated in [3.5](#s-cry-vox) | Out |
| Occlusion baked for the ground; later one from a height map, at a quarter of the resolution | The first obsolete in [3.6](#s-cry-ao), the second from [3.8.4](#s-cry-hmao) | Sky seen, baked beside the far colour: base |

Artists praise the [soft edge](#s-cry-art); one misses [imported masks](#s-cry-mask). The user
praises quick scattering, the blends, parallax and above all roads.

### Red Dead Redemption 2

| From | What it says |
| --- | --- |
| Rockstar | The ground's shadows are found by [marching across its height map](#s-rdr-sig) into 128 by 128 texels, which keep how high the shadow reaches and how long the ray was, for softness |
| A study of one frame on PC | Prints and wheel tracks go into [one map, 2048 square](#s-rdr2), read by parallax |
| The press | Its highest parallax costs [4 to 5%](#s-pcg) |
| Nobody found | How its materials blend, and its roads, snow and far ground are made |

*Ours:* the engine's share of that look is tracks, relief and light; the rest is art.

## Shape

The other ways are [quadtree patches](#s-cdlod), [clipmaps](#s-clip), [triangles split on the
GPU](#s-cbt) (0.1 ms on a Radeon 6800 XT to update, 1.7 to 1.9 to draw a planet) and ground cooked
to clusters of triangles as any dense model, which Unreal does. The last needs nothing new here.
*Ours*, from the code:

- **It is all there:** [culling](rendering.md#culling-meshlets), levels by a pixel of error,
  [streaming by pages](rendering.md#streaming-meshlets) under the
  [budget](rendering.md#the-geometry-budget), the [ray structures](rendering.md#ray-tracing), motion
  for [temporal anti-aliasing](rendering-effects.md#temporal-anti-aliasing), and the indexed path
  for devices without mesh shaders. And triangles go where the ground is rough.
- **No cracks.** The cook locks a vertex where two materials of one model meet, and those on a tile's
  edge (`Meshlets.cpp`), so tiles meet at any two levels. Normals come from the whole
  field, or light shows each join.
- **A floor of triangles.** A tile keeps its 1,024 edge vertices however far off it is, which is one
  more reason for far models.
- **Disk.** A tile 256 m across at a sample a metre is 131,072 triangles. One such tile, rough,
  cooked today to 3.3 MB of meshlets and 2.1 MB for the indexed path (measured 2026-12-27), so 1.4
  GB for 4 km square. The cook therefore simplifies the finest level by a set error, 2 cm to begin
  with, which leaves [a quarter to two fifths](#measured) of the sample's.

*Rejected:* patches made by mesh shaders, a second path through every pass; voxels, which only
digging needs.

**Holes, cliffs and overhangs.** As [Far Cry 5](#s-fc5) does: a mask leaves squares out, in the
model and in Jolt, which has a [value for no collision](#s-jolt), and a model from Blender with its
own collision goes there, that may use the ground's materials.

## A large world

**Unreal** cuts a world into [cells, 128 m by default](#s-wp), loaded within 256 m of a streaming
source, which a player is. Far off, [one merged mesh](#s-hlod) stands for many, and may be merged
again under a parent; ground has a builder of its own for them.

**Here every tile cannot stay loaded.** Each keeps a page of 128 KiB at least, so 4 km square takes
32 MiB of a pool of 128, and 16 km would take 512. At three images a tile it would also pass the
4,096 that the [texture table](rendering.md#the-texture-table) holds. So:

| Part | How |
| --- | --- |
| A cluster ([built](#clusters)) | 4 by 4 tiles, 1,024 m, and the [piece](streaming-a-world.md#what-a-piece-is). Its models load and go together |
| Its far model | Cooked from its heights: 256 KiB at most, some 8,000 triangles, about a metre of error, which is a pixel at 1 km. Its colour is one image of 512 |
| When | Tiles are drawn for clusters within 1 km of the camera, 9 at most, and loaded from 250 m further out, 16 at most. The far model stays until all of a cluster's tiles are in, then gives way by the dithered fade there is, at about a pixel of difference |
| Edges | Two clusters of tiles share every sample and match. A far model does not match what is beside it, so it has a skirt, a strip down from its edge as deep as its error. A gap there is a pixel or so wide, and the skirt fills it in the same colour |
| A second level | One far model for 4 by 4 clusters, so that the first are let go past 6 km. Wanted at 16 km and needed beyond: [J136r](kanban/01-to-do/rendering/p6-ft-j136r-far-ground-under-coarser.md) |
| What goes with a cluster | Its tiles, weights, far colour and road images, its [group](streaming-a-world.md#what-a-piece-is) of models and decals, and the density of its plants, from which the GPU places them anew. Rays meet the tiles that are loaded, and far models from there to 2 km. Materials are shared, and stay while any tile uses them |

**Collision** is one height field a cluster, by the rules of
[streaming a world](streaming-a-world.md#the-simulation): by saved state and [keepers](physics.md#keepers), never a camera, and
a step waits for a file that is late ([J162](kanban/03-done/simulation/p3-ft-j162-ground-held-by-keepers.md)). A cluster held is 4.6 MB,
its definition let go once the shape is made, and all of 16 km would be 1.2 GB. A player at a corner needs four, 18 MB. While
they are read there is up to 15 MB more for a moment, and past 100 m/s reading ahead may have eight in memory. A navigation mesh, where
there is one, is some 5 MB a cluster beside that.

| Stage | Largest world | Geometry always loaded, at most | Collision |
| --- | --- | --- | --- |
| J136a, all of it loaded | 4 km | 32 MiB | 105 MB |
| J136g, clusters | 8 km | 48 MiB | 420 MB |
| J162, keepers | 16 km | 96 MiB of 128: tight | 18 MB for each group of players |
| J136r, a second level | 32 km | 84 MiB | The same |

By then the disk decides: 16 km is 22 GB as measured, before it is simplified, and paint some 4
more. Two metres a sample is a quarter.

## Materials

An index map, one material a point, cannot be filtered like a picture, and Call of Duty had to [hide
its squares](#s-cod). Weights can. Their fault was cost without a bound. **We bound it twice**
(*ours*):

1. **Eight materials a tile at most** (the user's), from as many in the world as wanted. Unreal does
   much the same: a component [drops the layers it does not use](#s-ue-mat).
2. **The three strongest at a pixel.** The fourth's weight is taken from each before they are scaled
   to one, so a material fades out as it loses its place and never jumps.

A material may have 48 textures (`kMaterialTextureSlots`). Eight of colour, normal and roughness are
24, and the weights and the far colour 3 more. So a tile's ground is one material file for one new
program, whose textures stream by the [level wanted](rendering.md#streaming-textures) from metres a repeat.

**An artist paints one grey mask a material,** each laid over those before it, as layers in a paint
program are. The cook makes the weights, which then always add up to one. Such masks are what an
erosion tool writes too. They have half a metre a texel to begin with. **At a join** the cook makes
edge texels the same at every level, and lists what crosses in both tiles ([the paint](#the-paint)).

- **Blended by relief.** Each material's colour has its height in its alpha, and the higher shows
  through, by [Mishkinis's method](#s-height), so gravel fills the low places of the grass. Crysis
  blended [three at most](#s-crysis) too, tinted by a low image, so this should be no worse than
  what the user liked; it is judged by eye. The cook warns of a material with no relief.
- **Slopes.** Three projections of four materials took Far Cry 5 [48 samples](#s-fc5), and it had to
  cheat. We use the [two nearest](#s-biplanar) of the three, only where the slope needs them, as
  [Wildlands](#s-wild) did.
- **From afar** the [far colour](#far-off) has taken over by 200 m, so nothing repeats.
  Its alpha holds how much sky each place sees, so valleys darken for nothing. A [map laid over](#maps-laid-over-it)
  tints both.

The everyday level reads 12 textures a pixel on the flat, 21 on a slope, and the far colour and a mean a material over that. Past 200 m two a material take the place of three, and past 800 m none.

**The first materials are made** ([J164](kanban/03-done/rendering/p2-ft-j164-ground-materials.md)): grass, dirt, gravel,
rock, concrete, tarmac and, since J222, sand, and a road strip, in the test content (`materials/ground`, `textures/ground`), which the ground
sample's build copies them from. `scripts/make-ground-materials.py` makes them, and each material's file states its
repeat and its depth in metres, in its `ground` parameter. On a model they draw with `mesh`.

## Roads

The curve is the source, and the ground follows from it, in the cook. CRYENGINE's artists must
[align the ground again](#s-cry-road) after each change, and repaint. Ours is worked out afresh, as
Unreal's [layer for splines](#s-ue-spline) is, so moving a node puts the ground back where the road
was. [J136m](kanban/03-done/rendering/p6-ft-j136m-roads-along-a-curve.md) built it ([as built](#roads-as-built)), and [J168](kanban/03-done/rendering/p6-ft-j168-bridges-kerbs-and-rings.md) its bridges,
kerbs and rings. Tunnels came with J136i's holes. A crossing's own lines are [decals](rendering.md#decals).

| Part | How |
| --- | --- |
| A node | A point of a Blender curve: its radius is the width, its tilt the bank, and its weight scales the shoulder |
| Heights | Across the width the ground is the road's. Between two nodes it climbs evenly by the distance travelled, eased at each, so only the nodes' heights count. Over the shoulder it falls smoothly to the ground there was. The cook warns of too steep a grade or bank, naming the node |
| Paint | The road's material across the width and another over the shoulder, blended by relief as any |
| Lines and ruts | A tile with a road has one more image: how far along and across each place is. The ground's program lays the road's own texture by it, at any level of detail, with nothing drawn twice (*ours*). A [variant](rendering.md#program-variants), so other tiles pay nothing. Kerbs are models along the curve |
| Junctions | Roads that share a node agree there, and heights where two overlap are mixed by nearness. The crossing is plain road, its lines [decals](rendering.md#decals) |
| Bridges, tunnels | A stretch may be marked so: the ground is left alone between its two nodes, and a model with its own collision goes there |
| Drivers | The file is text a server reads too. Shared nodes make it a graph for the [path finding there is](ai.md#pathfinding), and the line and width a course to steer by. Walkers have their [navigation mesh](ai.md#navigation-meshes) |

## Plants and clutter

What is drawn only is [built](#plants), for plants (J172); what is solid is
[J136b](kanban/01-to-do/rendering/p6-ft-j136b-plants-by-the-thousand.md)'s.

**Where a thing stands is worked out from a seed and its square of the ground**, by whole numbers,
never from the camera or the order of a list. A layer has a density, painted as a grey mask or taken
from a material's weight, so painting gravel lays pebbles; and spacing, sizes, and limits of slope
and height.

| | Drawn only | Solid |
| --- | --- | --- |
| Such as | Grass, pebbles, leaves, small bushes | Boulders, logs, tree trunks |
| Placed by | The GPU, about the camera | The cook, into the cluster's [definition](streaming-a-world.md#what-a-piece-is) |
| A server | Knows nothing of it | Reads it, as [world content](files-and-mods.md#the-servers-world-content) |
| A player may thin it out | Yes | No |
| Named for a [save](kanban/03-done/simulation/p1-ft-j160-authored-things-known-by-name.md) | No | By layer, square and number, so repainting one place renames nothing elsewhere |

What a wheel or a foot would strike has to be solid, or it is driven through: as a guide, 10 cm and
up.

## Options

**An option may not make the base slower, or its files larger, for those who leave it off.** So each
is a variant of the ground's program, a pass that is not recorded, or a file written only when the
terrain asks. They come in this order; the costs are estimates at 1440p on an RTX 5060 Ti.

| Option | Who switches | On |
| --- | --- | --- |
| Tracks and weather ([J136j](kanban/01-to-do/rendering/p6-ft-j136j-tracks-and-wet-ground.md)) | Game, player | 0.1 to 0.2 ms, 8 MB |
| Parallax ([J136k](kanban/01-to-do/rendering/p6-ft-j136k-ground-close-to-the-camera.md)) | Player | 0.4 to 0.8 ms |
| A fourth material, and [hex tiling](#s-hex) against repeats (J136k) | Player | 0.8 to 1.2 ms |
| Objects blended into the ground ([J136n](kanban/01-to-do/rendering/p6-ft-j136n-objects-blended-into-the-ground.md)) | Game, by object | 0.1 to 0.3 ms, 130 KB a tile |
| Relief in triangles ([J136o](kanban/01-to-do/rendering/p6-ft-j136o-ground-relief-in-triangles.md)) | Player | 0.5 to 1.5 ms |
| A cache of blended ground ([J136p](kanban/01-to-do/rendering/p6-ft-j136p-a-cache-of-blended-ground.md)) | Game | 0.1 to 1 ms and 200 MB or more, less what the blend cost |

*Out:* voxels; ground that gives way (the user's); more than eight materials, as each four add an
image to every tile.

**Parallax** marches a few steps through the relief of the strongest material and moves where the
textures are read, fading out by some 15 m. *Ours*, for this renderer:

| It meets | How |
| --- | --- |
| The depth prepass | It has laid the flat surface, and parallax leaves it so. Writing the true depth would cost the early test |
| Wheels | The relief goes down from the surface and never up, so the tops of the stones are where the collision is, and a tyre rests on them. CRYENGINE has a [setting](#s-cry-pom) for that plane |
| The outline | A rut's edge stays flat, and a stone does not hide the foot behind it. That is its limit |
| Temporal anti-aliasing | It follows the flat surface, so deep relief would smear. The resolve can already follow [what lies behind a surface](rendering-effects.md#temporal-anti-aliasing), for mirrors; the relief's depth is given the same way |

**Triangles** cure the outline, at more cost. The mesh stages split a tile's near triangles, each
edge by its own length and distance, so both sides agree and no crack opens, and move the points
down by the same relief and the tracks, giving [last frame's
place](rendering.md#what-a-new-effect-keeps-to) too. No file grows. It takes parallax's place where
it is on, and is measured before it is promised.

**The cache** pays where decals and layers are many. Here the [depth
prepass](rendering.md#the-depth-prepass) means a pixel is blended once. It is worst when driving
fast: Far Cry 4 [spread its pages over frames](#s-fc4), and Call of Duty sees its [greatest loss of
quality](#s-cod) in compressing them. So it is last.

**Objects.** CRYENGINE blends the ground [over an object](#s-cry54) by depth. Ours keeps one opaque
surface: within a hand's breadth of the ground, the object's own program mixes in the ground's
colour and normal, as [Far Cry 5](#s-fc5) did.

**Tracks** are one map round the camera, into which wheels and feet press. It darkens, flattens and
tilts the surface, and deepens the relief. It is [presentation](glossary.md#presentation) only.
**Weather** is a number for wet and one for snow: darker and smoother, or white on what faces up,
first in the low places.

## Light

The [sun's rays](rendering.md#sun-shadows-by-rays) end at 2 km. For hills further off, The Witcher 3
kept a map of the [height below which ground is in shadow](#s-witcher), and Red Dead Redemption 2 a
[small one like it](#s-rdr-sig). So does the engine: [shadows of far hills](rendering.md#shadows-of-far-hills). A ray that hits the ground reads the far colour and
never the blend, as Assassin's Creed Shadows [has an atlas](#s-acs) for it.

## Collision

**The same heights at the same spacing, so what is seen is what is stood on.** *Ours*, from Jolt's
source:

- Jolt cuts each square along one fixed diagonal, from (x, y) to (x + 1, y + 1). The cook must cut
  the same way, or a wheel is off by centimetres on every bump. The drawn ground then differs only
  by the simplification and a pixel of level of detail.
- Jolt's check for false bumps works [within one shape](#s-jolt-docs), and tried, a crate sliding at 7 m/s
  over the join of two was thrown 19 cm up. A ring of samples with no ground round each field cures it,
  with no body the wiser ([height fields](physics.md#height-fields)): the crate crosses without a bump.
- The strongest material of each square goes into the shape, so a
  [footstep](kanban/03-done/audio-and-animation/p4-ft-j142-footsteps-by-surface.md) or a
  [wheel](physics.md#vehicles-on-wheels) learns its surface from the
  cast it makes already.

## Making it

**Blender paints, sculpts and places; the cook does the rest.** The user prefers a live view, or a
near-correct one in Blender where that is too slow. Tried on 2026-12-27, on a busy machine:

| Edit | In Blender 5.3 | In the running game, after a save |
| --- | --- | --- |
| Paint | At once. Eight materials of three maps, seven masks, the three strongest blended by relief and three projections drew in 0.4 s at 720p | About 1 s with quick settings, 4 to 5 with the usual ones: 0.25 the [watch](dense-geometry-and-ray-tracing.md#the-cook) waits, 0.4 or 3.8 to cook a tile's weights, up to 0.5 until it is looked for |
| Heights | At once | 1.5 to 2.1 s: the same waits, and 1.3 to cook a tile |
| A road's node | Under 0.1 s for 512 m square: 11 ms to work out the heights, 43 to show them | As heights, for each tile it touches |
| Collision | Not shown | As heights, in a game that watches for it (`Physics::PieceWatch`) |

Cook times and Blender's were measured; the sums are estimates. **So the view in Blender is enough
for most of the work, and was built first**
([J136q](kanban/03-done/rendering/p6-ft-j136q-ground-made-in-blender.md)). The live view needs only
a cook a tile and quick settings, and is no condition of the rest.

**The add-on** ([as built](#ground-made-in-blender)) opens a cluster as a grid with its masks, makes the
material and writes it all back. It shows a road's effect as a node is dragged, and writes the
curves as text, since glTF carries none.

| Where Blender's view differs | Does it matter while painting? |
| --- | --- |
| Light and exposure; no highlight of the sun, no shade in a material's hollows | For the colour of a material, yes: judge that in the game |
| No parallax, tracks or wetness, and textures at half their size | No |
| The far colour and levels of detail | For a vista, yes: look in the game |
| Plants | Some: their paint is a tint, and they are seen in the game |

**A large world.** One cluster is open at a time, a million points, which take 0.16 s to move. Its
neighbours are shown coarser and cannot be edited, and the samples they share are written to both
files.

**What a team needs of the engine:** views of the weights, the tiles and how many textures a pixel
reads, and a readout of the ground against its budgets
([J136s](kanban/01-to-do/rendering/p6-ft-j136s-the-grounds-weights-and-cost.md)).

**What Blender cannot do** is paint in the game's own light, among its plants. If artists need that,
it is raised with the user before any engine tool is planned.

**Mods** replace a cluster's files or a material; of two that do, the later wins.

## What it costs

At 2560 by 1440 on an RTX 5060 Ti with ground over most of the screen. These may be out by half.

| Work | Everyday | With parallax, hex tiling and a fourth material |
| --- | --- | --- |
| Culling, depth and motion | 0.3 ms | 0.4 ms |
| Materials | 0.6 to 0.9 ms | 1.8 to 2.7 ms |
| Ray structures, tracks | 0.2 ms | 0.3 ms |
| **Target** | **1.5 ms** | **3.5 ms** |

The [whole frame's](rendering.md#measuring-the-frame) budget is 4 ms, at 1080p. Sixteen materials of
three maps, 2048 square, take 270 MB at most of the 2 GiB for textures; the weights and far colour
of nine clusters some 400 MB at most, half of it each, if every tile's are wanted whole. BC7 would make that a quarter, and showed joins in the weights.

**To measure first:** pages arriving at 50 m/s. The blend, flat and steep, [is](#measured).

## Choices to make now

These cost little in the first two steps and a rewrite later:

| Card | Choice | What it leaves open |
| --- | --- | --- |
| J136a | Heights are a file a cluster, named by row and column, sharing their edge row | Clusters, and working on one at a time |
| J136a | The cook changes the whole field, then cuts it; the source is never written to | Roads; model, collision and paint from one set of heights |
| J136a | An index beside the tiles: where the terrain starts, its spacing, its clusters and tiles | Objects, plants and tracks that ask where the ground is |
| J136a | Each tile has its own cook key, from its own samples and those round them | A stroke that cooks one tile |
| J136a | A vertex stays on its sample: the simplifier drops them and never moves one | Relief in triangles; collision that agrees |
| J136f | The blend is one function of a place and how fast it changes over the screen, and knows nothing of the camera | The cache, and parallax, which only changes the place given |
| J136f | Relief has its depth in metres, by material | Blending, parallax and triangles that mean the same |

## The order to build in

| | Cards |
| --- | --- |
| First | [J136a](kanban/03-done/rendering/p0-ft-j136a-terrain.md) hills (done), [J136f](kanban/03-done/rendering/p6-ft-j136f-ground-painted-and-blended.md) paint (done), [J136q](kanban/03-done/rendering/p6-ft-j136q-ground-made-in-blender.md) the add-on (done), [J136m](kanban/03-done/rendering/p6-ft-j136m-roads-along-a-curve.md) roads (done), J136s the ground's weights and cost |
| Then | [J136g](kanban/03-done/rendering/p6-ft-j136g-ground-in-many-tiles.md) clusters (built), [J136h](kanban/03-done/rendering/p6-ft-j136h-ground-seen-from-far-off.md) the far colour (built), [J136i](kanban/03-done/rendering/p6-ft-j136i-cliffs-holes-and-caves.md) cliffs, caves and tunnels (built), J136b plants, J162 keepers, [J168](kanban/03-done/rendering/p6-ft-j168-bridges-kerbs-and-rings.md) bridges (built) |
| Last | The options, in the order above; J136r when a world nears 16 km |
| Outside this | A planet to land on, which would change the tiles and the collision |

## Sources

Read on 2026-12-27. The talks and papers were read as slides or text; pages marked * through a summary of the page.

- <a id="s-bf3"></a>Widmark, [Terrain in Battlefield 3](https://media.contentapi.ea.com/content/dam/eacom/frostbite/files/gdc12-terrain-in-battlefield3.pdf), GDC 2012
- <a id="s-witcher"></a>Gollent, [Landscape creation and rendering in REDengine 3](https://media.gdcvault.com/GDC2014/Presentations/Gollent_Marcin_Landscape_Creation_and.pdf), GDC 2014
- <a id="s-fc4"></a>Chen, [Adaptive virtual texture rendering in Far Cry 4](https://media.gdcvault.com/gdc2015/presentations/Chen_Ka_AdaptiveVirtualTexture.pdf), GDC 2015
- <a id="s-wild"></a>Werlé and Martinez, [Ghost Recon Wildlands: terrain tools and technology](https://666uille.files.wordpress.com/2017/03/gdc2017_ghostreconwildlands_terrainandtechnologytools-onlinevideos1.pdf), GDC 2017
- <a id="s-fc5"></a>Moore, [Terrain rendering in Far Cry 5](https://media.gdcvault.com/gdc2018/presentations/TerrainRenderingFarCry5.pdf), GDC 2018
- <a id="s-cod"></a>Etienne, [Large scale terrain rendering](https://advances.realtimerendering.com/s2023/Etienne%28ATVI%29-Large%20Scale%20Terrain%20Rendering%20with%20notes%20%28Advances%202023%29.pdf), SIGGRAPH 2023
- <a id="s-acs"></a>[Raytracing the world of Assassin's Creed Shadows](https://advances.realtimerendering.com/s2025/content/Advances%202025%20-%20Raytracing%20the%20world%20of%20Assassin's%20Creed%20Shadows.pdf), SIGGRAPH 2025, read in part
- <a id="s-cbt"></a>Benyoub and Dupuy, [Concurrent binary trees for large-scale game components](https://arxiv.org/pdf/2407.02215), 2024
- <a id="s-cdlod"></a>Strugar, [CDLOD](https://github.com/fstrugar/CDLOD); <a id="s-clip"></a>Losasso and Hoppe, [Geometry clipmaps](https://hhoppe.com/geomclipmap.pdf), SIGGRAPH 2004
- <a id="s-hex"></a>Mikkelsen, [Practical real-time hex-tiling](https://jcgt.org/published/0011/03/05/paper.pdf), JCGT 2022; <a id="s-height"></a>Mishkinis, [Advanced terrain texture splatting](https://www.gamedeveloper.com/programming/advanced-terrain-texture-splatting) *; <a id="s-biplanar"></a>Quilez, [Biplanar mapping](https://iquilezles.org/articles/biplanar/) *
- Epic: <a id="s-nanite"></a>[Nanite with landscapes](https://dev.epicgames.com/documentation/en-us/unreal-engine/using-nanite-with-landscapes-in-unreal-engine) *, <a id="s-ue-mat"></a>[landscape materials](https://dev.epicgames.com/documentation/en-us/unreal-engine/landscape-materials-in-unreal-engine) *, <a id="s-wp"></a>[World Partition](https://dev.epicgames.com/documentation/en-us/unreal-engine/world-partition-in-unreal-engine) *, <a id="s-hlod"></a>[hierarchical level of detail](https://dev.epicgames.com/documentation/unreal-engine/world-partition-hierarchical-level-of-detail-in-unreal-engine) *, <a id="s-ue-spline"></a>[landscape splines](https://dev.epicgames.com/documentation/en-us/unreal-engine/landscape-splines-in-unreal-engine) *
- Snow and mud: <a id="s-gow"></a>[God of War Ragnarök](https://80.lv/articles/santa-monica-s-senior-programmer-on-how-god-of-war-ragnar-k-s-snow-system-was-made), an interview *; <a id="s-rdr2"></a>[a frame of Red Dead Redemption 2](https://imgeself.github.io/posts/2020-06-19-graphics-study-rdr2), not Rockstar's *
- <a id="s-jolt"></a>Jolt's `HeightFieldShape.h` and `.cpp`, at the version we build, and <a id="s-jolt-docs"></a>[its documentation](https://jrouwe.github.io/JoltPhysics/index.html) *
- CRYENGINE's documentation, versions 3 and V: <a id="s-cry-paint"></a>[painting terrain](https://www.cryengine.com/docs/static/engines/cryengine-3/categories/1114113/pages/1048843), <a id="s-cry-road"></a>[the road tool](https://www.cryengine.com/docs/static/engines/cryengine-3/categories/1114113/pages/1048855), <a id="s-cry-pom"></a>[parallax](https://www.cryengine.com/docs/static/engines/cryengine-5/categories/23756816/pages/29450125), <a id="s-cry-grass"></a>[grass](https://www.cryengine.com/docs/static/engines/cryengine-5/categories/23756816/pages/24285892), <a id="s-cry-vox"></a>[voxel objects](https://www.cryengine.com/docs/static/engines/cryengine-3/categories/1114113/pages/1048838), <a id="s-cry-ao"></a>[terrain occlusion](https://www.cryengine.com/docs/static/engines/cryengine-3/categories/1114113/pages/1048830), <a id="s-cry-hmao"></a>[height map occlusion](https://www.cryengine.com/docs/static/engines/cryengine-3/categories/1114113/pages/21890652), <a id="s-cry54"></a>[what 5.4 added](https://www.cryengine.com/docs/static/engines/cryengine-5/categories/47316993/pages/44962676). Artists on it: <a id="s-cry-art"></a>[a western scene](https://80.lv/articles/making-wild-west-scene-with-cryengine/), <a id="s-cry-mask"></a>[landscapes](https://80.lv/articles/natural-landscapes-in-cryengine)
- <a id="s-crysis"></a>Mittring, [Advanced virtual texture topics](https://www.advances.realtimerendering.com/s2008/SIGGRAPH%202008%20-%20Advanced%20virtual%20texture%20topics.pdf), SIGGRAPH 2008, on Crysis
- <a id="s-rdr-sig"></a>Bauer, [The atmosphere of Red Dead Redemption 2](https://advances.realtimerendering.com/s2019/slides_public_release.pptx), SIGGRAPH 2019; <a id="s-pcg"></a>[PC Gamer on its settings](https://www.pcgamer.com/red-dead-redemption-2-settings-guide-system-requirements-performance-tweaks-benchmarks-and-more/)
