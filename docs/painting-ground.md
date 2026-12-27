# Painting ground: a guide for artists

How to shape and paint a game's ground in Blender, and see it in the running game. No code is needed. How it works
inside, and why, is in [terrain](terrain.md).

## What you work with

- **A terrain** is a stretch of ground, cut into squares called **clusters**. You open and edit one cluster at a time. The
  sample's hills are four clusters, 256 m a side.
- **Heights** give it its shape: one height a metre. The ground cannot overhang, so an arch or a cave is a model of its own.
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
- **The mask has two dots a metre,** so a line under half a metre wide will not hold. Use a model or, later, a road.

## Sculpting

- Any brush that moves points will do: Draw, Smooth, Flatten, Grab. Points only go up and down.
- **Do not add or remove points:** no remesh, no dynamic topology, no modifiers. Save Ground refuses such ground and says why.
- Ground has a lowest and a highest height, set in the terrain's file. What is past them is cut off, with a warning.
- **At a cluster's edge** your stroke stops. Save, go to the neighbour by the map, and finish the hill from its side. The edge
  itself is always shared, so there is never a crack.

## Seeing it in the game

Blender's view shows the materials' edges as the game does, but not its light: the game's grass is less bright, and it has the
sun's shine. Judge colour in the game.

With the ground sample built, open two more terminals in the project. In the first:

```bash
S=build/clang-debug/source; $S/tools/cook/jettison_cook $S/samples/ground/assets-source $S/samples/ground/assets --watch
```

In the second:

```bash
build/clang-debug/source/samples/ground/ground
```

In Blender's panel, open **Folders** and set **Live** to `build/clang-debug/source/samples/ground/assets-source`. From then on
each Save Ground shows in the game a few seconds later, while it runs.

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
| Nothing changes in the game | Is Live set, and is the first terminal still running? It says there what it refused, and why |

A save that fails changes no file, and your work stays in Blender.

## Not there yet

Roads that the ground rises to meet, scattering plants and clutter, holes for caves, new clusters, and rules set in the panel.
