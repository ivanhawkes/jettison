# Trees

How trees are to be made and drawn: what others do, the tools an artist has, and the way chosen. The [first tree](#the-first-tree) is made, and drawn as
any models are; [J173](kanban/01-to-do/rendering/p2-ft-j173-trees-from-parts.md) goes on to a wood of it. The rest was looked into on 2026-12-28, from the makers' own pages but
where it says otherwise. Prices and licences change, so read them again before buying.

## The technique

A tree's leaves as real triangles are millions, too many to keep a copy of for each tree. Two ideas make it possible, and Unreal's
[Nanite Foliage](https://dev.epicgames.com/documentation/en-us/unreal-engine/nanite-foliage), still experimental, has both written up:

| Idea | What it is | Here |
| --- | --- | --- |
| Parts | A trunk, and a few branches or fronds placed many times on it. Epic says its largest tree went from 3.5 GB to 29 MB | J173 |
| Bones for the wind | A small skeleton a tree, moved on the GPU, and still once the tree is small on the screen. No collision with players in Epic's | J173 |
| Detail by cluster | Triangles thinned out a small cluster at a time | [Built](rendering.md#drawing-meshlets) |
| Voxels far off | A cluster becomes voxels of about a pixel where those err less than its triangles, each with the spread of its normals: simplified leaves vanish, and these do not | [J136d](kanban/01-to-do/rendering/p6-ft-j136d-far-stand-ins-for-plants.md) settles it |
| No record a tree | The furthest wood is one model of its ground | J136d |

**The Chlorophyll Engine** is one developer's (Toni Macaroni), hand-written for dense forests, and is said to draw 3 to 10 million
trees by the last three, with no pictures of trees. The author's figure is 130 frames a second at 1440p on an RTX 3080, not
checked by anyone else. There is no source or paper, and what is known here is by
[journalists](https://wccftech.com/custom-forest-engine-delivers-stunning-visuals-at-130-fps-on-an-rtx-3080-at-1440p-without-hardware-ray-tracing/)
([and](https://gaming.hwupgrade.it/news/videogames/chlorophyll-engine-fa-paura-ai-tripla-a-10-milioni-di-alberi-su-15-km%C2%B2-con-una-grafica-pazzesca_162431.html)),
who do not agree on how many trees go with which figure. A viewer of its video faults its grass for bands at middle distance.
Its light under the trees is bounced by voxels, which is a work of its own and has no card.

## The tools

What is wanted of one: parts placed as instances and not one merged mesh, a skeleton of few bones, Linux, and trees that may
be shipped in a game on any engine. None says that it writes glTF; what is made in Blender goes out by Blender's own exporter.

| Tool | Parts | Skeleton | Cost | Against it |
| --- | --- | --- | --- | --- |
| [The Grove](https://www.thegrove3d.com/), for Blender, on Linux | Twigs are instances | Yes, of few bones, "even be used in games" | €99, €199 or €799, once | Its [buy page](https://www.thegrove3d.com/buy) says "Do not sell or distribute 3D models of trees grown with The Grove". A game ships its models, so **ask the maker in writing before buying** |
| [Unreal's Procedural Vegetation Editor](https://dev.epicgames.com/documentation/unreal-engine/procedural-vegetation-editor-in-unreal-engine?lang=en-US) | Yes, the technique itself | Yes | With Unreal | Experimental. It names no way out but Unreal's own assets |
| [Modular Tree](https://www.brandynbritton.com/blog/reviving-modular-tree), for Blender, on Linux | Leaves; branches not said | Not said | Free, open source | Bakes its wind for Unreal |
| [Easy Tree](https://github.com/jacobcjohnston/Easy-Tree), for Blender | Not said | Not said; a simple sway | Free, GPL-3.0 | Its author has not tried it on Linux |
| SpeedTree | By users of [Epic's forum](https://forums.unrealengine.com/t/required-structure-for-skeletal-mesh-nanite-assembly-using-usd-and-the-future-roadmap-for-nanite-foliage/2701126), not as Unreal needs them | By them, not whole | About $19 a month for a small team, by a search | Its own pages could not be opened, so nothing here is confirmed |

**Trees ready made:** Quixel's [Megaplants](https://quixel.com/news/discover-the-latest-quixel-megascans-and-free-megaplants) are free, under
Fab's [Standard License](https://www.fab.com/eula), whose summary allows any tool and shipping in a commercial game; its full text governs, and
was not read. They are made for Unreal's editor, and their file formats are not said.

## The way chosen

1. **One tree made in Blender** by our own script: a trunk, two or three branches placed many times, and a few bones.
2. **The engine takes parts, places and bones,** and nothing of the tool that made them, so tools can change later. Blender's
   exporter writes one mesh for many places.
3. **Voxels or pictures** for far off, settled with that tree (J136d).
4. **Then a tool** to make many: The Grove if its licence allows a game, or Megaplants if they come out of Unreal cleanly.

## The first tree

A beech some 11 m tall and 10 across, made whole by `scripts/make-tree-models.py`, the same bytes each run. The script says how it grows.

| File, of the ground sample | What it is |
| --- | --- |
| `models/trees/beech-trunk.glb` | The trunk and its limbs, on a skeleton of 12 bones: the trunk's two, its two leaders' and the eight heaviest limbs' |
| `models/trees/beech-branch.glb`, `-spray`, `-twig` | The branches: fine wood, and leaves of ten triangles near, folded along the rib. The file beside each says that it is leaves (`meshlets: {leaves: true}`). The stem goes along +X from the origin |
| `groups/trees/beech.yaml` | The places: an entity at each bone's head, and each branch under its bone's |
| `materials/trees`, `textures/trees` | Bark, a metre a repeat, and sixteen leaves' surfaces in an image, both at about the ground's texels to a metre |
| `build/trees/beech.blend`, not committed | The tree whole, its branches as instances hung from the bones, to look at and edit |

| Part | Placed | Triangles, level by level | Kilobytes before the cook, level by level | Cooked: the model, its meshlets |
| --- | --- | --- | --- | --- |
| Trunk | 1 | 16,375, 7,025, 2,744, 456 | 726, 346, 143, 24 | 594, none |
| Branch | 130 | 2,994, 864, 366, 102 | 145, 60, 27, 8 | 169, 350 |
| Spray | 95 | 1,714, 518, 242, 64 | 83, 35, 17, 5 | 108, 202 |
| Twig | 85 | 708, 210, 120, 30 | 35, 15, 8, 2 | 58, 73 |

The tree whole has 310 places and 628,605 triangles at its finest. Merged into one mesh, that level alone would be 30.4 MB before the cook; the parts'
finest levels are 1.0 MB, and all their levels 1.7 MB.

Far off its crown stays whole: a part that is leaves is [cut so that they grow](rendering.md#the-meshlet-page-file) as they are thinned out. Before that it was nearly bare at 66 m.

A scene places it with `group: groups/trees/beech.yaml`. Nothing in the sample does yet: each branch is an entity, which is what J173 takes away.

**What is wrong with it:**

- **No light comes through a leaf,** so against the sun the crown is dark, with white glints ([J133e](kanban/01-to-do/rendering/p4-ft-j133e-pot-plants.md)).
- **It is still,** and nothing collides with it.
