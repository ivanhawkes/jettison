# Painting ground: a guide for artists

How to shape and paint a game's ground in Blender, and see it in the running game. No code is needed. How it works
inside, and why, is in [terrain](terrain.md).

## What you work with

- **A terrain** is a stretch of ground, cut into squares called **clusters**. You open and edit one cluster at a time. The
  sample's hills are four clusters, 256 m a side. A large world has clusters of a kilometre.
- **Heights** give it its shape: one height a metre. The ground cannot overhang, so an arch or a cave is
  a [model of its own](#holes-caves-and-cliffs), and the ground is cut away for it.
- **Materials** are what it is made of: grass, dirt, rock, gravel. Each has a **mask**, a grey picture that is white where the
  material lies. Painting is painting that mask; the add-on makes and saves it for you.
- **Rules** lay a material without paint. In the sample, dirt appears by itself where the ground leans more than 17
  degrees, and rock from 24. Paint always wins over a rule.

## Setting up, once

From a terminal in the project's folder:

```bash
mkdir -p ~/.config/blender/5.3/scripts/addons
ln -s "$PWD/source/tools/blender/addons/jettison_ground.py" ~/.config/blender/5.3/scripts/addons/
```

Then start Blender 5.3 by typing `blender` **in that same terminal**, and turn on *Jettison ground* in Preferences, Add-ons.

Start it from there each time a texture is new or has changed: the add-on needs the project's own tool to read them. It keeps
what it has read, so Blender started any other way shows the rest.

## Your first strokes

1. In the 3D view press **N** and choose the **Ground** tab.
2. Press **Open Ground** and choose `source/samples/ground/assets/terrain/hills.terrain.yaml`. Row and Column, at the
   right of the file browser, say which cluster; leave them at 0 to begin with.
3. Press **gravel** in the list and paint. Hold **Ctrl** to take it away again.
4. Press **Sculpt** and raise a hill. As its sides get steep, dirt and then rock come out by themselves.
5. Press **Save Ground**.

> **Save Ground is the save that counts.** Ctrl S saves a Blender file, which keeps your work but does not change the game.

You are painting the sample's real hills. To put back the ones the project came with, losing all that has been changed since:
`git restore source/samples/ground/assets/terrain`.

## Painting

| To | Do |
| --- | --- |
| Change the brush's size, or its strength | F, or Shift F, and move the mouse |
| Take a material away | Hold Ctrl and paint |
| Use a material that is not on the list | **Add Material**, and choose from the library |
| Go to the next cluster | Press its name in the small map in the panel. North is up |
| Undo | Ctrl Z, as anywhere in Blender |

- **The list is a stack.** A material lies over those above it in the list. Gravel painted over grass hides it; grass painted
  where gravel already lies does not show, so take the gravel away instead.
- **Edges come from the materials, not the brush.** Where two meet, the higher parts of each show first: grass blades stand
  up through the gravel's edge, and gravel settles into the low places. A soft brush gives a wide, broken edge, and a hard
  one a clean edge.
- **Three materials show at one spot.** A fourth painted there fades out. That is seldom noticed, but five faint
  materials on top of each other are wasted work.
- **Eight materials at most on one tile** (256 m square). The game's cook refuses a ninth and names the tile. Blender does not
  warn you yet.
- **The mask has two dots a metre,** so a line under half a metre wide will not hold. Use a model, or [a road](#laying-a-road).

## Painting plants

Grass, long grass and the rest are under **Plants** in the Ground tab, by their names. Blender does not draw them: it tints the ground, and the game grows them.

1. Press a plant's name and paint where you want more of it. The ground goes **green** there.
2. Hold **Ctrl** and paint where you want none. The ground goes **red** there, if any would have grown.
3. Press **Save Ground**, and see them [in the game](#seeing-it-in-the-game).

- **Some plants grow by themselves,** and need no paint. Grass grows wherever the ground is grass; long grass stands here and there on it, and thicker where grass
  meets dirt. The tint shows only what you have changed.
- **To change your mind** about a spot, press **As It Grows** beside the plant's name and paint there. The tint goes, and it grows as if you had never been.
- **Half strength is half as many.** A soft brush makes a patch that thins out at its edge.
- **None stand on a road** or its shoulder, whatever you paint, nor under water, but for [those that live by it](#plants-by-water).
- Only the kind you have picked is tinted. Pick a material and the tint goes.

**Another kind** is a short text file in the game's `defs/plants`. Copy one of those there, give it a name of its own, and it is in the panel. What its lines say is in
[terrain](terrain.md#plants). The ones to try first:

| Line | Says |
| --- | --- |
| `density` | How many to a square metre where it is thickest |
| `scale` | The smallest and the largest of them, of the model's own size |
| `young` | 0 to 1. Towards 1 there are many small ones and few tall, and they are low where the patch thins out, as reeds and weed are. At 0 every size is as common, and the edge is a little taller |
| `models` | One to four, drawn as often as each other. Different shapes (young, full, sparse, broken) hide the repeat better than more sizes do |
| `material` | The ground it grows on by itself. Leave the line out for one that grows only where painted |
| `grouped` | `true` for one that stands in groups, with none between |
| `distance` | How far off the last is drawn, in metres. Small plants need less |
| `sway` | How far the wind moves its top |
| `depth`, `shore`, `water` | [Where it grows by water](#plants-by-water). Without them it is a plant of dry land |

### Plants by water

The terrain's text file says where its lakes and pools are, and what is in them:

```yaml
water:
  - {middle: [52, 98], size: [60, 60], height: -3}
  - {middle: [-90, 40], size: [30, 20], height: 6, kind: barren, dead: 5, ground: dirt}
```

`middle` and `size` are a box round the lake, in metres, a little wider than the water, and `height` is its surface's. `kind` is `fresh`, `brackish`, `salt` or `barren`. These lines in a plant's file have it grow there:

| Plant | Lines |
| --- | --- |
| A reed, from 0.6 m deep to 0.2 m above the water, at the lake's edge | `depth: [-0.2, 0.6]`, `shore: 4`, `water: [fresh, brackish]` |
| Weed on the bottom of a lake | `depth: [0.8, 6]`, `water: [fresh]` |
| Seagrass | `depth: [0.5, 8]`, `water: [salt]` |
| A mangrove, in the shallows and the mud beside them | `depth: [-0.5, 1.5]`, `shore: 15`, `water: [brackish, salt]` |

- **They still need somewhere to grow:** a `material`, or your paint. Paint past where the water lets them does nothing, so a broad brush along the shore will do.
- **`shore` is how far from the water's edge,** on land and in the lake. A plant that grows above the water has to have one.
- **Nothing thins out in a line.** Each range fades over its last part.
- **A barren pool** is poison, acid or a hot spring. Nothing grows in it, and the ground round it is dead: `dead: 5` is 2.5 m of bare ground, and 2.5 more in which it comes back. Leave it out for 4 m, or say 0 for a pool with green up to its edge.
  Stones stay. `ground` is the material its bed and the dead ground are laid of; without it the grass goes and the ground stays green. Your paint lies over it.
  How far the dead ground reaches is uneven by itself, from half of `dead` to the whole.
- **Filth rather than water:** a pool of sludge is a flat plane with a picture on it, and a decal of crust over its edge. Dead stalks and stones round it are models you place, since no plant grows there ([the sample's](sample-game.md#the-sludge-pool)).
- **A way in, to bathe:** paint sand from the bank down to where one would stop wading, 5 to 10 m wide. Grass and weed grow on grass, so they stop at the sand. Take the reeds' paint away over a few metres beside it, so that they thin out. A gentle slope of 5 to 8 degrees looks right, and steeper than 24 is laid as rock here.
- **The water you see is the game's to draw.** Move a lake there, and here.

### Countries of their own plants

A meadow, a heath and a desert on one map each have plants of their own: that is a biome, a text file in the game's `defs/biomes` that lists what grows there and how thick.

```yaml
version: 1
grows:
  - {plant: fern, share: 1}
  - {plant: pebble, share: 0.3}
```

The terrain's text file names its biomes, and may give each a rule: by height, slope, or how near water is ([all it can say](terrain.md#biomes)).

- **The first in the list is everywhere** that no other is. Put the commonest country there.
- **Plants it lists need no paint and no `material`.** Give a plant a `material` all the same if it should keep to that ground within its country. A plant in no biome's list, but in the terrain's, grows in all of them.
- **Ten kinds a biome** at most. A few that differ look richer than many alike.
- **Where two countries meet** their plants are mixed over 16 m, or what `border` says. Wider looks more natural from a height. Paint the edge as roughly as you like, but do not soften it for this.
- **The ground itself is yours to paint:** a desert's biome puts down no sand. Blend the sand over about as wide a strip as the plants.
- **Stones and shells** are listed like plants. Put `living: false`, `sway: 0` and `through: 0` in their files.
- **Painting a biome in Blender** is not there yet. Until then it is a grey image, white where the biome is, one dot a metre, in `terrain/<name>/biomes/<biome>`.

## Sculpting

- Any brush that moves points will do: Draw, Smooth, Flatten, Grab. Points only go up and down.
- **Do not add or remove points:** no remesh, no dynamic topology, no modifiers. Save Ground refuses such ground and says why.
- Ground has a lowest and a highest height, set in the terrain's file. What is past them is cut off, with a warning.
- **At a cluster's edge** your stroke stops. Save, go to the neighbour by the map, and finish the hill from its side. The edge
  itself is always shared, so there is never a crack.

## Painting colour over the ground

Dry grass on a sunny slope, a damp hollow, a stain below a cliff: **Colour**, at the end of the Ground tab, tints what is there and leaves its blades and stones as they are.

1. Press **Colour** and pick one beside the button. Pick what the ground should look like from a hundred metres off, not a tint: a tan, for dry grass.
2. Turn the brush's strength well down (Shift F), and paint. Half strength is half of the colour.
3. **Take Away** paints it off again. Holding Ctrl does nothing here.
4. Press **Save Ground**.

- **Paint broad things.** It has four dots a metre, and what is narrower than a metre is gone a hundred metres off. A path is a material, or a road.
- **It takes longer to show in the game** than paint does: some fifteen seconds where the map has eight dots a metre, as the sample's has.
- **The game shows it at any distance,** without a line where the far ground begins. Materials repeat, and a little colour over a hillside hides that better than anything.
- **It does not go on roads** or their shoulders.
- **Near black and near white look wrong.** The light is the game's to make. The cook warns of a map that has the sun in it.
- **At a cluster's edge** fade the patch out, or go on with it from the neighbour's side in the same colour and strength.
- **Where a colour map was taken in,** you paint on that one if it is the cluster's or its tiles', and over it if it is the whole ground's. One finer than 4096 dots a side is saved at 4096.

There is no brush for normals. Sculpt what is broad, and take the fine gullies in as [a normal map](#ground-from-world-machine-or-gaea).

## Ground from World Machine or Gaea

**Import Tiles**, in the Ground tab, takes in a folder of tiles that another program has built, all of them at once: heights, masks, a colour map and a normal map.

1. **The terrain's text file has to be there first,** `<name>.terrain.yaml` in the game's `terrain` folder. Copy the sample's and change it: `lowest` and `highest` are the heights, in metres, that the
   program's black and white stand for; `spacing` is the metres between two heights; `squares` is how many of those a tile has along its side, and `tiles` how many tiles a cluster has along its own.
   For tiles of 256 m that each stand alone: `spacing: 1`, `squares: 256`, `tiles: 1`.
2. **Build the tiles in the program,** with these settings:

| Setting | Heights | Masks, such as flow or snow | Colour map | Normal map |
| --- | --- | --- | --- | --- |
| Resolution of a tile | One more than its squares: 257 for 256 | Twice its squares: 512 | Up to 4096 | Up to 4096 |
| Format | PNG or TIFF of 16 bits, or RAW of 16 bits (`.r16`, `.raw`) | Any | PNG of 8 bits, sRGB, with no light or shadow in it | PNG or TIFF of 16 bits |
| Tiles' edges | Shared, if it can (World Machine's *Share edge vertices*) | Either | Either | Either |

3. Press **Import Tiles** and choose any one tile. The rest are found by their names, `_x0_y0` as World Machine writes them or `_y0_x0` as Gaea does, from 0 or from 1.
4. At the right of the file browser choose **They Are**, and whether **Each** is **Over** a tile or a cluster, and press **Import Tiles** there. For *Paint*, say which material the mask is of.
   Take the heights in first: everything else is laid over them.

- **A tile of 257 is best for heights,** since two that meet then have the same samples along the join. Tiles of 256 or 512 are taken too, and fitted, which moves a height by a little.
- **It turns the tiles the right way up** if the program has flipped each one, by which of their edges meet. It cannot tell whether the whole ground is mirrored from north to south: if it is, import again
  with **Y Grows North** the other way.
- **It finds out which way a normal map's green runs** from the heights, and writes that in the terrain's file.
- **A normal map has to be of the whole ground,** hills and all, as World Machine's own from the heights is. One of the fine detail alone would light the hills as if they were flat, and it says so.
- **One picture of the whole terrain** does as well as tiles: one with no numbers in its name is laid over all of it, up to 8192 a side for a colour or a normal map.
- **It writes over what was there** of the same kind, and cannot be undone in Blender. Save your ground in git first.
- **A single picture over the open cluster:** choose *The Open Cluster* for **Each Over**, and any one picture. Its name does not matter.
- Blender shows the colour and the normal map over the ground, near and far. It does not show how they fade out beside a cluster that has none.

What each file is called and how the maps lie over your paint is in [terrain](terrain.md#maps-laid-over-it).

## Laying a road

You lay a road by its **nodes**, the points it goes through. Between them the ground is raised or cut to meet it, evenly, and
painted, while you drag. The ground's own shape is never lost: move the road and the ground goes back to what it was.

**Your first road:**

1. Turn the view to look straight down (**7** on the number pad, or click the blue Z at the view's corner), over the place the road
   is to start.
2. Press **New Road**, under *Roads* in the Ground tab. A short piece of road appears, with its far node already chosen.
3. Press **E**, move the mouse to where the road goes next, and click. Do it again for each bend. A node every 30 to 50 m is plenty: fewer
   nodes make a smoother road.
4. Press **A** to choose every node, and then **Set on Ground**. Each goes to the height of the ground under it.
5. Now look from the side, and give the road its shape. Click a node, press **G** and then **Z**, and move it up or down. Lift the node in
   a dip and the ground rises to bridge it; lower the one on a hill and the hill is cut.
6. Press **Save Ground**.

**Changing it.** Press the road's name in the panel, and then:

| To | Do |
| --- | --- |
| Move a node | Click it, press G, move and click. From straight above it keeps its height; **Set on Ground** gives it the ground's |
| Move it up or down only | G, then Z |
| Put a node between two others | Click one, Shift-click the other, then right-click and choose Subdivide |
| Take a node out | Click it, press X, and choose Vertices |
| Go on from an end | Click the end node and press E |
| Take the whole road away | Tab, to stop moving its nodes; then X |
| Go back to painting or sculpting | Press the material, or **Sculpt** |

**Each node has three numbers,** in the panel, for all the nodes you have chosen:

- **Width**, in metres. The road goes evenly from one node's to the next.
- **Bank**: how far it leans, in degrees. **Above nought it is lower on the right**, going from the first node to the last. So a bend to the right
  wants a number above nought, and a bend to the left one below. 5 is a good bank.
- **Shoulder**: how far out from the road's edge the ground is its own again. Give a road high above the ground, or cut deep, more of
  it: some three metres for each metre up or down, or its sides are so steep that they turn to rock.

**The whole road** has a name, which its file is called by; what it is laid of, and its shoulder; and **Lines**, the picture with the white lines and
the broken edge that runs along it. Empty that for a dirt track. *Steepest* and *Most Bank* are only for a warning: the panel says which
nodes are past them, and the road is laid all the same.

- **Roads may cross or meet.** Bring them to the same height there. The lines stop at the crossing.
- **A road goes over as many clusters as you like.** You see and change the whole of it from any of them.
- **Sculpt and paint under a road** as anywhere. The road stays on top, and what you did shows if it is moved. *Show Roads* hides them all.
- **What you drive on** changes when the game is started again, as after sculpting.

**A ring.** Tick **Ring**, under *The whole road*, and the road goes on from its last node to its first. Tick it again to open it. In Blender the
lines are smudged for a metre where the two meet; in the game they are not.

**A bridge.**

1. Put one node at each side of the dip, where the bridge is to begin and end.
2. Press the road's name, click the first of the two, and Shift-click the other.
3. Tick **concrete, bridge** in the panel. The ground goes back to its own shape between them, and the bridge is there over it.

Choose more nodes in a row for a longer bridge, or one with a bend. Tick it again to take it away. The ground still slopes up to each end, over the end node's *Shoulder*.
If the ground stands through the bridge, raise the nodes or cut the ground with a brush.

**A tunnel.** Do as for a bridge, with a node on each side of a hill, and tick **concrete, tunnel**. The hill closes over the road, and at each node there is a wall
with the tunnel's mouth in it. The holes are made for you: mark none.

- **Put each node where the hill is higher than the tunnel's roof,** some 5 m over the road. The road goes up to it in a cutting. The game's cook warns where the roof comes out of the ground.
- **It is as long as nine squares at least,** 9 m in the sample.
- **It is dark inside.** Lamps go in the game's scene: ask a programmer for the first ones.
- A stretch has a bridge or a tunnel. Ticking the one takes the other away.

**Posts, kerbs and barriers.** Choose two nodes or more in the same way, and tick what is to stand between them, on the **left** or the **right**, going from the first node to the last. You
may have several. Blender shows a stake for each post and a line for a kerb or a barrier; the game has the models. They stop at a bridge, at a tunnel and where another road joins.

**Another kind** of bridge, tunnel or post is a short text file. Copy one of those in `defs/bridges`, `defs/tunnels` or `defs/roadside`, give it a name of its own, and it is in the panel. In it:

| Of | Line | Says |
| --- | --- | --- |
| A bridge | `material` | What it is made of |
| | `outline` | Its right side seen from behind, corner by corner: up from the road's edge, over the parapet, down and in under the road. `out` is metres out from the edge, `up` metres above the road |
| | `model` | Your own model, in place of those two. Its origin is where the bridge begins, and it runs along Blender's +Y |
| A tunnel | `material` | What its lining is made of |
| | `outline` | The right side of its room, corner by corner: up the kerb, up the wall and in over the road, and at most 1 m out from the road's edge. The arch is lit as round where it turns by less than 30 degrees |
| | `parapet` | How far the wall at its mouth stands over the ground behind, in metres |
| Beside a road | `model` | The model, its origin on the ground. In Blender its +X points away from the road and it runs along Y |
| | `out`, `every` | Metres from the road's edge, and from one to the next |
| | `joined` | `true` for lengths set end to end, a kerb's: `every` is then its length. `false` for posts |
| | `solid` | `false` for what you may drive through |

A model goes in the game's `models` folder, and the game is built again for it.

The sample has three to try, *ring*, *bridge* and *tunnel*. To put them back as they came: `git restore source/samples/ground/assets/defs/roads`.

## Holes, caves and cliffs

**A hole.** Press **Holes** in the Ground tab and paint. The ground is gone where you paint, at once, and you see through it. Hold **Ctrl** to fill it in again. Undo and Save Ground work
as for a material.

- **It goes by whole squares,** a metre each in the sample. A soft brush gives no soft edge.
- **It is a little smaller than your marks.** The ground is gone where four marked squares meet, so a line one square wide cuts nothing: make it two at least. In the game its corners
  are cut across, where Blender shows them square.
- **Nothing is under the ground.** What goes into a hole with no model in it falls for ever. The cook warns of one.
- No plants stand over a hole.
- **At a cluster's edge,** mark the squares on both sides, each in its own cluster.

**A cave, a cliff or a boulder** is a model of yours, called a **landform**. Blender shows those near the cluster you have open, where they stand, and you cannot move them there.

1. Make the model in a Blender file of its own. Its origin is the spot you will place it by. A cave is a skin seen from inside, with a floor, and its edges run into the ground round the hole.
2. Name its materials. `ground` is laid as the ground beside it is, paint and rules and all, so that rock runs on from the hill into the cliff with no seam. `ground-rock` is rock all over,
   and `ground-dirt` dirt. For another of the terrain's, copy one of those in `materials/landforms`. Any other name is a material of its own.
3. Export it to the game's `models/landforms` as glTF.
4. Copy one of the files in `defs/landforms/hills`, give it a name, and say in it where it stands:

| Line | Says |
| --- | --- |
| `model` | The model |
| `place` | East, up and south, in metres. In Blender that is X, Z and **minus** Y |
| `turn` | How far round it is turned, in degrees |
| `surface` | What it is to drive on: `rock` |

Open the ground again and it is there. In Blender it is plain grey where it is laid of the ground; its rock shows in the game. More is in [terrain](terrain.md#holes-and-what-is-set-into-the-ground).

- **What you drive into** is a second, simpler mesh in the same file, named `collision-mesh-` and a name of your choosing. Blender does not show it here.
- **Under an overhang and in a cave it is dark by itself.** The cook works out how much sky each spot sees.

The sample's cave is in the cluster r0-c-1, and its cliff in r-1-c-1.

## Seeing it in the game

Blender's view shows the materials' edges as the game does, but not its light: the game's grass is less bright, and it has the
sun's shine. Judge colour in the game.

Press **Show in Game** in the Ground tab. Blender stops for a few seconds while the ground is made ready, and the game opens. From then on, each
**Save Ground** shows in the game a few seconds later, while it runs. Press **Close the Game**, or close its window, when you are done.

- It shows the ground as it was **last saved**. Blender reminds you if something is not saved yet.
- It needs the game built for debugging (`build/clang-debug`), which runs slower than the one you play. If it says none was found,
  ask a programmer, or build it: `cmake --build --preset clang-debug`.

**Far-off ground takes care of itself.** From about 200 m the game shows a picture of the ground that it makes from your paint at each save, in which grass and
rock do not repeat. Blender does not have it: there, distant rock shows its pattern. So judge a view over the hills in the game.
Something narrower than a metre is soft, or gone, from far away; a road stays clear.

**In a large world** the game draws the ground in full for a kilometre round you, and beyond that a simpler model of each cluster, made from your heights at
each save. You need do nothing for it. Bumps smaller than a metre or so are gone from it, and it is meant to be too far off to tell.

**Houses, lamps and other models beside your ground** can come and go with the cluster they stand on. They go in one text file a cluster, a
[group](scene.md#groups), named after it: `groups/terrain/hills/r0-c0.yaml`. Heights in it are the ground's own, and distances are from the cluster's north-west corner. Ask a
programmer for the first one.

**You still walk and drive on the old shape** until the game is started again. Only the picture changes at once.

## Making a material

A material is three square pictures that repeat with no seam, and a short text file. Copy one of those in
`source/test/content/materials/ground`, whose names are the ones you see in Blender.

| Picture | Holds |
| --- | --- |
| `<name>-color.png` | The colour, with no light or shadow painted in. **Its alpha is the height:** white is the top and black the bottom |
| `<name>-normal.png` | A normal map with green up (OpenGL's way, which Blender bakes) |
| `<name>-orm.png` | Red: how open to the sky each spot is. Green: roughness. Blue: black, for ground is not metal |

- **The height matters most.** Without it a material can only fade into its neighbours. Use the whole range, black to white.
- **Avoid anything that stands out:** one bright stone or dark patch is seen again at every repeat.
- In the text file, `ground: [2, 0.05, 0, 0]` says how it lies: one repeat covers **2 metres**, and black is **0.05 metres** (5 cm) below white. The
  first number must divide the tile evenly: 1, 2, 4 and 8 all do.

The ones there are, to match:

| Material | A repeat covers | Depth |
| --- | --- | --- |
| Grass | 2 m | 6 cm |
| Dirt | 2 m | 3 cm |
| Gravel | 2 m | 5 cm |
| Rock | 4 m | 16 cm |
| Concrete | 4 m | 1.2 cm |
| Tarmac | 2 m | 0.8 cm |

In the text file, change each `path` to your picture, `.png` and all. Put it in the game's own `materials` folder and the pictures in its
`textures` folder, and **Add Material** lists it. The game shows a new material once it has been built again; ask a programmer if you do not
build it yourself.

## Rules, and the order of the list

These are set in the terrain's text file, `hills.terrain.yaml` for the sample, and not in Blender yet:

```yaml
materials:
  - material: grass            # the first lies everywhere
  - material: rock
    slope: [24, 31]            # begins at 24 degrees, whole from 31
  - material: snow
    height: [40, 55]           # begins at 40 m, whole from 55
  - material: gravel           # only where painted
```

A change there shows in Blender after the next Save Ground.

## When something goes wrong

| You see | Do this |
| --- | --- |
| A material is one flat colour, and the panel says no ktx tool was found | Start Blender from a terminal in the project's folder |
| "points were added or taken away" | Undo the remesh or the edit that did it |
| "the ground has modifiers or shape keys" | Apply or remove them |
| "Changed since they were opened" | Someone, or a script, has written those files since. Overwrite keeps yours; to keep theirs, cancel and open the cluster again |
| "Close without saving?" | You are leaving a cluster with unsaved work. Cancel, and press Save Ground |
| Your material is not under Add Material | Its text file has no `ground` line, its program is not `mesh`, or its repeat does not divide the tile |
| "a road is one Bezier curve" | The road is in two pieces, or has a single node. Undo, or take the odd piece away |
| "a ring cannot be a bridge all the way round", or a tunnel | Take the tick from one stretch of it |
| "there is no defs/bridges/...", "defs/tunnels/..." or "defs/roadside/..." | The road has a kind whose file is gone. Put the file back, or untick it where it was |
| A post stands in the wrong place at a node you put between two others | Choose the two nodes and tick again what you want there |
| "two roads are named" | You copied a road. Give one of them another name in the panel |
| "the tiles do not meet along their edges" | They are from two builds, or *Y Grows North* is the wrong way round |
| "there is no tile for a part of the cluster" | Heights have to cover whole clusters. Build the tiles that are missing, or say that each is over a cluster |
| "it grows by salt water, and ... has none" | The game goes on. The plant wants water the terrain does not have: look at its `water` and the terrain's `kind` |
| "there is no kind of plant" | Its file is gone from `defs/plants`. Put it back, or take its name out of the terrain's file |
| Nothing changes in the game | Did you press Save Ground, and start the game by Show in Game? The terminal Blender was started from says what was refused, and why |
| "the game stopped by itself" | The same terminal says why, in its last lines |

A save that fails changes no file, and your work stays in Blender.

## Not there yet

Scattering stones and logs, moving a cave or a cliff, new clusters but by an import, and rules set in the panel.
