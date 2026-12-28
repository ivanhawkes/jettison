# Trees

How trees are to be made and drawn: what others do, the tools an artist has, and the way chosen. The [first tree](#the-first-tree) is made and drawn; [J173](kanban/03-done/rendering/p2-ft-j173-trees-from-parts.md) goes on to a wood of it. The rest was looked into on 2026-12-28, from the makers' own pages but
where it says otherwise. Prices and licences change, so read them again before buying.

## The technique

A tree's leaves as real triangles are millions, too many to keep a copy of for each tree. Two ideas make it possible, and Unreal's
[Nanite Foliage](https://dev.epicgames.com/documentation/en-us/unreal-engine/nanite-foliage), still experimental, has both written up:

| Idea | What it is | Here |
| --- | --- | --- |
| Parts | A trunk, and a few branches or fronds placed many times on it. Epic says its largest tree went from 3.5 GB to 29 MB | J173 |
| Bones for the wind | A small skeleton a tree, moved on the GPU, and still once the tree is small on the screen. No collision with players in Epic's | [One rule](rendering.md#trees) of a place in the tree instead, with no bones |
| Detail by cluster | Triangles thinned out a small cluster at a time | [Built](rendering.md#drawing-meshlets) |
| Voxels far off | A cluster becomes voxels of about a pixel where those err less than its triangles, each with the spread of its normals: simplified leaves vanish, and these do not | [Pictures](rendering.md#pictures-of-trees) instead ([J136d](kanban/01-to-do/rendering/p6-ft-j136d-far-stand-ins-for-plants.md)) |
| No record a tree | The furthest wood is one model of its ground | J136d |

**The Chlorophyll Engine** is one developer's (Toni Macaroni), hand-written for dense forests, and is said to draw 3 to 10 million
trees by the last three, with no pictures of trees. The author's figure is 130 frames a second at 1440p on an RTX 3080, not
checked by anyone else. There is no source or paper, and what is known here is by
[journalists](https://wccftech.com/custom-forest-engine-delivers-stunning-visuals-at-130-fps-on-an-rtx-3080-at-1440p-without-hardware-ray-tracing/)
([and](https://gaming.hwupgrade.it/news/videogames/chlorophyll-engine-fa-paura-ai-tripla-a-10-milioni-di-alberi-su-15-km%C2%B2-con-una-grafica-pazzesca_162431.html)),
who do not agree on how many trees go with which figure. A viewer of its video faults its grass for bands at middle distance.
Its light under the trees is said to be bounced by voxels: [how a wood is lit](forest-light.md#a-volume-of-light-and-the-chlorophyll-engine) weighs that.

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
2. **The engine takes parts and places,** and nothing of the tool that made them, so tools can change later. Blender's
   exporter writes one mesh for many places.
3. **Pictures** for far off, as they were the cheapest over ten thousand trees (J136d). Voxels were an estimate and not built.
4. **Then a tool** to make many: The Grove if its licence allows a game, or Megaplants if they come out of Unreal cleanly.

## A tree's file

One glTF, as Blender's exporter writes a scene of it, with `tree: true` in the settings file beside it:

| In the scene | What it is |
| --- | --- |
| A mesh node | A place of a part, of one scale along its axes. Nodes of one mesh are one part. One that stands there once is the trunk with its limbs, and one of many a branch, whose leaves flutter |
| A skin and its joints | Left out: a skinned mesh is taken at rest. They stay in the Blender file and the source glTF, for a tree that falls or a bought one's rig |
| `far-<mesh>` | A coarse mesh that stands for that part far off, and is not itself placed. A part without one is merged as it is |

The cook makes one GLB and its [page file](rendering.md#the-meshlet-page-file) of it (`Geometry::WriteTree`), and [pictures of it](rendering.md#pictures-of-trees):

- **Its default scene is the tree far off:** all the parts at rest, by their coarse meshes, merged into one mesh. So whatever knows nothing of trees sees a model like any other.
- **Each part is a mesh of its own, stored once,** in a second scene, `tree-parts`: a node a part with all its places
  (`EXT_mesh_gpu_instancing`). `Geometry::ReadTree` reads it.
- **Its pictures** are `<model>--pictures.material.yaml` beside it (`Geometry::TreePicturesPath`) and the two textures that names, drawn from its parts and their materials (`source/tools/cook/Pictures.cpp`). The beech's
  are 18 MB, and take some 17 s on 24 threads, most of it the encoding.

A scene places a tree as any model, `mesh: {model: models/trees/beech.glb}`: one entity. How it is drawn is in [rendering](rendering.md#trees).

## The first tree

A beech some 11 m tall and 10 across, made whole by `scripts/make-tree-models.py`, the same bytes each run. The script says how it grows.

| File, of the ground sample | What it is |
| --- | --- |
| `models/trees/beech.glb` | The tree. Its skeleton is of 12 bones: the trunk's two, its two leaders' and the eight heaviest limbs'. A branch's stem goes along +X from its origin |
| `materials/trees`, `textures/trees` | Bark, a metre a repeat, and sixteen leaves' surfaces in an image, each of a tint of its own, both at about the ground's texels to a metre. The model has a tint a leaf besides, in the colour set its cook settings name `bark`, which the leaves' material does not read: every vertex pays for a colour ([drawing meshlets](rendering.md#drawing-meshlets)) |
| `build/trees/beech.blend`, not committed | The scene the glTF is of, to look at and edit |

| Part | Placed | Triangles | Far off |
| --- | --- | --- | --- |
| Trunk | 1 | 16,375 | 2,744 |
| Branch | 130 | 2,994 | 120 |
| Spray | 95 | 1,714 | 76 |
| Twig | 85 | 708 | 36 |
| The tree | | 628,605 | 28,624 |

A leaf is ten triangles, folded along its rib, and two far off, where one in six is left, as much larger as has them cover what all did: 2.7 to 2.8 times. The script works that out, and refuses a tree
whose leaves far off are out by more than a tenth of its 219 m² (J178). For a tree of another tool's the cook warns of it, and says by how much: rays and the light under the tree go by the far leaves. The finest triangles merged into one mesh would be 30.4 MB before the
cook. The source is 1.2 MB, and cooked it is 5.5 MB: 1.7 of vertices and 3.8 of meshlets, the most of both the merged mesh's.

**What is wrong with it:** a wood of it [costs more than it may](rendering.md#trees) (J173).
