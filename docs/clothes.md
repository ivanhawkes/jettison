# Clothes: a guide for artists

How to make a coat, a cape or a skirt that swings as its wearer moves, or bring one in from another tool, all in Blender. No code is needed.
How it works inside, and why, is in [characters](characters.md#clothes).

## How it works

- **A garment is a mesh on a body**, both on one skeleton. Part of it is held by the bones, as any clothing is, and part hangs free and is simulated while the
  game runs. You say which by painting.
- **It lies on rods**, not on the skin. A rod is a round-ended bar on a bone: one along a shin, one along a thigh. The cloth is pushed out of them.
- **What it is made of is a cloth**, a small text file: wool, silk, leather, canvas. It says how heavy and how stiff.
- **A fine garment follows a coarse one.** The game simulates a mesh with a vertex every 4 cm, which nobody sees, and yours, with its pockets, buttons and
  lining, follows it. **Make a Garment** makes the coarse one for you.

## Setting up, once

From a terminal in the project's folder:

```bash
mkdir -p ~/.config/blender/5.3/scripts/addons
ln -s "$PWD/source/tools/blender/addons/jettison_clothes.py" ~/.config/blender/5.3/scripts/addons/
```

Then turn on *Jettison clothes* in Blender's Preferences, Add-ons. In the 3D view press **N** and choose the **Clothes** tab.

## A coat from nothing

You need the wearer in the file: a body with an Armature modifier and weights to its bones, standing at rest.

1. Select the body, go into Edit Mode, and select the faces the coat is to cover: chest, back and arms, down to the waist.
2. **Shift D**, right click, then **P, Selection**. They are now a mesh of their own, with the body's weights already.
3. Select that mesh, go into Edit Mode and press **A**. **M, By Distance** joins what was cut, and **Alt S** grows it 2 or 3 cm off the body.
4. Select the edge loop at its foot. **E, Z** and draw it down 4 or 5 cm; again and again, as far as the coat goes. Scale a loop now and then to
   give the skirt its width: cloth with no spare width cannot swing.
5. Delete a strip of faces down the front if it opens there.
6. Give it a material that the game's library has, by its name (`coat-wool`).
7. Leave Edit Mode and press **Make a Garment**.
8. Press **Paint How Free**, and [paint](#painting-how-free-it-is).
9. Press **Check the Garments**. Put right what it says.
10. **File, Export, glTF 2.0**, as a GLB with the body, into the game's `models` folder. The game's build takes it from there.

## What Make a Garment does

It does each of these where it is not done yet, and leaves what is there. So press it again whenever you like: nothing painted is lost. **Ctrl Z** undoes all of it.

| Part | What it does | Its own button |
| --- | --- | --- |
| Seams | Joins edges that meet within a millimetre and are not joined | Close the Seams |
| Weights | Each vertex with none gets the body's, from the skin behind it. A hand that hangs inside the coat gives none | Take Weights from the Body |
| The simulated mesh | If yours is finer than about 2.5 cm: a coarse copy, `<name>-cloth`, shown as wire | Make the Simulated Mesh |
| Looseness | Held for the upper two fifths, looser below, sleeves held | Start Its Looseness Again |
| Rods | If the skeleton has none: one or more, fitted, on each bone beneath what hangs free | Add the Rods, Add a Rod |
| Skin | Marks what the held part covers, so that it cannot show through | Hide the Skin Beneath |

**Its own button does that one part anew**, and puts it in place of what was there: Take Weights gives every vertex the body's again, and Start Its Looseness
Again paints over yours. Make the Simulated Mesh alone carries your paint over to the new one.

- **A mesh of your own to be simulated:** select it too, with the finished one active, before Make a Garment. A lined or padded coat needs one: a single
  layer, as the coarse copy of two layers is two layers.
- **Several garments:** make each on its own. They [do not know of one another yet](kanban/01-to-do/characters/p8-ft-j218-clothes-what-was-left-for-later.md), so keep an inner one held where an outer one swings.
- **The skin that is hidden** is a vertex group of the body, `Covered <name>`, to paint like any other. The body in Blender stays whole.

## Bringing one in

**Bring in a Garment** opens a USD, FBX, OBJ or Alembic file and does all of the above. The wearer has to be in the scene.

- **Export the clothes alone**, without the figure they were cut on. All the meshes of a file become one garment.
- **It must fit the wearer as he stands at rest.** It is not fitted for you.
- **A size out by a hundred or a thousand** is put right, and it says so.
- **Of an Alembic file** the frame you are on is taken, not the movement.

### Many at once

With no window, each on the same wearer, and each written as a model with him:

```bash
blender -b --factory-startup --python source/tools/blender/bring_clothes.py -- \
    wearer.blend coat.usd cape.fbx --out models --cloth wool --blend
```

`--blend` also saves each as a Blender file, to paint. `--held-above` gives the height in metres it is held above, and `-- --help` lists the rest. One the game
would refuse is not written, the reason is printed, and the others go on.

### From Marvelous Designer

**Not tried on a real file.** Nobody here has a licence yet, so this is made to what is said of its files, and tested on a stand-in we wrote ourselves.

- Export **USD** with its garment simulation data. A mesh in the file with *sim* in its name is taken as the simulated one.
- A UV map with *pattern* or *flat* in its name is taken as the **flat pattern**. If yours is called something else, choose it as *Pattern* in the panel.
- Its fabrics do not come over. Choose a cloth of the game's.

**The pattern gives each edge the length it was cut at**, so a gathered skirt keeps its fullness and does not hang as if it had grown in the shape it was
exported in. Any UV map will do that is the pieces laid flat at one scale. With none, the lengths are the mesh's own.

## Painting how free it is

Black (0) is held to the skin. Red (1) may go the whole **Reach** from where the skin has it. Halfway may go half as far.

| Part | Paint |
| --- | --- |
| Shoulders, chest, sleeves, a belt | 0 |
| Just below what holds it | 0.1 to 0.3, over 10 cm or more |
| From the hip down | rising to 1 at the hem |
| A cape | 0 along the collar only, and 1 soon after |

- **Something must be held.** Every separate piece needs some 0, or it falls off.
- **Leave room for a leg.** A thigh lifts the cloth 10 to 20 cm: with a reach of 0.6 m, paint 0.3 and more where it does.
- **A hard step from 0 to 1** makes a crease there. Blur it.
- **Reach** is how far the loosest may go: 0.6 m for a long coat, 0.2 for a shirt's tail.

## Choosing and tuning a cloth

**Cloth** in the panel is a file's name: `wool` is `cloths/wool.cloth.yaml`. The engine has wool, silk, leather and canvas. A game can add its own, or put one of the
same name in place of the engine's.

```yaml
version: 1
weight: 400            # grams a square metre: silk 80, wool 400, leather 900
stretchStiffness: 1    # 0 gives, 1 does not
shearStiffness: 0.4    # how it keeps its squares square: low drapes, high is stiff
bendStiffness: 0.55    # 0 folds anywhere, 1 stands like card
damping: 0.6           # how soon a swing dies: 0 swings on, 1 is dead at once
air: 0.4               # how hard the air holds it where it faces its way: a light cloth needs less, silk 0.06
friction: 0.3          # how it drags on the body
thickness: 4           # millimetres it is kept off the body
```

**It is read again as you save it**, so tune it on someone who is walking:

```bash
build/clang-debug/source/test/render_test --run 'sequence coat' \
    --scene build/clang-debug/source/test/content/scene/coat.yaml
```

Edit the build's copy, `build/clang-debug/assets/cloths/wool.cloth.yaml`, while that runs. When it is right copy it to `assets/cloths`, or the next build puts the old one back.

| It should | Change |
| --- | --- |
| Stop flapping | `damping` up, then `air` up |
| Swing less after a stop | `air` up |
| Hang heavier | `weight` up |
| Fold smaller | `bendStiffness` and `shearStiffness` down |
| Trail behind less | `air` down |
| Blow about more in a wind | `weight` down |

The wind is the scene's: give an entity a [field](rendering-effects.md#fields) of `wind`, and one of `turbulence` in the same place, or the cloth only leans.

## What can be wrong

**Check the Garments** says it in Blender, with a button that shows you where. The game's build looks again and says nearly the same, with the place as Blender's 3D cursor has it.
What is **refused** does not get into the game: the export stops, and says why.

| It says | | Do |
| --- | --- | --- |
| Has vertices with no weights to a bone | Refused | Take Weights from the Body |
| Is held everywhere | Refused | Paint some of it above 0 |
| Is free and nothing holds it | Refused | Close the Seams, or paint some of that piece 0 |
| Is 170 m at its longest | Refused | Scale it, then Object, Apply, Scale |
| Has too many free vertices to simulate | Refused | Make the Simulated Mesh, or give that a wider Spacing |
| Is so many times as long on its pattern | Refused | Choose the UV map that is the flat pattern, or none |
| Is so far from the one it follows | Refused | Make the Simulated Mesh again |
| Would burst out of a rod | Refused | Move the cloth off the body there, or make the rod narrower |
| Will be pushed out of a rod | Told | The same, if it shows. A centimetre or two seldom does |
| Has a seam left open | Told | Close the Seams, with a wider Within |
| Has no body to lie on | Told | Add the Rods |
| Is over a body that stands out past its rods | Told | Scale that rod wider, or add one |

**A rod is an empty named `capsule-<bone>`.** Move, turn and scale it like any other: its scale is half its width, half its depth and half its length. Its Custom Property `rod` says
the rest: `round` is 1 for a limb and 0 for a box, `taper` makes the far end wider or, below 0, narrower, and `over` is for what goes over the garment. **Add the Rods** fits all of that to the body, and says how
far the skin stands out past them.

**Hands go over a coat.** Where an arm hangs beside the skirt it gets rods that push the cloth from outside. Hold the arms a little off the hips in every clip, 8 degrees at the shoulder
for a wool coat: with a hand against the hip there is nowhere for the cloth to be, and it goes through one or the other.

## When something is wrong in the game

| What you see | Why |
| --- | --- |
| It does not move at all | Its cloth's file has another name: the log says so once. Or it is painted 0 |
| It moves close up and not far off | It is meant to: someone under a tenth of the picture's height has it as the bones do. Paint the weights well, as that is what is seen there |
| It never moves, whoever wears it | The player's setting Moving clothes is off |
| A knee comes through | The paint is too near 0 there, so it may not go far enough. Or the leg has no rod |
| A hand is in the skirt | The clip holds it against the hip: turn the upper arm out. Or it has no rod marked `over` |
| It stands off the body | A rod is too wide |
| Skin shows at the collar or a cuff | `Covered` is painted too far out. Take some away |
| The skirt goes into a chair | It lies on its wearer only, not yet on seats or the ground |
| It passes through another garment | They do not know of one another yet |
| It looks torn between the legs | Its weights change from one leg to the other at once. Take Weights smooths that, or blur them by hand |
