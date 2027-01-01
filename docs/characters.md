# Characters: blend shapes, blend spaces, skin and hair

The plan, agreed on 2026-11-25, for animated people:

- faces that talk and emote through blend shapes;
- walking driven by blend spaces over a character controller;
- skin, eyes and hair cards to shade them;
- characters made with Epic's MetaHuman, animated in Blender, drawn as authored (added 2026-12-01, J76 to J81).

It is a track of its own, J51 to J60, scheduled apart from the backlog until the user places it. The deform pass with rigs of several meshes, J51, the character controller, J56, blend shapes' first, second and fourth steps, J52a, J52b and J52d, poses and layers, J53, and skin, J58a, are done ([J51](kanban/03-done/characters/p2-ft-j51-the-deform-pass.md), [J56](kanban/03-done/characters/p2-ft-j56-the-character-controller.md), [J52a](kanban/03-done/characters/p2-ft-j52a-blend-shapes.md), [J52b](kanban/03-done/characters/p2-ft-j52b-wrinkle-maps.md), [J52d](kanban/03-done/characters/p2-ft-j52d-tag-based-control.md), [J53](kanban/03-done/characters/p2-ft-j53-poses-cross-fades-and-layers.md), [J58a](kanban/03-done/characters/p2-ft-j58a-pre-integrated-skin.md)); the rest is not started. The [roadmap](kanban/README.md#groups) carries one row per stage. This document holds the decisions, the facts they rest on, the design, the stages and their exit criteria, and the risks.

It began from a Gemini transcript. Every claim in it was checked against this repository, the glTF specification, the Blender exporter's source and the libraries' own repositories; [what was checked](#facts-checked) says which held.

## Summary

- **What it gives a game:**
  - Blend shapes (glTF morph targets), driven by clips, by the game's code by name, by tags, and by lip-sync clips made in Unreal or Blender, with wrinkle maps over them.
  - Tag-based control: tags on a character choose its clips, layers and weights through a control file.
  - 1D and 2D blend spaces kept in step on sync markers.
  - Cross-fades and layers masked by joint.
  - A character controller in the simulation that walking reads.
  - Skin, eye and hair-card materials.
  - Two-bone IK and a look-at.
  - Correctives driven by the pose, so a blend, a layer or IK bends an elbow with its shape.
- **What it costs the core:**
  - No new runtime dependency, and no authoring tool: shapes, rigs, clips and wrinkle data are made in Blender, lip sync in Unreal first, and replayed (decided 2026-12-01 and 2026-12-24).
  - One new compute pass, which [J42](kanban/03-done/geometry-and-ray-tracing/p6-ft-j42-ray-tracing-foundation.md) was going to build anyway.
  - The animation module's sampler grows from one clip to a blend of poses.
  - Physics gains a controller over Jolt's `CharacterVirtual`, which the pinned Jolt already ships.
- **What stays as it is:**
  - Animation is presentation alone ([animation](animation.md)). Locomotion plays in place, its rate matched to the speed the simulation moves the character at, and no clip moves the simulation.
  - The forward renderer and its pass list stay, as do the clip and clip-file formats (extended, not replaced) and the engine's own sampler (ozz-animation stays out).
- **The consumers:**
  - Manifest: portraits in its panels, people walking in stations and ships, seated pilots.
  - The ground sample: a walker beside its rover.
  - The test content: generated characters.
  - The art team's mechanical morphs: hull damage, folding parts.

## How it was decided

The user's answers in the planning interview, 2026-11-25:

| Question | Answer |
| --- | --- |
| Who needs it | Manifest, a future game, the engine's test content, and mechanical morphs |
| Manifest's uses | Portraits (faces close up), people walking in interiors, seated pilots. Not crowds |
| What drives a face | Authored clips, the game's code by name, and lip sync |
| Lip sync | Made by the cook from each dialogue line's audio, as a clip |
| Locomotion | In place: the simulation moves the character, and the blend space follows its velocity at a matched rate |
| Combining animation | Components (players, cross-fades, layers by joint mask), chosen by a control file's rules and machines or by the game's code; no graph |
| Blend spaces | 1D and 2D, kept in step on sync markers |
| Inverse kinematics | Two-bone IK, built as the track's last stage, with the look-at |
| Where morphing and skinning run | One compute pass, built in this track, which J42 reuses |
| Mesh nodes per model | Several (body, eyes, teeth, clothing), sharing one hierarchy and its clips |
| Face shading | Skin, eyes and hair: pre-integrated skin, an eye material, alpha-tested hair cards; strands out |
| Shape-key names | ARKit's 52 names for faces |
| Character controller | The engine's, in physics, in this track |
| ozz-animation | Not adopted; the engine's sampler is extended |
| When | After the cook ([J37](kanban/00-epics/geometry-and-ray-tracing/p6-ep-j37-geometry-the-cook-and-levels-of-detail.md)), before or beside J42 |

**Revised on 2026-12-01, the user's.** Animation is authored in Blender and the engine replays it:
lip sync is a Blender-authored clip played with the voice, not something the cook makes, and the engine
builds no tool that makes animation. What plays is chosen by tags through a control file
([tag-based control](#tag-based-control)). Faces gain wrinkle maps ([wrinkle maps](#wrinkle-maps)). The
planning for both is under J52, which is now four steps, and J57 is folded into it
([stages](#stages)). The engine also shades the principled BSDF Blender authors
([J74](kanban/00-epics/rendering/p6-ep-j74-the-principled-bsdf.md)), which skin and wrinkles stand on.

**Revised on 2026-12-24, the user's.** Lip sync is made in Unreal first, by MetaHuman Animator from a line's audio,
and in Blender second ([lip sync](#lip-sync)).

**Added later on 2026-12-01, the user's.** The engine aims for a MetaHuman-compatible path: people made
with Epic's MetaHuman, animated in Blender, drawn as authored ([characters from
MetaHuman](#characters-from-metahuman)), in five more stages, J76 to J80. Later the same day the
user took in Epic's OpenRigLogic: the engine evaluates a MetaHuman's rig from its DNA, J81, where it
had been going to replay only what Blender baked.

## What exists today

| Part | Today | Where |
| --- | --- | --- |
| Rig | One node hierarchy and its mesh nodes, each with a skin of its own or none ([J51](kanban/03-done/characters/p2-ft-j51-the-deform-pass.md)) | `animation/Rig.h`, `RigLoader.cpp` |
| Clips | Tracks of translation, rotation and scale; values are four floats; linear, step and cubic | `animation/Clip.h` |
| Shapes | Morph targets read, sparse included, cooked and morphed in the deform pass before the skin; a `weights` channel a track a shape; weights set by name ([J52a](kanban/03-done/characters/p2-ft-j52a-blend-shapes.md)); wrinkle regions read from the mesh's extras, weighted by instance and drawn by `mesh`'s wrinkles variant ([J52b](kanban/03-done/characters/p2-ft-j52b-wrinkle-maps.md)); correctives weighed by a joint's rotation, from the mesh's extras ([J78](kanban/03-done/characters/p6-ft-j78-correctives-driven-by-the-pose.md)) | `animation/Rig.h`, `geometry/PoseDriver.h`, `render/vulkan/Model.h`, [rendering](rendering.md#the-deform-pass) |
| Playback | A clip per entity (`AnimationPlayerComponent`), a changed clip faded from the pose it was in, and layers over it by joint and shape mask (`AnimationLayersComponent`), blended as local poses ([J53](kanban/03-done/characters/p2-ft-j53-poses-cross-fades-and-layers.md)); clips, layers and shapes chosen by tags through a control file ([J52d](kanban/03-done/characters/p2-ft-j52d-tag-based-control.md)) | `animation/Components.h`, `animation/Pose.h`, `animation/Playback.h` |
| Skinning | In the deform pass, up to eight joints a vertex (`joints`, `joints1`), from a palette written each frame, into vertices every pass reads ([J51](kanban/03-done/characters/p2-ft-j51-the-deform-pass.md)); a skinned draw is never culled | [rendering](rendering.md#the-deform-pass) |
| Clip events | Clip files' and glTF clips', the latter authored in Blender as an action's custom property and kept by the cook with the foot contacts and ground velocity it finds ([J54](kanban/03-done/characters/p2-ft-j54-clip-events-sync-markers-and-speed.md)) | `animation/Clip.h`, `animation/Rig.h` |
| Materials | glTF metallic-roughness and materials as data, the principled BSDF's lobes ([J74](kanban/00-epics/rendering/p6-ep-j74-the-principled-bsdf.md)) and pre-integrated skin ([J58a](kanban/03-done/characters/p2-ft-j58a-pre-integrated-skin.md)); no alpha test; transparent draws cast no shadow | [rendering](rendering.md) |
| Characters in physics | A body of kind `Character`, walked over Jolt's `CharacterVirtual` ([J56](kanban/03-done/characters/p2-ft-j56-the-character-controller.md)) | [physics](physics.md#characters), `physics/Character.h` |
| Control rigs | A MetaHuman's rigs, cooked beside its model, loaded with it and driven each frame by Epic's RigLogic from the controls its clips key, its tags' rules and the game set, and its joints' rotations, at the level drawn, into its joints, shape weights and wrinkle regions ([J81a](kanban/03-done/characters/p2-ft-j81a-riglogic-evaluates-a-cooked-rig.md), [J81b](kanban/03-done/characters/p2-ft-j81b-a-character-driven-by-its-controls.md), [J81f](kanban/03-done/characters/p2-ft-j81f-rig-inputs-from-the-frame.md)) | `animation/ControlRig.h`, `animation/Playback.h` (`PoseRig`), [RigLogic in the engine](#riglogic-in-the-engine) |

## Facts checked

Checked on 2026-11-25.

| Claim | Verdict | Source |
| --- | --- | --- |
| Morph targets are deltas applied before skinning, weighted per mesh, defaulting to `mesh.weights` or zeros | Holds, but a node's `weights` override its mesh's for that instance; the transcript left that out | glTF 2.0 specification, "Morph Targets" and "Instantiation" |
| Shape names are in `mesh.extras.targetNames` | Holds, as a convention many tools follow; the specification names no field | The same section's implementation note |
| Every primitive of a mesh with targets has the same number, and one set of weights serves them all | Holds | The same |
| Morph deltas can be quantised | Holds: `KHR_mesh_quantization` allows byte and short positions, normalised byte and short normals and tangents | Its README |
| Blender's "Apply Modifiers" drops shape keys | Holds: the option's own text says it prevents exporting them | glTF-Blender-IO `__init__.py` (5.4.18) |
| Set Animation Mode to "NLA Tracks" for one clip per action | Unneeded: the default, "Actions", exports every action, active or on an NLA track, as its own animation | The same |
| (Not in the transcript) Blender exports shape keys as sparse accessors when smaller, and tangent deltas only if asked | Both by default (`export_try_sparse_sk` on, `export_morph_tangent` off), so the loader reads sparse accessors and the cook makes tangent deltas | The same |
| (Not in the transcript) Blender exports no timeline markers to glTF | No marker export in the exporter's source | glTF-Blender-IO, searched |
| (Checked 2026-12-01, for J74e) Blender exports the Principled BSDF's subsurface | Does not hold: no subsurface, `KHR_materials_diffuse_transmission` or `_volume_scatter` anywhere in the exporter; its material extensions are anisotropy, clearcoat, dispersion, emissive strength, IOR, iridescence, sheen, specular, transmission, volume, variants and unlit. A material's custom properties go to its extras with Custom Properties on (`export_extras`, off by default) | glTF-Blender-IO 5.4.23 (`main` at 620515e, 2026-11-26), searched |
| Store deltas in a storage buffer, not vertex attributes | Holds, but deltas sparse by vertex, not dense per shape; see [blend shapes](#blend-shapes) | Design |
| Morph in the vertex shader | Rejected: it repeats in every pass (prepass, opaque, each cascade) and J42 needs posed vertices anyway | [Dense geometry](dense-geometry-and-ray-tracing.md#ray-tracing) |
| Blend three poses by `slerp` | Rejected: chained slerps depend on their order; a weighted, sign-aligned normalised lerp is used | Design |
| Normalised time keeps gaits in step | Only when every clip has the same steps and starts on the same foot; sync markers are used | Design |
| Delaunay triangulation for 2D blend spaces | Holds; run at load over a handful of samples | Design |
| "1 to 3 weeks", "a few days with Claude Code" | Not used: [the stages](#stages) are estimated at this repository's bar | |
| fastgltf reads targets, mesh weights and sparse accessors | Holds | `fastgltf/types.hpp`, `tools.hpp` (1.0.1, pinned) |
| (Checked 2026-12-01, for J52a) fastgltf's accessor tools check a sparse accessor's indices | Does not hold: they read as many indices and values as it claims and match each index in turn, so the reader holds both within their views and the indices rising within its count | `fastgltf/tools.hpp`, `validate.cpp` (1.0.1, pinned) |
| Rhubarb Lip Sync: MIT, permissive dependencies, maintained, Linux build | Holds: v1.14.0, April 2025; PocketSphinx for English, a phonetic recogniser for other languages; a dialogue text file improves it; 6 basic and 3 extended mouth shapes | Its LICENSE.md, README, releases |
| ozz-animation: MIT, maintained | Holds: 0.17.0, August 2026 | Its LICENSE.md, releases |
| Jolt has a character controller | Holds: `CharacterVirtual` | Pinned Jolt source |

## Design

### Where the code goes

| Part | Module | Depends on |
| --- | --- | --- |
| Morph targets read and cooked; sync markers and clip speeds made; a MetaHuman's clip files read | `geometry` and `jettison_cook` ([dense geometry](dense-geometry-and-ray-tracing.md#where-the-code-goes)) | |
| A line's voice, and how far it has played | `audio` (`SoundSources`) | `animation` (`SpeechComponent`) |
| Poses, blending, layers, masks, blend spaces, sync, shape weights, IK and look-at | `animation` | `geometry` (the cooked reader), `serialise` (blend-space files) |
| The players' components | `animation` and `scene`, as today | |
| The deform pass, skin, eye and hair materials, alpha test | `render` | |
| The character controller | `physics` | Jolt |

Animation stays presentation. The controller is simulation, deterministic like the rest of physics, and its state is saved as other bodies' is.

### One frame

```mermaid
flowchart LR
    sim["simulation: the character controller moves the body"] --> vel["velocity, ground state"]
    vel --> bs["blend-space player: parameters, phase on sync markers"]
    clips["clip players and cross-fades"] --> layers
    bs --> layers["layers by joint mask, then shape weights"]
    game["the game's code: weights by name"] --> layers
    lips["a line's lip-sync clip, at its voice's time"] --> layers
    layers --> pose["local pose, then joint matrices and weights per mesh"]
    pose --> deform["render: deform pass (morph, then skin) per instance"]
    deform --> passes["prepass, opaque, cascades, and J42's refits"]
```

### Rigs with several meshes

A model may have several mesh nodes, each with its own skin or none, sharing one node hierarchy and one set of clips. Shape weights are addressed by name across the model, so `eyeBlinkLeft` set once moves the face mesh and the eyelashes alike; a mesh without the name ignores it. Each mesh node is a draw of its own, placed by its node and posed by its own skin, and a mesh two nodes draw is one model they share (built in [J51](kanban/03-done/characters/p2-ft-j51-the-deform-pass.md): [models](rendering.md#models-and-textures)).

### Blend shapes

- **Read.** The cooked reader takes each primitive's targets (positions, normals, tangents), sparse or not, the default weights and `targetNames`. A node's own `weights` override its mesh's, so two nodes sharing one mesh keep their own authored shapes; weights are held per mesh node, and an animation's weights channel moves its own node's. A model whose targets have no names gets `0`, `1` and so on, with a warning.
- **Cooked.** The cook remaps the targets with the vertices whenever it reorders them (vertex cache and fetch optimisation), keeps them on every level of detail (`meshopt_simplify` keeps a subset of the original vertices, so their deltas carry over), though a mesh whose targets move any vertex keeps only its finest automatic level, since simplification measures the rest positions alone, quantises them as `KHR_mesh_quantization` allows, and makes tangent deltas by running MikkTSpace on each target's shape and subtracting the base's, both over the base's vertices as they are, a vertex MikkTSpace would split on the shape alone taking the first. As built (J52a): position deltas stay float, since 16 bits would need a dequantising scale only a node's transform carries, which a skinned mesh's glTF ignores; normal and tangent deltas are 16 bits where every one is within [-1, 1], float otherwise ([the cooked model](rendering.md#the-cooked-model)).
- **Stored sparse, read by the shapes weighed.** Shapes touch few vertices (a blink, a jaw). As built in J52a, the model's deltas were laid out by vertex, each vertex's list read whole, so a draw cost every delta whatever it weighed. Since [J81c](kanban/03-done/characters/p2-ft-j81c-deform-pass-reads-weighed-shapes-only.md) they are laid out by shape on the device, each shape's sorted by vertex, and a draw's weighed shapes, those of a weight not 0, ride in the frame's skin palette after its joints, so the pass reads only their deltas and binds nothing new; a workgroup adds them to its vertices in shared memory a shape at a time, in shape order, so it needs no atomics and its sums are the same every run ([the deform pass](rendering.md#the-deform-pass)).
- **Weights.** A weights channel becomes one scalar track per shape, so `Sample` serves it as it serves the others (a value in `x`). A clip, a lip-sync clip and the game's code all write weights. The game's, through a `ShapeWeightsComponent` keyed by name, override the layers' value for that name while set ([J53](kanban/03-done/characters/p2-ft-j53-poses-cross-fades-and-layers.md)), and the console's `shape` line sets one ([animation](animation.md#a-gltf-models-rig)).
- **Bounds.** A skinned draw is never culled, as today. A morphed draw that is not skinned has its bounds made each frame from its current weights: the rest bounds widened by each shape's longest position delta times the absolute value of its weight. That holds for any weight, negative or above one, which glTF does not forbid and cubic tracks overshoot to. As built (J52a), the longest delta is measured from the deltas as the model reads them, not taken from the min and max glTF requires of a `POSITION` target, which a file need not have right.

### Wrinkle maps

Creases a shape alone cannot carry (a brow's furrows, crow's feet, a nose's bunching) are normal
detail faded in as the face moves into them, as Oat (2007) and Jimenez et al. (2011) do it and
MetaHuman ships it: a few wrinkle normal maps over the face's own, each region of the face weighted
on its own.

- **Authored in Blender.** The wrinkle normal maps (one for compression and one for stretch is the
  usual pair; MetaHuman uses three) and the region masks are textures the artist bakes. Which shapes
  move which regions is data, since Blender's drivers do not export to glTF: the mesh's glTF
  `extras` carry, for each region, the shapes that drive it and a gain. A wrinkle channel the artist
  keys directly on Blender's timeline is a shape key with no deltas named `wrinkle.<region>`, whose
  weight track glTF does export; the cook drops its empty target from the geometry and keeps its track
  as the region's.
- **Replayed.** Each frame a face's region weights are the sum of its shapes' weights times their
  gains, plus the region's own track, plus what a tag sets ([tag-based control](#tag-based-control)) or
  a sequence keys, clamped to 0 to 1. They go into a per-frame buffer by instance, so faces sharing a
  material stay one batch.
- **Shader requirements**, for the `WRINKLES` variant, real time (built in J52b as a variant of `mesh`
  by specialisation constant, as each lobe is, since the skin program is J58's, which is to take it
  over: [program variants](rendering.md#program-variants)):
  1. **Tangent-space normal mapping** in the lit programs, with the vertex's tangent and its sign
     (built, [J74a](kanban/03-done/rendering/p2-ft-j74a-normal-mapping-in-mesh.md), [normal maps](rendering.md#normal-maps)); the deform pass writes
     skinned tangents as it does normals and morphed ones too ([J52a](#j52-blend-shapes)'s tangent
     deltas).
  2. **The wrinkle maps** as two-channel normal textures (BC5, the third component rebuilt), each
     stored as a partial-derivative (slope) map, so blending is a weighted sum before one normalise,
     the same in any order. Bound through the texture table, a slot each.
  3. **The region masks**: one to ten RGBA masks, a region a channel, linear, at a lower resolution
     than the normal maps (up to sixteen until [J81g](#j81-riglogic-and-dna-in-the-engine)).
  4. **The weights by instance**: up to 48 floats a face (sixteen until J81g), read by instance index
     from the frame's buffer, never a material parameter, which would split the batch.
  5. **The blend**: for each wrinkle map, its weight at the pixel is the masks' regions times their
     weights, summed and clamped; the wrinkle slopes, so weighted, are added to the base map's
     slopes and the sum normalised, then the detail normal applied in the tangent frame.
  6. **Optional colour and cavity**: a wrinkle albedo or cavity term darkening the creases and a
     small roughness change with the same weights, as MetaHuman's wrinkle albedo does (its colour
     built in J81g).
  7. **Specular anti-aliasing**: animated creases shimmer under a sharp highlight, so the roughness
     is widened by the blended normal's variance (Toksvig, or the slope maps' own mip variance).
  8. **Every pass that shades normals reads them**: the opaque pass, and the prepass where it writes
     normals; the cascades do not. Faces are skinned and stay on the indexed path
     ([J40](kanban/03-done/geometry-and-ray-tracing/p2-ft-j40-gpu-culling-and-mesh-shader-drawing.md)), so no meshlet variant is needed.
  9. **Cost on faces alone**: two to three normal fetches and one to four mask fetches more a pixel,
     paid only by the `WRINKLES` variant.
  10. **Debug views**: the region weights and the blended wrinkle weight as colours.
- **As built (J52b).**
  - *Read and cooked.* The mesh's extras' `wrinkleRegions`, `[{"name": "forehead", "drivers":
    {"browInnerUp": 1, ...}}, ...]`, in the masks' channels' order, at most sixteen, each driver a
    target of the mesh's (`Geometry::GltfFile::WrinkleRegions`, refused naming the file otherwise);
    a `wrinkle.<region>` target must name a region. The cook writes them back, and keeps a channel's
    target in its place, for the weights the mesh and its clips give it, as a `POSITION` with no view,
    which glTF reads as zeros and which takes no bytes: the target is not dropped outright, since the
    weights channel Blender exports has a value for every target. The reader takes a view-less
    accessor as a morph target's, as Blender's "omit sparse accessor if empty" writes one.
  - *Weighed.* `Rig::MeshPoses` writes each mesh node's region weights (`MeshPose::regions`):
    the drivers' weights times their gains, summed in shape order whatever the file's (`RigRegion`),
    plus the channel's weight, plus what `ShapeWeightsComponent` sets under `wrinkle.<region>`
    (added, not in the channel's place), clamped to 0 to 1; the channel's own weight is then 0, so it
    morphs nothing. The console's `shape <entity> wrinkle.<region> <weight>` sets one, and a control
    file's rule by tag ([tag-based control](#tag-based-control)).
  - *Drawn.* The weights of a draw that weighs any go in the frame's skin palette, a matrix's place
    ([the deform pass](rendering.md#the-deform-pass)), and a deformed draw is instanced as any other.
    Each mask was assigned a map whole, so a mask's four regions creased one map (J81g, below, lets
    several maps read a mask). The maps are read as the base map is
    stored (UASTC, transcoded to BC7), two channels with z rebuilt; a BC5 path is not built. The
    specular anti-aliasing is Tokuyoshi and Kaplanyan's (2019): the screen-space variance of the
    wrinkles' added slope widens alpha squared, so only creases widen it. The prepass writes the
    vertex's normal for ambient occlusion, as it does with a base normal map, so only the opaque pass
    reads the wrinkles. A draw whose regions weigh nothing skips them, and draws as without the
    variant. The optional wrinkle colour and cavity (6) were not built.
- **As built (J81g), for a MetaHuman's animated maps.**
  - *What MetaHuman ships* (Betty's export and head DNA, read 2026-12-03): three wrinkle normal maps
    (`WM1` to `WM3`) and three blood-flow colour maps (`CM1` to `CM3`), each the head's whole map
    at an expression, the same as the base's outside its creases and flush (a median of 1 level of
    255 apart); ten 256-square masks, four of `wm1`, three of `wm2`, two of `wm3` and one of
    `wm13`, whose 37 used channels are the regions; and RigLogic's 82 animated maps, a map's weight of
    a region each, `head_wm<n>_normal.head_wm<f>_<region>` and `head_cm<n>_color.head_wm<f>_<region>`.
    `wm13`'s regions, the lips' four, are weighed apart for maps 1 and 3 (purse and tighten for 1,
    stretch and corner pull for 3), so that mask is read by two maps. Each colour map's 41 outputs have
    their normal map's conditions, control for control, so a colour map takes its normal map's
    weights. Which channel is which region is not named in the export: read from the channels'
    centroids, each family's regions fill its masks in their names' order from the first mask's red,
    `_L` before `_R` (`blink_L`, `blink_R`, `browsRaiseInner_L`, ...), its unused channels last.
  - *The scheme.* `wrinkleMapMasks`' x to z are the masks each map reads, as bits, a mask readable by
    several maps; a mesh's regions are four for each mask a map reads, in the maps' order and each
    map's masks' (`Geometry::GltfFile::WrinkleRegions`), at most 48 (`kMaxWrinkleRegions`), an
    unnamed region (no drivers) a channel none uses. Ten mask slots and three colour slots
    (`wrinkleColor0` to `2`) fill the material block's 32. A wrinkled draw's weights take three
    palette matrices (`Render::kWrinkleMatrices`), so the shader reads as many as a material names
    without reading past them. The maps are whole: each map's weight, its masks' channels times their
    regions' weights summed and clamped, and all three scaled to sum to 1 where they come to more,
    fades the base's slope towards the map's (`base + Σ w (map − base)`), the same in any order; the
    colour maps fade the base colour map's texel alike. With no base normal map, as the generated
    face's, that is the sum J52b drew, so its views did not move. How Unreal's material orders its
    blends where two maps' regions overlap is not knowable without its source; the sum differs from a
    chain of lerps only there.
  - *A MetaHuman's.* Its source's `wrinkleRegions` name each mesh's regions by the mesh's name less
    its level, an animated map of either DNA's or empty, a name neither DNA has refused
    (`Cook::MetaHumanSource`); the cook writes them into every level's extras with no drivers, and
    its rig's maps weigh them by name ([RigLogic in the engine](#riglogic-in-the-engine)). The import
    script lists the head's 44, for maps 0 (`wm1`, then `wm13`), 1 (`wm2`) and 2 (`wm3`, then
    `wm13`), and binds the six maps and ten masks to the head's material
    ([importing an export](#a-metahuman-from-its-dna)).
  - *Test content.* The generated face's frown mask holds a blush on its green, read by map a as well
    as map b, with a colour map for a that flushes the cheeks; the face's regions gain the blush and
    the three channels no region uses, and the `wrinkles-blush` reference view sets it.

### Tag-based control

What plays on a character is chosen by tags, as the user decided on 2026-12-01: a game, a script or
a sequence says what the character is doing or feeling, and the character's control file says what
that looks like. It selects among the players and layers below (J53); it is not a graph, and the
game's code can still drive a layer directly. Since J155 a rule may play a machine, whose states follow
one another ([a character's moves](character-moves.md)).

- **Tags.** The engine's one kind of [tag](cues.md#tags): a `Cues::TagsComponent` holds an entity's tags, dotted names held as string ids
  (`face.mood.angry`, `speech`, `body.seated`); a query for `face.mood` matches every tag under
  it. Game code sets them through the component, scripts through the script API, a sequence by a
  track that holds a tag over a span ([J22](kanban/03-done/rendering/p4-ft-j22-cinematics-and-grading-leftovers.md)), a clip event for a time it names, and a
  dialogue line while its voice plays (`speech` and the line's own tag; not built).
- **The control file** (`.control.yaml`, a resource, hot-reloaded) is a list of rules in order.
  Each has a condition (`all`, `any` and `none` of tags) and what it does while it holds: play a
  clip on a layer (`face`, `upper`, `base`, or one the file names with its joint or shape mask) with
  a fade in and out, a weight, a speed and whether it loops; set shapes or wrinkle regions to weights;
  or play a clip in step with the voice (lip sync). On each layer the first rule that holds wins, so
  the outcome is the same every run; when the winner changes, the layer cross-fades (J53).
- **Faces in layers.** A blink and idle layer, an expression layer chosen by mood tags and a speech
  layer masked to the mouth's shapes combine as layers do: an upper layer's masked shapes override
  the ones below, the others pass through.
- **Presentation only.** Tags and the control are evaluated in the frame, never saved, and no rule
  changes the simulation; a tag that matters to gameplay is the game's own state, mirrored into the
  component.
- **As built (J52d).**
  - *Tags* are held, counted: `Cues::HoldTag` and `ReleaseTag` ([tags](cues.md#tags), out of `animation` since
    [J157](kanban/03-done/audio-and-animation/p2-ft-j157-tags-and-cues-anything-answers.md)), so the game and a sequence may
    hold one tag apart. The component keeps each tag by its text and each tag and each of its parents
    by its `Core::StringId`'s hash with the holds under it, so `HasTag(face.mood)` is one lookup and
    the same whatever order the tags were held in.
  - *The file*, `animations/<name>.control.yaml` (`Animation::ControlFile`, its format in
    `animation/ControlFile.h`), names every layer, with its joints and shapes, none built in; a rule
    has `all`, `any` and `none`, a `layer` and its `clip`, one `fade` for in and out, a
    `weight`, `speed` and `loop`, and `shapes`, shape or `wrinkle.<region>` names to weights. A
    rule with no condition always holds; one with a layer and no clip holds that layer at rest.
  - *Chosen* by `RunControl` in the scene update, on the worker pool, each entity its own: on each
    layer, and for each shape, the first rule that holds. A changed winner gives the layer its clip
    and fade, so its player cross-fades as J53's do, and its weight moves to the new rule's over the
    fade, or is set at once when no rule held the layer and its last clip has faded out, as its clip
    fades in by its cover; a layer no rule holds fades its clip out over the last rule's fade. A
    shape's value moves likewise and how much the control holds it rises to 1 or falls to 0 over the
    fade.
  - *Laid* by `PoseRig`: the control's layers over the entity's player and under the game's
    `AnimationLayersComponent`, its shapes mixed over them by how much it holds each, and covered as
    much, so a control rig's channel a rule sets, `ctrl.<control>`, moves that control as a clip's
    does (since [J81f](#j81-riglogic-and-dna-in-the-engine)); its wrinkle regions added to what
    `ShapeWeightsComponent` sets, whose shapes override all.
  - *Named* by a scene entity's `control`; reloaded with its file, or given another, the control
    is built again and its first choice cuts. A rule's clip the rig lacks plays as the rest.
  - *Set* from code, from the console (`tag <entity> <tag> [off]`) and by a sequence's tag track
    (`tags: [{role, tag, start, end}]`), held while the sequence's time is in the span and held again
    each frame, so a player removed by anything lets its tags go on the next update; and by a model's
    clip events, `hold:<tag>` and `release:<tag>` (J54, [clip events](animation.md#clip-events)).
  - *Voiced* (J52c): a rule with `voice: true` holds only while the entity says a line its model has a
    lip-sync clip for, and plays that clip at the voice's time ([lip sync](#lip-sync)). A layer's shape
    may end in `*` for every shape that starts so.
  - *Open:* scripts and voices do not set tags yet ([roadmap](kanban/00-epics/characters/p0-ep-j52-blend-shapes-in-four-steps.md)).

### Authoring in Blender

Shapes, rigs, clips and wrinkle data are made in Blender (decided 2026-12-01), and lip sync there when it is
not made in Unreal, the first route ([lip sync](#lip-sync)); the engine builds no tool that makes them. What follows is guidance for the art pipeline, from the research of
2026-12-01, not engine work:

- **Shapes from a neutral head.** The usual route transfers a template's ARKit or FACS shapes to a new
  head: register the template to the head by landmarks and a non-rigid fit, then deformation transfer
  (Sumner and Popović, 2004); with a shared topology the template's deltas apply directly, as NVIDIA's
  Audio2Face-3D pipeline does. Learned auto-riggers (RigAnyFace, NeurIPS 2025; OmniFaceRig, 2026, with
  teeth, gums and tongue) make a FACS rig from a neutral mesh; their code and licences need checking.
- **Lip sync.** Rhubarb Lip Sync (MIT) gives mouth shapes from audio and text, and has Blender
  add-ons; NVIDIA's Audio2Face-3D, open since 2025, gives ARKit weights from audio with emotion, under
  NVIDIA's licence. Either result is baked to shape-key keyframes and exported as a clip. Visemes need
  coarticulation (overlapping shapes eased in and out) for speech to read as speech.
- **Wrinkles.** Wrinkle normal maps are baked from sculpted expressions; which shapes drive which region
  can be found from the mesh's tension (edges compressed or stretched against the neutral), as Blender
  Studio's procedural wrinkles and Raman et al. (2023) do, then written as the mesh's extras.
- **Export.** Shape keys keep ARKit's names; the glTF exporter writes them as morph targets with their
  names and their weight tracks as animations.
- **Skin.** The exporter writes none of the Principled BSDF's subsurface, so the add-on
  `source/tools/blender/addons/jettison_gltf_export.py` carries the node's Subsurface Weight,
  Radius and Scale into the material's extras as `subsurfaceWeight`, `subsurfaceRadius` and
  `subsurfaceScale`, and the cook makes them the skin's parameter ([the principled
  parameters](rendering.md#the-principled-parameters)). To install it, copy or symlink the file into
  Blender's user add-ons folder (`~/.config/blender/<version>/scripts/addons/`, or any folder added
  under Preferences, File Paths, Scripts), or install it from disk in Preferences, Add-ons, and
  enable "Jettison glTF export"; a headless run enables it with `addon_utils.enable`
  (`scripts/make-export-fixtures.py`). Then set the subsurface on the Principled BSDF and
  export glTF as usual: the exporter's Custom Properties option need not be on, and a weight of 0 or
  a weight driven by a texture writes nothing. A custom property typed by hand on the material,
  of the same name, wins over the node, with Custom Properties on or off.
- **Anisotropy and absorption.** Blender and glTF mean different things by the Principled BSDF's
  Anisotropic and by a Volume Absorption's colour, and Blender's exporter copies the values across,
  so the same add-on writes the glTF that draws what Blender draws: the roughness across the tangent
  and the strength that stretches it along, as Cycles shapes the lobe, and the attenuation colour
  exp(-(1 - colour)) at the exporter's distance, 1 / density ([decided](decisions.md#rendering)).
  A texture driving either is exported as it is; the anisotropy's rotation is the exporter's. A
  material with both anisotropy and transmission exports its transmission sharper than Blender draws
  it, as glTF shares the roughness, and the add-on prints a warning naming it.

- **Correctives.** A shape that mends a bend (an elbow's point, a shoulder's fold) is sculpted as any
  shape key and driven by the mesh's custom property `poseDrivers` ([the form](#correctives-driven-by-the-pose)),
  a Python value typed in the property's editor or set by a script, as `scripts/make-test-models.py` does:
  Blender's exporter writes it to the mesh's extras with Custom Properties on. A pose's rotation is the
  pose bone's own quaternion, read off the bone as it is posed, written x, y, z, w where Blender shows
  W first. Leave the shape keys out of the clips: a driver on them in Blender is baked into every clip the
  exporter writes, and a clip's weights stand over the engine's. An authored level of detail is a mesh of
  its own, so it carries a `poseDrivers` of its own, for the shapes it has.

### Characters from MetaHuman

The user's aim, 2026-12-01: a person made with Epic's MetaHuman (Unreal Engine 5.8 or later), animated
in Blender and exported to glTF, draws in the engine as it was authored. Epic's tools make the head,
body, skeleton, weights, face rig and its shapes; Blender is where it is animated ([authoring in
Blender](#authoring-in-blender)); the engine reads the result and replays it, as it does any character.

- **What already fits.** A MetaHuman is several meshes (body, face, teeth, eyes, lashes) on one
  skeleton ([J51](kanban/03-done/characters/p2-ft-j51-the-deform-pass.md)); its vertices take up to twelve joints, of which the cooked vertex
  holds the eight heaviest ([a MetaHuman from its DNA](#a-metahuman-from-its-dna));
  its corrective shapes are morph targets ([J52a](kanban/03-done/characters/p2-ft-j52a-blend-shapes.md)); its wrinkle maps and masks are what
  [wrinkle maps](#wrinkle-maps) were modelled on; its skin, cavity and roughness maps are principled
  BSDF inputs ([J74](kanban/00-epics/rendering/p6-ep-j74-the-principled-bsdf.md)); its hair, brows and lashes come as cards at its lower levels,
  which [J59](#j59-hair-cards-and-alpha-tested-materials) draws.
- **RigLogic in the engine** ([J81](#j81-riglogic-and-dna-in-the-engine)). MetaHuman's rig, described
  by a head and a body DNA file, turns about 250 controls into joints, corrective shapes and wrinkle
  weights. The engine evaluates it with Epic's OpenRigLogic (MIT), so a clip carries the controls, not
  hundreds of joint and shape tracks, and a pose the engine makes keeps its correctives. It is
  evaluation, not authoring: the controls are keyed in Unreal or Blender. A character that is not a
  MetaHuman replays what Blender baked, as before.
- **What it adds**, each a stage: one MetaHuman taken through the pipeline and measured first
  ([J76](#j76-a-metahuman-through-the-pipeline)), whose numbers size the rest; a model's own levels of
  detail, since MetaHuman's are authored, each with fewer joints and shapes
  ([J77](#j77-authored-levels-of-detail)); correctives weighted by the pose at run time, for poses the
  engine makes itself, for characters that are not MetaHumans ([J78](#j78-correctives-driven-by-the-pose)); a texture's finer mips streamed,
  for heads of 4K to 8K maps ([J79](#j79-texture-streaming)); and screen-space subsurface scattering,
  should pre-integrated skin fall short of MetaHuman's look close up
  ([J80](#j80-screen-space-subsurface-if-skin-asks)); and RigLogic itself
  ([J81](#j81-riglogic-and-dna-in-the-engine)). The eye material built to its eye meshes, and
  their blended overlays (the eye occlusion and the tear line), are built
  ([J58b](#j58b-the-eye-material-and-its-overlays)); J76 checks them on a MetaHuman's.
- **What stays out.** Strand hair (MetaHuman's grooms): its cards are used. Unreal's materials as
  such: their maps are read through the principled BSDF and the skin and eye materials. A MetaHuman in
  the repository: Epic's terms allow a MetaHuman in another engine since UE 5.6, but the test content
  stays generated, so a MetaHuman is checked outside the gate, as Mega Geometry is.
- **Where its controls are keyed** (decided 2026-12-24, the user's): in Unreal first, by MetaHuman Animator from audio
  or a performance and corrected there; in Blender second, on the model the cook makes or with an add-on that evaluates
  the rig (Poly Hammer's, built on OpenRigLogic).

### A MetaHuman from its DNA

Built in [J76](#j76-a-metahuman-through-the-pipeline) on 2026-12-02, the user's call that day: the
cook reads a MetaHuman's DNA itself, so no Blender step stands between Unreal's export and the engine.

- **The source.** `<name>.metahuman.yaml` names its body's and its head's DNA, beside it or below it,
  and the library material each mesh binds, by the mesh's name less its level (`head` for
  `head_lod0_mesh`, `eyeLeft`, `teeth`, `body`); a mesh it does not name binds none. Its clips,
  unless its model is one edited in Blender (below), key its rigs' raw controls by name, each a value
  at each of its times, linearly between ([J81b](#riglogic-in-the-engine)): each control they key is a
  channel, `ctrl.<control>`, on the head's finest mesh, and each clip a weights track on it, a control
  the clip does not key held where the rig starts it (0, a quaternion input's w 1); a clip with no
  track is refused. More clips may stand in files of their own, `<name>.clips/<clip>.yaml` beside the
  source, each a map of `clips` alone; every one there is cooked with the source's, a name given twice
  refused ([lip sync](#lip-sync), J52c). The DNA and clip
  files are its references, in its cook key, with no outputs of their own; it cooks to `<name>.glb`,
  and from there on as any model does (`Cook::MetaHumanGlb`).
- **A model edited in Blender** ([J81e](#j81-riglogic-and-dna-in-the-engine)). The workflow: cook the
  MetaHuman, import its glb into Blender, key its `ctrl.<control>` channels there (shape keys with no
  deltas, as [J81b](#riglogic-in-the-engine) cooks them), edit, export a glb beside the source, and
  name it with `model: <path>`, relative to the source as `body` and `head` are. The cook then takes
  that file as the MetaHuman's model in place of `Cook::MetaHumanGlb`'s, as any model (its materials
  from its own glTF materials, its clips from its own animations, its files beside it, settings as the
  source's), the file one of the source's references, in its cook key, and not a model cooked of its own
  too; it still writes both rigs, and before it does it checks the model's names against the two DNAs
  (`Cook::CheckMetaHumanModel`), read as the engine reads them (a joint is a skin's node, a mesh a node
  that draws one, its shapes the mesh's `targetNames` and its regions its `wrinkleRegions`). A
  mismatch is refused, naming the source, the model and each name wrong (the first twenty, and a count
  of the rest):
  - **Joints.** A joint a DNA lists for a level whose meshes the model keeps that no skin of the model
    has, and a skin joint neither DNA names.
  - **Shapes.** On each mesh node named as a DNA's mesh (`head_lod0_mesh`), a channel of that DNA mesh
    the model's targets lack, and a target that is none of the DNA mesh's channels, `ctrl.<a control
    either DNA has>` or `wrinkle.<region>`.
  - **Wrinkle regions.** A region of such a mesh, not empty, that is no animated map of either DNA.
  - **Meshes.** A mesh the DNA names but the model leaves out is allowed, as an edited model may
    drop levels (its level's joints are then not asked for); a mesh named as a level (`_lod<N>`)
    that neither DNA has is refused, as Blender names a copy `head_lod0_mesh.001`. A mesh of any
    other name, a prop, is the model's own and unchecked.

  A `model` beside `materials`, `wrinkleRegions`, `clips` or a clip file is refused, as the model has those of
  its own: the source's are for the model the cook makes. A model that is not a file beside the source
  or below it, or is empty, is refused as a DNA is.

  ```yaml
  body: betty-body.dna
  head: betty-head.dna
  materials:
    head: betty-head
  clips:
    - name: talk
      tracks:
        - {control: CTRL_expressions.jawOpen, times: [0, 0.25, 1], values: [0, 0.5, 0.5]}
  ```
- **What the cook makes of it.** Epic's DNA library (OpenRigLogic, MIT) reads each file at every
  level and converts its axes to glTF's, and the cook its centimetres to metres. One node a joint: the
  body's, then the head's the body lacks, by name, each in its neutral pose; one node a mesh of a
  level, named as the DNA names it (`head_lod3_mesh`), so a mesh's levels are a group of authored
  levels ([J77](#j77-authored-levels-of-detail)); one skin a DNA and level, bound where that DNA's own
  pose puts its joints, so the head follows the body's spine and neck as Unreal's face follows the
  body. A level's skin holds the joints the DNA lists for it, and those its meshes weigh that the list
  lacks (Betty's head lists 840 of 870 at its finest level and a vertex of it weighs only a joint
  outside the list); a mesh the DNA lists for several levels is written once, under the finest. A
  mesh's shapes are its own, so a coarser level has fewer. A mesh's vertex layouts are its vertices,
  its polygons fans of triangles, its V flipped to glTF's origin; a vertex keeps its eight heaviest influences, renormalised, with a
  warning counting the vertices that had more; its blend shapes are sparse morph targets named by
  their channels.
- **Measured on Betty**, a female MetaHuman from Unreal 5.9's beta (2026-12-02): DNA of 4.6 MB for the
  body (format 2.8) and 46.6 MB for the head (2.5); 1,185 joints, 342 the body's and 843 the head's
  own, 27 in both; at the finest level 30,455 positions in the body and 24,049 in the head, with
  teeth, eyes, lashes, eye shell, eye edge, saliva and cartilage besides; up to 12 influences a vertex,
  7,982 of the body's vertices and 8,385 of the head's past 8; 737 shapes on the head, each moving
  3,015 of its 24,408 vertices on average, 2.2 million deltas, the deepest (`jaw_open`) 5 mm, with 41
  on the teeth, 76 on the cartilage and 2 on each eye. It cooks to a 64 MB GLB in 53 s at 0.66 GB, in
  a debug build.
- **Her textures**, from Unreal 5.8.4's MetaHuman export (2026-12-03), beside a new export of her DNA
  (4.5 and 53 MB; 8,418 of the body's vertices past 8 influences): seventeen 2048-square PNG maps
  (Teeth_Color 1024) and ten 256-square TGA wrinkle masks, 82 MB. Eleven were imported at
  first, and cooked to 25 MB of UASTC in 8 minutes on the cook's threads, her model in 57 s, her GLB
  80 MB; since J81g all seventeen and the masks, 41 MB, her whole cook 654 s. Every normal map but the eyes' is green-down,
  found by the sign of each map's curl; `SRMF` is specular, roughness, metallic and fuzz.
- **Its deform cost** on the RTX 5060 Ti at 1920 × 1080, Release, at its finest level (2026-12-02):
  skinned alone, 0.038 ms for one and 0.131 ms for four; with a shape weighed (`jaw_open` at 1),
  0.717 ms for one and 2.290 ms for four, the frame 1.61 ms and 3.92 ms. The model holds 116 MB on the
  GPU, its vertices and its 2.2 million deltas, once for every instance; each instance's deformed
  vertices hold 10 MiB (two frames in flight). Since [J81c](kanban/03-done/characters/p2-ft-j81c-deform-pass-reads-weighed-shapes-only.md) the pass reads only the
  weighed shapes' deltas; measured again on 2026-12-03, the camera nearer (`render_test --offscreen
  --gpu 5060 --window 1920x1080 --benchmark 300`; four Bettys 0.4 m apart, 257,174 vertices
  deformed), before and after:

  | Shapes weighed | One, before | One, after | Four, before | Four, after |
  | --- | --- | --- | --- | --- |
  | None | 0.039 ms | 0.029 ms | 0.130 ms | 0.088 ms |
  | One (`jaw_open`) | 0.828 ms | 0.036 ms | 2.746 ms | 0.102 ms |
  | Forty (the head's first forty) | 0.827 ms | 0.053 ms | 2.743 ms | 0.137 ms |
- **What it found.**
  - The shapes' cost was their deltas', not their weights': the pass read every delta of a vertex
    (`Render::MorphTargets`, by vertex) to weigh it, so one shape weighed cost what all 737 do,
    0.68 ms a head, where skinning costs 0.04 ms. A MetaHuman under RigLogic weighs a few dozen at
    once, so [J81c](kanban/03-done/characters/p2-ft-j81c-deform-pass-reads-weighed-shapes-only.md) laid the deltas out by target on the device and reads the weighed
    ones alone: 0.053 ms a head for forty shapes.
  - Dense, the head's targets would hold 54 million deltas in the cooked file (positions and the
    tangents the cook makes), past the reader's limit; a cooked target is sparse where that holds less,
    and counted by what it holds ([the cooked model](rendering.md#the-cooked-model)).
  - The cook's generated levels were picked too coarse for a skinned face close up: Betty's face drew
    faceted at 0.7 m with five of them, smooth with one. The cook now reads her own levels, eight for
    the head and four for the body ([J77](#j77-authored-levels-of-detail)), whose errors it measures:
    the head's first is 4.4 mm and its eighth 29 mm. The renderer draws the one her distance picks,
    her face smooth at 0.7 m.
  - Its shapes are correctives a few millimetres deep; its expressions are its joints, which RigLogic
    moves ([J81](#j81-riglogic-and-dna-in-the-engine)), so its face does not move without it.
  - Epic's DNA library asserts, rather than refuse, on a file it cannot open; the cook refuses one
    first.
- **Importing an export.** `scripts/import-metahuman.sh <export-dir> <source-dir>` reads Unreal's
  `ExportManifest.json` and writes the MetaHuman into a cook source tree under this repository's
  names: its DNA as `<name>-body.dna` and `<name>-head.dna` beside `<name>.metahuman.yaml`, its maps
  as `textures/characters/<name>/<name>-<part>-<map>.png` and a material a part. Its header holds the
  table of which Unreal file becomes which: base colours as they are, normal maps' green flipped up,
  `SRMF`'s roughness and metallic into an `orm` with white occlusion; since J81g the wrinkle maps
  (green flipped too), the blood-flow colour maps and the masks, as PNGs, bound to the head's material
  with its `wrinkleMapMasks`, and the head's 44 wrinkle regions in the `.metahuman.yaml`
  ([wrinkle maps](#wrinkle-maps)). Not read: `SRMF`'s specular and fuzz. The skin takes the test content's
  scattering, and the eye's iris is 0.15 of its map. The export has no maps for the eye's overlays,
  which Unreal shades procedurally: the test content's `eye-occlusion`, painted for its own eye's
  texture coordinates, covered Betty's eyes black, so the shell takes a uniform fifth of black, and
  the eye edge keeps `eye-tear-line`. Everything is checked before anything is written: the manifest's
  types, the maps and masks it must list (names compared whole), each path in it a relative one with
  no control character, so a newline cannot be stripped from the name of the file copied, and no `..`
  component, whatever it resolves to, and each folder, map, mask and DNA it leads to, which must be a
  file, or a folder, inside the export once symlinks are followed (a link out is refused), the path
  it resolves to read whole, a newline ending a link's target included, so the file checked is the
  file copied, and the export and source directories' own names read so too, so a name ending in a
  newline is not another's; a refused export leaves the source tree as it was.
  `scripts/test-import-metahuman.sh` checks these and the sidecar's refusals on a fixture export.
- **Unreal's values beside an export.** What Unreal keeps in `.uasset` files and its export leaves
  out is written by `source/tools/unreal/export-materials.py`, run in Unreal, or typed by hand into
  `<name>.unreal.yaml` beside `ExportManifest.json` (version 1), which the
  import reads if it is there. A value left empty (`~`) is not given, and the import keeps its default;
  a key it does not know is refused at every depth of the map, so a typo is not lost and a key with a dot
  in it is not the nested one, and so is a value of the wrong kind, a map where a value belongs
  included (`asset` and `srmfAlpha` a string; `meanFreePathColor`, `surfaceAlbedo` and
  `transmissionTintColor` an array of three numbers from 0 to 1; `meanFreePathDistance` a number above 0;
  `worldUnitScale` and the profile's other scales a number; `lobeMix`, and `hair` and `brows`' `melanin`
  and `redness`, a number from 0 to 1), each checked on its own whether or not the others are given. A key
  given twice in one map, at any depth, is refused, as the last would hide the first from the checks,
  and so is a distance whose radii no 32-bit float holds, which the material loader would refuse. `subsurfaceProfile` is the head material's
  Subsurface Profile asset, as its Details panel shows it: `asset` (its path), `meanFreePathColor`
  (`[r, g, b]`, linear, 0 to 1) and `meanFreePathDistance` (in metres: Unreal shows centimetres, and the value is converted
  as it is typed, like every length in the file), whose product is the skin's
  scattering radius by colour (`skin`, in metres, as Blender's subsurface radius gives it,
  [skin](rendering.md#skin)), for the head and the body; `worldUnitScale`, `surfaceAlbedo` and
  `transmissionTintColor` are read with the mean free path (below), and
  `transmissionTintColor` is the head's and the body's `skinTint`, the tint on the
  light inside the skin ([light through skin](rendering.md#light-through-skin)). `head.srmfAlpha` says what the head material feeds from `Head_SRMF`'s
  alpha (fuzz, read off Betty's head material's graph on 2026-12-04). The profile's `roughness0`,
  `roughness1` and `lobeMix` are the skin's `skinLobes`, `maps`' scatter maps its `skin` slot's, and
  `tearLine`, `eyeOcclusion` and `eyes`' caustic multiplier make the eye's maps; `extinctionScale`, `distanceScale`, `normalScale`, `scatteringDistribution` and
  `ior` are recorded and not yet read, and so is the rest of what
  [our shaders must match](metahuman-shading.md#what-the-export-lacks): `teethProfile` and `eyeProfile`
  (the same keys as `subsurfaceProfile`), `eyes`, `eyeOcclusion`, `tearLine`, `teeth`, `lashes` and
  `bodyMicroDetail` (their materials' parameters, named as Unreal names them), and `maps`, the paths from
  the export's folder of the maps it leaves out (`eyeMidPlaneScale` is what a white texel of the eye's
  mid-plane is, whose floats a 16-bit PNG holds scaled). The script sets each value in place, leaving the
  comments and `head.srmfAlpha`, which is read off a graph by eye, and writes the maps into `Unreal/Maps`
  and every parameter of the character's materials into `Unreal/materials.json`. Everything our scripts
  export goes in `Unreal/`, its textures as PNG; `Maps/` and `Masks/` are Unreal's own export, which
  writes the masks as TGA. `hair` and `brows` give the
  `hairMelanin` and `hairRedness` of the material instances the Blueprint's Hair and Eyebrows groom
  components use, as `export-grooms.py` also reads them; recorded for
  [J59b](#j59b-a-metahumans-card-hair)'s hair shading, which takes the same values from the groom manifest
  instead (below), so they are not read. The skin's radius is the root-mean-square distance
  light travels, made of the mean free path, the albedo and `worldUnitScale`
  ([how far Unreal scatters](metahuman-shading.md#how-far-unreal-scatters),
  [J110](kanban/03-done/characters/p2-ft-j110-skin-scattering-radius-as-unreals.md)), times the scatter
  map by the pixel. The SRMF's red, Unreal's Specular, is the skin's specular colour map. The eye's iris is
  darkened by the 2.5 its export brightens it by for Unreal's caustic; the tear line and the eye
  occlusion take maps baked as Unreal's materials compute them; the lashes are shaded as hair and
  blended; and the cartilage and the saliva, which Unreal hides, are not drawn.
- **The check.** `scripts/metahuman-check.sh <export-dir> <out-dir>` imports a MetaHuman into a copy
  of the test content and draws it whole, its face, its face with `jaw_open` weighed, and its face
  playing a clip of its controls (the jaw half open, the brows raised, the mouth's corners up and the
  left eye shut), its grooms' cards beside it ([J59b](#j59b-a-metahumans-card-hair)), and the two views
  `source/tools/unreal/capture-comparison.py` renders in Unreal
  ([comparing with Unreal](metahuman-shading.md#comparing-with-unreal)), on lavapipe;
  nothing of it is committed. Where the export holds Unreal's values of the face's rig, it first
  checks RigLogic against them ([J81d](#j81-riglogic-and-dna-in-the-engine)).
- **Grooms.** Where `export-grooms.py` wrote `Unreal/Grooms/GroomManifest.json` into the export, the import
  makes each groom with cards a model, `<name>-<groom>.glb` (`Hair_S_UpdoBuns` is `hair-s-updobuns`),
  of its finest card level, sitting on the head as exported: Unreal's placeholder material and its
  textures give way to one named for the library, its two sets are `unique` (the atlas) and `root`,
  and its settings keep it to one level, which the cook's simplifier would fold. Its material is
  `mesh` with its `hair` variant ([hair](rendering.md#hair)), alpha-tested with soft coverage (brows blended, at 0.55 of their
  coverage, as thin as Unreal's strands) and double-sided, cut out of the `Attribute` atlas's red, the cards' coverage in Unreal's `LAYOUT2`; the `Tangent`
  atlas, the strands' directions in the card's tangent space (alpha their way from root to tip), is its
  `hairTangent`, as `<name>-<groom>-strands-mask.png` (the map word that makes it linear); its colour
  is the hair's as `M_hair_v4` makes it from the melanin and redness of the material the Blueprint's groom
  component uses ([its graph](metahuman-shading.md#hair-cards)): the melanin raised to 2.2, Chiang et al.'s (2016) colour of the absorption by Unreal's eumelanin and pheomelanin
  coefficients at Chiang's roughness 0.3, reddened by the redness, and its roughness the material's `HairRoughness`; each varied
  strand by strand by the `Attribute` atlas's seed (its blue) and the material's `MelaninVariationFine`,
  `MelaninVariationRough` and `RoughnessVariation`, from the value to the power of one plus the variation
  at seed 0 to its root at 1, baked into the colour map, over the palest strand's colour, which the base colour
  holds (an 8-bit map keeps a near-black hair's steps so), and the orm map's green, over the roughest,
  which the roughness holds; the orm map's red occludes a strand by half its depth in the card (the
  atlas's green). Unreal's coarse variation, by clump, waits on an atlas with clumps. The material
  takes what `M_hair_v4` does on desktop (read from the asset, 2026-12-06): R's weight twice its
  Specular, a strand's lerp from `Spec1` to `Spec0` by its seed times the mean of `SpecEdge` and
  `SpecFront`, the greatest in the parameter (0.75 for Betty) and each strand's over it in the orm
  map's blue, TT whole, a fifth of the light among the strands (its Scatter is unconnected, but
  Unreal's lit hair is a dark red one fibre's scattering does not give), and on the
  colour map's alpha, the coverage through the material's curve, `OpacityNear` times it to the power
  `OpacityPowNear` (2 and 0.5), where Unreal dithers it under temporal AA. A groom with no cards, or of another layout, is named and skipped; its paths are checked
  as the manifest's are, before anything is written.

### RigLogic in the engine

Built in [J81a and J81b](#j81-riglogic-and-dna-in-the-engine) on 2026-12-03: a MetaHuman's rig cooked
beside its model, read and evaluated in `animation`, and driven each frame from a clip of its
controls.

- **What the cook keeps.** For each of its DNA files, `<name>.head.rig` and `<name>.body.rig` beside
  `<name>.glb`, written before it (`Cook::MetaHumanRig`): the DNA's definition, behaviour, RBF
  solvers, twists and swings and its joints' representations, in Epic's binary DNA format, which is
  what RigLogic reads; a format of the engine's own would only copy it. Its axes are converted to
  glTF's by the DNA library as the model's are (joint deltas, the RBF poses' quaternions, twist
  axes), and its translations from centimetres to metres (the neutral pose and the joint groups'
  translation rows); its rotations stay in degrees, which RigLogic reads by the file's unit. Its
  joints and shape channels are named as the model's, from the same file. A DNA with machine-learned
  behaviour is refused, since the engine does not load it (Betty's have none). The RBF poses' joint
  outputs, which RigLogic does not read and the library writes no setter for, are kept in centimetres.
- **What the engine reads.** `Animation::ControlRig::Read` checks what RigLogic would follow
  ([what a loader checks](files-and-mods.md#what-a-loader-checks)) and makes one RigLogic, shared by
  the characters it drives, each with a `ControlRigState`: raw controls by name
  (`CTRL_expressions.jawOpen`, and a solver's input quaternion as `neck_01.qx` to `.qw`), a level,
  and `Evaluate`, which gives the joints the rig drives at that level as local transforms (the
  neutral plus the delta, the rotation the neutral's times the delta's, as Epic's example composes
  them), the shape channels' weights and the animated maps' weights, by name. The cook reads each rig
  it writes with the same reader, so a rig the engine would refuse is not cooked.
- **Driven each frame.** The scene's update loads a rigged model's rigs by its name, `<name>.body.rig`
  and then `<name>.head.rig` for `<name>.glb`, those of the two its mount has
  (`Resource::ResourceManager::Exists`), looking again when the model's rig has a new revision, as a recook
  may add a rig or drop one (a model left with none is let go of its binding), and at each resource
  poll (`ResourceManager::ChangeChecks`), for a rig added or removed on its own, which no handle's file or
  the model's rig shows; and once they and the model's rig are in, binds them by name
  to the rig of each entity drawing it (`Animation::BindControlRig`, `ControlRigComponent`), again when a
  rig file has a new revision or another file's rig stands where a bound one was, a sidecar swapped for
  another in one poll having the same count and, at a first load, the same revision, and keeping the level (a
  rig whose sidecar is gone stops posing at once, each rig remembering the path it was bound from, though
  its replacement has not loaded or fails to): each
  control to its channel, each joint to the node of its name, each shape to every mesh node's of its
  name, each map to the wrinkle regions named for it; what either lacks is left out. Each frame, on the
  workers with the rest of the pose and after the player's, the control file's and the game's layers
  (`Animation::PoseRig`), each rig in turn sets each control from its channel where the pose's clips
  or a control file's rules cover it and where it starts elsewhere, then each quaternion input from
  the pose (below), the game's set controls over those, evaluates at the component's level (below),
  and sets its joints on the pose, its shapes' weights on the mesh nodes' and adds
  its maps' weights to their regions as a set value is; the game's shape weights then go over all
  ([wrinkle maps](#wrinkle-maps)). A character is the same to the bit whatever other characters do and
  on whatever worker. A new revision of the model or a rig binds it again, keeping its level; until it does, a binding made
  against the model's earlier revision, whose indices are that rig's, poses nothing.
- **Controls in clips and from code.** A clip keys a control as a channel: a shape key named
  `ctrl.<control>` (`ctrl.CTRL_expressions.jawOpen`, `Geometry::kControlShapePrefix`) with no deltas,
  whose weight track glTF exports, and which the cook keeps without deltas as it does a wrinkle
  region's channel. The game sets one as a shape weight of the same name (`ShapeWeightsComponent`), as
  the console's `shape <entity> ctrl.CTRL_expressions.jawOpen 1` does, and lets it go to its channel.
  A MetaHuman's source keys its clips by control, unless its model is one edited in Blender
  ([a MetaHuman from its DNA](#a-metahuman-from-its-dna)). A control file's rule sets one by the same
  name, `ctrl.<control>` in its `shapes`, while its tags hold ([tag-based control](#tag-based-control)).
- **The level drawn** ([J81f](#j81-riglogic-and-dna-in-the-engine)). A DNA's level N is its meshes named
  `_lod<N>`, cooked as the members of level groups, of which the renderer draws one a group by
  distance, with hysteresis ([J77](#j77-authored-levels-of-detail)). After each frame's draw the shell
  (`shell.levels`, [the frame](app-shell.md#the-frame)) sets each character's `ControlRigComponent::level`
  to the finest level of its groups the renderer drew (`Render::IRenderer::DrawnLevel`,
  `FinestDrawnLevels`), so its rigs evaluate there the next frame. Last frame's choice, not the same
  function of distance worked out again in the scene's update: posing runs before the draw, and the
  draw's choice rests on its camera, its view's height, its threshold, its hysteresis and which levels
  have loaded, which a second reckoning would have to copy and could part from; one frame late, within
  the hysteresis band, is the price. The finest of the groups', so no member drawn is posed by a
  coarser level than its own. Where none is drawn (a model of no groups, or no renderer) the level is
  kept, 0 at first; the game no longer sets it, and the renderer's level threshold
  (`IRenderer::SetLodThreshold`) is the way to draw and evaluate finer.
- **Quaternion inputs from the pose** ([J81f](#j81-riglogic-and-dna-in-the-engine)). Each quaternion a
  rig's RBF solvers, twists and swings read is found once, as the rig is read
  (`ControlRig::QuaternionInputs`), by its controls' names, `<joint>.qx` to `<joint>.qw` in that
  order as MetaHuman's are (`neck_01.qx`), with the joint's neutral rotation; the joint's node is the
  one the binding found for it. Each frame it is set to the joint's rotation from its neutral as the
  pose has it after the layers, the control file and the earlier rigs (the body's turns joints the
  head's reads): `conjugate(neutral) * rotation`, the delta on the side RigLogic composes its own
  outputs (`neutral * delta`, Epic's example), so a twist's axis is the joint's own. The cook converts
  the poses' quaternions to glTF's axes as it does the joints' (OpenRigLogic's
  `convertRBFSolverRawControlValues`, read 2026-12-03), so the delta in glTF's axes is the one they
  are compared with. Its sign is the pose's, as RigLogic's twist angle tells a turn past half a
  revolution by it. **Which wins:** the pose over a channel that keys the control, whether a clip's or
  a rule's, as a keyed quaternion that is not the joint drawn would give correctives for a pose not
  shown; the game's set value over both, as for every control. A quaternion whose joint the model
  lacks holds where it starts, the identity; a rig whose input's controls are named otherwise, or name
  no joint of the DNA's, is refused by `ControlRig::Read`, naming the control, as it would hold so
  whatever the pose ([what a loader checks](files-and-mods.md#what-a-loader-checks)).
- **Choices.** RigLogic scalar and in floats, so a result does not hang on the CPU; the same bits
  whatever order or thread characters evaluate in. Rotations asked as quaternions, so no Euler order
  is applied twice. Every raw control starts at 0, but the w of each solver's and twist's input
  quaternion at 1, which the pose then sets (above): the input is a joint's rotation from its
  neutral, as both of Betty's DNAs give their RBF poses' `default` as the identity (read 2026-12-03). The face board's GUI controls are
  not mapped: a clip keys raw controls, as Unreal's animation curves do.
- **Measured on Betty** (2026-12-03, a Debug build): the head has 263 raw controls (251 expressions
  and the 12 quaternion inputs of its one RBF solver, the neck's, of 38 poses), 545 correctives
  (PSD), 870 joints of which 840 are driven at the finest level, 782 shape channels, 82 animated
  maps and 8 levels; its rig is 4.2 MB, read in 70 ms. The body has 176 raw controls, all the
  quaternion inputs of 72 RBF solvers (215 poses), 8 twists and 8 swings, and 342 joints, 258 driven
  at the finest level, and no shapes or maps; its rig is 82 KB. `jawOpen` at 1 moves 668 of the
  head's joints, up to 6 cm (under the chin) and 25.6 degrees (the jaw line), and weighs `jaw_open`
  and two maps, `head_wm1_normal.head_wm1_jawOpen` and `head_cm1_color.head_wm1_jawOpen`. An
  evaluation takes 0.29 ms for the head and 0.02 ms for the body on one thread in Debug; Release's
  is below.
- **Measured in Release** (J81b, 2026-12-03, the 3900X, `control_rig_benchmark` over Betty's cooked
  rigs, four controls moving each frame): a head takes 0.28 ms a frame on one thread, the same as the
  Debug build's (RigLogic's cost is its arithmetic), and a body 0.022 ms. Thirty-two heads take 8.9 ms
  on one thread and 1.0 ms on the caller and its 11 workers, eight heads 0.51 ms, to the same bits;
  so the scene's update hands its rigs to the workers one at a time, not in chunks.

### The deform pass

One compute pass, early in the frame, writes each animated instance's posed vertices into a buffer of its own: a share of the frame's deformed vertices. It applies the shapes ([J52](kanban/00-epics/characters/p0-ep-j52-blend-shapes-in-four-steps.md)), then the joints, up to eight a vertex. Every pass reads those vertices, and the vertex shaders do not skin. [J42](kanban/03-done/geometry-and-ray-tracing/p6-ft-j42-ray-tracing-foundation.md) refits each instance's bottom-level structure from the same buffer, so ray tracing builds no skinning of its own. Each animated instance holds a copy of its vertices, so crowds stay out: dozens of characters, not hundreds. Both parts are built ([J51](kanban/03-done/characters/p2-ft-j51-the-deform-pass.md), [J52a](kanban/03-done/characters/p2-ft-j52a-blend-shapes.md)); how it works, and the shape its output takes for J40, J42 and J47, is in [rendering](rendering.md#the-deform-pass).

### Poses, cross-fades and layers

Built in [J53](kanban/03-done/characters/p2-ft-j53-poses-cross-fades-and-layers.md), in `animation/Pose.h` and `animation/Playback.h`.

- **A pose** (`Animation::Pose`) is each node's local translation, rotation and scale, with the model's shape weights, and for each value a cover: 1 where the pose's clips move it, 0 where the rest holds. Sampling a clip writes a pose (`Rig::SampleClip`); joint matrices, shape weights and wrinkle region weights are made from the final pose once (`Rig::MeshPoses`), so the region weights follow the blended shapes and their channels.
- **Blending** (`BlendPoses`) is a weighted sum, normalised. Each value is summed at its pose's weight times its cover, so a pose that does not move a value leaves it to the others. Rotations are summed after each is turned into the hemisphere of the rotation weighed heaviest there, then normalised. The poses are summed from the heaviest, an exact tie in weight going to the pose with the lower place in its list (a fade's: what it fades from first; a blend space's: its file's order), which is fixed. So the result is the same to the bit whatever order the poses are given in. It is close to slerp for rotations within about 90 degrees of each other, as a locomotion blend's are; rotations further apart blend poorly by any linear method, which nothing checks a blend space's samples for: its author keeps its clips' joints within it.
- **Cross-fades** take J20's row: a player's clip changed part-way fades from the pose the player is in, held as it was at the change, a fade part-way included, the new clip's weight rising evenly over `fadeTime` (0.2 s unless the change gives its own; 0 cuts). A player's first clip does not fade, so a scene opens on its clips' poses. A change to no clip fades its cover out, handing the values back to what is below.
- **Animation layers** (not a scene's [layer](glossary.md#layer); `AnimationLayersComponent`) are listed on the entity, each a player, a weight and the joints it moves, applied in order over the entity's `AnimationPlayerComponent` (`ApplyLayer`). A mask names joints and their children (`Rig::JointMask`); no names is every joint. A layer moves only what its clip covers, so a face layer of weight tracks needs no mask: weight tracks and joint tracks do not meet. A layer's shapes, by name, mask its shapes likewise (`AnimationLayer::shapes`, `Rig::ShapeMask`, J52d). `ShapeWeightsComponent`'s names override the layers' result.
- **What each layer plays** is picked by the game's code or by a control file, by its rules or, since [J155](#tag-based-control), its machines. No graph of blends is built.

### Sync markers and clip speed

The markers and the velocity as built in [J54](kanban/03-done/characters/p2-ft-j54-clip-events-sync-markers-and-speed.md); a blend's sync, rate and events as built in [J55](kanban/03-done/characters/p2-ft-j55-blend-spaces.md), in `Animation::PosePlayer` (`animation/Playback.h`).

- **Markers** are clip events of a kind the engine knows: `foot.left` and `foot.right` (`Animation::kLeftFootEvent`). Blender's exporter writes no marker, so the cook finds them (`Animation::FindStride`): it samples each clip 120 times a second as a cycle, its end its start, and follows the foot joints its settings name (`feet: {left, right}`, Blender's `foot.L` and `foot.R` by default). A foot is planted while it is within a tenth of its rise above its lowest, and lands as it is first planted; a foot that rises less than 2 cm does not step. The cook writes the landings as the clip's events in the cooked GLB's extras, beside those authored in Blender ([clip events](animation.md#clip-events)); a clip whose own events name a foot's marker keeps them, and is given none found for that foot.
- **Velocity.** The cook measures each such clip's ground velocity on the model's axes: the planted feet's travel back over the middle half of each contact, where neither landing nor lifting moves it, plus how far each foot ends from where it began, over the clip's length, so a clip played in place and one that moves its root give the same; walking forward and strafing are different vectors at one speed. It writes it beside the markers, read as `Animation::Clip::velocity`; an action's own `velocity` custom property stands over it.
- **In step.** A blend space's clips are a sync group (`Animation::SyncGroup`). Its phase, the player's `phase`, is counted in segments, from one marker to the next round the lap, the first sample with markers giving their names and order; each clip plays its own segment between the same markers (`SyncTime`), so their contacts meet whatever their lengths, a walk of a second and a run of two thirds. A clip with the same markers in another rotation (its lap starting on the other foot) is turned to match; one with none (an idle), with others, or with two at one moment (a landing on both feet), follows in normalised time. A clip of one key, an idle of no length, is its pose held, with no travel and no events.
- **Rate.** The phase moves at the rate that matches the blend's travel to the velocity asked: each weighed clip's cooked velocity times its current segment's length, the retiming sync gives it, summed by weight, is the blend's travel a segment, and the phase moves by the velocity's speed over that length for a space with a speed axis, or by the velocity's projection on it (their dot product over its squared length) for one of the velocity's parts, so a diagonal blend of forward and strafe moving diagonally plays at rate one. A frame that crosses a marker plays its time up to it at one segment's rate and the rest at the next's, so the gait's timing is the same at any frame rate. Below 5 cm/s of travel (an idle alone, or with a sliver of walk) the heaviest clip plays as authored, and a held pose leading holds the phase; travel is counted from the timed clips first, so a lighter walk moves the phase under a heavier one-key idle. Animation never moves the body.
- **Events from blends.** A blend's events are its heaviest clip's alone (the first of a tie), delivered as the group's phase crosses them, by `AdvanceClip`'s rules for a looping clip from where the phase was to where it is, so blended clips give one footstep a contact, not one a clip. The phase is what has been delivered up to, so when the lead passes to another clip mid-segment, the new leader delivers only the events after it: none is repeated and none is lost. A clip that does not lead, at any weight, delivers nothing; a cross-fade's outgoing pose, held, delivers nothing; a layer playing a clip delivers its own clip's events as before.

### Blend spaces

As built in [J55](kanban/03-done/characters/p2-ft-j55-blend-spaces.md), in `animation/BlendSpace.h` and `animation/Playback.h`; how one is played is in [sync markers and clip speed](#sync-markers-and-clip-speed), and why it takes this shape in [decisions](decisions.md#animation-and-cinematics).

- **A file**, `animations/<name>.blendspace.yaml` (`Animation::BlendSpace`, its format in `animation/BlendSpace.h`), read through the resource manager and reloaded as a control file is. It names one or two axes, each the locomotion velocity's `speed` or one of its parts, `x`, `y` and `z`, on the model's axes (forward +Z, as glTF faces), and samples, each a clip, by name on whatever rig plays it, at a point. Clips are placed at their own velocities, as the cook finds them, so the blend moves at the velocity asked.
- **Played** by a player in place of its clip (`AnimationPlayerComponent::blendSpace`): the entity's own, a game's layer, or a control file's rule's (`blend`), each a change of it cross-fading as a clip's does. Its velocity is the entity's `Animation::LocomotionComponent`, presentation's, which the game sets each frame from the controller's locomotion velocity ([the character controller](#the-character-controller)) turned into the model's axes; the console's `locomotion <entity> <x> <y> <z> | off` sets it. The scene update loads each blend space named before the rigs are posed on the worker pool.
- **1D** blends the two samples either side of the point, linearly, and the nearer end's alone past them. **2D** triangulates the samples by Delaunay at load (every triangle whose circle holds no other sample; where samples share a circle, as a grid's squares do, the candidates are taken in the order of their corners and each kept unless it overlaps one kept before), so the result never changes, and blends the triangle's three by barycentric weights. A point outside the samples' hull is moved to the nearest point on it.
- **Refused**, naming the file: no axes or more than two, an axis that is none of the four or named twice, fewer samples than the axes and one or more than 32, a sample of no clip or not at a finite number for each axis, two samples at one point, and two axes' samples on one line.

### Lip sync

Built in [J52c](kanban/03-done/characters/p0-ft-j52c-lip-sync-replayed-with-the-voice.md) on 2026-12-24. The
clip is made in Unreal first, in Blender second, and the engine makes none (decided that day). The Unreal script has
not been run in Unreal yet: [the check on a real performance](kanban/01-to-do/characters/p4-ft-j125-lip-sync-checked-on-a-line-from-unreal.md) waits on one.

- **A line** is an `Audio::SoundComponent` on the voice bus with `loop` false, which a game puts on the speaker and
  audio takes away as the sound ends ([sounds on entities](audio.md#sounds-on-entities)); the console's
  `say <entity> <sound>` puts one on. While it plays the entity has an `Animation::SpeechComponent`: the line's name,
  which is its sound file's without folder or extension, and how much of it the mixer has played.
- **Its clip** is the clip of that name among the model's own: `voice/hail.wav` is shown by `hail`. So two recordings
  of one line, for two languages, need two names (`hail-fr`). A line with no clip plays its voice with the face at
  rest, which is no error.
- **Played** by the control file's voice rule, on a layer masked to the mouth. The layer is held at the voice's time and
  not advanced, so a line that starts late or stalls keeps the mouth with it, and the clip's events do not fire. The
  rule's `fade` eases the mouth in and out.

  ```yaml
  layers:
    - name: speech
      # A MetaHuman's controls; for a face with ARKit's shapes, [jaw*, mouth*, tongueOut, cheekPuff].
      shapes: [ctrl.CTRL_expressions.jaw*, ctrl.CTRL_expressions.mouth*, ctrl.CTRL_expressions.tongue*,
               ctrl.CTRL_expressions.teeth*, ctrl.CTRL_expressions.neckSwallow*]
  rules:
    - {layer: speech, voice: true, fade: 0.1}
  ```

- **What a clip costs.** A key of a glTF weights channel holds a weight for every shape of its mesh, about a thousand on
  a MetaHuman's head: 4 KB a key in the GLB, and by estimate, not measured, some 600 KB of memory a second of speech at
  30 keys a second. A new clip also cooks the whole MetaHuman again. That suits a handful of lines; a game with many
  needs a file a line.

#### A line from Unreal

The menu names below are those in Unreal 5.8's source, not tried in its editor.

1. **Import the audio** as a Sound Wave. Name it, and the clip below, as the game's sound file.
2. **Make the performance.** In the Content Browser, right-click the Sound Wave and choose MetaHuman Performance, then
   Process And Export to Anim Sequences, which gives an Animation Sequence at once. To correct the face first, choose
   Create Performances And Process, open the Performance, and in its editor's MetaHuman Animator menu choose Export Level
   Sequence; correct the face's Control Rig there, then right-click its track and choose Bake Animation Sequence. The
   sequence must start where the audio does, as the clip's times are the voice's.
3. **Export the clip** in Unreal's Output Log, set to Cmd:

   ```text
   py "<checkout>/source/tools/unreal/export-face-clip.py" /Game/<path>/<sequence> <source>/<name>.clips/<line>.yaml
   ```

   It writes the controls that leave rest, by their DNA names, without the keys a straight line between the others gives
   to within a thousandth of a control's range. It takes only the face's controls: the head's turn is not among them.
4. **Cook.** Every file in `<name>.clips`, beside `<name>.metahuman.yaml`, is among the MetaHuman's clips at the next
   cook ([a MetaHuman from its DNA](#a-metahuman-from-its-dna)); nothing in her source is edited. Put the sound file in the
   game's content, under the clip's name.

**In Blender second**, and for a face that is not a MetaHuman: an action of the line's name on the face, its ARKit shapes
or its `ctrl.<control>` channels keyed by hand or baked from a tool the artist runs ([authoring in
Blender](#authoring-in-blender)), exported with the model. A MetaHuman whose `model` is one edited in Blender takes its
clips from that file alone, so clip files beside it are refused.

### Skin, eyes and hair

What Unreal does for each, and what ours lacks beside it, is in
[MetaHumans: what our shaders must match](metahuman-shading.md).

- **Skin** is pre-integrated (Penner and Borshukov, *GPU Pro 2*, 2011). A lookup texture of scattering by light angle and curvature is made once, and the forward shader reads it, so no pass or buffer is added. Thin ears in backlight were its known weakness, answered by light through thin skin, from a thickness the cook bakes ([J105](#j105-transmission-through-thin-skin)). As built (J58a): `mesh`'s `skin` variant, its curvature from screen-space derivatives of the deformed surface rather than cooked per vertex ([decided](decisions.md#rendering)), so a face's material takes it with the wrinkles ([skin](rendering.md#skin)).
- **Eyes** are `mesh`'s `eye` variant, built to MetaHuman's eyeball (J58b): the iris read through the cornea by parallax, its limbal ring, the sclera's skin and the wet specular; the eye occlusion and the tear line over it are glTF `BLEND` materials, drawn blended ([eyes](rendering.md#eyes)).
- **Hair** is alpha-tested cards; strands stay out. These are the engine's first alpha-tested materials:
  - an alpha-tested variant of the prepass, the opaque pass and the cascades;
  - a cut at the cutoff, which temporal AA smooths, with no dither ([J59d](#j59d-the-dither));
  - for ray queries, hair's geometry is not flagged opaque, and the query loop [tests each candidate's alpha](rendering.md#rays-through-cut-outs).
- **Off the meshlet path.** Hair and every other skinned draw stay on the indexed path, as [J40](kanban/03-done/geometry-and-ray-tracing/p2-ft-j40-gpu-culling-and-mesh-shader-drawing.md) has it.

### The character controller

`Physics` gains a character controller over Jolt's `CharacterVirtual`, neutral of genre:

- a capsule moved by a wanted velocity;
- steps and a steepest slope;
- the ground under it and its state;
- standing on a moving body, such as a ship's deck or a turning platform, carried by the ground's velocity, which Jolt reports at the contact (`GetGroundVelocity`); a [local frame](glossary.md#local-frame) translates and does not rotate, so rotation comes from the body.
- a **locomotion velocity**: its velocity minus the ground's, in the character's frame, published in the snapshot. A passenger standing still on a turning deck has none, though it moves through the frame, so the blend space plays its idle.

Its state is saved and replayed with the simulation's. The game decides what makes it move; the blend space reads its locomotion velocity and ground state. As built ([J56](kanban/03-done/characters/p2-ft-j56-the-character-controller.md)), the locomotion velocity is how it moved over the ground rather than what it was asked, so a character walking into a wall plays its idle too; the controller's design is in [physics](physics.md#characters).

### Two-bone IK and look-at

Built in J60; how it works and is used is in [feet, hands and gaze](animation.md#feet-hands-and-gaze) and [characters in physics](physics.md#characters). The design:

- two-bone IK on chosen chains, for feet on steps and slopes and hands on controls. The capsule's one supporting contact cannot say where each foot lands, and presentation reads only the snapshot. So the controller sweeps a grid of cells down around the capsule each step, in the character's frame: each cell's footprint is a box swept down with `CastShape`, which finds the highest surface anywhere under the cell, however narrow, where a ray could fall between. Each cell's height and normal go into the snapshot. The grid's size (about a stride each way) and spacing come from the character's definition. Presentation places each animated foot, wherever the pose puts it, so strides stay free, at the highest of the cells its sole overlaps. A foot therefore never ends inside a surface, a strip narrower than a cell included. The error is one-sided: a foot may stand above the ground by at most the rise within one cell, which the spacing bounds. The grid is fixed in size, so it costs the same every step, replicates like the rest of the snapshot, and needs no command;
- a look-at on chosen joints (eyes, head, neck), with angle limits and a blend weight.

Both run after the layers, as presentation. Decided as it was built:

- **The chains and the look are the control file's, the targets the game's.** A control file already says how one model is animated, so its limbs' names, limits and fades are there, and a component holds what changes each frame.
- **Between the layers and the control rigs.** A MetaHuman's correctives then follow the limbs and the neck as they are turned, and her eyes turn by her rig's look controls, her lids with them. A game's own weight for a control still wins.
- **The look over the pose, the eyes in its place.** The head's turn is added to what a clip has it do, so a nod in a line is kept, and the eyes make up the difference.
- **The body moves with the lower foot.** Two legs of fixed length cannot reach two steps otherwise; the upper leg bends.
- **A foot's height is eased in the world, not the model's space,** since the controller lifts the model a step at once.
- **The grid is presentation's, though physics finds it:** shown in snapshots, neither saved nor hashed, so no pinned hash moved.
- **ozz-animation's solvers were not needed:** the triangle of two bones is solved in closed form.

### Correctives driven by the pose

Built in [J78](kanban/03-done/characters/p6-ft-j78-correctives-driven-by-the-pose.md), for characters that are
not MetaHumans, whose correctives are their DNA's ([RigLogic in the engine](#riglogic-in-the-engine)); the
solver is `Geometry::PoseSolver` (`geometry/PoseDriver.h`). Skinning alone folds an elbow in; a corrective
shape mends it, and a pose driver weighs that shape by how the joint is turned, so a pose the engine makes (a
cross-fade, a layer, a blend space, IK) has it as a clip's would.

- **The data** is the mesh's extras' `poseDrivers`, written in Blender ([authoring](#authoring-in-blender)) and
  carried through the cook as they are:

  ```json
  "poseDrivers": [
    {"joint": "forearm.L", "measure": "swing", "poses": [
      {"rotation": [0, 0, 0, 1], "shapes": {}},
      {"rotation": [0.7071, 0, 0, 0.7071], "shapes": {"elbow-point.L": 1, "biceps.L": 0.8}}]}]
  ```

  Each driver names one joint and from 2 to 32 poses of it, each its rotation from its rest, in its rest's
  axes, and the weights of the shapes it wants there; a shape one pose names and another does not is 0 at the
  other. The rest is a pose like any other, and is authored: with none, the nearest pose's shapes show at rest. A
  shape may be a wrinkle region's channel (`wrinkle.<region>`), so a bend can crease.
- **The distance** between two rotations is an angle, by the driver's `measure`. `swing`, which it is where none
  is given, is the angle between where the two point the bone (its +Y, as Blender lays one), whatever its
  roll, so a forearm's roll does not undo its elbow. `twist` is the difference of their rolls about the bone,
  whatever its swing. The whole angle between two quaternions is neither, so no driver has it.
- **The kernel** is the exponential of that angle over a quarter turn. It is positive definite on a sphere, where
  a Gaussian of the angle need not be, so distinct poses always solve, with no radius to choose. Each pose has
  a function that is 1 at it and 0 at the others; the functions' undershoot is cut off and they are divided by
  their sum. So the weights are exactly a pose's at that pose, to a float's rounding, and between poses a mix of
  theirs that never passes them: along a hinge, of the two either side alone, within 1% of a straight line for poses 65
  degrees apart. The rate changes as a pose is passed, as a line's does at a key.
- **Outside the poses** the nearest is held: an elbow bent past its last pose keeps that pose's shapes, until
  the way round to another is shorter.
- **Solved as the file is read** (`GltfFile::Parse`), so the cook refuses what a load would, and nothing solved is
  stored that a loader would have to check: 32 poses are a 32 by 32 matrix. Refused, naming the file, the mesh, and
  the joint: two poses within a degree of each other by the measure, which is the only way the solve is
  singular; a joint no node or more than one is named; a shape the mesh lacks, a control rig's control
  (`ctrl.`), a shape two drivers drive or one pose names twice; a driver of no shape; and a form other
  than the one above, a rotation not of length 1 included.
- **The order.** `Rig::MeshPoses` weighs them, from the pose as the layers, the control's shapes, the targets (IK and
  look) and any control rigs leave it, and before the wrinkle regions are summed and the weights handed to the
  deform pass.
- **A clip that keys a driven shape keeps it.** What the driver gives takes the rest's place, not the clip's: by as
  much as a pose's clips cover the shape ([poses](#poses-cross-fades-and-layers)) the weight is theirs, so a clip
  that fades out hands the shape to the driver evenly. A control file's shape does the same, and the game's own weight
  (`ShapeWeightsComponent`) stands over both. glTF keys all of a mesh's shapes in one channel, so a clip that
  animates any shape of a mesh keeps every corrective of that mesh.
- **Levels of detail.** Drivers are a mesh's, so an authored level has its own, for the shapes it has, and one
  without them pays nothing; a mesh with shapes has no automatic levels ([blend shapes](#blend-shapes)). Every
  level is weighed each frame, as every level is posed.
- **Presentation, as all animation is.** The simulation reads none of it. Each rig is weighed on one worker, from
  its own pose alone, so the weights are the same to the bit on the pool as off it; across machines they are as near as
  `exp` and `atan2` are.

The `elbow` reference view shows it: one elbow bent by a cross-fade with its correctives, the same without, and
one bent by IK. Not built: a driver of several joints together, and an add-on that reads the poses off a rig in Blender.

### Clothes

A garment is a mesh part of which hangs free: a coat's skirt, a cape. The skin holds the rest. It is simulated for the picture
alone, by a solver of our own ([J204](kanban/00-epics/characters/p0-ep-j204-cloth-on-characters.md)): nothing of it is in
the world, a save or a hash. How one is made and brought in is [the artists' guide](clothes.md).

**In the file** it is a skinned mesh of a model with its wearer, marked and painted in Blender (`addons/jettison_clothes.py`), and
the cook carries all of it:

| What | Where | Meaning |
| --- | --- | --- |
| The mark | The mesh's extras: `{"garment": {"cloth": "wool", "reach": 0.6}}` | Its cloth, by name, and how far its loosest vertex may go from where the skin has it, in metres |
| How free each vertex is | The attribute `_FREE` | 0, held by the bones, to 1, free to the whole reach. In Blender it is the vertex group `Loose`, for Weight Paint |
| The flat pattern | The attribute `_PATTERN`, if it has one | Where each corner was on the cloth as it was cut, in metres: every length at rest is from there. With none, they are the mesh's as drawn |
| The body in its way | Empties named `capsule-<name>` under the bones | A rod each, along its own long axis (Blender's Z): its scale is half its size across (X), deep (Z in glTF, Blender's Y) and, whole, along |
| What a rod is like | The empty's extras: `{"rod": {"round": 0.1, "taper": -0.2, "over": true}}`, each if it has one | How round it is, from 1, a limb, to 0, a box; how much wider its far end is than its middle, and its near end narrower; and whether it goes over the garment, as a hand beside a coat does |

Vertices at one place are one, so a seam the exporter splits stays sewn. What cannot be simulated is refused with its place as
Blender's cursor gives it: nothing free, a piece that nothing holds, a vertex with no weights, a pattern not in metres. So are the
`layer` of an outfit, which is [not built yet](kanban/01-to-do/characters/p8-ft-j218-clothes-what-was-left-for-later.md), and any other key.

**A finished mesh follows a coarse one.** Its extras are `{"garment": {"follows": "Coat-cloth"}}`, the name of the mesh that is simulated for it, which is then not
drawn; both are on one skin. Each vertex is bound, as the model is read, to the nearest place on the cloth at rest (`Geometry::GarmentSurface`): the joints of
that triangle's three corners, in their shares, and so it turns with the cloth and keeps its distance from it. One nearest to what is held keeps its own weights.

**The cook looks a garment over** (`Cook::CheckGarments`), as the add-on does before it exports, for what the reader does not refuse. It refuses a size no
garment has, a finished mesh more than 20 cm from the one it follows, and cloth that starts more than 7 cm inside a rod. It warns of a seam left
open, cloth a little inside a rod, a body with no rods, and one that stands out past them on a part the garment is worn on. Each says where, and what to do. The skin a
garment covers is left out by the exporter, so neither the cook nor the engine knows of it.

**A cloth** is a file of a few plain numbers, `cloths/<name>.cloth.yaml` (`Animation::Cloth` says what each is), read again as it is
saved, so it is tuned on someone who is walking. The engine has wool, silk, leather and canvas in its own assets, and a game's
file of the same name is taken in place of one.

**A step** (`Animation::StepGarments`) runs once each wearer is placed, a wearer to a task on the workers, from the garment's last
places to the frame's pose. It is position based, in steps of 1/240 s of one pass each: gravity and the air; the lengths of its edges,
its squares' diagonals and its folds; no further from what holds it than along the cloth; no further from where the skin
has it than it is free to go; and out of the body, whose rods move with it from step to step, so a fast leg pushes the cloth
and does not pass it.

**Two levels, by how large the wearer is** (the frame system `scene.clothes`, `Scene::SceneUpdateSystem::UpdateGarments`). Whoever stands to a tenth of the view's height, 27 m off at 40 degrees, has the cloth stepped; under 0.08 it is as the skin has it, at the
cost of skinning alone. It comes from the one to the other over half a second, vertex by vertex, or at once where the picture [cuts](rendering-effects.md#what-a-cut-is). Size goes by distance and not by whether they are in view, as shadows and mirrors show those who are not. **A cut finds clothes hung:** one of those
who are small is stepped each frame, in turn, and it is run once the camera is placed, so the first frame of a shot is right. All of it is off, and everyone's as the skin has it, by the player's setting [`render.clothes`](app-shell.md#display-settings), as the console's `setting render.clothes false`.

**The body is kept out all over the cloth, not at its vertices alone.** A rod (`Animation::Rod`) is a limb, narrower at one end, or a box, or between the two, so
one stands for a square thigh or a chest as well as a round shin. Of each triangle near one the deepest place is found, and the three corners are pushed out by
their shares of it. **An arm goes over a coat:** its rods and the hand's push the skirt from outside. A sharp turn swings the skirt over a hand all the same, and a coat may be cut
around one. Cloth found on the arm's far side is drawn in through it, and the arm goes on pushing what is not: let through cloth that stayed over it, as it was at first, it was swallowed whole by a coat in a wind. Clips for someone
in a long coat hold the hands off the hips, or there is no room there for the cloth: the test content's do, by 8 degrees.

How much of the body is outside the coat, on the test scene's walk, run, sharp turn, stop and seat (2026-12-31): square centimetres, the mean over that part, and the deepest place in cm. The coat is
the fine one brought in from an FBX, on the figure of boxes, but for Blender's.

| | Thigh, running | Thigh, seated | Shin, seated | Hand in the skirt, running | And after the turn |
| --- | --- | --- | --- | --- | --- |
| Vertices alone, round rods, no hands | 14, 3.1 | 105, 8.3 | 81, 9.6 | 250, 4.9 | 170, 4.8 |
| And the triangles | 0.3 | 0.3 | 0.5, 3.7 | the same | the same |
| And rods of the body's shape, 4 mm clear of it | 0 | 0, 0.2 | 0, 0.9 | 249, 4.9 | 167, 4.8 |
| And the arms held out 8 degrees | 0 | 0, 0.2 | 0 | 0 | 29, 4.8 |
| And rods for the hands and forearms | 0 | 0, 0.2 | 0 | 0 | 6, 2.1 |
| The same on a body as round as a person's | 0 | 0 | 0, 0.1 | 0 | 0.4, 1.9 |
| Blender's denim on the coarse coat, without the arms | 0 | 0 | 0 | 175 to 235 | |

In the sharp turn a hand is up to 3.8 cm in for a few frames. At 30 frames a second it does as well. It takes 1.3 ms a frame of one core of the 3900X for 949 free vertices, 0.75
before (both rough: other work was running).

**What it costs** (2027-01-01, commit 1c86abdb, Release, Ryzen 9 3900X, NVIDIA 620.85.02, the other lanes frozen), for the test content's coat (540 free vertices), walking, at 60 frames a second, the middle of three runs:

| | One, close up | Twenty, on the worker pool |
| --- | --- | --- |
| CPU time a frame, all cores together | 0.83 ms | 17.8 ms |
| The damping's share of the step (`Step::Settle`) | 7% | 8% |
| The frame's wall time, clothes on less off (`render.clothes`, 640 x 360 on a 5070 Ti) | 0.80 ms | 1.58 ms |
| The pass `deform` on a 5060 Ti at 1440p, the same with clothes on and off | 0.003 ms | 0.018 ms |

**One garment close up** is accepted at 0.83 ms (the user's, 2027-01-01), over the first mark of 0.5, a best guess. A scene with no garment pays nothing: no sample falls in `UpdateGarments`. The CPU time is the task clock sampled by `perf` at 4 kHz under it, the frames 150 to 450 of `render_test --benchmark`, in
the scene `coat.yaml` with its wearer walking by its clip, and in the same with twenty wearers in rows.

**A garment's levels of detail are judged bent.** Laid out at rest a coat is nearly flat, so a sixteenth of its triangles passed for the whole at arm's length, and a knee's corner came through
those. The cook now makes a garment's levels of triangles much of a size, and counts each as far off as its longest side is from a bend of 6 cm. Rays are traced against the finest.

**A fold is held by how far its edge is out of line** with the corners across it (`Geometry::GarmentFold`), as Bergou et al. have it ("A quadratic bending model for inextensible surfaces", 2006).
The length from corner to corner, which held it until 2026-12-31, hardly changes while a fold is shallow, so a sharp turn left the skirt crumpled at every vertex, in dark smudges. Those were no shadow, nor cloth
through cloth: they stayed with the rays and the occlusion off, and were the sun's own shading of true dents. On the test content's coat of before that, half the cloth's edges turn less than:

| | Walking | In the turn | Half a second after it |
| --- | --- | --- | --- |
| By the lengths across a fold | 4.2 degrees | 12.6 | 7.9 |
| By its edge | 2.0 | 7.3 | 3.2 |
| Blender's denim | 2.8 | 6.6 | 4.1 |

**A swing dies by the cloth's own `damping`**: every two linked vertices go on more nearly alike, by what one does and the other does not, so
falling and being carried cost it nothing. Without it nothing but the air took a swing's energy, and a wool coat flapped as in a stiff wind. The numbers are set
by the same coat, body and motion in Blender's own cloth (2026-12-31), at the hem, whose mean speed is told from the wearer:

| | Walking at 1.2 m/s | Running at 3.5 m/s | Under 0.2 m/s after the stop in |
| --- | --- | --- | --- |
| Wool with no damping | 0.86 m/s, 10 cm from the skin's place | 1.42, 12 cm | 1.15 s |
| Wool | 0.44, 6 cm | 1.12, 9 cm | 0.68 s |
| Blender's denim, the nearest it has to wool | 0.46, 6 cm | 1.03, 9 cm | 0.73 s |
| Its leather | 0.36, 6 cm | 0.81, 8 cm | 0.62 s |

Those are from before folds were held by their edges, and before the air's hold below.

**The air holds each triangle by the way it faces,** and lets it slip edge on (`Step::HoldAir`, by the cloth's `air`). It is what stops the whole skirt's swing, which damping between neighbours does not. The air about
someone goes along with them, within a coat and behind it, so it is taken to move at 0.8 of the wearer's speed: held by air that stood still, a coat that stops as soon trailed 10 cm on a run, as in a wind.
It costs 0.1 to 0.2 ms a frame for the fine coat, measured beside other work.

**The wind is the scene's [fields](rendering-effects.md#fields),** asked at each vertex once a frame (`Scene::AirAt`), by the same source and the same clock as the particles, so dust and a coat go one way. To stand in a wind is to run as
fast through still air. Past 4 m/s, a run's, what a square metre meets of the air holds the cloth too, by the air's weight: so a wind's push goes by the square of its speed, and by how light the cloth is. A coat that no field reaches costs
nothing more; the fine one took some 0.4 ms a frame more in a wind, measured beside other work. Someone in a [room](audio.md#rooms), a box of the scene's or of a model's own, is carried by it and
its air with them, so in a ship's cabin or a train the clothes feel only how they move about in it. One who rides in the open has the wind of it. The breeze that sways [plants](rendering.md#plants) is the same in every scene, indoors too, and is not put on clothes.

How far the hem is blown on someone who stands with his side to a steady wind, the mean and what a tenth of it passes, in cm:

| | 4 m/s | 8 m/s | 12 m/s |
| --- | --- | --- | --- |
| Wool | 5, 10 | 12, 24 | 17, 31 |
| Canvas | 5, 9 | 15, 27 | 17, 29 |
| Leather | 4, 7 | 10, 22 | 15, 27 |
| Silk | 4, 9 | 15, 29 | 20, 36 |

With the wind in his face silk goes 33 cm at 8 m/s, wool 10, canvas 8 and leather 5. Blender's wind is no measure of how fast: its cloth weighs a kilogram a vertex. Given the push of a real wind for the real weight, it blew every
cloth but leather level at 4 m/s, as nothing there stands in the body's lee; the order of the four is the same.

**The four cloths are set by Blender's** on the fine coat and the round body (2026-12-31). Its silk and leather are its presets as they come. It has no wool or canvas: its denim stood for both, with a bending stiffness of 4 for
wool and 30 for canvas, where denim has 10. Each cell is ours, then Blender's. The edge's turn is the middle one of the skirt's, and the stop the middle one of eight, from a run at 3.5 m/s, at different points of the stride:

| | Edges turn: standing | Running | After a sharp turn | Seated | Folds round the skirt, standing | Hem under 1 cm from rest after a dead stop | Hem's speed, running | Trails, running |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| Wool | 1.8°, 3.4° | 3.7°, 5.8° | 6.0°, 5.8° | 4.6°, 6.3° | 2.3, 3.5 | 0.9 s | 0.62, 0.67 m/s | 5.4, 4.6 cm |
| Canvas | 1.7°, 1.8° | 3.5°, 4.3° | 5.0°, 4.9° | 4.3°, 5.6° | 1.2, 2.0 | 0.9 s | 0.67, 0.63 m/s | 5.0, 5.0 cm |
| Leather | 1.4°, 2.9° | 3.2°, 3.5° | 4.2°, 3.6° | 4.1°, 6.9° | 1.3, 1.7 | 1.2 s | 0.71, 0.54 m/s | 4.4, 3.9 cm |
| Silk | 2.4°, 4.2° | 4.5°, 6.7° | 7.0°, 7.2° | 5.3°, 8.8° | 4.7, 4.5 | 1.0 s | 0.64, 0.65 m/s | 5.6, 6.8 cm |

Wool at a `bendStiffness` of 0.4 folds more as Blender's does standing, but a sharp turn dents it: 0.55 is the softest that stays smooth. Silk is kept 5 mm off the body and not 2, as its sharp folds cut
the corner between vertices 4 cm apart: at 2 a shin showed 9 mm through it in a turn, and at 5, 5 mm and a quarter of the area.

A garment is first put on from the shape it was cut in, the body moved from there to its pose over 16 steps. Started where
the skin has it, a leg already through the cloth stays through it: 7 cm deep for as long as he ran. A wearer who goes from one frame to the
next at over 15 m/s, turns at over 20 radians a second or comes to another speed by over 5 m/s, as a [proxy](glossary.md#proxy)'s jumps are told, was put there: for that frame the garment goes along as it hangs and goes on as fast as it went. So it does
through a frame of over 0.1 s, the time past which is not stepped through, and a pause leaves it to the bit. Before that a snap turn put a leg 10 cm through a coat and pulled an edge to 25 times its length, a hop of 20 cm blew it out like a
gale, and a stall of 0.4 s at a run threw its hem half a metre.

**Set down elsewhere**, by a cut or a respawn, a wearer has the garment along as it hangs, and by the next frame it is known how they go there. As before, as a runner through a door does, and nothing was felt. Otherwise, by over 1 m/s (`kSetDownSpeed`), it is put on anew: a coat that
streamed behind them would swing on past one who stands. Carried at 8 m/s and set down to stand, a coat's hem was up to 67 cm from how it hangs, and off it for over a second; it is within 8 cm from the second frame. One far off, whose cloth waits its turn to be stepped, has it
taken along too, where a step of 1.5 m aside was felt as a run and swung it 27 cm in the shot that cut to them.

A clip that starts elsewhere needs nothing: no leg comes through, from any of the figure's to any other.

**Drawn** it is skinned like any mesh. Each simulated vertex is one more joint after the skin's own, and the mesh's free vertices
are bound to theirs alone, so the depth, the shadows, the rays and the motion vectors have it with no pass of its own. A draw of one
is bounded with its whole reach about it, and its sway wakes no [probe](rendering.md#probes-follow), which the wearer's bones do. A model
with no garment costs a flag read.

What it does not do yet:

- It lies on its wearer's body, and not on a seat, the ground or itself: a coat's tail goes into the chair.
- Gravity is the scene's downward axis, not a planet's.
- Where the thighs of someone seated meet the lap, a few edges are pulled to twice their length.
- A cabin that starts, stops or turns does not swing the clothes of those in it.
- Cloth as light as silk is blown over an arm by a wind of 8 m/s: up to 5.5 cm of forearm is in it, for wool 1.3 cm of a hand.
- A coat first put on in someone seated, or whose wearer sits from one frame to the next, is seen to fall into the chair, for 1 to 2 s. To settle it unseen would take 30 ms at steps that do not burst it.
- The level is the main camera's. A screen that shows another camera's view of someone far from it has their clothes as the skin does, whatever their size on it.
- A cut to someone who came into the scene, or sat down, a moment before finds the clothes still settling: the more are small in the view, the longer.

The bench is `scene/coat.yaml` of the test content, and `sequence coat` walks, runs, turns, stops and seats its wearer.

### Test content

Generated at build time, as the dense test meshes are, so nothing large is committed and nothing carries another's licence:

- a jointed figure with several mesh nodes;
- the figure's body at three authored levels, `body_lod0` to `body_lod2`, each a node, mesh and skin of its own with fewer vertices, joints (3, 2, 1) and shapes (2, 1, 0), and a clip that turns the joints and weighs the shapes (`models/characters/figure-levels.glb`, J77a);
- a face with ARKit's 52 shapes, most written sparse, and a clip of their weights (`models/characters/face.glb`, J52a); its five wrinkle regions, the forehead's channel keyed in Talk, and clips holding a brow raised and a squint (J52b), whose wrinkle maps and masks `scripts/make-sample-textures.py` paints (`textures/characters/face`); and `hail`, the lip sync of a hummed test line, `audio/voice/hail.wav` (`scripts/make-sample-sounds.py`, J52c);
- an eye built as MetaHuman's is, an eyeball with a cornea, set back behind lids that have an inner wall, and its two blended overlays (`models/characters/eye.glb`, J58b), its iris and the overlays' alpha painted by `scripts/make-sample-textures.py` (`textures/characters/eye`);
- hair-card strips.

One fixture is made by Blender itself, headless, and committed, small as it is: a walker's hips and feet in place (`models/walker.glb`, `scripts/make-test-models.py`), a one-second Walk (J54) and a Run of two thirds of a second (J55) whose foot contacts and speeds are known, the walk's events and the run's its actions' custom property, and an Idle and a Sit with no stride (J55). The same script makes a whole person of boxes, 1.7 m tall, with legs, arms, a neck, a head and eyes, playing the same clips (`models/person.glb`, J60); the ground sample's content holds a copy, which it writes too, as its walker. And an arm of three bones whose elbow's two correctives its mesh's pose driver weighs, with a clip straight and one bent 130 degrees (`models/elbow.glb`, J78). The same person in a long coat, marked and exported by the clothes add-on, is `scripts/make-coat.py`'s (`models/person-in-coat.glb`, J204a). Strafe clips are not made yet.

The art team's assets serve Manifest's acceptance scenes. A MetaHuman is never committed: J76's check draws one from outside the repository.

## Stages

Effort is for one developer at this repository's bar: tests, documents, a green gate and cross-review.

| ID | Stage | Needs | Effort |
| --- | --- | --- | --- |
| J51 | The deform pass and rigs with several meshes | J37 | 2 to 3 weeks |
| J52a | Blend shapes | J51 | 2 to 3 weeks |
| J52b | Wrinkle maps | J52a, J74's normal mapping | 1 to 2 weeks |
| J52c | Lip sync replayed with the voice (J57 folded in) | J52a, J53 | 1 week |
| J52d | Tag-based control | J53 | 2 weeks |
| J53 | Poses, cross-fades and layers | J51 | 1 to 2 weeks |
| J54 | Clip events from the cook, sync markers and clip velocity | J37, J53 | 1 to 2 weeks |
| J55 | Blend spaces | J54 | 2 to 3 weeks |
| J56 | The character controller | | 2 to 3 weeks |
| J58a | Skin | J37, J74's normal mapping | 1 week |
| J58b | The eye material and its blended overlays | J58a | 1 to 2 weeks |
| J59 | Hair cards and alpha-tested materials (J59a to J59d done) | J51 | 2 to 3 weeks |
| J60 | Two-bone IK and look-at (done) | J53, J56 | 2 weeks |
| J76 | A MetaHuman through the pipeline | J52a | 1 week |
| J77 | Authored levels of detail | J76 | 1 to 2 weeks |
| J78 | Correctives driven by the pose (done) | J53, J76 | 1 to 2 weeks |
| J79 | Texture streaming | J43 | 2 to 4 weeks |
| J80 | Screen-space subsurface, if skin asks | J58 | 2 to 3 weeks |
| J81 | RigLogic and DNA in the engine | J76, J52b | 3 to 4 weeks |
| J105 | Transmission through thin skin | J58a | 1 to 2 weeks |

About 4 to 6 months in all, and 3 to 4 more for J76 to J81, which start with J76. J56 stands apart, so it can be built at any time; J55's walking acceptance waits on it. [J42](kanban/03-done/geometry-and-ray-tracing/p6-ft-j42-ray-tracing-foundation.md) now needs J51.

```mermaid
flowchart LR
    J37 --> J51
    J51 --> J52a --> J52b
    J74a["J74a (normal mapping)"] --> J52b
    J74a --> J58a --> J58b
    J52a --> J52c
    J53 --> J52c
    J53 --> J52d
    J52d -. "voice rule" .-> J52c
    J51 --> J53 --> J54 --> J55
    J37 --> J54
    J51 --> J59
    J56 -. "walking acceptance" .-> J55
    J53 --> J60
    J56 --> J60
    J51 --> J42["J42 (dense track)"]
    J52a --> J76
    J76 --> J77
    J53 --> J78
    J76 --> J78
    J43["J43 (dense track)"] --> J79
    J58 --> J80
    J58 --> J105
    J76 --> J81
    J52b --> J81
```

### J51. The deform pass and rigs with several meshes

Done on 2026-11-29 ([history](kanban/03-done/characters/p2-ft-j51-the-deform-pass.md)); the pass is in [rendering](rendering.md#the-deform-pass). The last criterion, under the geometry budget, moved to [J43](dense-geometry-and-ray-tracing.md#j43-streaming), which delivers the budget.

- **Delivers.**
  - The compute pass that skins each animated instance into its own vertex buffer, with every pass reading it; the vertex shaders' skinning removed.
  - Several mesh nodes per model in the rig and the renderer.
  - Its memory in `GetFrameStats`, as part of the geometry budget's fixed share, with the budget's two steps for animated instances: deform a coarser level, then draw at rest. Since J43c it is the budget's deformed share, and since J43d it takes the two steps ([rendering](rendering.md#the-geometry-budget)).
- **Exit criterion.**
  - The skinned reference views unchanged, to the reference fuzz.
  - A generated figure of several meshes, skinned, in a new view.
  - Synchronisation validation clean in the smoke test.
  - The pass's time for ten figures recorded on the 5060 Ti.
  - Once the budget exists ([J43](kanban/00-epics/geometry-and-ray-tracing/p6-ep-j43-geometry-streaming.md)), many instances of one figure under a small budget deform coarser levels, then the farthest draw at rest, each step logged, and the total stays within the budget: met in [J43d](kanban/03-done/geometry-and-ray-tracing/p2-ft-j43d-the-overflow-order.md).

### J52. Blend shapes

Four steps, planned on 2026-12-01 around what Blender authors and the engine replays.

#### J52a. Blend shapes

Done on 2026-12-01 ([history](kanban/03-done/characters/p2-ft-j52a-blend-shapes.md)).

- **Delivers.**
  - Targets read, sparse included, with their names.
  - The cook's remapping, levels of detail, quantisation and tangent deltas.
  - The by-vertex delta buffer and the morph in the deform pass, with tangents.
  - Weight tracks.
  - `ShapeWeightsComponent` by name, with a console line to set one.
  - Morph-only bounds.
- **Exit criterion.**
  - The `geometry` suite round-trips targets through the cook, with weights applied on the CPU matching the source's within quantisation.
  - The animation suite samples a weights clip.
  - Reference views of the generated face at rest, with `jawOpen` at 1, and mid-clip.
  - A generated stress model, with many shapes over one mesh, read and drawn.

#### J52b. Wrinkle maps

Done on 2026-12-01 ([history](kanban/03-done/characters/p2-ft-j52b-wrinkle-maps.md)).

- **Delivers.** The design in [wrinkle maps](#wrinkle-maps): the regions and their drivers read from the mesh's extras, `wrinkle.<region>` tracks kept as region tracks, the region weights by instance each frame, and the `WRINKLES` variant, of `mesh` until J58's skin program takes it, meeting the shader requirements listed there.
- **Exit criterion.**
  - The animation suite computes region weights from shape weights, a region's track and a set value, clamped, the same in any order.
  - Reference views of the generated face with a brow raised and a squint, wrinkles on and off, and the debug view of the weights.
  - Two faces with one material, posed differently, are one batch.

#### J52c. Lip sync replayed with the voice

J57 folded in (2026-12-01): nothing is cooked from audio.

Done on 2026-12-24 ([history](kanban/03-done/characters/p0-ft-j52c-lip-sync-replayed-with-the-voice.md)); the design as
built is in [lip sync](#lip-sync).

- **Delivers.** An Unreal script that exports a baked sequence's face controls as a clip; a dialogue line's lip-sync clip, from Unreal or Blender, found by its audio's name; played on the speech layer, masked to the mouth's shapes, its time following the voice's play position.
- **Exit criterion**, met:
  - A test line's clip stays within a frame of its voice through a late start and a stall.
  - A reference view of the face mid-line.
  - A line with no clip plays its voice with the face at rest, with no error.

#### J52d. Tag-based control

Done on 2026-12-01 ([history](kanban/03-done/characters/p2-ft-j52d-tag-based-control.md)), but for the tags scripts and voices set, which
are open ([roadmap](kanban/00-epics/characters/p0-ep-j52-blend-shapes-in-four-steps.md)); the ground sample's walker sits by its tag since J55.

- **Delivers.** The design in [tag-based control](#tag-based-control): a tags component with hierarchical queries; tags set by code, scripts, sequence tracks, clip events and voices; the control file, its rules, layers and fades, hot-reloaded.
- **Exit criterion.**
  - The animation suite picks the same rule for a tag set every run, ties by order, matches a parent tag, and cross-fades when the winner changes.
  - A sequence's tag track turns a face from neutral to angry and back in a reference sequence.
  - The ground sample's walker sits when tagged `body.seated`, its face blinking on its own layer: it sits since [J55](kanban/03-done/characters/p2-ft-j55-blend-spaces.md); it has no face to blink.

### J53. Poses, cross-fades and layers

Done on 2026-12-01 ([history](kanban/03-done/characters/p2-ft-j53-poses-cross-fades-and-layers.md)).

- **Delivers.**
  - Local poses and their blend.
  - Cross-fades on a changed clip (J20's row).
  - Layers with joint masks.
  - Joint matrices made once from the final pose.
- **Exit criterion.**
  - The animation suite proves the blend gives the same result for every order of its poses, ties included, and is normalised.
  - A cross-fade starts from the current pose, a fade part-way through another included.
  - A masked layer leaves the other joints as the layer below has them.
  - The existing clip reference views unchanged.

### J54. Clip events from the cook, sync markers and clip speed

Done on 2026-12-01 ([history](kanban/03-done/characters/p2-ft-j54-clip-events-sync-markers-and-speed.md)); event delivery from blends moved to J55.

- **Delivers.**
  - Events authored in Blender, as an action's custom property, read and kept in the cooked GLB (J20's other row), and fired as a model's clips play, through fades, loops, speed changes and layers, heard as clip-file events are ([clip events](animation.md#clip-events)).
  - A clip event's hold or release of a tag, so a clip drives the control file (J52d's left item).
  - Foot contacts found from named joints, and each clip's ground velocity.
- **Exit criterion.**
  - A Blender-made fixture clip with authored events cooks to a clip whose events fire at their times through a loop's wrap, a fade and a speed change, each exactly once, in the animation suite.
  - An event holds and releases a tag that a control file acts on.
  - The cook finds the fixture walk's contacts within a frame of where Blender's script put them, and its velocity within 5%.
  - Every reference view unchanged.

### J55. Blend spaces

Done on 2026-12-01 ([history](kanban/03-done/characters/p2-ft-j55-blend-spaces.md)), but for what needs strafe clips or a view of the walker, which is open ([roadmap](kanban/01-to-do/characters/p6-ft-j55-blend-spaces-diagonal-and-views.md)).

- **Delivers.**
  - The blend-space file and its reader ([blend spaces](#blend-spaces)).
  - 1D and 2D blending, with Delaunay triangulation, clamping to the hull, and refusing collinear 2D samples.
  - Sync groups on markers, and event delivery from blends, by [the rule above](#sync-markers-and-clip-speed).
  - The playback rate from speed.
  - The ground sample's walker, a controller (J56) with a blend space, sitting by J52d's tag.
- **Exit criterion.**
  - The animation suite proves the barycentric weights sum to one, and the same parameter gives the same pose every run.
  - Feet stay in step across a walk-to-run sweep (contacts' phase within a tolerance).
  - A walk and run blended give one `foot.left` per contact; a lead changing mid-segment repeats and loses none; a loop's wrap fires once; a zero-weight source fires none. A planted foot's slide stays within a tolerance at a blend of walk and run, and at a diagonal blend of forward and strafe, the rate taken after sync: met but for the diagonal, which waits on strafe clips.
  - The ground sample's walker standing on a turning platform plays its idle: open (the sample has no platform).
  - Reference views of the walker at three speeds and while strafing: open; the sample's test shows it walk, run and sit instead.
  - The ground sample's smoke-test stage walks it: the walker strolls in every run of the sample, the smoke test's included, but no stage waits on it.

### J56. The character controller

Done on 2026-11-29 ([history](kanban/03-done/characters/p2-ft-j56-the-character-controller.md)); how it works is in [physics](physics.md#characters).

- **Delivers.**
  - `CharacterVirtual` behind the physics interface: walking, steps, slopes and ground state.
  - Carriage on a moving body by the ground's velocity.
  - The locomotion velocity in the snapshot.
  - Its saved state.
- **Exit criterion.**
  - The physics suite walks a capsule up steps and stops it at a steep slope.
  - It carries the capsule on a rotating deck, the same to the bit across two runs, and a capsule standing still on it reports a locomotion velocity of zero.
  - A save and load mid-walk replays identically.

### J57. Lip sync at cook time

Folded into [J52c](#j52c-lip-sync-replayed-with-the-voice) on 2026-12-01: lip sync is authored outside the engine and replayed, and the cook runs no lip-sync tool.

### J58. Skin and eyes

Two steps, split on 2026-12-01, both done that day. A MetaHuman's face and eyes drawn by J76's check, outside the gate, waits on [J76](#j76-a-metahuman-through-the-pipeline).

#### J58a. Skin

Done on 2026-12-01 ([history](kanban/03-done/characters/p2-ft-j58a-pre-integrated-skin.md)), with [J74e](kanban/03-done/rendering/p2-ft-j74e-subsurface.md), Blender's subsurface mapped to it.

- **Delivers.** The skin and its lookup table, made once; its curvature (from screen-space derivatives, [decided](decisions.md#rendering)); as `mesh`'s `skin` variant with its parameter, per [materials as data](rendering.md#materials-and-programs) ([skin](rendering.md#skin)).
- **Exit criterion.** Reference views of the generated face under a key light and in backlight; `BrdfTests` checks the skin's GLSL against `scripts/brdf-reference.py`; a material without skin draws as before; the variant's frame cost on the 5060 Ti recorded.

#### J58b. The eye material and its overlays

Done on 2026-12-01 ([history](kanban/03-done/characters/p2-ft-j58b-the-eye-material-and-its-overlays.md)).

- **Delivers.** The eye material, built to MetaHuman's eye meshes, as `mesh`'s `eye` variant with its parameters ([eyes](rendering.md#eyes)); their blended overlays, the eye occlusion and the tear line, drawn as glTF `BLEND` primitives by `mesh`'s `alphaBlend` variant ([J24](kanban/03-done/rendering/p4-ft-j24-sorted-and-soft-particles.md)'s row, taken here; [transparency](rendering-effects.md#transparency)).
- **Exit criterion.** Reference views of the generated eye, with its occlusion and tear line, square on and at an angle, where the iris's refraction shows; `BrdfTests` checks the eye's GLSL against `scripts/brdf-reference.py`; every other reference view unchanged; the cost on the 5060 Ti recorded.

### J59. Hair cards and alpha-tested materials

Four steps, planned on 2026-12-03, all done. The approach is decided: alpha-tested cards, cut
at the cutoff and smoothed by temporal AA; strands are out.

#### J59a. Alpha-tested materials and doubleSided

Done on 2026-12-03 ([history](kanban/03-done/characters/p2-ft-j59a-alpha-tested-materials.md)).

- **Delivers.** glTF's `MASK` and `alphaCutoff`, and its `doubleSided`, read by the cook into the
  library material as `mesh`'s `alphaTest` and `doubleSided` variants; the alpha test in the
  depth prepass, by which the opaque pass is cut out, and in the cascades; back faces culled by material for opaque and blended draws alike, a back face's normal
  turned over; a double-sided draw by meshlets, and an alpha-tested one drawn indexed
  ([alpha-tested materials](rendering.md#alpha-tested-materials)). Betty's lashes cut out
  (`scripts/import-metahuman.sh`).
- **Exit criterion.** Reference views of the generated hair cards, lit and shadowed by the cascades,
  from the front and from behind, and with the depth prepass equal to the byte to the view without
  it; the cook suite reads `MASK`, its cutoff and `doubleSided`; the render suite reads the variants
  and the program's `doubleSided`; every other reference view unchanged or changed by the culling
  alone.

#### J59b. A MetaHuman's card hair

- **Delivers.** A MetaHuman's groom as cards (its hair, brows and beard card meshes and their
  textures, imported beside the head), drawn by J76's check; alpha-tested materials on the meshlet
  path, if the cost of the cards drawn indexed asks for it; the cost on the 5060 Ti recorded.
- **Exit criterion.** A MetaHuman's card hair and brows drawn by J76's check, outside the gate, with
  her lashes the head mesh's own section as J59a imports them: a lash groom with strands only has no
  cards, and generating them in Unreal waits (the user's choice, 2026-12-05).
- **The export** ([waiting on you](kanban/README.md#waiting-on-the-user)): Betty's export holds no groom, so
  her grooms' cards are exported by `source/tools/unreal/export-grooms.py`, run in Unreal's Python
  console (Unreal 5.8, the glTF Exporter plugin on) on her content folder: each Groom asset in it or
  used by her Blueprints (to two references deep, through a binding), wherever it lives, its card
  meshes as glTF and their textures as PNG, and its material slots' parameters, the hair's melanin
  colour among them, in `GroomManifest.json`, into `~/projects/characters/betty/Unreal/Grooms`. A groom
  with no cards is warned of; its cards are generated in its editor first.
- **What the export holds** (run 2026-12-04 in 5.8.4): `Hair_S_UpdoBuns`, its cards at five levels
  (the groom references 1 and 3) and its helmets at levels 5 to 7, with their atlases, and the
  character's hair material instances (`hairMelanin` 0.8, `hairRedness` 0.25, no dye: MetaHuman's
  default, which she then had). A later run (2026-12-05) reads, beside them, the groom components of
  her Blueprint and their material overrides: her hair is at melanin 0.967, redness 0.514, her brows
  at 0.944, 0.302 and her lashes at the default, also typed into `betty.unreal.yaml`; her brows'
  cards are found (levels 1 and 3 referenced, 0 to 4 exported), as her brows were not at first. Her
  lashes, `Eyelashes_L_Curl`, have no cards, nor has `Eyelashes_L_SlightCurl`, which no component
  uses; her lashes stay the head mesh's own section. Read for the import: the meshes are in metres, Y up, at her head's
  height (Y 1.52 to 1.84 m), so they sit on the head as exported; their material is the placeholder
  `WorldGridMaterial` and their slot is empty, so the hair's shading is built from the manifest's
  parameters; the card `Attribute` atlas (2048², RGB) has no alpha and the `Tangent` atlas (512²,
  RGBA) does, so the cut-out's coverage is likely `Tangent`'s alpha, checked by eye at the import;
  each mesh carries two UV sets. Recommended model: Opus, medium effort, for the hair's shading.
- **Built so far** (2026-12-06): Betty's hair and brows drawn by J76's check as cards
  ([grooms](#a-metahuman-from-its-dna)), cut out of the `Attribute` atlas's red, not `Tangent`'s
  alpha, which is a gradient along the strand. Left: the cost on the 5060 Ti, and the meshlet path if
  it asks. Not built: the card levels past the finest, and the cards bound to the head's joints, so
  her brows stay put as her face moves.

#### J59c. Alpha-tested geometry for ray queries

Done on 2026-12-25 ([history](kanban/03-done/characters/p6-ft-j59c-alpha-tested-geometry-for-ray-queries.md)):
[rays through cut-outs](rendering.md#rays-through-cut-outs), hair and the skin under it lit so, strands thinner than a pixel
blended, and [two qualities of hair](rendering.md#two-qualities-of-hair).

#### J59d. The dither

Closed on 2026-12-26 with no dither ([measured](kanban/03-done/characters/p6-ft-j59d-the-alpha-dither-with-j49.md)): under temporal AA
what is cut out hard is better cut at the cutoff. The card has what to build if a game's far cut-outs ask for more.

### J60. Two-bone IK and look-at

- **Progress.** Done 2026-12-24 ([the record](kanban/03-done/characters/p6-ft-j60-two-bone-ik-and-look-at.md)). Exit criterion met.
- **Delivers.** The controller's ground grid, published in the snapshot; two-bone IK on named chains, fed by it; the look-at with limits and weight.
- **Exit criterion.**
  - The animation suite proves the solver reaches reachable targets and stops at limits.
  - In a test, a walker's stride across a tread's edge puts the foot on the tread, never below its surface, and above it by no more than the rise within one cell; a strip narrower than a cell under the foot lifts it onto the strip.
  - Reference views of the walker on a step and of a seated figure looking at a target.

### J76. A MetaHuman through the pipeline

- **Progress.** Done 2026-12-03 ([history](kanban/03-done/characters/p2-ft-j76-a-metahuman-through-the-pipeline.md)). 2026-12-02: cooked from its DNA and drawn
  skinned and morphed, its numbers and its deform cost on the 5060 Ti recorded ([a MetaHuman from its
  DNA](#a-metahuman-from-its-dna)). 2026-12-03: her textures from Unreal's export imported and drawn,
  and her face driven by a clip of her rig's controls under RigLogic, a frame captured
  ([J81b](#j81-riglogic-and-dna-in-the-engine)). Exit criterion met.
- **Delivers.**
  - One MetaHuman exported from Unreal, cooked from its DNA (or through Blender to glTF) and drawn, animated by a clip; any reader limit it meets raised, or reported by name.
  - `scripts/metahuman-check.sh`, outside the gate, cooking and drawing it from a path outside the repository.
  - Its numbers recorded here: joints, influences a vertex, shapes and their size a level, file and texture sizes, wrinkle maps and mask channels, and the deform pass's time and memory for one and for four heads on the 5060 Ti.
- **Exit criterion.** Its head and body draw skinned and morphed through a clip, a frame captured; the numbers recorded; J77 to J80 revised from them.

### J77. Authored levels of detail

- **Progress.** Done 2026-12-02 in two steps. J77a, the cook and the reader: nodes named `_lod<N>`
  are the levels of a group, each cooked as one level with its error measured and written to the
  scene's extras ([the cooked model](rendering.md#the-cooked-model)); a MetaHuman's DNA is cooked at
  every level, each its own nodes, skin and shapes; a generated figure has three levels of fewer
  vertices, joints and shapes (`models/characters/figure-levels.glb`). J77b, the renderer: an
  entity draws, deforms and shadows the one member of each group its distance picks, with the
  hysteresis of a model's own levels ([models and textures](rendering.md#models-and-textures)); the
  `figure-levels` reference view draws the figure at 3, 7 and 14 m, levels 0, 1 and 2. Exit
  criterion met. **Left:** the rig still poses every member each frame, a cost on the CPU a
  MetaHuman's eight head levels make felt (J81f left it: posing only the member drawn needs the
  member a level change fades from as well, and the level chosen in time for the posing, a frame
  before the draw that changes it); a clip's weight track moves the node it is keyed on alone
  (Blender exports a level's shape keys with its object), where weights set by name move every
  level; the geometry budget keeps every level of a group loaded; and the deform pass rests a member
  past its cap rather than taking a coarser one.
- **Delivers.**
  - A model's own levels read from its file (by a name Blender exports, `_lod<N>`, chosen in J77a), each with its own vertices, joints and shapes, in place of simplified levels; a model with none is simplified as today.
  - The deform pass and the geometry budget over levels that differ in joints and shapes.
- **Exit criterion.**
  - A generated figure with three authored levels, each with fewer joints and shapes, draws each at its distance, skinned and morphed.
  - The simplified models' reference frames unchanged.

### J78. Correctives driven by the pose

Done on 2026-12-24 ([history](kanban/03-done/characters/p6-ft-j78-correctives-driven-by-the-pose.md)); as built in [correctives driven by the pose](#correctives-driven-by-the-pose).

- **Delivers.** For characters that are not MetaHumans (a MetaHuman's correctives are its DNA's, which [J81](#j81-riglogic-and-dna-in-the-engine) evaluates): shape weights computed each frame from joint rotations by radial basis functions, as Unreal's pose drivers do, from drivers and their poses in the mesh's extras, written on the Blender side. They run after the layers, so a pose the engine makes (a cross-fade, a blend space, IK) carries its correctives; a clip that keys a corrective's weight overrides its driver.
- **Exit criterion.**
  - The animation suite matches the driven weights to reference values at the drivers' poses and between them.
  - A reference view of a generated elbow bent by a cross-fade, its corrective on and off.

### J79. Texture streaming

Done 2026-12-03 in three steps, its exit criteria met ([history](kanban/00-epics/characters/p6-ep-j79-texture-streaming.md)); of J79a's two unmeasured costs,
the wait on the queue went with [J174](kanban/03-done/rendering/p2-ft-j174-textures-placed-a-few-a-frame.md), and the texture-coordinate density's load time is
9.4 ms on Betty (the middle of three: 9.0, 9.35, 9.4), of about 100 ms that `Model::Finish` takes for the models of her scene: the task clock sampled by `perf` at 20 kHz over a load by a Release `render_test` with `-g`, counting the samples in `MeanCoordinatesPerUnit` and `FewestCoordinatesPerUnit` (2027-01-01, commit 1c86abdb, Ryzen 9 3900X).

- **Delivers.** A texture's coarse mips loaded with its material and its finer ones read on demand, by the size it is drawn at, within a texture budget, through the VFS's ranged reads ([J43](kanban/03-done/geometry-and-ray-tracing/p2-ft-j43-ranged-reads-in-the-vfs.md)); the finer mips fading in under [J71](kanban/00-epics/rendering/p6-ep-j71-fades-for-what-loads-late.md); the budget in `GetFrameStats`. It serves every scene, not characters alone.
- **Exit criterion.**
  - Four heads' textures held within a budget smaller than their whole, the nearest head's finest mips resident.
  - The reference frames unchanged with the budget unbounded.
- **Steps** (planned 2026-12-03):
  - **J79a. The coarsest levels first, the finer as draws near.** Done 2026-12-03
    ([history](kanban/03-done/characters/p2-ft-j79a-a-textures-coarsest-levels-first.md)). A cooked KTX 2 texture loaded by ranged reads with its levels of
    128 a side and smaller; its finer levels read by range on the I/O worker as a draw wants them, by
    the most pixels a unit of its model covers over the fewest texture coordinates a unit spans, for
    a program that reads its textures through the mesh's sets (`streams: true`), every level for
    any other; the textures' bytes in `GetFrameStats`. Nothing is given up: there is no budget yet.
    Exit criterion: the render suite decodes a file's levels from their range alone to the whole
    file's bytes, and on a device loads the 2048 floor grid from level 4 and reads the rest as a draw
    nears it; the reference frames unchanged ([streaming textures](rendering.md#streaming-textures)).
  - **J79b. The texture budget.** Done 2026-12-03 ([history](kanban/03-done/characters/p2-ft-j79b-the-texture-budget.md)). A budget for the
    textures' finer levels (`--texture-budget`, `render.textureBudget`, 2 GiB by default), in
    `GetFrameStats`, the Renderer panel and `--benchmark`, planned by the geometry budget's planner:
    the textures furthest short of their want served first, and the finer levels of textures no draw
    wanted, or wanted least, given up for them ([the texture budget](rendering.md#the-texture-budget)).
    Exit criterion: the stage's two.
  - **J79c. The finer levels faded in.** Done 2026-12-03 ([history](kanban/03-done/characters/p2-ft-j79c-a-textures-finer-levels-faded-in.md)). A finer level
    that arrives sharpens from the coarser over the fade-in time, [J71](kanban/00-epics/rendering/p6-ep-j71-fades-for-what-loads-late.md)'s mips: the
    level its draws sample no finer than eased from the old image's finest to the new one's
    ([the texture fade](rendering.md#the-texture-fade)). Exit criterion: a reference view caught half
    way through a texture's sharpening.

### J80. Screen-space subsurface, if skin asks

- **Delivers.** A separable screen-space subsurface pass (Jimenez et al., 2015) over skin's pixels for faces close up, pre-integrated skin kept at a distance and as the fallback. Built only if J58's skin, set beside MetaHuman's in Unreal at the same view, falls short; decided then.
- **Exit criterion.** Reference views of a face close up in key light and backlight, the pass on and off, and its cost on the 5060 Ti recorded.
- **Set beside Unreal** (2026-12-06): Betty's key light matches; her backlight asks for light through the flesh, which this pass cannot give, so [J105](#j105-transmission-through-thin-skin) is built first, and this pass only if J105 falls short ([J80](kanban/01-to-do/characters/p6-ft-j80-screen-space-subsurface-if-skin-asks.md)).

### J105. Transmission through thin skin

- **Delivers.** Light through thin skin from behind, by a thickness the cook bakes per vertex, from the sun, shadowed past the flesh, and from the local lights ([light through skin](rendering.md#light-through-skin); [decided](decisions.md#rendering), the user's, 2026-12-06, in place of a thickness read from the cascades, whose texels are wider than an ear is thick) ([J105](kanban/03-done/characters/p2-ft-j105-transmission-through-thin-skin.md)).
- **Exit criterion.** Betty under Unreal's backlight beside its frame, her ear rims and shoulders' edges lit as Unreal lights them; its cost on the 5060 Ti recorded.
- **Done** (2026-12-07): set again beside Unreal's frames with Lumen off, as the profile's transmission, on lit skin too; her face's faint fill, Lumen's indirect light, is not needed (the user's).
- **First built** (2026-12-06): built and measured, its reach lengthened to 30 and her Subsurface Profile's `transmissionTintColor` read as the light's hue (the user's). Her ears glow orange-red and the light wraps dimly onto her neck and shoulders, as in Unreal, her key-light frame all but unchanged; it costs about 0.08 ms with her face filling 1920 × 1080 on the 5060 Ti.

### J81. RigLogic and DNA in the engine

- **Progress.** 2026-12-03: J81a, J81b, J81c, J81e, J81f and J81g done ([J81a](kanban/03-done/characters/p2-ft-j81a-riglogic-evaluates-a-cooked-rig.md),
  [J81b](kanban/03-done/characters/p2-ft-j81b-a-character-driven-by-its-controls.md), [J81c](kanban/03-done/characters/p2-ft-j81c-deform-pass-reads-weighed-shapes-only.md), [J81e](kanban/03-done/characters/p2-ft-j81e-blender-model-checked-against-its-dna.md), [J81f](kanban/03-done/characters/p2-ft-j81f-rig-inputs-from-the-frame.md),
  [J81g](kanban/03-done/characters/p2-ft-j81g-a-metahumans-animated-maps.md)), J81b split as below. J81f's lip sync came with [J52c](#j52c-lip-sync-replayed-with-the-voice). 2026-12-26: J81d done, and with it J81.
- **Steps**, planned 2026-12-03, each useful and complete on its own:
  - **J81a. RigLogic evaluating a cooked rig.** Done ([RigLogic in the engine](#riglogic-in-the-engine)).
    RigLogic built from `source/external`; the cook writing each DNA's rig beside the model, in
    glTF's axes and metres; `Animation::ControlRig` evaluating controls into joints, shape weights
    and wrinkle-map weights. *Exit criterion, met:* the animation suite evaluates a DNA it writes
    (two controls, a corrective, two levels) into the joints, shapes and maps expected, to the same
    bits in either order and on two threads, and refuses one with an index past its joints; the cook
    suite cooks a MetaHuman's rigs, in metres, and evaluates them; Betty's cook and evaluate outside
    the gate.
  - **J81b. A character driven by its controls.** Done ([RigLogic in the engine](#riglogic-in-the-engine)).
    A MetaHuman's rigs loaded with its model, by its name; its controls in clips as `ctrl.<name>`
    channels and set by name from code and the console; each frame, per character on the worker pool,
    the driven joints written onto the pose by name, the shapes' weights onto the mesh nodes' and the
    maps' weights onto the wrinkle regions named for them; a MetaHuman's source keying its clips by
    control. Split on 2026-12-03, as the level drawn waits on J77's and the rest is apart: the level,
    the pose's quaternions, tags and lip sync are J81f's. *Exit criterion, met:* the animation and scene
    suites drive a generated rig from a clip, the scene's alike with and without the workers; the cook
    suite cooks a MetaHuman's clip into channels that drive its rig; Betty driven by a clip of controls
    in `scripts/metahuman-check.sh`, a frame captured, which closes
    [J76](#j76-a-metahuman-through-the-pipeline); the CPU time a head a frame recorded on the 3900X,
    Release, for one head and for many on the workers.
  - **J81c. The deform pass reading only what is weighed.** Done ([history](kanban/03-done/characters/p2-ft-j81c-deform-pass-reads-weighed-shapes-only.md)): the
    morph deltas laid out by shape on the device and a draw's weighed shapes alone read. J76's finding:
    one weighed shape cost what all 737 of Betty's head's do, as the pass read every delta of a vertex.
    *Exit criterion, met ([its deform cost](#a-metahuman-from-its-dna)):* Betty's deform cost with RigLogic's few dozen shapes weighed recorded beside J76's 0.72 ms; the
    reference views unchanged.
  - **J81g. A MetaHuman's animated maps.** Done ([wrinkle maps](#wrinkle-maps)), added 2026-12-03, as
    J81b left open how her 82 maps meet sixteen regions: her wrinkle maps and blood-flow colour maps
    imported with her ten masks and weighed by RigLogic's animated maps, a mask read by several maps,
    up to 48 regions, the maps faded in whole. *Exit criterion, met:* the geometry, animation, render
    and cook suites read, weigh, lay out and cook the regions, unnamed ones and the most included; a
    reference view of the generated face blushing by a region of a mask two maps read; Betty's
    clip-driven face in `scripts/metahuman-check.sh` creased at the brows, as her rest frame is not,
    and flushed as her colour maps hold.
  - **J81d. Checked against Unreal.** Done ([history](kanban/03-done/characters/p6-ft-j81d-riglogic-checked-against-unreal.md),
    which has the measurements): `scripts/metahuman-rig-check.py`, run by `scripts/metahuman-check.sh`,
    feeds the cooked head rig (`control_rig_dump`) the export's controls and holds every joint it drives
    and every animated map to Unreal's at each frame, to 0.003 mm, 0.001 degrees, a scale of 0.00001 and
    a weight of 0.000001, which is rounding. *Exit criterion, met:* the first of the stage's below, by a check
    outside the gate, against the joints and animated maps Unreal evaluates, exported below.
    Betty's face mesh in Unreal (`SKM_betty_FaceMesh`, 5.8) has no morph targets, so her face moves
    there by joints alone and no shape weight of Unreal's is compared; RigLogic's shapes come from the
    same controls as its joints and maps, by its blend shapes' mapping alone. *The export*, in Unreal 5.8 (menu names as in 5.x, 5.8's may
    differ slightly):
    1. *Key.* A new Level Sequence with `BP_betty` dragged in, the only one in the level (a second
       left in its place shows its closed mouth through hers); its Face track carries
       `Face_ControlBoard_CtrlRig` (else Face, + Track, Control Rig). One held setting a frame, the
       settings of `scripts/metahuman-check.sh`'s clip: 0 neutral; 1 the jaw open 0.5; 2 the inner
       brows raised, left and right, 1; 3 the mouth's corners up, left and right, 1; 4 the left eye
       blinked 1; 5 all of them; the playback range ending at 5. Every control used keyed on every frame, 0 where off, and every key
       set to Constant interpolation, so no frame carries another's value. The board's control names
       differ from the clip's; the dump records the expression curves RigLogic is given
       (`CTRL_expressions_*`), and the check is fed those.
    2. *Bake.* Betty's Face binding, right-click, Bake Animation Sequence, a new Animation Sequence
       (not the Level Sequence), saved beside her (say
       `/Game/MetaHumans/betty/AS_betty_rigcheck`), with morph targets and attribute and material
       curves on where the options offer them. `ABP_Face_PostProcess` stays enabled: it is what runs
       RigLogic, controls into joints and shapes.
    3. *Dump.* In the Output Log, the console set to Cmd:
       `py "<checkout>/source/tools/unreal/dump-rig-evaluation.py" /Game/MetaHumans/betty/AS_betty_rigcheck
       "G:/projects/characters/betty/betty.rig-evaluation.json"` (the sequence may also be named
       alone, or by its Copy Reference): each frame's joints relative to their parents and every
       float curve, in Unreal's units. Its last line counts the curves as controls, animated maps
       and shapes, and warns if no joint moves (the controls alone, the face then read as it plays)
       or no shape is weighed.

    *What the export holds* (run 2026-12-06 in 5.8.4, `betty.rig-evaluation.json` in the characters
    project): 7 frames (0 to 5 and a neutral 6), 875 joints, 694 of them moving, and 16 curves: the 6
    controls the clip sets (`CTRL_expressions_jawOpen` 0.5, `browRaiseInL`/`R`, `mouthCornerUpL`/`R`,
    `eyeBlinkL`) and 10 animated maps' weights (`head_wm1_normal_head_wm1_jawOpen` 0.167 at the jaw
    half open, `squintInner_L` 0.3 with the blink); no shape, as her face mesh has none.

    *Where the bake holds no value of the rig's* (J81d, 2026-12-26). Unreal's face mesh starts at the
    DNA's level 1, and a leaf joint no vertex of it weighs is not posed: the bake holds it at the mesh's
    origin (287 of the 875), and the check compares nothing there. The joints no face rig drives (35) are
    Unreal's skeleton's, not RigLogic's: `FACIAL_C_FacialRoot`, `Neck1Root` and `Neck2Root` sit 2.8%
    further from their parents than her DNA has them (1.05 mm at most), and `spine_03` and `spine_04` are
    turned 0.05 degrees from `body.dna`'s. The check reports those and fails if Unreal moves one.
  - **J81e. A model edited in Blender checked against its DNA.** Done ([history](kanban/03-done/characters/p2-ft-j81e-blender-model-checked-against-its-dna.md),
    [a MetaHuman from its DNA](#a-metahuman-from-its-dna)), 2026-12-03: a MetaHuman's source takes an
    optional `model`, a glTF edited in Blender, and the cook checks its joint, shape and wrinkle-region
    names against the two DNAs, a mismatch refused by name. *Exit criterion, met:* the cook suite cooks
    a generated MetaHuman with its model exported as Blender would, its names as the DNAs'
    (a renamed mesh that drops a level included), and refuses a joint, a shape, a control, a wrinkle
    region and a level's mesh named otherwise, each by name, a model with its own materials,
    wrinkleRegions or clips beside it named and an absent one; Betty's edited model is outside the gate.
  - **J81f. The rig's inputs from the frame.** Done 2026-12-03, lip sync 2026-12-24
    ([RigLogic in the engine](#riglogic-in-the-engine)): each character's rigs evaluated at the finest
    level the renderer drew of its level groups last frame, which the shell hands over after the draw,
    where the game set it; the solvers', twists' and swings' input quaternions taken from the pose, each
    a joint's rotation from its neutral after the layers and the earlier rigs, mapped to its joint as
    the rig is read, where they held at the identity; a control file's rule moving a control by its
    channel, `ctrl.<control>`, which it had set without covering, so the rigs never read it. Lip sync
    sets controls through the voice rule with no code of its own ([J52c](#j52c-lip-sync-replayed-with-the-voice)). Left:
    [J77](#j77-authored-levels-of-detail)'s rig posing only the member drawn, which stays in J77's
    Left. *Exit criterion, met:* the render suite takes the level a draw of the generated figure picks,
    the finest of two groups', and the app suite hands it to a character's rigs, the animation suite
    evaluating a generated rig at a level as before; the animation suite drives a generated head's
    corrective from a neck its body's rig turned, whole at the solver's pose, half at half the turn and
    none at the neutral, which the other side of the neutral does not give, a set value over the pose
    and the pose over a rule's channel; a tag moves a control, through a rule, that turns the neck.
- **Delivers.**
  - Epic's OpenRigLogic (MIT, its `5.8` branch, no third-party dependency) through `source/external`: its DNA library came in with J76, RigLogic joins it; its own types kept inside `animation`'s sources and the cook's, behind one adapter each.
  - The cook keeping a MetaHuman's behaviour layers (with their RBF and twist-swing correctives) with the model it makes of its DNA ([a MetaHuman from its DNA](#a-metahuman-from-its-dna)), whose names match by construction; a model edited in Blender has its joint, shape and wrinkle-map names checked against its DNA, a mismatch refused by name ([J81e](kanban/03-done/characters/p2-ft-j81e-blender-model-checked-against-its-dna.md)).
  - The rig's controls in clips as `ctrl.<name>` channels with no deltas, as [wrinkle maps](#wrinkle-maps) keep a region's, and set by name from code, the console, tags and lip sync.
  - Each frame, per character on the worker pool: controls into RigLogic at the drawn level, its joint deltas onto the pose, its shape weights into the shapes', its wrinkle-map weights into the regions'. Unreal's frame and units converted to glTF's once, at the cook.
- **Exit criterion.**
  - J76's MetaHuman, driven by a clip of controls, matches the joints and shape weights Unreal evaluates at the same controls, within a stated tolerance, by a check outside the gate.
  - The animation suite runs a DNA written by the suite through the adapter and checks its outputs, the same in any order of characters.
  - The CPU time a head a frame recorded on the 3900X, for one head and for many on the workers.

## How it is tested

- **Suites.**
  - `geometry` and `cook`: targets, markers, speeds, pose drivers and a MetaHuman's clips.
  - `audio`: a line's lip sync against its voice, through a control rig.
  - `animation`: poses, blends, layers, sync, blend spaces, IK and driven correctives.
  - `physics`: the controller and its ground grid.
  - `render`: the deform pass's plan (each draw's range, the palette's joints, the limits it keeps
    to), and its output: a test on a device (lavapipe, skipped where there is none;
    `DeviceFixture.h`) runs `deform.comp` through the production dispatch for four draws of two
    models, one at rest, with all eight influences weighed at every vertex, and compares each
    position and normal with a CPU calculation in double precision, and the buffer past the draws
    with what it was filled with; and the generated face, morphed alone at weights below 0 and past
    1, and a skinned model morphed then posed, against the cooked file's own deltas (J52a). The
    figure's and the faces' reference views check the pass as pictured.
- **Reference views** of the generated figure, face and hair, each feature also forced off where it has a fallback (the deform pass has none: it replaces vertex skinning).
- **The ground sample's** walker is the independent engine consumer. Manifest adds its portraits, interiors and pilots as it takes each stage up ([game integration](game-integration.md#provisioning-a-capability)).

## Where it meets the existing roadmap

| Item | How |
| --- | --- |
| [J20](kanban/03-done/audio-and-animation/p4-ft-j20-a-vehicles-own-rigs.md) | Its glTF-clip-events row moved to J54 and its cross-fade row to J53, both done ([J54](kanban/03-done/characters/p2-ft-j54-clip-events-sync-markers-and-speed.md), [J53](kanban/03-done/characters/p2-ft-j53-poses-cross-fades-and-layers.md)); its clamps and its vehicle's rigs are done too |
| [J37](kanban/00-epics/geometry-and-ray-tracing/p6-ep-j37-geometry-the-cook-and-levels-of-detail.md) | Relies on it: the cooked reader, the cook's settings and its records. J52 and J54 add processors to it |
| [J40](kanban/03-done/geometry-and-ray-tracing/p2-ft-j40-gpu-culling-and-mesh-shader-drawing.md) | Skinned, morphed and hair draws stay on the indexed path |
| [J42](kanban/03-done/geometry-and-ray-tracing/p6-ft-j42-ray-tracing-foundation.md) | Now needs J51: it refits from the deform pass, and builds no compute skinning of its own |
| [J44](kanban/03-done/geometry-and-ray-tracing/p6-ft-j44-ray-traced-sun-shadows.md) | Hair's non-opaque geometry is the shadow rays' first candidate test |
| [J49](kanban/00-epics/geometry-and-ray-tracing/p6-ep-j49-temporal-foundation-glossy-reflections.md) | Hair is cut at the cutoff, and temporal AA smooths it |
| [J21](kanban/03-done/audio-and-animation/p4-ft-j21-doppler-vehicle-sounds-and-occlusion.md) | Lip sync's play position from audio came with J52c |
| [J74](kanban/00-epics/rendering/p6-ep-j74-the-principled-bsdf.md) | Its normal mapping is what wrinkle maps (J52b) and skin (J58) stand on; skin is the principled BSDF's subsurface on faces |
| [J22](kanban/03-done/rendering/p4-ft-j22-cinematics-and-grading-leftovers.md) | A sequence's tag tracks and keyed weights drive faces (J52d) |
| [J24](kanban/03-done/rendering/p4-ft-j24-sorted-and-soft-particles.md) | Its glTF `BLEND` row moved to J58, for MetaHuman's eye overlays, and is done ([J58b](kanban/03-done/characters/p2-ft-j58b-the-eye-material-and-its-overlays.md)) |
| [J43](kanban/00-epics/geometry-and-ray-tracing/p6-ep-j43-geometry-streaming.md) | J79 streams textures through its ranged reads, as J43 streams pages |
| [J71](kanban/00-epics/rendering/p6-ep-j71-fades-for-what-loads-late.md) | J79's finer mips arrive under its texture fade |
| [J28](kanban/03-done/samples/p2-ft-j28-the-ground-samples-frames-held.md) | Its skinned reference frame, `models`, held to the pixel through J51 |
| [Dense geometry](dense-geometry-and-ray-tracing.md) | Its deforming meshes come from J51 |

## Expected issues

| Issue | Effect | What is done |
| --- | --- | --- |
| Blender's "Apply Modifiers" drops shape keys | A face exports without them | The artists' notes say so; the cook warns when a model named as a face in its settings has no targets |
| Simplification ignores shapes | A face's shapes coarsen at a distance | A mesh whose shapes move vertices keeps its finest automatic level (2026-12-10); authored levels carry their own shapes. Cost: a deforming mesh far away is drawn whole |
| Feet slide in blends between speeds | Visible on floors | Speed-matched rate and markers; J60's IK stands a foot on its ground but does not hold its place |
| Rhubarb is weaker outside English | Mouths looser in French, German, Japanese | Not the engine's since 2026-12-01: Unreal makes the clip first, and an artist corrects it |
| Alpha-tested cards shimmer | Hair flickers in motion | Strands thinner than a pixel are blended (J59c); hard edges are cut and smoothed by temporal AA (J59d) |
| A copy of the vertices per animated instance | Memory grows with characters | Part of the geometry budget's fixed share, with steps of its own in its [overflow order](dense-geometry-and-ray-tracing.md#memory): a coarser level deformed, then the farthest drawn at rest; crowds stay out |
| Quaternion signs in blends | A limb flips through a blend | Every rotation aligned to the first's hemisphere before summing |
| A controller on a moving deck | Jitter as the frame turns | Moved in the frame's coordinates, as the simulation's bodies are; the rotating-deck test, in which a passenger stays within 17 µm of where it stood over 3.5 s (J56) |
| Animating a MetaHuman's face in Blender | Without the rig evaluated there, its controls cannot be seen while keyed | A rig add-on in Blender or MetaHuman Animator, the user's choice ([characters from MetaHuman](#characters-from-metahuman)) |
| RigLogic's frame against glTF's | Unreal's centimetres and Z up against glTF's metres and Y up, about the DNA's neutral pose: a face's joints off | Converted once at the cook; J81's check against a frame Unreal evaluates |
| Blender changes a MetaHuman's topology or names | Its DNA no longer matches its mesh | The cook refuses a mismatch by name ([J81e](kanban/03-done/characters/p2-ft-j81e-blender-model-checked-against-its-dna.md)) |
| A MetaHuman's finest level is heavy | Hundreds of joints and shapes deformed a frame | Measured in J76; authored levels (J77) and the geometry budget's steps |
| Pre-integrated skin on thin parts | Ears too dark in backlight | Light through thin skin from a baked thickness, [J105](#j105-transmission-through-thin-skin) (2026-12-06) |

## Sources

- glTF 2.0 specification, Morph Targets: https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html#morph-targets
- KHR_mesh_quantization: https://github.com/KhronosGroup/glTF/tree/main/extensions/2.0/Khronos/KHR_mesh_quantization
- glTF-Blender-IO, export options: https://github.com/KhronosGroup/glTF-Blender-IO/blob/main/addons/io_scene_gltf2/__init__.py
- Rhubarb Lip Sync (a Blender-side tool, not the engine's): https://github.com/DanielSWolf/rhubarb-lip-sync
- Oat, "Animated Wrinkle Maps", SIGGRAPH 2007 course notes: https://www.advances.realtimerendering.com/s2007/Oat%20-%20Wrinkles%20-%20Course%20notes%20(SIGGRAPH%202007).pdf
- Jimenez et al., "Practical and Realistic Facial Wrinkles Animation", *GPU Pro 2*, 2011: https://www.iryoku.com/wrinkles
- Unity, "Wrinkle Maps in The Blacksmith": https://unity.com/blog/technology/wrinkle-maps-in-the-blacksmith
- Blender Studio, procedural wrinkles: https://studio.blender.org/blog/procedural-wrinkles/
- Raman et al., "Mesh-Tension Driven Expression-Based Wrinkles for Synthetic Faces", WACV 2023: https://openaccess.thecvf.com/content/WACV2023/papers/Raman_Mesh-Tension_Driven_Expression-Based_Wrinkles_for_Synthetic_Faces_WACV_2023_paper.pdf
- Sumner and Popović, "Deformation Transfer for Triangle Meshes", SIGGRAPH 2004
- NVIDIA, "Audio2Face-3D: Audio-driven Realistic Facial Animation For Digital Avatars", 2025: https://arxiv.org/abs/2508.16401
- RigAnyFace, NeurIPS 2025: https://arxiv.org/abs/2511.18601
- OmniFaceRig, 2026: https://arxiv.org/abs/2606.08043
- ozz-animation: https://github.com/guillaumeblanc/ozz-animation
- Apple, ARFaceAnchor.BlendShapeLocation (the 52 names): https://developer.apple.com/documentation/arkit/arfaceanchor/blendshapelocation
- Penner and Borshukov, "Pre-Integrated Skin Shading", *GPU Pro 2*, 2011
- Jolt Physics, `CharacterVirtual`: the pinned source, `Jolt/Physics/Character/CharacterVirtual.h`
