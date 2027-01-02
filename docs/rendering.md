# Rendering

The `render` module draws a [scene](glossary.md#scene) on the GPU with Vulkan 1.4. Each
[frame](glossary.md#frame-rendering) it reads the scene's components as
[presentation](glossary.md#presentation) left them, culls and batches what is in view, lights it,
and writes it to the window with the UI over it. It owns the window, the device, the swapchain, the
materials and the models. No Vulkan type leaves the module: the rest of the engine sees one
interface, `Render::IRenderer`.

It is a **clustered forward** renderer. A compute pass sorts the local lights into a 3D grid of
view-space cells, and each surface is shaded once, in its own material program, by the lights
listed for its cell. There is no G-buffer. Transparency, particles, ambient occlusion, bloom,
outlines, masks and colour grading have their own document,
[transparency, particles and post-processing](rendering-effects.md).

## Concepts

| Term | What it is |
| --- | --- |
| Render space | The scene's double-precision positions with the camera's position taken off, made float only then. Every position the GPU sees is in it ([render space](coordinates.md#render-space)). |
| View | The scene as one camera sees it, with all that is kept of that from frame to frame ([views](#views)). |
| Pass | One node of the frame: graphics, compute or transfer. It declares the images and buffers it touches and how (`Render::PassList`). |
| Frame in flight | One of two slots (`Renderer::kFramesInFlight`) the CPU writes a frame's data into while the GPU draws the other. |
| Program | A shader pair (or a compute shader) found by name in `assets/shaders`, with a descriptor, `<program>.program.yaml`, listing its parameters and texture slots. |
| Material | A YAML file naming a program and setting its parameters and textures, some moving with time (`materials/<class>/<name>.material.yaml`). |
| Model | What a mesh draws: a glTF file, or a procedural shape made in code. |
| Level of detail | One version of a model's geometry and its geometric error in metres. The renderer draws the coarsest whose error covers under a pixel. |
| Batch | Draws that share a model, a level, a material and stencil bits, drawn as one instanced draw. |
| Cluster | One cell of the light grid: a screen tile times a depth slice. |
| Cluster range | The view depth where the light grid ends, 2 km. |
| Local light | A point or spot light (`Scene::LightComponent`), always with a finite range. |
| Sun | The scene's one directional light (`Scene::SunComponent`), shadowed by [rays or cascades](#sun-shadows). |
| Cascade | One of the sun's four shadow maps, each covering a slice of the view's depth. |
| Close map | The sun's fifth shadow map, a millimetre or so a texel over the view's first 1.5 m, for hair on hair and a face's own shadows. |
| Environment | The sky captured into cube maps and filtered, which lights every surface with image-based lighting. |
| Body | Here, a scene entity marked `Scene::BodyComponent`, not a physics [body](glossary.md#body): a round mesh drawn as a sphere, which hides what is behind it and may have air and rings. |
| Debug view | What the lit programs show instead of the shaded scene: a light heat map, the cascades, the ambient access, the normals, what [rays](#ray-tracing) hit, or how many a pixel traces for the local lights' shadows (`Render::DebugView`). |

## How it works

### What the renderer reads

The renderer reads the scene and never writes it; presentation has animated it and composed its
world transforms before `IRenderer::Render`. It draws these components:

| Component (`Scene::`) | What the renderer does with it |
| --- | --- |
| `CameraComponent`, `CameraPoseComponent`, `SequencePlayerComponent` | The active camera's view: a cinematic's pose while one plays on it, else the pose a rig wrote, or the authored one (`Render::ActiveCameraView`). |
| `MeshComponent` | A model file or a procedural shape, with an optional material. |
| `StillThingsComponent` | Many of a few models that stand still, with no entity for each ([still things](#still-things)). |
| `LightComponent` | A point or spot light in the cluster grid. |
| `DecalComponent` | A marking laid over what is in its box ([decals](#decals)). |
| `SunComponent` | The directional light, in the frame constants. |
| `SkyComponent` | The procedural sky, drawn behind the scene and captured into the environment. |
| `HazeComponent` | The scene's haze, over all that is seen through it ([haze](#haze)). |
| `BodyComponent`, `AtmosphereComponent`, `RingsComponent` | A body's occluding sphere, its air and its rings. |
| `ColourGradeComponent`, `ParticleEmitterComponent`, `OutlineComponent`, `MaskComponent` | The effects in [transparency, particles and post-processing](rendering-effects.md). |
| `HiddenComponent` | Set on a hidden [layer's](glossary.md#layer) entities: neither drawn nor casting shadows. |

### Why clustered forward

Clustered forward was chosen from the start, for five reasons:

- **Material variety:** hulls, terrain, air, glass and emissive panels are each their own program,
  with no common G-buffer layout imposed on them.
- **Transparency:** glass and particles are lit by the same lights through the same code, where
  deferred shading would still need a forward path for them.
- **Bandwidth:** no fat render targets, which matters on laptops and on
  [lavapipe](glossary.md#lavapipe), the CPU device the gate draws with.
- **Many small lights:** a structure can carry hundreds, but few reach any one pixel, and clustering
  keeps a fragment's cost to those.

Effects that need a G-buffer stay out, screen-space reflections among them
([decided](decisions.md#transparency-particles-and-post-processing)). Ambient occlusion needs only
the depth and normals the depth prepass writes, so it is in.

### The frame

The frame is a declared list of passes (`render/PassList.h`). Each pass names the resources it uses
and how, and `PassList::Compile` derives every barrier between them once, at start-up. A pass
therefore adds its uses, never its synchronisation, and compute passes sit beside graphics passes on
the same terms. The backend records the plan with dynamic rendering and synchronization2.

Every pass is in every frame's plan, except `screenshot`, which is there only when the swapchain can
be read back; `depth-pyramid` and `depth-prepass-late`, only where the meshlet path is on;
`acceleration-structures`, `probes`, `ray-check` and `rays-view`, only in a frame that something
[traces rays](#ray-tracing) in, its plans compiled beside the others;
`opaque-copy`, `laid-rays`, `laid-across`, `laid-down` and `transparent`, which only a frame with a refractive draw runs, a second plan the list
compiles ([refraction](rendering-effects.md#refraction)); and
`soft-transparent`, which only a frame with a soft emitter in view and no refractive draw runs, a
third ([particles](rendering-effects.md#particles)); and `particles-landing`, which takes the place of `particles` in a frame with an emitter whose particles
[land](rendering-effects.md#particles-that-land), in as many plans again. A pass a frame does not need records nothing, but its barriers are still recorded, so
the plan the gate's synchronisation validation checks is the plan every run has. The diagram shows
the passes in order and the main resources between them.

```mermaid
flowchart TD
    cpu["CPU: collect, cull, batch,<br/>fit cascades, list lights"]
    screens["screens"]
    deform["deform"]
    shadows["sun-shadows"]
    stills["still-things<br/>(a frame with any<br/>the GPU chooses)"]
    prepass["depth-prepass"]
    pyramid["depth-pyramid,<br/>depth-prepass-late<br/>(meshlets)"]
    plants["plant-placement,<br/>plant-prepass"]
    reset["cluster-reset"]
    bounds["cluster-bounds<br/>(when stale)"]
    lights["cluster-lights"]
    particles["particles"]
    shafts["light-shafts<br/>(a haze lit)"]
    ao["ambient-occlusion,<br/>-half-blur, -blur"]
    opaque["opaque: surfaces, sky, air,<br/>transparent draws"]
    copy["opaque-copy, laid-rays to laid-down,<br/>transparent<br/>(a refracting frame);<br/>soft-transparent (a soft frame)"]
    bloom["bloom-down, bloom-up"]
    outlines["outline-seeds, -flood, outlines"]
    temporal["temporal-depths to<br/>temporal-resolve, particle-light,<br/>exposure-meter"]
    dof["depth-of-field<br/>(a sequence's lens)"]
    output["output: tonemap, grade,<br/>fade, bars, UI"]
    readback["cluster-readback, screenshot"]
    exposure["exposure,<br/>exposure-readback"]
    cpu --> screens --> exposure --> deform --> shadows --> stills --> prepass --> pyramid --> plants --> reset --> bounds --> lights --> particles --> ao --> opaque
    particles -.-> shafts -.-> opaque
    opaque --> outlines --> temporal --> dof --> bloom --> output --> readback
    opaque -.-> copy -.-> outlines
```

The passes, by the names `Renderer::CreatePassList` gives them:

1. **CPU preparation:** culling, levels of detail, batching, the cascades' fit and the light list
   ([collecting and culling](#collecting-and-culling)).
2. **`exposure`** (compute, `exposure`). What the frame's light is multiplied by as it is shaded, and
   **`exposure-readback`** (transfer), a copy of it for the frame's stats alone ([exposure](#exposure)).
   **`deform`** (compute, `deform`). Each skinned draw's vertices posed by its skin into its share of
   the frame's deformed vertices, which every pass after it draws ([the deform pass](#the-deform-pass)).
   **`water-waves`** (compute, `water_waves`), in a frame with water: [its waves](#water) summed into their tiles.
   In a frame that traces rays, as every frame with a sun does where [its shadows are
   traced](#sun-shadows-by-rays), **`acceleration-structures`** (compute) then builds what they are traced against
   ([ray tracing](#ray-tracing)). **`probes`** (compute, `probe_ask` and `probe_gather`), in a frame that fills the rooms' probes or keeps them up, gives them a share of their rays ([rooms lit by probes](#rooms-lit-by-probes)).
3. **`sun-shadows`** (graphics). Each cascade renders its casters, depth only, into one layer of the
   shadow map ([sun shadows](#sun-shadows)). A scene with no sun only clears them, and a frame that
   traces the sun's shadows draws and clears nothing.
4. **`still-things`** (compute, `still_things`), in a frame with any that it is to choose, writes the still things in the view and their draws
   ([still things chosen by the GPU](#still-things-chosen-by-the-gpu)). **`depth-prepass`** (graphics). The view's batches lay down depth, view-space normals, object
   IDs and motion, every frame ([the depth prepass](#the-depth-prepass)). Where the meshlet path is on,
   **`depth-pyramid`** (compute, `depth_pyramid`) then reduces the depth it left, and
   **`depth-prepass-late`** (graphics) draws the meshlets that uncovers
   ([occlusion culling](#occlusion-culling)); a frame with no meshlets in view records neither.
   **`plant-placement`** (compute, `plant_place`) and **`plant-prepass`** (graphics) then stand the ground's [plants](#plants) and lay their depth.
5. **`cluster-reset`** (transfer). Zeroes the light index list's allocator.
6. **`cluster-bounds`** (compute, `cluster_bounds`). Each cluster's view-space bounds, rebuilt only
   in a frame whose projection, viewport or cluster range changed; the buffer keeps its contents.
7. **`cluster-lights`** (compute, `cluster_lights`). Assigns the lights to the clusters
   ([clustered lights](#clustered-lights)), and in a frame with [decals](#decals) in view those (`cluster_decals`).
8. **`particles`** (compute). Steps every live emitter's particles in place, then sorts each smoky
   emitter in view furthest first ([particles](rendering-effects.md#particles)). A frame with an emitter whose particles
   land runs **`particles-landing`** in its place, which reads the prepass's depth and normals
   ([particles that land](rendering-effects.md#particles-that-land)), and then **`debris-prepass`** (graphics), which lays the depth of any
   [debris](rendering-effects.md#debris). In a frame with [light shafts](#light-shafts), **`light-shafts`** (compute) then lights the haze, in a
   grid of its own.
9. **`canopy`** (transfer), in a frame with trees: [the leaves over each place](#light-under-trees) copied to their image. **`far-hills`** (transfer), in a frame with a new map of [the shadows of far hills](#shadows-of-far-hills). **`ambient-occlusion`**, **`ambient-occlusion-half-blur`** at [the everyday level](rendering-effects.md#two-levels-of-ambient-occlusion), **`ambient-occlusion-blur`** (graphics). How much ambient light reaches
   each pixel, from the prepass's depth and normals, [by rays](rendering-effects.md#ambient-occlusion-by-rays)
   where the frame traces them. Where [soft shadows](#soft-shadows) are on, **`shadow-rays`** to **`shadow-blur`**
   (graphics) then leave the sun's, and **`lamp-shadow-rays`** to **`lamp-shadow-blur`** [a lamp's](#soft-shadows-by-a-lamp).
   **`probe-light`** (graphics, `probe_light`), once a scene has had a volume, leaves [the light by probes](#rooms-lit-by-probes) at half size.
10. **`opaque`** (graphics). Into an RGBA16F HDR target: the surfaces front to back, then the sky, then
    the bodies' air and rings, then the transparent draws back to front. **`depth-copy`** (transfer)
    then copies the depth and stencil, for the passes that read them with the targets themselves
    attached. In a frame with a refractive draw, **`opaque-copy`** (transfer)
    copies the colour with its mips, **`laid-rays`** (graphics) traces what [water](#water) mirrors at half size, **`laid-across`** and **`laid-down`** (graphics) take its mean, and
    **`transparent`** (graphics) draws the transparent draws over the targets the opaque pass left ([refraction](rendering-effects.md#refraction)). In a frame with a soft emitter in view and no
    refractive draw, **`soft-transparent`** (graphics) does so without the copy, its particles faded
    by the copied depth ([particles](rendering-effects.md#particles)).
    Where [glossy reflections](#glossy-reflections) are on, **`glossy-rays`** to **`glossy-blur`** (graphics) lay them
    over the opaque surfaces before the copies, and the transparent draws then have a pass of their own. In a frame with
    any [haze](#haze), **`haze`** (graphics) lays it over the surfaces and the sky between the copies, and they have one too.
11. **`outline-seeds`**, **`outline-flood-16`** to **`-1`**, **`outlines`** (graphics), then the passes of
    [temporal anti-aliasing](rendering-effects.md#temporal-anti-aliasing), up to **`particle-light`**, which
    make the frame out of this one's samples and the last frame, the outlines' edges smoothed with the rest. While a sequence
    shows a lens **`lens-layers`** (graphics), before the last, lays the [depths of what is transparent](rendering-effects.md#what-is-transparent).
    **`exposure-meter`** (compute, `meter`) then measures it, where the scene's exposure adapts.
12. **`depth-of-field-circles`**, **`depth-of-field-tiles`**, **`depth-of-field`** and **`depth-of-field-mix`** (graphics). At half the frame's
    size, the frame with each pixel's circle of confusion, and how far what is before the focus spreads into each tile; a cinematic's blur gathered from those, a
    pixel's own and a nearer surface's over it; then both over a copy of the frame. Recorded only while a sequence shows a lens
    ([depth of field](rendering-effects.md#depth-of-field)). While a shutter is open, **`motion-blur`** and **`motion-blur-mix`** (graphics) go over the same
    copy after them, from what **`motion-sweeps`**, **`motion-tile-sweeps`** and **`motion-tiles`** took before `lens-layers` ([motion blur](rendering-effects.md#motion-blur)).
13. **`bloom-down-1`** to **`-5`**, **`bloom-up-4`** to **`-1`** (graphics). The bloom chain. With a lens that flares, **`flare-bright`**, **`flare-discs`**, **`lens-flares`**
    and **`lens-flares-up`** (graphics) add to its top level ([lens flares](rendering-effects.md#lens-flares)).
14. **`output`** (graphics). The tonemap into the sRGB swapchain image, with bloom added where the stencil allows; then the colour grade, the
    fade and a cinematic's letterbox; then the game UI's overlay, clipped where RmlUi masks it by a
    stencil of the pass's own ([clipping](ui.md#the-game-ui)), and the dev tools over it. A frame
    with any UI draws the scene into a target of the overlay's instead, lays it under the UI in one of four
    samples a pixel, and resolves that into the swapchain image before the dev tools
    ([edges and layers](ui.md#the-game-ui)).
15. **`debris-readback`** (transfer) copies out where the [debris](rendering-effects.md#debris) is, in a frame with any.
    **`cluster-readback`** (transfer). Copies the grid out for the cluster check, when it is on.
    **`screenshot`** (transfer) copies the swapchain image as the output pass left it, UI included,
    when one is asked for. It is written as a PNG through stb once that frame's fence is waited on,
    or as the renderer finishes (`Finish`), so a run can end on the next frame.

The sky is not a pass of its own. It is one full-screen triangle at depth 0, the far end of the
reversed-Z range, drawn inside the opaque pass and tested against the depth, so it shades only
pixels no surface covered. A separate pass would have to load the target again.

The tonemapper is Khronos PBR Neutral (`assets/shaders/include/tonemap.glsl`). A base colour that shows
one of the display's whites of light shows as authored, and highlights compress towards white without
changing hue. Last of all the colour is moved by under half a step of 8 bits, by a share that differs from pixel to pixel and not with time
(`Dithered` in `include/colour.glsl`), so that a slow gradient shows no bands. A colour that is a step already stays it, and the linear debug views are left alone.

<a id="the-depth-prepass"></a>**The depth prepass** runs every frame
([decided](decisions.md#rendering)), and the opaque pass draws where it laid the depth: each
material's pipeline tests its depth for equal and writes none, an alpha-tested one's with its masked
variant off, cut out by the prepass's depth alone, and with specialisation
constant 1 (`kDepthLaidConstant`) set, so `mesh.frag`, `planet.frag` and `unlit.frag` skip their
fade's discard, which the prepass made already (`MaterialCache::Pipelines`). With no discard and no
coverage of its own, the depth and stencil tests run before the fragment stage, and a surface hidden
behind another is not shaded. On the 5060 Ti at 1920 × 1080 (2026-12-06), with ambient occlusion
off, the frame went from 2.26 to 2.04 ms in the meshlet benchmark, 0.80 to 0.68 ms in `kit`, 0.64
ms either way in `main`, and, Betty's face filling the frame, 3.13 to 2.03 ms, her hair's cards no
longer shaded behind one another
([J59b](kanban/03-done/characters/p2-ft-j59b-a-metahumans-card-hair.md)).

### Views

What the renderer holds of the scene as one camera sees it is a `ViewState` (`render/src/vulkan/ViewState.h`): the images it draws into and
the histories in them, its draws with their levels and fades, the light clusters, the exposure, and the sets that name all of it. What every
view reads is `Renderer`'s: models and materials, the deformed vertices, the ray structures, the particles, the shadow maps and the probes.
The rule for a new effect: what is made from the camera, or kept for the next frame, goes in the view.

A view keeps two of whatever the CPU writes or the next frame reads, and goes from one to the other by its own turns (`ViewState::turn`),
which for a view drawn every frame are the frames in flight.

**A second view** draws what a camera sees onto [a screen](#a-screen-in-the-world): a security camera's picture in another room, a mirror on a
card with no rays, an item in [a panel of the UI](ui.md#a-view-in-a-document). The camera's entity says which (`Scene::ScreenCameraComponent`), and any material that names the screen's place shows it.
The screen's size is the view's. The console's `screen_camera <entity> <place> <camera> <width> <height>` makes one, in the UI for the entity `-`.

- **When.** So many pictures a second, 20 unless the component says, by the presentation's clock; 0 is every frame. It is drawn only while its
  screen is seen, in the window, in the window's UI or on another screen that is seen. Of those that go by a rate only the one furthest behind is drawn in a frame, so
  that several do not fall in the same one. Between pictures the screen shows the last. There are 4 at most; those past them draw nothing,
  logged once.
- **What it has.** Ambient occlusion, by depth and never by rays; reflections by rays and soft shadows only if the component asks. No
  [light shafts](#light-shafts): its haze is seen by its own light. The game's
  effects on the window are not on it: fade, letterbox, lens, a sequence's grade, held exposure. Its exposure is its own.
- **What it shares.** The passes in `m_sharedPasses` run once, for all: deforms, structures, the particles' step, probes, screens. A draw's
  level in the structures, and the level its vertices are deformed at, is the finest any view wants. A structure and a probe volume are placed
  about the window's camera, and `FrameUBO::toShared` is the way there from this one. Only what is near the window's camera is in the
  structures, so a view whose camera is more than half `kRayTracingRange` off has its shadows by maps.
- **What streams** does by whichever view wants it finest: a texture's levels, a model's and its meshlets' pages; and a terrain's clusters about
  the nearer of the window's two halves' cameras.
- **Its pipelines** are the window's view's, layouts included, so one that comes as the game runs waits for none.
- **How it is recorded.** After the window's view is drawn and before its output pass, by a plan of its own of the same passes less the shared
  ones (`PassList::Compile`), with a barrier against everything on either side. So the window's own plan is what it is with no second view,
  and its picture the same to the byte.
- **The window in halves.** While a camera has `Scene::HalfCameraComponent` the window's right half is what it sees, in every frame, and its left
  the active camera's: two players side by side. The window's view is then drawn at half the width, and the output pass draws both. The right
  has what the left has, the fade, the bars, the grade and a held exposure included, but no lens. Both have ambient occlusion by depth, to look alike. Each
  has its own exposure, as each player sees by what is before them. The UI is one, over the whole window; lines and a recorded frame's
  [averaged samples](recording.md) are the left's alone. A pick is through the half the pointer is in. Dividing the window, or making it whole,
  waits for the device once, as a resize does.
- **A view of a view** shows the other's last picture, and one that sees its own screen its own last, so none recurses.
- **What it costs**, roughly, at 2560 x 1440 beside other work (2026-12-29, milliseconds of the GPU):

| | RTX 5070 Ti | RTX 5060 Ti |
| --- | --- | --- |
| The lounge alone | 4.1 | 7.8 |
| With the corridor at 1280 x 720 in every frame | 5.2 | 9.7 |
| The same at 20 a second, a mean frame | 4.2 | 8.0 |
| The ground sample whole | 2.5 | 4.2 |
| In halves | 2.5 | 3.9 |
| A plain room, `scene/item.yaml` | 1.8 | 3.3 |
| With the figure in a panel, 306 x 408 in every frame | 1.95 | 3.5 |

Ambient occlusion is a tenth of a millisecond of the corridor's on the RTX 5070 Ti. The halves have it by depth, which is cheaper than the rays
the whole window has.

### What a new effect keeps to

Three rules (2026-12-27), so that what is planned can be added without taking apart what is built:

1. **Fog lies between the opaque surfaces and the transparent draws.** Light a pass adds to the opaque surfaces, as
   [J49c](kanban/03-done/geometry-and-ray-tracing/p6-ft-j49c-glossy-reflections-denoised.md)'s glossy reflections do, is added
   before the [haze](#haze), or it would shine through it. The transparent draws and particles come after, each asking
   `hazed.glsl` for what is in front of it, as a new program must for itself.
2. **Indirect light is asked for in one place.** A new program or pass takes it from `lighting.glsl`'s and `light_reach.glsl`'s functions and never reads the
   sky's cubes itself, so that [probes](#rooms-lit-by-probes) can stand in for the sky. Only a ray that meets nothing reads them directly.
3. **What moves a vertex says where it was.** It gives the vertex's place last frame by the same function as this frame's, and moves it alike in every
   pass that draws it, so that the depth, the shadows and the [motion](rendering-effects.md#temporal-anti-aliasing) agree. The
   [deform pass](#the-deform-pass) does, and so does [the wind](#plants).

### Collecting and culling

The CPU decides what to draw before recording (`render/Culling.h`, `render/DrawBatches.h`), in
render space and in double precision: a planet's centre may
be ten thousand kilometres off while a structure a hundred metres away is tested against its
horizon.

A mesh is left out of the view when:

- **It is outside the frustum:** its bounding sphere is wholly outside one of the five planes.
  There is no far plane.
- **It is behind a body's horizon.** A body is a sphere shrunk by its level's error, so it is wholly
  inside the mesh it draws, and whatever it hides the mesh hides too (`Occludes`).
- **It is too small to see:** its breadth, the model's radius times its transform's middle scale,
  covers under a pixel at its nearest point (`TooSmallToSee`). So a long thin stroke of paint
  vanishes from afar, while the wide plate it is painted on does not.
- **Its transform's scale is zero**, as a rig's stowed part is.

A model file is a draw for each of its mesh nodes, each placed by its node and culled by its own
mesh's bounds, a morphed one's widened to hold its shapes ([the deform pass](#the-deform-pass)). A
skinned draw's pose can leave those bounds, so it is never culled. A model file's
meshes are not drawn until its rig has placed them within its file.

Each kept draw takes the coarsest level of detail whose geometric error, scaled and projected,
covers no more than the threshold (`SelectLod`): a pixel (`kDefaultLodThreshold`) unless
`IRenderer::SetLodThreshold`, or the console's `lod_threshold`, sets another. A mesh keeps the
level it drew last frame, remembered by its entity and mesh node, while that level's error covers no more than
`kLodHysteresis` (1.25) times the threshold and the next coarser level's more than the threshold
over it, so a draw near a switch's distance changes level once as it passes rather than back and
forth; a level so kept depends on the frames before, such as a first frame drawn at another size.
A procedural shape has five levels, but the box has one; a model file has its file's
([the cooked model](#the-cooked-model)). Draws sharing a model, a level, a material and stencil bits become one
instanced draw, mirrored and unmirrored draws apart: a transform that mirrors (a negative scale) reverses its
triangles' winding, so its batch sets the front face turned with it, dynamic state of every mesh pipeline
(`BatchKey::mirrored`), and its fronts stay drawn and its backs culled. Deformed draws are batched too, each instance reading its own pose's vertices and its own wrinkles'
weights ([the deform pass](#the-deform-pass)), so faces of one material posed apart are one draw. The batches are ordered front to back by their nearest instance, so the depth test
rejects hidden surfaces before they are shaded; ties break by draw index, so the order is the same
every frame.

Each cascade keeps only the casters whose sphere reaches the prism its map shadows (`CastsInto`).
A light is left out when its sphere lies wholly past the grid's far plane (its view depth less its
range past the cluster range, `BeyondClusters`), outside the frustum or behind a body, since every
surface it could light is too. Where [reflections are traced](#reflections-by-rays), whose hits may be out of
the view, all the lights in the rays' range follow the view's in the list, for the hits alone.

#### Still things

What stands where it was put, such as a wood's trees, needs no entity (J192). One `Scene::StillThingsComponent`, on whatever holds the things, has them by model: for each its place, turn and scale from
the holder, as three rows of a transform in 48 bytes (`Scene::StillPlaceOf`). The arrays are shared and never written again.

- **The holder's transform places them all,** so they may ride a ship. They are hidden with it, take a [stand-in's](#a-stand-in-and-what-it-stands-for) place as what is under it does, and are inside its outline and its mask.
- **A model's rig is posed once,** at rest, for all its things (`SceneUpdateSystem`).
- **The CPU can make a draw of each** (`CollectDraws`), before the entities' and in the arrays' order, as it would of an entity of that model under the holder. All after that is one way for both. A draw's part has the thing's place
  among the holder's (`StillPart`), so each is known from frame to frame. Hence at most a million things a holder, and 1,024 mesh nodes a model: one of more is an error in the log and is not drawn.
- **An entity it stays** if it is animated, has a child, a material, a glow, a screen or an outline of its own, or rooms or doors in its model. [Which of a group's parts](scene.md#groups) are still things is the scene's to say.
- **One taken out** keeps its row, as `Scene::kTakenOut`, in a new array: the others keep their places in it, and so what is remembered of them. The GPU's copy is made again without it, before that frame is drawn.

The sample's [wood](sample-game.md#the-wood) is one, and a [cluster's](terrain.md#clusters) groups are the others. What they cost, and why, is on [J192's card](kanban/03-done/rendering/p2-ft-j192-placed-objects-that-cost-nothing-at-rest.md#what-goes-by-the-models).

#### Still things chosen by the GPU

For the view and for each shadow map a compute pass chooses them (`StillRenderer`, `still_things.comp`), and the CPU makes no draw of any, so that the CPU's cost goes by the holders, the models and groups of 64 things. `gpu_stills off` in the console has the CPU do it, whose
picture is the same but for a few pixels in a hundred million: both place a thing by one source (`still_place.glsl`), to the bit, and only its size and distance, which its level goes by, are rounded their own way.

- **Which:** a holder's things of one model, all or none. The CPU keeps those with an outline or a mask, one that mirrors, a model of which any mesh has no meshlets, authored levels or a skin, one whose materials are still loading or are drawn some other way than
  by meshlets, and what is past some 262,000 things a frame.
- **On the device once:** the array as it is, but with things near one another together, so that a group is a small box (`Gather`). It is known by the pointer to the scene's array.
- **Each thing is tested as `WriteInstances` tests a draw:** the view, what hides it over the horizon, its size, then whether it is drawn by its tree's parts, by its pictures or meshlets, or by both. The horizon is that of eight bodies. A recording keeps those just out of the view too, by the same margin as the CPU's draws ([asking ahead](#streaming-meshlets)).
- **What is nearest comes first,** or the prepass draws what is then hidden: in the arrays' order ten thousand trees took it 1.6 ms more of 6. So each group counts its things in 64 shells of distance, ten to a doubling from 8 m, and a running sum over a model's groups shell by
  shell gives each its place, by its distance among those of its group in its shell. No atomic decides one, so a frame is the same every run.
- **It writes what the CPU would,** after the CPU's in the same buffers: instances, motions and indirect draws, so no program that draws knows of it. Where a batch starts is the CPU's to know, and only its count is the device's. How far the things
  [stray](rendering-effects.md#ambient-occlusion-by-rays) from what rays hit is in a buffer beside them, by object ID (`StillLifts`).
- **What is at rest is kept.** While the holders are the last frame's, each whole and where it was, so are the runs (a holder's things of one mesh), their groups' bounds and their order by model, and only where the camera is from them is worked out (`Stays`). One
  holder that comes, goes, moves or fades has them all made again.
- **Object IDs** go on from the CPU's draws; past 65,535 in the view a thing has [none](rendering-effects.md#outlines), which is said once in the log. By the order of the IDs it is the last models' things that go without, near or far.
- **What textures are wanted** is the CPU's own answer, exact, and needs nothing read back: the group that may be nearest is looked through first, and those after it only while they might be nearer (`TexelPixels`).
- **The canopy** has the trees from the arrays, in their order, and only when they come, go or move, or the camera has gone 16 m.
- **A fade** is one a holder's model and not one a thing, whichever way they are drawn.
- **The rays** meet all there are, so the pass writes each thing's instance of the [structure](#ray-tracing) as it looks at it, seen or not, in room `RayScene` leaves after the draws' (`PlacedInstances`): one past their range, or of no volume, has a mask that no ray has. A model's things have one record
  between them, and the budget leaves a holder's things of a model out together.
- **The cascades,** those that a frame draws, are each a view more to the same pass, after the camera's in the same buffer: a thing is drawn whole, by its meshlets, where it reaches into the map or stands sunwards of it, whatever its size, and has no motion or lift. The CPU lays out only the groups that do, and
  the views share the steps' barriers. A map whose things the instances have no room for has none of them in that frame, and the buffer grows for the next, up to what one storage binding holds on the device; past that it is said once.
- **In the stats** the things left out are those of the slot's last frame, and the triangles of far trees' pictures are not counted.
- **Checked.** A test runs the pass and holds what it keeps, its place, last place, dither, scale, stray and draws to the CPU's functions.

### Clustered lights

The grid is 32 x 18 screen tiles times 48 depth slices (`render/Clusters.h`), the slices
exponential in view distance from the near plane to the cluster range. Depth is reversed-Z with an
infinite far plane, so the slices come from view-space distance, never from the depth buffer. Past
the cluster range a surface is lit by the sun, the environment and its own emission only, so a
distant structure's lights are its emissive panels.

The assignment runs one compute invocation per cluster. It tests each light's sphere, and a spot's
cone, against the cluster's bounds, and writes an offset and a count per cluster into one global
light index list. The list's first word is its allocator, from which each cluster reserves its share
with one atomic add. The list holds 32 entries per cluster on average
(`kRendererLightIndicesPerCluster`): a budget for the frame, not a cap on any one cluster. A cluster
whose share no longer fits is marked instead (`kClusterAllLights`) and shades with every light of the
frame, so a frame past the budget costs more and looks the same; the cluster check still fails it.

The rules the grid sets:

- **Every local light has a finite range.** Falloff is inverse-square, windowed to reach zero at the
  range: `(1 - (d/r)^4)^2 / d^2`. Culling a light against a cluster is then exact. A scene file
  that leaves out a light's range is refused.
- **A spot's cone** is an inner and an outer half-angle about the entity's -Z, as glTF's
  `KHR_lights_punctual` has them.
- **The sun is not a cluster light.** It is held in the frame constants and has [shadows](#sun-shadows).
- **Light data lives in storage buffers**, one per frame in flight. The frame's uniform buffer holds
  only the light count and the grid's parameters.
- **One lighting implementation.** Every lit program shades through `lighting.glsl` over
  `brdf.glsl`, glTF's metallic-roughness model with the principled BSDF's lobes over it
  ([the principled lobes](#the-principled-lobes)). No material lights itself its own way. `brdf.glsl`
  and `tonemap.glsl` are in the subset of GLSL that GLM compiles, so the render suite runs the
  shaders' own source as C++ against reference values (`BrdfTests.cpp`,
  `scripts/brdf-reference.py`).

**The cluster check** proves the GPU's assignment right. `clusters.glsl` is written in the same
subset, and `render/Clusters.h` is that source compiled as C++. With
`RendererOptions::clusterCheck` on, as in the smoke test, each frame's grid is read back and
compared, cluster by cluster as a set, with a CPU reference built on it (`CheckClusterAssignment`).
The tolerance is a hundred-thousandth of the largest distance a test involves, with a floor of
10⁻⁴ (`Clusters.cpp`).

### Light units

What gives light is written in the units it is sold and measured in, in scenes, materials, sequences and
components alike:

| What | Field | Unit | To go by |
| --- | --- | --- | --- |
| A lamp | `light: lumens` | lumens, all it gives off | a household bulb 800, a shop's panel 4,000, a floodlight 50,000 and up |
| The sun | `sun: lux` | lux, on what faces it | overcast 1,000 to 10,000, full sun 100,000, in space at the Earth 133,000 |
| The brightest star | `sky: starLux` | lux | |
| The sky's band and nebula | `color` | nits (candelas a square metre), by colour | |
| A glow: `emissive`, an `unlit` program's `color`, a planet's `night` | the parameter's fourth value | nits | a monitor 300, a lit sign 1,000, a fluorescent tube 10,000 |
| A particle's own light | `color`, `colorEnd`: the fourth value | nits | |

A glTF's emission is nits too, its `emissiveFactor` times its `KHR_materials_emissive_strength` (which multiplies a [library
file](#the-material-library)'s glow where there is one, so give the nits in one of the two), as the
extension has it: a model whose emission is left at 1 glows by one nit, which is to say not. What multiplies a light is a plain number and stays so:
`emissiveScale`, a light's animation, a screen's brightness. So do the outlines' and the debug lines' colours, which are marks on the display and no
light: 1 is its white, whatever the exposure.

The formulae, for lumens *Φ*, a distance *d* and what faces the light:

- **Candelas** are lumens over the solid angle they are spread through, *I = Φ / Ω* (`Scene::LightSolidAngle`). A point's is the sphere,
  *4π*. A spot's is what its falloff leaves of its cone. That falloff is the square of how far the way's cosine is from
  the outer half-angle's to the inner's, and a solid angle's step is a step of cosine, so with
  inner half-angle *i* and outer *o* it is **Ω = 2π((1 − cos i) + (cos i − cos o) / 3)**. A spot of the same lumens is therefore brighter the
  narrower it is, as a lamp in a tighter reflector is, and all the light of either adds up to its lumens.
- **Lux** from a lamp are *E = I / d²*, less the [range's window](#clustered-lights). So a point needs *4π E d²* lumens to give *E* at
  *d*: 1,000 lux two metres off is 50,000 lumens. A lumen is of white; the light's colour is a filter over it, and takes its share.
- **By day** a lamp shows only where its lux are a fair share of the sun's. Under the ground sample's sun of 4,000 lux, a warm lamp a metre or so from
  a crate hardly shows at 30,000 lumens, some 2,400 lux, and is plain at 150,000; under a full sun it takes 25 times as many.
- **A shape** spreads its lumens as a matt lamp of one brightness does. A panel is as bright as the cosine to its middle, *Ω = π*; a tube
  as the sine to its length, its ends left out, *Ω = π²*; a ball alike all round, *4π*. Its nits are its candelas over
  the area it shows, and those are what [the fitting's own glow](#light-shapes) is to be.
- **Nits** from a matt surface of albedo *ρ* are *L = ρ E / π*, and the sun's disc is its lux over the solid angle it fills,
  *2π(1 − cos r)*.

The GPU's light list, the frame's constants and the materials' blocks hold these numbers as they are. The sky's cubes alone hold them over
`kNitsPerWhite` (1,000, `assets/shaders/include/exposure.glsl`), since a half float has no room for a sunlit planet, and
`lighting.glsl` multiplies it back.

### Light shapes

A `light` may have the shape of its fitting, a maker's beam profile, or a picture in front of it (J133c). Without them it is
a point, whose highlight is a point's, and is drawn as it always was.

```yaml
    light: {type: point, shape: tube, length: 1.2, lumens: 3400, range: 9}
    light: {type: point, shape: panel, length: 0.6, width: 0.6, lumens: 4000, range: 9}
    light: {type: point, profile: textures/lights/downlight.ktx2, lumens: 1200, range: 8}
    light: {type: spot, pattern: textures/lights/blind/blind-mask.ktx2, lumens: 3000, range: 9, outerConeAngle: 0.5}
```

| Field | Of | What it is |
| --- | --- | --- |
| `shape` | a point light; `ball` a spot's too | `ball`, `tube` or `panel`. A tube lies along the entity's X. A panel lies in its X and Y and shines along its -Z alone |
| `size` | `ball`, `tube` | metres across: 0.1 and 0.026 where it is left out. With no shape it is [the shadow's breadth](#soft-shadows-by-a-lamp) alone |
| `length` | `tube`, `panel` | metres along X, 1.2 where it is left out |
| `width` | `panel` | metres along Y, 0.3 where it is left out |
| `profile` | a point light with no shape or a `ball` | how bright it is each way: [the cook's texture](dense-geometry-and-ray-tracing.md#the-cook) of an `.ies` file. Its axis is the entity's -Z, its 0° along X and 90° along Y |
| `pattern` | a spot, its outer half-angle 1.4 at the most | a texture across the cone, its top towards Y. Its red is what comes through |

- **The lumens are always the light's own.** A shape spreads them over itself, a profile says only which way they go (the cook
  scales it to a mean of 1 over the sphere, so the file's candelas and lumens are not used), and a pattern stops some
  of them: a spot's are those before it.
- **The range** is still from the light's middle, for [the clusters](#clustered-lights), so give a long tube one that
  passes its ends.
- **A light whose picture is loading is dark**; one whose picture failed shines without it, and the log says so.
- **The fitting is not drawn.** What glows is a mesh with an emissive material, as for any lamp, its nits the light's.

**How it is lit** (`light_shapes.glsl`). A point sees a shape as an outline: a panel's four corners; a tube's rectangle, turned to face the point;
a ball's disc as a figure of eight sides, or of sixteen from near by. The light on a matt surface is Lambert's sum over the
outline's edges, cut exactly at the surface's horizon. A highlight is the same sum with the outline bent by the matrix
that turns a cosine into the material's lobe: linearly transformed cosines (Heitz et al., 2016), read from their table
(`LightLobes.h`), times the split sum's scale and bias. One way for all three shapes, and no noise.

**A ball has two levels** (J201), by `render.softShadows`: with [soft shadows](#soft-shadows) on, the sum above; without, the everyday one, a
third of its cost or less. The setting is at once, and a camera that draws to a screen has its own. A tube and a panel have the one.

- **Everyday, light on a matt surface** is a disc's that faces the point, in closed form, with a parabola for where the horizon cuts it.
- **Its highlight** is GGX's lobe laid flat over the half vectors' slopes, of which a disc there takes a share that has a closed form, from the middle to
  the faint skirts that a bright lamp shows on a dark floor. Karis' representative point (2013) was tried first and is not used: with a ball broader than the lobe
  it gives several times too much light, and dimmed to the right amount it loses the skirts.
- **What differs** by eye is next to nothing. With a ball 0.2 m across 0.3 m over a floor of roughness 0.5, one of 0.12 and steel, the worst pixel is 4, 19 and 14 of 255 away. Against points
  summed, over 60,000 views and lamps at random, the two levels are equally near: 10% off in the mean.
- **What a ray hits, and a probe**, are lit at the level of the view, by the same light list: a mirror shows the room beside it, and lit otherwise the two would part.

**Who reads it.** Every reader of a lamp goes through `light_list.glsl`: surfaces, skin, hair, a coat, particles, fire and smoke, and what a ray hits.
The base's highlight, an anisotropic one and a coat's are the shape's. Sheen, what is transmitted, hair and skin's diffusion
take the shape's light as from one way, the one it comes from on the whole, so their highlight is a point's. [Soft shadows](#soft-shadows-by-a-lamp)
draw their rays to places all over the shape, and their blur goes by a disc nearly as large; a hard shadow's ray goes to the middle.

**Limits.**

- Against 180,000 points summed (`LightShapeTests.cpp`), light on a matt surface is within 3% and a highlight within 6%, seen up to 45° or so from
  the normal. Seen along a floor (75°) a dielectric's is up to a third off, and a panel half under a rough metal's horizon is up to 1.9 times
  as bright as it should be: the fit's own error, not the sum's.
- An everyday ball is within 12% of the same points, and 30% seen along a floor, a polished surface's skirts among them. A few degrees off the surface, with the ball half set behind it, its highlight is
  not cut at the horizon and is up to twice as bright as it should be.
- A tube's ends send nothing.
- Where a fitting glows and rays trace reflections, a mirror shows the light's highlight and leaves out as much of the mesh's glow
  (`GlowPastLamps`), sharp or glossy: the two together would be the lamp twice. What glows and is no light's own shape is mirrored whole, and
  so is as much of a fitting as its light is short of at that range. A lamp of no shape still shows [both](#reflections-by-rays).
- A profile is a type C file's, with `TILT=NONE`. A pattern has no colour.

**What it costs.** By light, for a whole view of 2560 x 1440 lit by it, rough figures of the opaque pass taken beside other work (2026-12-29, eight
lights before a wall):

| | RTX 5060 Ti | RTX 5070 Ti |
| --- | --- | --- |
| a plain point or spot | 0.04 ms | 0.02 ms |
| a point with a profile | 0.10 ms | 0.05 ms |
| a spot with a pattern | 0.08 ms | 0.04 ms |
| a tube, a panel | 0.31 ms | 0.15 ms |
| a ball; one near by | 0.51 ms; 0.87 ms | 0.24 ms; 0.40 ms |
| an everyday ball, near by or not | 0.16 ms | 0.08 ms |

So give a range no longer than a fitting needs, and a shape to those whose mirror image or near light is seen.

**A scene with none pays nothing.** The code for shapes and pictures takes registers from every pixel, whichever way it branches: with it in, a plain light
costs a third more. So it is behind a specialisation constant (`kFitsLights`), off until a scene has a light that needs it. Then
the programs that light are built again on the workers (`PipelineCache::FitLights`), and until they are, such a light shines as a plain one. They stay so
for the rest of the run.

The `light-shapes` reference view has all of it, over a floor polished on one side and rough on the other
(`source/test/content/scene/light-shapes.yaml`).

### Rooms lit by probes

What a lamp lights lights what is about it. In a room that is most of what reaches a ceiling, or a wall turned from the lamps. A **probe volume** is a box of points,
the probes, that each hold the light arriving there from every side; a surface in the box is lit by those about it in place of [the sky](#the-environment).
The method is Majercik et al.'s, from "[Dynamic Diffuse Global Illumination with Ray-Traced Irradiance Fields](https://jcgt.org/published/0008/02/01/)" (JCGT 2019) and
"[Scaling Probe-Based Real-Time Dynamic Global Illumination for Production](https://jcgt.org/published/0010/02/01/)" (JCGT 2021).

```yaml
  - id: lounge-room
    transform: {translation: [-1.5, 1.6, -4], scale: [4.5, 1.6, 4]}   # half its sides, from wall to wall
    probes: {spacing: 0.8, margin: 0.3}                               # metres; 1 and 0.3 when left out
```

- **The grid** (`Render::PlaceProbes`) has whole cells as near the spacing as fit, with a probe about the middle of each, so none starts in the wall its box ends at. A volume moves and turns
  with its entity, light and all, for its light is kept by its own axes. 0.5 to 1 m suits a furnished room.
- **A probe** (`probe.glsl`) is two square tiles in two atlases of half floats, each the sphere folded flat: the light over pi on a surface facing each way, 6 x 6 texels, and the mean and mean square of how far off
  what it meets is, 14 x 14, each with an edge of a texel for filtered reads. There are three layers, one read and two worked in, and what [following](#probes-follow) goes by: 10.5 KiB a probe.
- **A surface** (`probes.glsl`) reads the eight probes about it from a quarter of a step off itself, each by how near it is, whether it is before the surface, and how much of the place it sees by its distances. That last is what stops a lit
  room's probes from lighting the dark one next door.
- **What the opaque pass shades is read for in a pass of its own**, `probe-light` (`probe_light.frag`): at half size, of one pixel in each two by two, the nearest and the furthest by turns, from the prepass's depth and normals. It leaves the light as a
  luminance that goes straight with the way a surface faces, true for the normal and where it mirrors, and one colour (`ProbeLightOf`), with the sky's light mixed in where the probes' is not all. A lit program takes two reads of it for its own normal
  and mirror, from the four about it, or where one of those is another surface, from the nearest in depth. The two images are bloom's and depth of field's, which have no use until later. What is drawn see-through, what a ray hits, and [a leaf](#light-through-a-leaf) at its best, whose back is not laid, reads the probes
  itself. The pass runs from the first scene that has a volume.
- **One way in.** `SurroundingIrradiance` and `SurroundingRadiance` give the probes' light where a place has some, so everything lit takes it: surfaces and their coats, hair, skin, glass, particles and smoke, a mirror too rough to be traced, and what a
  reflection's ray hits. The probes know nothing sharper than what falls on a surface, so any lobe of a surface has the light on one that faces where its base mirrors.
- **Between two volumes** the one a place is deeper in has it, and both share it where they are as deep to within the margin. Past a box's edge its light gives way to the sky's over the margin.
  A margin wider than the wall between two rooms has the floor and ceiling by that wall lit a little by both, so give thin walls a small one.
- **Ambient occlusion** counts for less there. The probes' light has most of the darkness of an edge or a corner in it already, so what is left of the light is raised to the power 0.4
  (`AccessPastProbes`), fitted at the edges of the room below. A cup on a table keeps its contact, as near to a thing there is little left to raise.

**They are filled by rays** (`Render::ProbeField`, `probe_fill.comp`), 128 a probe in each of 48 steps, by two programs: one traces them into a buffer of 4 MiB,
the other works the probes' texels out of it. In one program they lost the device ([the faults of others](faults-of-others.md#drivers-and-tools-gone-round)); the second costs [about 0.1 ms a frame](decisions.md#rendering) at `on`. A ray is lit where it ends as a [reflection's](#reflections-by-rays) hit is: by the lamps with their shapes, the sun, what glows, and the last
step's probes, which is a bounce more. The first twelve steps each replace the last, and the rest are averaged. What glows within 2 cm of a lamp's shape is its own fitting, and brings nothing, or
it would count twice. What a ray meets is taken as rough at 0.6 or more: a lamp's highlight on something smooth is met by one ray in hundreds, and the probes were blotched by which. Its light is the same, spread wider.

**Where a probe stands.** As they are filled, one that meets the backs of things with more than a quarter of its rays stands in a wall, and is moved out through the nearest; one nearer to a surface than a fifth of a step is moved off it. Neither
goes further than 0.45 of a step (`BetterShift`). One that finds no way out, or that a door or a crate has swallowed since, is not read, and is again once it is free.

They are filled as a scene loads, behind the fade that waits for them, once its models and textures are in and have been for three frames, so that the rays meet the same levels in every run; when a volume comes within 2 km of the camera or
changes size; and by the console's `fill_probes`. What was shown stays till the new is whole.

<a id="probes-follow"></a>**Then they follow what changes** (`Render::ProbeKeep`), and rest when nothing does:

- **What counts as a change** (`WatchProbes`): a lamp whose range reaches a volume, the sun, or anything drawn within 2 m of one, that moves by 2 mm, turns by a hundredth, or shines or glows by a fiftieth more or less; one that comes, goes or takes
  another material or colour; a joint of a figure that takes it 0.1 m; and the sky's own light. Not a screen's picture, a level of detail, a face, nor a plant that sways: the probes stand too far apart to tell, and a room with plants would never rest.
- **The same rays are asked again.** A probe holds the mean of all its rays, and what the last 128 brought. Those are cast again, and only what they bring otherwise moves the mean (`ProbeFollowed`): more by as much, less by the same
  share. So where nothing changed nothing stirs, however few the rays, and with every lamp out there is no light left. What is shown takes on 0.4 of that a frame, which is a bounce more each time.
- **New rays are asked besides**, slowly, of a quarter of the probes a frame, for the mean to stand on more than those 128 while something goes on changing. How many it stands on is kept, so what has just changed by much takes them on sooner.
- **It ends.** After 40 passes over a volume with no change, and 100 more of new rays for the mean, its probes rest and cost nothing until the next.
- **Which first:** the volume the camera is in, or nearest to, has three quarters of a frame's rays while others wait.
- **Two levels**, and off: `--probe-updates`, or the setting `render.probeUpdates`. `on`, the default, gives 896 probes their rays in a frame, and 224 new ones; `high`, which `--best` has, three rounds of 1,280 and as many new. It follows three
  times as fast, and is sooner smooth after a great change. `off` keeps what was filled.

In the lounge a lamp put out has left a wall at a twentieth of its light in 0.1 s and is gone in 0.3 (`sequence two-rooms-lamps` puts out both rooms' lamps). With a thing turning in the room without end, a patch of the picture goes no
further from frame to frame than in a still one: 2.4 levels of 255 at the most, where plain averaging of new rays had 77.

A device with no ray queries has the sky, as if there were no volumes. The code that reads probes is compiled in only once a scene has a volume, as for [light shapes](#light-shapes).

**Against a path tracer.** `scene/red-wall.yaml` is a white room with one red wall and one lamp. `scripts/red-wall-reference.py` builds the same room from that file in Blender, renders it with Cycles, and compares the engine's frame
with it by parts:

| Part, mean of the three colours, of Cycles' light | By rays, before | By rays | By the screen's samples, before | By samples | Without occlusion |
| --- | --- | --- | --- | --- | --- |
| The red wall, the right wall, the middle of the far one | 1.01 | 1.01 to 1.02 | 1.01 to 1.02 | 1.01 to 1.02 | 1.01 to 1.02 |
| The ceiling | 1.03, 1.04 | 1.05, 1.07 | 1.02, 1.03 | 1.05, 1.07 | 1.07, 1.09 |
| The far wall by the red one, and by the white one | 0.96, 0.98 | 1.02, 1.02 | 0.97, 0.97 | 1.02, 1.02 | 1.06, 1.05 |
| The front of the low box | 0.90 | 0.95 | 0.90 | 0.99 | 1.00 |
| The floor in the tall box's shadow | 0.92 | 1.04 | 0.97 | 1.06 | 1.12 |
| The far corner | 0.87 | 1.01 | 0.87 | 1.01 | 1.08 |
| At the edges: the far wall's top | 0.73 | 1.04 | 0.71 | 1.03 | 1.16 |
| its foot | 0.74 | 0.93 | 0.79 | 0.94 | 1.02 |
| its edge by the right wall | 0.76 | 0.98 | 0.67 | 0.97 | 1.07 |
| the right wall's foot | 0.77 | 0.94 | 0.61 | 0.92 | 1.01 |
| the low box's foot | 0.71 | 0.92 | 0.27 | 1.01 | 1.03 |
| the top right corner | 0.34 | 1.09 | 0.57 | 1.15 | 1.34 |
| A pixel is off by, in the mean | 6.8% | 4.4% | 9.2% | 4.3% | 5.0% |

"Before" is until 2026-12-31, when occlusion took the light [straight off](rendering-effects.md#ambient-occlusion) and whole. All on lavapipe. The largest difference to the eye is the lamp's shadow, which a panel throws soft in Cycles and which here has a hard edge unless
[soft shadows](#soft-shadows-by-a-lamp) are on.

**What it costs**, at 2560 x 1440 in the [two rooms](#two-rooms), rough figures taken beside other work (2026-12-29):

| | 5060 Ti | 5070 Ti |
| --- | --- | --- |
| Reading them, the corridor | 0.26 ms | 0.16 ms |
| The door between | 0.32 ms | 0.17 ms |
| The lounge, whose floor and panes mirror | 0.43 ms | 0.25 ms |
| Its window | 0.17 ms | 0.09 ms |
| Following, the two rooms' 575 probes, `on` | 0.6 ms | 0.4 ms |
| The same, `high` | 1.4 ms | 0.9 ms |
| At rest | 0 | 0 |

Reading is the `probe-light` pass, 0.16 ms on the first card, and the opaque pass over what it takes in the same rooms with no volume. With the eight probes read in the lit programs themselves it was 0.44 to 1.08 ms.
In the corridor all of it is there only since a ray's hit may be on [a leaf](#light-through-a-leaf): with that branch of `HitRadiance` left out, reading comes to nothing, and in the same rooms without a volume the branch costs 0.03 ms. Leaving out the
leaf's own read of the probes there, or any other one part of a leaf's light that was tried, saves nothing. A scene with no volume costs what it did.

Following by proportion comes to 0.9 ms on the first card for as many probes as `on` gives rays in a frame, and 3.2 ms for `high`; more probes take more frames, not more time.

Filling gives up to 2,048 probes their rays in a frame, so a room of up to that many takes 48 frames, 0.8 s at 60 a second. The two rooms' 575 took 0.21 ms of each on the 5060 Ti and 0.10 ms on the 5070 Ti, which by proportion is 0.75 ms for 2,048 on the first. They take 5.9 MiB.

### Two rooms

`source/test/content/scene/two-rooms.yaml` is where the work on interiors is judged (J133): a corridor of six bays, lined within the station kit's hull, and past a door a
lounge of 9 by 8 m with a window on space. `scripts/make-room-models.py` makes its models and textures. Each lamp, seat and table is a [group](scene.md#groups).

- **Its lamps are what such fittings are sold as**, by [shape](#light-shapes): panels of 3,600 and 3,400 lumens, tubes of 1,500 behind a valance, a globe of 2,000. The sun is as it is
  at Saturn, 1,500 lux, for the glass lets all of it in.
- **No lamp stands for the light that bounces**: a [probe volume](#rooms-lit-by-probes) in each room holds it.
- **Its planter** has a weeping fig, a peace lily and three sword ferns in it ([pot plants](#pot-plants)), and the vents under the window's bench send faint dust up through the sun's light.
- **A screen by the lounge's door**, dark until a camera is shown on it, for who is coming down the corridor:
  `screen_camera lounge-screen face corridor-camera 1280 720` ([views](#views)).
- **A short behind the louvres** of the corridor's second bay throws sparks on the deck when it is told to: `cue short service-short` ([particles that land](rendering-effects.md#particles-that-land)).
- **The console's `sequence two-rooms`** walks from the far end of the corridor to the window in 21 s, with a clap in each room to hear [its ring](audio.md#rooms).

Four moments of that walk are reference views (`two-rooms-corridor`, `-door`, `-lounge` and `-window`), and what each costs at 2560 x 1440 is below, by the
[benchmark](build-and-gates.md#benchmark) and without their probes and their plants, whose costs are [above](#rooms-lit-by-probes) and [below](#pot-plants). Rough figures, taken beside other work (2026-12-29). *Everyday* is what a card with ray queries has by default, all shadows, reflections and occlusion by rays; the other is `--best`.

| | 5060 Ti, everyday | its opaque pass | `--best` | 5070 Ti, everyday | its opaque pass | `--best` |
| --- | --- | --- | --- | --- | --- | --- |
| The corridor | 7.9 ms | 3.5 ms | 20.0 ms | 4.2 ms | 1.8 ms | 10.8 ms |
| The door between | 9.5 ms | 5.1 ms | 22.8 ms | 5.0 ms | 2.7 ms | 12.3 ms |
| The lounge | 11.9 ms | 9.0 ms | 23.4 ms | 6.3 ms | 4.7 ms | 12.6 ms |
| Its window | 11.0 ms | 8.4 ms | 20.4 ms | 5.9 ms | 4.4 ms | 10.9 ms |

### Exposure

Nothing that is drawn holds nits. Light is multiplied by the exposure **as it is shaded** (`Exposed` in `frame.glsl`), so the frame, its history and the
passes after are in the display's whites, a frame in full sun fits its half floats, and the output pass only tonemaps. A program or pass that adds
light does the same, once: the lighting's functions return exposed light, and what a program adds of its own it exposes itself.

An exposure is an **exposure value** (EV at ISO 100), as a camera's is. The display's white is **1.2 × 2^EV nits** and the
exposure one over that; one more is half as much light. White at 1,000 nits is EV 9.70 (`Scene::kDefaultExposureValue`), what a scene that gives none is
shown at: the test content's bright interiors and hazy suns. A scene in full sun asks for about 15, a room in the evening 5 to 7.

A scene gives its own (`Scene::ExposureComponent`, one a scene), and what is over it, in order: the console's `exposure <value>`, a
[sequence's shot](animation.md#sequences) by its share of the blend, the scene's. Where its `least` is under its `most` the scene's **adapts** between
them, starting from `value`; otherwise it is fixed, and nothing is metered.

Adapting is the GPU's alone; the CPU is told the value a frame or two later, for the stats:

1. `exposure-meter` counts every second pixel each way of the finished frame into 256 bins by the power of two of its nits. A pixel at the middle
   counts eight times one at a corner. Black, under a thousandth of a nit, is left out: it says nothing of the light.
2. The next frame's `exposure` leaves out the darkest 70% of what was counted and the brightest 2%, and takes the mean power of the rest. So a view of a
   bright hull in black space is metered by the hull, and a dark cabin round a bright windscreen by the windscreen. The value a light meter gives for that is **log2(L / 0.125)**, which shows it
   at about a tenth of white.
3. The exposure value closes on it, held to the scene's range, by a share **1 − e^(−s t)** of what is left in a frame of *t* seconds: *s* is 3 a second towards
   brighter light and 1 towards darker (best guesses, open to change). It never passes what it closes on, and by the frame's own time step, so a fixed-step run is
   the same to the byte. A frame the clock is held in, as a capture's are while it loads, neither counts nor adapts. A new scene, or a changed component, starts at its `value`.

**At [a cut](rendering-effects.md#what-a-cut-is) it settles at once** (the user's choice, 2027-01-01): a cut is no movement of an eye. The shot's first frame is drawn before its light is known, at the last shot's exposure; so once it is metered,
`exposure-cut` finds the value it asks for, and the output pass shows the finished frame multiplied by the ratio of the two (`exposure.shown`, 1 in every other frame), as the lens flares are taken from it. The next frame starts at that value, and adapts from
there. A sequence's shot that says [`exposure: eye`](animation.md#sequences) is left to adapt from the shot before's, for the dazzle of coming out of the dark. `FrameStats::exposureValue` has the new value a frame after the picture does.

**What outlasts a frame was drawn at another exposure**, so it is brought to this one's by the ratio of the two (`exposure.change`) as it is read: temporal anti-aliasing's
history, the glossy reflections' history, and their tiles' spread, which is of squares and takes the ratio's square. A ray's bound is in whites and follows by itself. A new pass that keeps light
from one frame to the next does so too; what keeps a share, a depth or a mask has nothing to do.

### Sun shadows

The sun's shadows are traced [by rays](#sun-shadows-by-rays) where the device can, and drawn by the
cascades otherwise: on a device without ray queries, with the path turned off, and on lavapipe unless asked.

The cascades are four shadow maps (`render/Shadows.h`): the layers of one
2048 x 2048 reversed-depth array image. The view's depth is cut into four slices by the practical
split scheme, a blend of even and logarithmic splits (0.8 towards logarithmic), from the near plane
to the **shadow distance**, 400 m. Past it nothing but [a far hill](#shadows-of-far-hills) shades the sun. The CPU fits the cascades each
frame; `shadows.glsl`, compiled as C++ the same way, selects and samples them.

- **Stable by construction.** A still caster lands on the same texels every frame, however the
  camera moves. Each map covers the bounding sphere of its slice, so its texel size depends only on
  the projection. Its centre is snapped to whole texels in the sun's frame, which is built from the
  system's axes, never the camera's. The snap is measured from the camera's **frame origin**
  (`CameraView::frameOrigin`), the [local frame](glossary.md#local-frame) the camera moves in, and
  taken in double precision; only the render-space-to-map matrix becomes a float.
  `Render::ActiveCameraView` sets that origin to what an orbit camera circles or, for a pilot
  camera, to the entity its vehicle flies by (`Scene::PilotCameraComponent::frame`). A grid fixed
  to the frame's origin would slide under a fast-moving platform and make its shadows' edges crawl.
- **Each map keeps a border** of 4 texels (`kShadowBorderTexels`): half for the snap, 1.5 for the
  filter's taps, the rest for the normal offset.
- **Casters sunwards of a map still shadow it.** The shadow pass clamps depth rather than clipping
  it (`depthClamp`, a required device feature).
- **Acne** is kept off by a slope-scaled depth bias, and by moving each receiver along its normal
  before the lookup: up to 1.5 cascade texels at a surface edge-on to the sun.
- **Lookup.** A fragment selects its cascade by view depth and takes nine bilinear comparison taps a
  texel apart, a 4 x 4 texel neighbourhood. Across the last tenth of each cascade it blends into the
  next, or out of shadow past the last. Each cascade is fitted from the start of the previous one's
  blend band, so the blend's second lookup lands inside its map. The taps name the map's one level
  (`textureLod`, GL_EXT_texture_shadow_lod) and not gradients of nothing, which read the same texels
  for far more time: the frame without rays went at 2560 x 1440 on an RTX 5070 Ti from 1.50 to 1.08 ms
  in the kit, 0.87 to 0.74 with the figures, 2.90 to 2.65 in the two rooms and 1.69 to 1.18 at the
  lake (2026-12-31).
- <a id="close-map"></a>**The close map.** The first cascade spans some 20 m from a 0.1 m near
  plane, a texel of a centimetre or more, coarser than a hair card and as wide as an eyelid. A fifth
  layer covers the view from the near plane to `ShadowSettings::closeDistance`, 1.5 m, held within
  the first cascade, fitted and drawn as a cascade is: with Betty's face filling a 22 degree view, a
  texel of 0.8 mm. A fragment nearer than its end takes it, and blends into the cascades across its
  last tenth; the four cascades are fitted as before, overlapping it, so a frame with nothing within
  1.5 m is unchanged. It is what shadows hair on hair, which turned Betty's backlit hair from a lit
  mass to a rim at its silhouette, and an eyelid on the eye. With her face filling a 1920 × 1080
  frame on the 5070 Ti, it costs the shadow pass 0.034 ms (0.048 to 0.082 ms) and the opaque pass
  0.02 ms (0.778 to 0.797 ms); its lookup in the opaque pass shares the cascades' two call sites, since a
  third cost 0.35 ms in the hair's and skin's larger programs. The `cascades` view shows it in cyan.

**The distance and the blend were measured** (J209, 2026-12-30) at 1280x720, as the root mean square difference of a frame from the same by rays and,
for the lounge, whose lamps rays shadow too, from cascades that end at 25 m:

| Distance, blend | Ground | Truck | Road | Station kit | Lounge |
| --- | --- | --- | --- | --- | --- |
| 400 m, 0.8 (kept) | 0.0062 | 0.0121 | 0.0004 | 0.0336 | 0.0256 |
| 400 m, 0.9 | 0.0068 | 0.0132 | 0.0005 | 0.0368 | 0.0146 |
| 400 m, 0.95 | 0.0065 | 0.0126 | 0.0011 | 0.0378 | 0.0103 |
| 200 m, 0.8 | 0.0078 | 0.0132 | 0.0005 | 0.0370 | 0.0145 |
| 200 m, 0.9 | 0.0077 | 0.0128 | 0.0008 | 0.0383 | 0.0117 |

A shorter distance is worse out of doors, where it takes far shadows away. A blend of 0.9 ends the first cascade at 11 m and not 21, so a room's shadows
are plainly sharper, but what is some 25 to 45 m off is coarser. The hall's sun does not reach what its view shows.

#### Sun shadows by rays

One ray towards the sun from each lit fragment, opaque and ended at the first thing it hits, so the
shadow is hard-edged (J44), unless the player asks for [soft ones](#soft-shadows). Each lit program has a variant of its own, built with `RAY_QUERY` and named after it with
`_rays` (`kRayVariantSuffix`), whose `SunShadow` in `light_reach.glsl` traces (`rays.glsl`'s
`LightBlocked`) where the plain one samples the maps; it is used for a material whose program has one in
the same mount as its fragment stage, and a program without, as a mod's may be, is lit unshadowed and
logged at debug level. A trace is most of such a program, inlined at every place that makes one, and costs time
in each pixel it draws whether the pixel traces or not, so the sun, its light through skin, the local lights and
the rays that follow each are [one loop about one trace](decisions.md#rendering) (`TraceLights`, `ReachByRays`).
While a frame traces, no cascade is drawn, cleared or read, and the [close map](#close-map) only for the hair and
skin it reaches:

- <a id="close-map-with-rays"></a>**Hair and skin** within the close map take the sun from it as they do without rays:
  its filtered shadow, hair's depth and skin's spread (`SunReachByMaps`). It is softer than a ray's, as light is that
  scatters in both, it is what a MetaHuman was matched to Unreal with, and rays through her cards cost several
  times as much. Across its last tenth it gives way to the ray. What it shadows it by is all that the ray
  sees and more, since casters any distance sunwards are drawn into it; but a body is its mesh there and a sphere to the ray.
  Everything else keeps the ray, the shirt beside the neck and the wall behind. The map is drawn
  only in a frame where something of `mesh`'s `skin` or `hair` variant is nearer than its end
  (`Renderer::CloseMapReaches`), so any other costs what it did. Nearness is by bounds, doubled for a skinned model
  as its pose may leave them, so a figure somewhat past the end has the map drawn and unread.

- **The path** is `DevicePaths::rayShadows`, on the ray-tracing path, turned on or off by
  `--ray-shadows` and `--no-ray-shadows` or the setting `render.rayShadows`, and logged as [the
  others](#the-device-and-its-capabilities) are. It is on unless turned off, except on a CPU
  device, where only `--ray-shadows` turns it on. The log says what a scene's sun shadows are by as that changes, and why; `FrameStats::raySun`,
  the Renderer panel and the benchmark's report say it too.
- **A frame that keeps the cascades:** one that shows the `cascades` view.
- **What casts** is [what is traced](#ray-tracing): opaque draws within 2 km of the camera, in view or
  not, that the geometry budget has not left out; one left out is drawn, and shadowed, but casts
  nothing. The cascades take casters any distance sunwards. **Bodies** are tested as spheres, those that
  may stand between the sun and anything within the range (`MayShade`), from a buffer in the rays' set:
  so a planet or a moon shadows a ship, as its mesh does in the cascades, its edge as hard.
- **What receives** is everything within 2 km, where the cascades end at 400 m, the shadow fading out
  over the last tenth, past which there are [the hills'](#shadows-of-far-hills): opaque surfaces, planets, glass, refracting and blended ones, and particles,
  whose fragments each trace a ray from the particle's own place.
- **Where the ray starts.** A draw may be rasterised at one level of detail, or by a cut of its
  meshlets, and traced at another, so its two surfaces cross. The ray starts off the surface, along the
  vertices' normal on the side lit, by the sum of: how far the two levels stray from the finest, as [the
  cook measured it](#the-cooked-model) (`RayStray`), nothing where they are the same triangles, as for a
  draw that deforms; a pixel's breadth, and three times the threshold a cut of meshlets is chosen by,
  for each metre of distance; and how far the smooth surface the vertices' normals describe stands off
  the flat triangle (`LeaveSurface`), without which a coarse round mesh is shadowed triangle by triangle
  where the light grazes it. That last fades out as the sun rises to a sine of 0.25 over the triangle
  (`kBulgeSine`), where its neighbours cannot shadow it: the shadows on a flat face whose vertices'
  normals are bent would be bent with them. A caster nearer the surface than that casts nothing on it,
  and a shadow's edge has the shape of the level traced, which [`rayTracingError`](#the-cooked-model)
  sets.
- **Skin.** Its softer, coloured edge takes a second ray, lifted by the widest scattering radius, only
  where the first was stopped. Past the terminator both start from where the light would leave the ball
  the surface turns away as (`SkinChord`), and the light through flesh traces one from past the flesh.

It costs the `acceleration-structures` pass and the structures' memory in every frame with a sun, and spares more
time than it costs in nearly every scene [measured](dense-geometry-and-ray-tracing.md#performance-budgets). The structures
take their share of the [geometry budget](#the-geometry-budget) before the finer levels do; the maps
stay allocated for the frames that use them; and each material's pipelines are built twice, as it loads.
The `*-sun-rays` reference views draw the benches so, each beside the same view by the cascades, and
`eclipse` a moon's shadow.

#### Soft shadows

The sun is a disc, so a shadow by it is sharp where it starts and widens with the distance to what casts it. Where
the player asks for it (`render.softShadows`, `--soft-shadows`; off by default) the opaque surfaces take the sun
so (J49b), on [the path above](#sun-shadows-by-rays), by the motion and jitter of
[temporal anti-aliasing](rendering-effects.md#temporal-anti-aliasing). Its arithmetic is `soft_shadows.glsl`, which the tests
compile as C++. Five passes, between the ambient occlusion and the opaque pass:

1. **`shadow-rays`**: one ray a pixel, to a place in the disc that is another each frame, in turns of 32, and another
   in each pixel, so a tile's rays in a frame are over the whole disc. It keeps the light, and from how far off the
   ray was stopped how wide the shadow's edge is there. It starts where a hard shadow's would
   ([where the ray starts](#sun-shadows-by-rays)), which the depth prepass works out and leaves in its normals' alpha, floats in a
   frame that may need it. Beside the ray it leaves the history there, for the next pass to hold it against.
2. **`shadow-change`**: for each tile of 8 by 8 pixels, whether its rays are further from the history than chance has
   them (`ShadowEvidence`), and how wide the edges there are. It keeps how far and not which way (`TileChange`): the next pass reads between
   the tiles, and where a thin shadow moves, one tile grows darker as the one beside it grows lighter.
3. **`shadow-history`**: each pixel's mean light, over up to 32 frames where it is still and 12 where it moves, less
   where its tile has changed. Each texel holds its surface's depth, and is read for no other surface.
4. **`shadow-blur-across`**, **`shadow-blur`**: as wide as the shadow's edge while the history is young, and nothing
   once it is whole: the rays taken are then the edge's own shape.

The lit programs read the mask that leaves in place of tracing (`readsSunMask`). What the mask is not of keeps its
own hard ray: glass and blended surfaces, particles, and light that comes through a surface; hair and skin in the
close map keep that. So does every surface in a scene's first frame, and in one with the clock held. An edge is never wider than 32 pixels (`kMostShadowBlur`, either way of its middle).

While a [level of detail](#collecting-and-culling) fades into another whose rays start elsewhere, a shadow that differs
between the two fades with it, and a few single pixels may show for some six frames more.

At 1440p its images take 64 MiB of the device's memory or so, a fifth of it the prepass's wider normals; none is
made where the path is off. The `soft-shadows` reference view draws a bench of it, and `view sun-shadow` the mask.

#### Soft shadows by a lamp

A local light that [casts](#local-shadows-by-rays) and has a `size` (`Scene::LightComponent`, metres across, 0 by default) is a
ball that wide, so the edge of a shadow by it widens with that and with how near the caster is to it (J132). It
is by the setting, the history and the passes of [the sun's](#soft-shadows), run again for it after them; three are built
again with `LAMP`, `shadow_rays_lamp`, `shadow_history_lamp` and `shadow_blur_lamp`. A frame with no such light in view
runs none of them, and draws as it did to the byte.

- **One lamp a pixel** has a mask, as a denoiser wants each light's shadow by itself: of those with a size, the one that sends the
  surface most light, by its intensity, distance, cone and the vertices' normal (`FindLamp`). It is chosen by the
  surface and the lights alone, so the camera moves nothing. Every other light keeps its hard ray.
- **Where the choice changes there is no line.** As the next lamp's light comes to more than half of the strongest's, the soft
  shadow gives way to the hard one, which is all there is where the two are equal (`LampSoftness`): there both lamps
  are hard, on either side. A pixel between pays for the mask and the ray.
- **No lamp's history is read for another.** Each texel's lamp is kept beside its history by the light's number, which is
  its entity's (`GpuLight::lamp`), and neither the history nor the blur crosses from one to another.
- **The ray** goes to a place in the disc the lamp shows the surface, and ends 0.25 m short of it as the hard one does. It starts
  where the hard one does too: which way the lamp is, the prepass does not know, so it leaves what the start is worked out by
  beside the object's ID (`PackLeave`), in a frame that may need it.
- **An edge that is wide on the screen** stays blurred by a quarter of its width once its history is whole (`kSettledBlur`),
  as 32 places in the lamp show as grain across much of a view.
- **Skin** facing the lamp takes the mask and its own ray too, whose light round what stops it near by (the fold of a lid) the mask
  has not; past the terminator, only its ray. **Hair, what transmits light, glass, blended surfaces and
  particles** keep the hard ray, and so does what a mirror shows.
- **If the chosen lamp is not among the four** nearest that cast, it is unshadowed there, as [it would be hard](#local-shadows-by-rays).

`FrameStats::softLights`, the Renderer panel and the benchmark's report say when it is on. At 1440p its images take
another 74 MiB or so, made with the sun's: the lamps' histories, which lamp each is of, its mask, and the wider object IDs. The `lamps-soft` reference view draws
the `lamps` bench by it.

#### Shadows of far hills

A terrain's hills shade what is further from them than rays or the cascades reach, at sunset most of all (J136l,
`Render::FarHills`, `far_hills.glsl`). One map of the whole field holds, for each square of 16 m, the height below which it is
in shadow and how far off the hill is that throws it, as The Witcher 3 and Red Dead Redemption 2 [do](terrain.md#light).

- **What is shaded** is whatever stands there and not the ground alone, by its own height: every lit surface, a particle, a puff of smoke,
  what a mirror's ray meets, and the haze a [shaft](#light-shafts) is in. A tower has its foot in the shadow and its top in the sun.
- **What casts** is the ground alone, by its mean height in each square (`Geometry::TerrainRelief`), which the cook writes in the
  terrain's index. A bridge, a tree or a landform far off casts nothing, and ground cooked before there was a relief has no such shadow. A
  running game reads the index as it starts, so ground sculpted since throws the shadow it threw then.
- **The edge** is as soft as the sun is broad at that distance: 46 m from light to dark at 5 km. The least is 2 m, about what so coarse a height
  is out by.
- **No line where the others end.** It comes in between 0.8 and 0.9 of their reach (1.6 to 1.8 km by rays, 320 to 360 m by the cascades), where they are
  still whole, and it multiplies them, so over the change a place has both, which agree.
- **Nearer the camera** a hill past the rays' reach still shades a place: by the map, since no ray meets it. A hill the rays do meet is
  theirs. The map holds only the highest shadow over a place, which is enough: what is under a lower one is under that too. The cascades take casters any distance
  sunwards, so within their reach they need none of it.
- **It is made of lines** away from the sun, one for each square across the field, each carrying the highest shadow it has met and
  letting it fall as the sun is high. So a square costs the same however low the sun is, where marching from each would cost by the length of the shadows,
  and nothing blurs on its way, as it would if each square asked the one before it.
- **As the sun moves** 32 rows are made a frame on the CPU, some 0.1 ms, so a field of 8 km is made anew in 16 frames, and what is drawn goes evenly from the last whole
  map to the next, over as many again: from the light by one to the light by the other, for between their heights a shadow's edge hurries and then waits. Each is made for where the sun will be when it is drawn alone, so the shadow keeps with the sun and does not
  step. A sun that turns by three degrees at once has the whole map in that frame; one that stands still costs nothing, nor does one that has moved by less
  than a hundredth of its disc.
- **Nothing is looked up,** and the frame is the same to the byte, in a scene with no terrain; under a sun high enough that no hill shades another; and where all of the terrain is
  within 0.8 of the other shadows' reach, as the ground sample's is by rays.
- **Where a far hill stands in the sun's way** no ray is traced towards it.

8 km has squares of 16 m; 16 km would have 32 (`Geometry::kMostReliefSide`). The image is two layers of 512 by 512, 2 MiB, made with the
renderer. A scene's first terrain alone has one. The haze outside the light shafts' grid, and a planet's air, are lit as if there were no
hill: along a way through them it would have to be asked many times over, and not once.

### Local shadows by rays

A point or spot light that asks to (`castsShadows` on `Scene::LightComponent`, false by default) is shadowed
by one ray from each lit fragment to it and no further, hard-edged as [the sun's](#sun-shadows-by-rays) unless [it has a
size](#soft-shadows-by-a-lamp), in the
same programs' `_rays` variants and on the same path and settings (J45). There is no other way to draw them:
where a frame does not trace, the light shines through everything, as one that does not ask always does.

- **At most four a fragment** (`kShadowedLightsPerPixel`, `clusters.glsl`), whatever a scene asks: the nearest of
  those that cast and reach it. **The rest light it unshadowed**, so a light past the bound leaks rather than
  goes out. A blended surface's fragments and a particle's each have four of their own.
- **Which four** depends on the point and the lights alone, never the camera, so nothing flickers as it moves.
  Only a light that may reach the point is counted: within its range and cone, not wholly dimmed, and above
  the horizon of the vertices' normal, not of the shaded one, which a normal map and the view bend. One below
  that horizon has the surface itself in its way, and is dark without a ray. Skin, hair and what transmits light
  are lit from behind too, so for them, as for particles, every light in reach is counted. Of two as near, to a
  two-thousandth of the distance, the first in the light list is taken (`kNearerLight`), or two lamps on one mast
  would speckle between them by rounding.
- **The lamp itself.** The ray ends 0.25 m short of the light (`kLampRadius`), so a lamp's glass, its bulb or the
  box of a small floodlight about its origin does not shadow it; nor does anything else so near. A larger
  housing is a rule of scenes: its light stands at its opening, or outside it.
- **Where it starts** is as the sun's ray does, by the levels' stray, the pixel's breadth and, where the light
  grazes the triangle, the smooth surface (`RayStart`).
- **What casts, and on what,** is as for the sun's rays: what is within 2 km of the camera, bodies as spheres.
  Glass [tints it](#coloured-shadows).
- **Skin** takes the one ray for all of a light: from past the flesh for a light behind it, so what comes round
  the terminator and through an ear is shadowed by what stands beyond them. The edge of a shadow on it is
  not coloured as the sun's is, which takes a second ray. Hair, and skin under hair, are as [in the
  sun](#rays-through-cut-outs).
- **The `cascades` view** leaves the local lights unshadowed.
- **With no sun** the structures are built for the lights alone, for as long as one that casts has any of its
  reach within 2 km, in view or not, so they are not made again as the camera turns. With neither a sun nor such
  a light nothing is built and nothing traced.
- **What is said.** The log has what the local lights' shadows are by as that changes, and why there are none,
  once a light asks; `FrameStats::castingLights` and `rayLights`, the Renderer panel and the benchmark's report
  say it too, and `view shadow-rays` shows each pixel's count.

#### Coloured shadows

Light through coloured glass throws its colour, through smoked glass a grey, and through clear glass nearly all of itself (J209), for the sun and
the lamps, where [their shadows are by rays](#sun-shadows-by-rays). It is the shadow's own ray that finds it.

- **What tints.** The transparent primitives whose material lets some light through and takes some of it (`Geometry::TintsLight`): of a program whose
  `hit` is `Pane`, as `glass`, by its tint from both sides; and of `mesh`, by what covers and what transmits (`panes.glsl`), its volume's colour
  over its thickness with it, from the sides that are drawn. So a light reaches a place as a camera there would see the lamp through the pane. A sheet is
  [a whole pane](rendering-effects.md#transparency), its tint once; a box of glass is two, its tint twice. Not in it: the light a pane mirrors, a twentieth but where it grazes, and the light a volume bends together.
- **How.** A model's panes are a structure and an instance of their own, with a mask that only a light's ray asks for (`kLightInstances`), so no
  other ray meets them. The ray steps through them as candidates and multiplies its light by each one's share, up to eight (`kMostPanes`), past which the
  light goes on as it is; under a 250th of it left (`kLeastTinted`), it is stopped.
- **A plain pane's share is worked out by the processor** (`PlainPane`), once a frame, and is in its geometry's record in place of the material's block.
  Only one with a texture, its vertices' colours or an alpha test is read by the ray, and the programs hold that code only in a scene that has one.
- **A scene with none pays nothing a frame.** The loop is behind specialisation constants (`kFitsPanes`, `kFitsPanePictures`), off until a scene has a pane, and
  such a scene's frames are the same to the byte. Compute programs are not told of either, so those that fill the probes hold the loop in every scene.
- **With [soft shadows](#soft-shadows)** the masks hold what stops light alone, and one more ray, which meets panes and nothing else, has the colour. A solid
  thing's shadow is soft over it, but the colour's own edge is hard, as where a ball of glass stands free. In a window it lies under the frame's shadow.
- **[Bounced light](#rooms-lit-by-probes) takes it too.** What fills the probes lights what its rays hit by rays that meet panes (`TINTED_HITS`), so a room behind
  red glass is lit red about its corners, by either way of filling them, and where the frame's own shadows are by maps as well.
- **What takes no colour:** the light in [fog](#fog-placed-by-hand) and [light shafts](#light-shafts) (`NO_PANES`), and the light on what
  [a mirror shows](#reflections-by-rays), all of which have panes let everything by, as they did.
- **A device with no rays** has no coloured shadows: a shadow map holds one depth.
- **What it costs** (RTX 5070 Ti, 2560x1440, all by rays, medians of three runs beside other work, 2026-12-31): in the lounge, whose window is clear glass, a
  frame takes 0.09 ms more (7.65 to 7.74), and at the window 0.20 (7.36 to 7.55), or 0.33 with soft shadows (8.79 to 9.12). With no pane met, 0.06 and 0.09
  were the code alone, before the last of it was saved. Red glass costs what clear does. On the RTX 5060 Ti 0.18 ms in the lounge (14.48 to 14.66) and 0.41 at the window (13.95 to 14.36), at a load of 16 to 27.

The `stained` reference view is a window of six panes and a lamp through a ball of glass, and `stained-soft` the same with soft shadows.

The `lamps-rays` reference view is a spot's shadows and `lamps` the same with nothing traced; `lamps-all-rays`
is twelve lights that all cast, and `lamps-all-count` its rays a pixel.

### Reflections by rays

A smooth surface mirrors the scene by one ray along its reflection, to the nearest thing drawn, in place of
what [the environment](#the-environment)'s cube has there (J47; `reflections.glsl`). `mesh`, `mesh_triplanar`
and `glass` do, opaque, blended and refracting alike, in the `_rays` variants that take [the sun's shadow by a
ray](#sun-shadows-by-rays). What is mirrored so is sharp, whatever the roughness says; [glossy
reflections](#glossy-reflections), which the player may ask for, blur it by that and reach rougher surfaces.

- **The path** is `DevicePaths::rayReflections`, on the ray-traced shadows' path, whose programs trace it:
  `--ray-reflections` and `--no-ray-reflections`, or the setting `render.rayReflections`, off on a CPU device
  without the first, and logged as [the others](#the-device-and-its-capabilities) are. The log says what the reflections
  are by as that changes, and why; `FrameStats::rayReflections`, the Renderer panel and the benchmark's report say
  it too. While it is on the structures are built in every frame, a sun or none.
- **The cut-off** is a material's: `reflectionRoughness`, 0.3 by default. A surface up to half as rough takes the
  ray's answer whole, and from there gives way evenly to the cube, so a roughness map crosses it with no line. At 0
  the material traces nothing. **A material that never mirrors** (`Geometry::MayMirror`) is drawn by a program built
  without the reflections, by specialisation constant 3 (`kMirrorsConstant`), about a quarter of the size with them:
  one with no clear coat whose roughness, by no map and never animated, is at the cut-off or over, which looks the
  same, and all hair, and skin but an eye's, which look the same but where skin is very smooth. An anisotropic lobe
  counts as rough as it is where it is roughest, so brushed metal keeps the cube.
- **Energy.** The ray's answer takes the place of the cube's radiance and nothing else: the split sum's reflectance,
  the coat's weight and what each leaves the lobe beneath are as they were. The ray has met what stands in the way,
  so [ambient occlusion](rendering-effects.md#ambient-occlusion) no longer dims what is traced; the material's own
  occlusion map, whose cavities no ray sees, still does. The sun's and the lights' highlights are the lit surface's
  own, as before, and the cube has no sun in it, so neither counts twice; nor does [a lamp with a shape](#light-shapes). Of one with none the
  glowing mesh and the light's highlight are both seen, as they are without rays.
- **Clear coat** traces a ray of its own along its own normal, so a coated surface whose base is smooth too traces
  two. Sheen and hair have no mirror and keep the sky. An eye reflects at its cornea; other skin mirrors the
  cube alone. A planet's surface mirrors the cube alone.
- **Where the ray starts** is where [the shadows'](#sun-shadows-by-rays) do (`RayStart`): off the surface by the
  levels' stray and a few pixels' breadth. Where something stands on the surface that start may be inside it: a first
  hit on a back face has the way from the surface to the start traced too, and what is met there is what is mirrored,
  or every contact in a mirror would have a dark line round it. That way begins a twentieth of itself off the surface (`kOwnTriangle`), past
  the surface's own triangle. A normal map may send the reflection into the triangle
  it leaves, and it is turned back up out of its plane.
- **At a hit** the surface is lit as plain metallic roughness, with its textures and normal map, by the sun with a
  shadow ray of its own, the local lights, the environment and its glow, the draw's own `emissiveScale` and
  [screen](#a-screen-in-the-world) included. Its own mirror is the cube, so a mirror seen in a mirror shows no room. The program's descriptor says how it is read (`hit`, `Geometry::ProgramHit`):
  `Surface` by `mesh`'s layout, `Triplanar`, `Glow` for `unlit`, `Ground`, a terrain's [far image](terrain.md#far-off), or without one its strongest material there laid flat, and never the blend, and `Plain`, the default for a game's own
  program, by its first colour alone, matt.
- **The local lights at a hit** are all that reach it (J128), by the functions a surface seen directly is lit by
  (`LocalLighting`, `LocalRay`), so a mirror shows a room as it is lit. None is chosen over another:
  each fades to nothing at its range and its cone's edge, so none jumps as the camera or a lamp moves. Those that
  cast are shadowed by [the same rule](#local-shadows-by-rays), a ray each for the nearest four, which depends on
  the point alone, so a mirror shows the shadows the surface has. A hit is often out of the view, which the clusters
  do not cover: every light whose reach comes within 2 km of the camera follows the view's in the light list, in one
  order whichever way the camera turns, and each hit walks them all, a distance test for one out of reach. The cube
  has the sky and the bodies in it and no lamp, so no light counts twice.
- **The texture's level** at a hit is by the breadth of what the pixel sees there: the pixel's own, twice what the
  surface's normal turns across it, and the lobe's, over the distance. Edges have no such filter, so what is thinner
  than a pixel in the mirror breaks into dots, and crawls as the camera moves.
- **A miss** is the cube's radiance along the ray, at the surface's roughness. **Bodies** are in the cube and not in
  the structures, so a hit past one is the cube's too.
- **What is mirrored** is [what is traced](#ray-tracing): what the geometry budget leaves out of the structures is
  missing from every mirror, as are glass, particles and lines; everything ends 2 km from the camera, fading out over
  the last tenth of it. What is seen only in a mirror is at its ray level, its textures at the levels loaded for
  where it is, and a screen out of view keeps its last picture.

The `reflections` reference view is their bench, `polished-hull-rays` a station in a hull, `canopy-rays` glass and
`eye-window-rays` a cornea, each beside the same without; `interior-polished-rays` is a room lit by lamps in its own
floor and a mirror ball, and `interior-polished-ball-rays` the ball close by.

#### Glossy reflections

A rough surface mirrors what is about it blurred, and the less the nearer it is. Where the player asks for it
(`render.glossyReflections`, `--glossy-reflections`; `on` or `high`, off by default) the opaque surfaces between the roughness one
sharp ray is right for and the cube mirror the scene so (J49c), on [the path above](#reflections-by-rays), by the motion and
jitter of [temporal anti-aliasing](rendering-effects.md#temporal-anti-aliasing). Its arithmetic is `glossy.glsl`, which the
tests compile as C++.

**What each roughness mirrors by**, as shares of the material's `reflectionRoughness` (0.3 by default), each eased into the
next so that a roughness map crosses them with no line:

| Roughness | At the default | By |
| --- | --- | --- |
| Up to half (`kMirroredWhole`) | 0.15 | One sharp ray, in the lit program, as without the setting |
| To three quarters (`kLobeWhole`) | 0.225 | Rays spread ever further over the surface's lobe |
| To three quarters of the reach (`kGlossyWhole`) | 0.45 | Rays over the whole lobe |
| To the reach | 0.6 | Those, giving way to the cube |

**The two levels** are one set of programs and passes with other numbers (`GlossyQuality`), so what either shows is of the same shape
and brightness; switching between them starts the history afresh:

| Level | Rays in a frame | The history and its first blur | The blur's taps, either side |
| --- | --- | --- | --- |
| `on` | One for each two by two pixels, another of them each frame | A texel for each ray | 3 |
| `high` | One a pixel | A texel a pixel | 6 |

The opaque pass draws what leaves a glossy reflection first, by a third build of its program (`_glossy`,
`kGlossyVariantSuffix`), which traces nothing for it: it leaves out the reflection and writes, in two images of the pass's
own, the shaded normal, the roughness, how far off the surface a ray starts, and the weight the reflection has
there, its reflectance and occlusion. Five passes follow, before anything reads the frame or is drawn over it:

1. **`glossy-rays`**: the level's rays, each along the lobe's visible normals (`LobeNormal`), to a place in it that is another each
   frame and another in each pixel, by [the soft shadows'](#soft-shadows) sequence. What it meets is lit as [any reflection's
   hit](#reflections-by-rays) is, but that a highlight there sharper than the lobe is lit as the whole lobe sees it, as broad as
   the lobe and from its middle: few of the lobe's rays would find it, and each would be a spark (a path made rougher where
   it is hard to find: Pharr, Jakob and Humphreys, *Physically Based Rendering*, 4th ed., 2023, 13.4.1). It keeps the light
   without the weight, so that no texture is blurred, and how far off the thing met is seen to be.
2. **`glossy-change`**: for each tile of 8 by 8 pixels, how far its rays are from the history on the mean, how much one of them
   differs from it by chance, which is kept from frame to frame, and how many there are: every ray of the frame, in the display's
   whites, what is kept brought to the frame's exposure.
3. **`glossy-history`**: each texel's mean, its neighbours' rays among its own where the lobe is wider than a pixel; over up
   to 32 frames where it is still and 16 where it moves, and over as few as the tiles about say it is worth (`GlossyWorth`):
   all of them up to 2.75 times what chance makes of so many rays, then steeply fewer, seven at 2.8 times, one at 3 and none
   from 3.1. The numbers are tuned by the tests, and the rays are counted as if each were alone, which neighbours' are not
   quite: it is a measure and no level of confidence. A history is held to what a ray may be at the frame's exposure. The last frame's is read from
   where the reflection was, by how far behind the surface it stands, giving way to where the surface was as the roughness grows
   (`FollowedShare`); and never for a surface of another depth, normal or roughness. A texel of `on` that lies on an edge has
   its ray from one surface in one frame and from the other in the next: it takes the history of the texels about it that are
   of its own.
4. **`glossy-blur-across`**, **`glossy-blur`**: as wide as half the lobe is on the screen, by the roughness and how far off
   what is mirrored is, or as eight pixels where the history is all noise and the lobe narrower (`kNoisyGlossyBlur`), and
   narrower as the noise goes (`GlossyNoise`: how much the tile's rays differ, against the light and the frames the history
   has, which the blur is tuned by and is no estimate of the error left); never over an edge in the depth, the normal or the
   roughness. Where a texel is for more than a
   pixel its few taps are moved a little further on in each pixel and frame, or they would weave the noise into a cloth, and the
   second (built again with `BETWEEN`) finds each pixel's light among the texels about it of its own surface, and lays nothing
   over a pixel none of whose four holds anything in that frame: a strip a pixel wide has its reflection at `on` in the frames
   its own pixel's ray is traced. The second lays the reflection over the frame by its weight, and leaves in the frame's alpha [how far behind the
   surface it stands](rendering-effects.md#temporal-anti-aliasing).

- **A bright small thing** would be sparks, so a ray counts for no more than sixteen times the display's white (`kMostGlossyLight`). What
  is brighter loses the rest: a lamp's glowing mesh of a hundred whites is mirrored at a sixth of its light. The highlight
  its light has on the surface is the lit surface's own, and loses nothing.
- **What keeps the sharp ray or the cube**: the clear coat, whose ray stays sharp under its own cut-off; blended surfaces, glass and
  particles; hair, and skin but an eye's; an anisotropic lobe; and every surface in a scene's first frame, in one with the clock
  held, and in one that shows a debug view of its own.
- **What pays**: a material that is never rough enough, or always rougher than the reach (`Geometry::MayMirror`), is drawn as without the
  setting, and a frame that shows no other runs none of the passes and is the same to the byte.
- **What moves** at once is all but gone from where it was within eight frames, to a thirtieth of its light. **What keeps moving**
  leaves little: behind a white plate that slides past a mirror of roughness 0.45 at a tenth of a metre a frame there is 0.07 of
  the display's white more than once it has stood, on the mean down its edge, at `on` and 0.04 at `high`, and 0.15 and 0.07 at
  the worst pixel, where 0.65 is the plate. That is on one of the four turns a ray has at `on`: over seven frames to stop at,
  a whole 1920 by 1080 frame each, the mean was 0.05 to 0.11 at `on`, and 0.03 to 0.05 at `high` (2026-12-27). The card asked for 0.08 and 0.05 and the first test put them to every pixel; the
  tests now hold the mean down the edge to them and a pixel to twice that, so the worst pixel is over the figures first asked
  ([J49c](kanban/03-done/geometry-and-ray-tracing/p6-ft-j49c-glossy-reflections-denoised.md)).
- **What is left of the noise**: a lamp's highlight in something polished, seen in something rough, is met by few rays and shows as faint
  blotches that come and go, by three to five of the display's 255 steps at either level, as at the foot of the benches' walls; and
  a dark wall lit by a small lamp has streaks of about one. Small faces are a little uneven at `on`.
- **The nearest a thing stands** to a rough mirror, its reflection's edge is a few pixels wide where it should be sharp.
- **The sky's stars** are squares in a smooth wall with the setting or without: each is a texel of [the environment's](#the-environment) cube.

`FrameStats::glossyReflections`, the Renderer panel and the benchmark's report say when it is on. At 1440p its images take
some 156 MiB at either level, made only where the path is on. [What it costs](dense-geometry-and-ray-tracing.md#performance-budgets). The
`reflections-glossy` and `reflections-high` reference views are the reflections' bench by each.

### The environment

The sky is drawn behind the scene and also lights it (`render/src/vulkan/Environment.h`). Its stars,
galactic band and nebula are procedural, from the scene's `SkyComponent` and a seed, and `sky.glsl`
draws them both in the frame and into a cube map. A scene without a sky has a black one that lights
nothing.

When a scene loads or its sky changes, the renderer **bakes** the sky into image-based lighting: a
128-texel cube capture, a specular cube filtered with one roughness per mip level, and a
cosine-weighted irradiance cube. The split sum's lookup table depends only on the BRDF and is made
once, with the sheen's albedo in its third channel ([the principled lobes](#the-principled-lobes)), as
is pre-integrated skin's ([skin](#skin)). The bake runs on the graphics queue outside the pass list, and
waits for the queue. The sun is not in the capture: it lights the scene as the directional light,
and a disc in the capture would light it twice.

The capture also draws up to eight of the nearest bodies as lit spheres of their mesh's colour,
with their air and rings (`body.glsl`), so a surface over a planet reflects it and its night side is
lit by the planet's day side. A body smaller on the sky than a fifth of a texel of the capture is
left out, since it would light nothing. The capture is of where the camera is, so it is baked again
when what lights it moves by about a texel (`CaptureMoved`): a body's or the sun's direction by a
hundredth of a radian, a body's size by 2%, or a body come or gone; or when what it reads changes
where it stands, the sun's irradiance or size, or a body's colour, air or rings. It is baked at most
every 16 frames, since a bake waits for the queue; but at [a cut](rendering-effects.md#what-goes-over-a-cut) at once,
however lately it was, or a mirror would show the last shot's sky. With no sky the bake is black, and is not made
again for the sun or the bodies.

### Atmospheres and rings

A body can have air (`AtmosphereComponent`) and rings (`RingsComponent`). Both are maths over a
sphere, not meshes or baked tables (`atmosphere.glsl`, `rings.glsl`), in the GLSL subset GLM
compiles, so the render suite runs the shaders' own source as C++ (`render/Atmosphere.h`) against
brute-force integration.

- **Air** is single scattering: Rayleigh for the air itself and Mie for haze, each with a density
  falling off exponentially with height; the defaults are Earth's, after Hillaire (2020). The
  column of air along a ray has a closed form, so an atmosphere is only its parameters. Multiple
  scattering is left out, which darkens a sky seen from the ground and matters little from orbit.
- **Rings** are an annulus in the body's equatorial plane, of bands and gaps drawn from a seed.
  Their bands fade to their mean where a pixel spans them, which keeps their shadow from aliasing.
  The body's shadow on them has a penumbra as wide as the sun.

Every such body is in the frame's body list, and three programs read it. `planet` reddens the
sunlight on the surface by the air it passes through, darkens it in the rings' shadow and adds
haze. `atmosphere` is a full-screen triangle at depth 0 after the sky, so it draws only the limb,
the sky from inside the air and the rings over space. The environment's capture is the third.

`planet` also draws clouds and city lights from noise (`planet.frag`, through `noise.glsl`, which the
sky and the rings share). Clouds are white and rough,
warped by a coarser copy of their noise so they swirl, drift round the body by a time-driven turn,
and cast a shadow a little sunwards. City lights are clusters on the night side's land, broken into
towns and streets and faded to their mean from afar, each town with a glow, all dimmed by the cloud
over them. A detail layer repeats over the maps, kept to the land by the height map's sea level. The
tangent frame comes from the direction out of the body's centre, so a planet is normal-mapped
without vertex tangents.

What stands or flies in a body's air is seen through it as the ground is ([haze](#haze)). Bodies are not sorted, which is wrong
only where two bodies' air or rings overlap on screen ([J27](kanban/01-to-do/rendering/p4-ft-j27-rendering-not-yet-placed.md)).

### Haze

A scene may have one haze (`HazeComponent`): the light in nits that is seen where nothing shows through it, the share it stops a
metre at its entity's place, and the metres over which it thins by e up the entity's own Y, none for one that is the same at every height.
That and a body's air lie over everything that is seen through them (J134a, `RendererHaze.cpp`), and so does [the water](#under-water) a camera is in.

- **In closed form.** The density along a straight way is an exponential, so there is no grid and nothing to march: how thick a way of length *d*
  is comes of the densities at its two ends, *d* (ρ₀ − ρ₁) / (h₁ − h₀), and of a series where they are nearly level (`haze.glsl`, which the
  render suite runs as C++ against sums over 200,000 steps). The heights are over the haze's base, worked out in doubles for each view's camera.
- **One function** gives what a way adds and what it lets through (`hazed.glsl`'s `VeilAlong`): the haze, before each body's air by `TraceAtmosphere`
  with 4 samples a half for `planet`'s 8, which is within half a percent over 5 km of the Earth's air and 1.3 over 30. A pass asks it for the opaque surfaces, each transparent draw for itself,
  each particle once, at its middle and in its vertices, and a reflection's ray for its own way. A `planet` lays its own air over itself
  (`ProgramDefinition::ownAir`), and the pass knows its pixels by their object ID.
- **What covers only part** of what is behind it adds only that part of the haze before it, since what is behind has its own already: *A* and *T*
  ([transmissive blending](rendering-effects.md#transparency)) become *tA* + *I* (1 − *T*) and *T*, with *I* and *t* what the way to it adds and lets through. So nothing is
  sorted anew. A pane that refracts takes its own haze off what it reads of the opaque copy first, and is then hazed whole.
- **The sky** has the haze of the whole way: a low mist leaves the stars overhead and hides the horizon, and a haze alike at every height hides all of it.
- **None, no cost.** The code is compiled in at the first haze, and that for the air at the first frame that sees something in a body's
  (`PipelineCache::FitLights`, `SeenThroughAir`), so a frame with neither is the one it was, to the byte.
- **What it costs,** the pass `haze` at 2560 × 1440 on an RTX 5060 Ti and a 5070 Ti: 0.123 and 0.063 ms with every pixel hazed (`scene/haze.yaml`), and 0.081 and 0.045
  with four towers on a planet (`scene/tower.yaml`), where a pixel with none before it is not blended. With no haze (`two-rooms`) the benchmark's list of passes has `haze` at 0.000: it does not run.
  Taken with `--benchmark 300`, two runs of each, within 2%, the other lanes frozen and no other build running (2027-01-01, commit 1c86abdb, Release, Ryzen 9 3900X, NVIDIA 620.85.02). Of the first figure 0.11 on the 5060 Ti is the blending's memory (a rough trial, 2026-12-29).

- **How thick to have it.** At a density of ρ a metre one sees 3.9 / ρ metres, to where a fiftieth of a thing's contrast is left. A room's air is far thinner than one thinks of:
  a beam in it is to be seen by the light's own [`haze`](#light-shafts), not by more haze. Rough figures:

  | Looks like | `density` | One sees | Lost across a 10 m room |
  | --- | --- | --- | --- |
  | Clean air in a room | 0.0001 | 39 km | 0.1% |
  | Dust in a sunbeam | 0.001 | 3.9 km | 1% |
  | Mist out of doors | 0.003 | 1.3 km | 3% |
  | A lived-in room, as pictures have it; a smoky bar | 0.01 | 390 m | 10% |
  | A room where the beams are the point; fog out of doors | 0.02 | 195 m | 18% |
  | Thick fog | 0.1 | 39 m | 63% |
  | Steam where it leaves a pipe, a [fog placed by hand](#fog-placed-by-hand) | 5 | 0.8 m | all |

- **In a box**, `boxed`, it fills the box of its entity's transform, half sides by its scale as a [probe volume's](#rooms-lit-by-probes), and there is none outside: a
  room's, whose window shows the stars.

What it does not do: it takes no light from the sun or the lamps on their way to a surface, and they light it only with [light shafts](#light-shafts) on. The environment's cubes and the probes are filled without it,
so a rough surface's reflection of the sky is as clear as on a day with none. What a ray does not meet, glass and particles, is not in a mirror, hazed or not. A particle that is
metres deep has the haze of its middle all through. A still thing or a particle seen from outside a body's air does not by itself have the air drawn.

### Light shafts

A haze with an `albedo`, the share it sends on of the sun's and the lamps' light that it stops, is lit by them and shows the shadows in it, where the player has
that on: `--light-shafts` or `render.lightShafts`, off by default (J134b, `ShaftGrid.cpp`, `RendererShafts.cpp`). Its own `color` stays, as what comes to it from all round.

- **A grid over the view**, after [Wronski](https://bartwronski.com/publications/) and [Hillaire](https://www.ea.com/frostbite/news/physically-based-unified-volumetric-rendering-in-frostbite): as many
  cells across and down whatever the window's size, and away from it to 64 m, each deeper than the one before. The first is 8 cm deep and one 10 m off 70 on the everyday level (`shafts.glsl`,
  which the render suite runs as C++). Three programs, in the pass `light-shafts`: `shafts_light` lights each cell, `shafts_steady` steadies its shadows over the frames, `shafts_sum` adds the
  cells up from the camera. How the light goes on is Henyey and Greenstein's function, somewhat forwards.
- **The grid holds light alone.** How thick the haze is on the way to a thing is the [closed form's](#haze), to that thing's own depth, and the grid gives the mean light of what
  is seen of it. So glass, smoke and the surfaces behind them stand in the shafts with no seam, and past the grid's end it is lit by the sun unshadowed, into which the last tenth fades; one in a box by its own light. A mirror's ray
  takes six places along its way from the cells, and where it is out of the view, the cell it starts in.
- **What lights a cell** is the sun and its cluster's lamps, with their shapes, profiles and patterns, as they light a [particle](rendering-effects.md#particles). Two rays a cell at most, however many lamps: the sun's, and one
  to a lamp picked by its share of the light. A cell behind the surface seen there is lit as well, so that what a figure uncovers is steady at once, but gives nothing to those before it. Without rays the sun's shadow is the maps' and a lamp has none.
- **A light's share** is its `haze`, a lamp's and the sun's, from 0 to 16 and 1 unless given: how many times its light the haze is lit by, which its light on surfaces does not
  follow. More than 1 has a beam seen in air as [thin](#haze) as a room's: ten times as thin and ten times the share is the same beam, with the room as clear. A lamp that casts no
  shadow lights the haze behind a wall as well, and is to be given less.
- **Steady, with no trail.** Each frame's rays start from another place in each cell, and are averaged with the last frames', a sixteenth new, from where the haze's own entity was then, so that a room in a ship that flies keeps its shafts.
  What is averaged is the share that is *not shadowed*, and never the light, which each frame works out anew: a lamp that swings or goes out leaves nothing. The history is held
  within one and a half deviations of the cells around, which a shadow that passes changes at once.
- **Its views.** The window's, and each of its two halves, have a grid. A [camera's picture](#views) on a screen has none, which would cost as much for a few pixels.
- **Off, no cost.** The programs are made and the code compiled in at the first haze to light with the setting on. Off, the frame is the haze's alone to the byte.

**What it costs** the whole frame at 2560 × 1440, milliseconds of the GPU with `--light-shafts` on less off, the pass `light-shafts`'s own in brackets; the rest is mostly the mirrors' and the opaque surfaces' look into the grid.
Taken with `--benchmark 300`, two runs of each, within 2%, the other lanes frozen and no other build running (2027-01-01, commit 1c86abdb, Release, Ryzen 9 3900X, NVIDIA 620.85.02). The mark was 1 ms for the everyday level on the RTX 5060 Ti, and it is met. The grid takes 35 MiB on that level and 158 on the high.

| | 5060 Ti, on | high | 5070 Ti, on | high |
| --- | --- | --- | --- | --- |
| A room with the sun and a floodlight, over a mirror (`scene/shafts.yaml`) | 0.62 (0.27) | 1.71 (1.29) | 0.32 (0.13) | 0.80 (0.52) |
| Open haze over a mirror (`scene/haze.yaml` with an albedo of 0.92) | 0.58 (0.25) | 1.65 (1.26) | 0.32 (0.13) | 0.84 (0.57) |
| The lounge, a haze of 0.02 in a box about it (`two-rooms`, `sequence two-rooms 14`) | 0.86 (0.32) | 1.80 (1.39) | 0.43 (0.18) | 1.02 (0.65) |

The lounge's whole frame, some 14 ms, repeats to 0.2 ms, so its differences are the loosest; the pass's own figures repeat to 0.015.

What it does not do: the haze takes none of the light on its way to a cell, so a thick one is as bright deep inside as at its edge. A haze with no box leaks by up to a cell past a thin wall. What
is narrower than a cell, 16 pixels at 1440p on the everyday level and 11 on the high, blurs. Lamps shine no further into the haze than their range. The light that bounces in a room does not light it, nor do glowing surfaces.

### Fog placed by hand

A scene may have fog where an artist puts it (`FogComponent`, J134c, `fog.glsl`): a leak, mist along a floor, dust in a bay. It is the box or the ball that a shape is, by its entity's
transform, so it moves with the entity and hides with its layer.

| Field | What it is | Unless given |
| --- | --- | --- |
| `shape` | `box` or `ball`. A ball is thickest in its middle and thins all the way out | `box` |
| `density` | The share of the light it stops a metre at its thickest ([how thick](#haze)) | 0.5 |
| `color` | What it glows with, or has from the light all round, in nits: seen where nothing shows through it | the haze's |
| `albedo` | The share of the sun's and the lamps' light it sends on, with [light shafts](#light-shafts) on | 0.9 |
| `edge` | A box's soft edges at its +X, +Y and +Z faces: 0 is sharp, and 1 thins all the way from the middle | 0.5 each |
| `edgeOpposite` | The same at its -X, -Y and -Z faces | as `edge` |
| `noise` | How uneven it is, from 0 to 1 | 0.5 |
| `noiseSize` | The metres across its largest billows | 1 |
| `drift` | The metres a second that they go by, along the entity's axes | none |
| `animation` | Its density over time, as a [light's](#light-shapes) lumens are: a leak that starts and stops | none |

**To place one**, have its box end inside the walls and the floor with sharp edges there, and soft ones where it ends in the open: none of it is past its faces, however thin the wall. A
leak is a chain of balls stretched along its way and laid over each other: some centimetres thick and all but solid at the hole, a hundred a metre with little `noise` and a `drift` of metres a second, and each after it wider, thinner, slower and
more uneven. One loose ball reads as a puff. A game has a vent open by `FogLevelComponent`, the share of its density that it is at.

- **Its thickness is a closed form**, as the [haze's](#haze) is: a ball's exactly, and a box's by twelve places in its soft edges, within a thousandth of what is let through on the mean and 2% at the worst. So the surfaces, glass, smoke and
  a mirror's rays each read it to their own depth, and its edge has no cells. The billows are eight waves, whose mean along a way is a formula too.
- **Its light is the shafts' grid's**, where the player has them on: each cell holds the mean light of the haze and the fogs in it by how thick each is there. A cell just outside a fog holds its light
  too, for what is read between the two. With them off, and past the grid's end, a fog is seen by its `color` alone.
- **Several on one way** are taken one after another into one fog of all so far, and of any two each is seen through what of the other lies before its middle, the haze last. The order is that they were
  made in and not how far off they are, so nothing jumps as a camera moves; but three or more thick ones in each other, each of its own colour, mix by that order too.
- **A way that misses the ball about a volume** passes it by, which most do.
- **Sixteen a frame**: those in view first, the nearest first. A mirror shows those out of view too.
- **None, no cost.** The code is compiled in at the first.

What volumes add to a frame at 1440p in the test content's `shafts` room, with rays and light shafts on: a frame of 4.0 ms on an RTX 5060 Ti and 2.1 on a 5070 Ti with a plain floor, and of 4.8 and 2.5 with its
mirror for one. Medians of four runs with each card to itself but the processor busy (2026-12-30):

| Volumes in view | 5060 Ti, plain floor | 5060 Ti, mirror floor | 5070 Ti, plain floor | 5070 Ti, mirror floor |
| --- | --- | --- | --- | --- |
| 8 | 0.19 ms | 0.33 ms | 0.11 ms | 0.21 ms |
| 16 | 0.55 ms | 0.79 ms | 0.31 ms | 0.45 ms |

A mirror's rays go through the fog again, each volume of it. Their billows and their light cost next to nothing there: only fewer volumes would.

What it does not do: it casts no shadow, on itself or on a floor. The billows are flattened along a way through many of them, as real ones are, and are not in how the grid weighs its light. A particle has the fog of its
middle.

### Materials and programs

Materials are data (`geometry/Material.h`): a file names a program and sets its parameters and
texture slots. A parameter may move with presentation time along a wave (sine, triangle, saw or
square) between two values. The time is reduced to the wave's cycle in double precision, so a
session hours long animates as smoothly as its first minute.

A program's descriptor, `assets/shaders/<program>.program.yaml`, lists its parameters (vec4s, with
defaults), its texture slots (each with a fallback: white, black or a flat normal), its blend,
opaque or transparent, whether its back faces are drawn (`doubleSided`, glass's; [alpha-tested
materials](#alpha-tested-materials)), whether what is seen stands behind its geometry, at a depth that a prepass of its own lays (`laysDepth`,
[pictures of trees](#pictures-of-trees)' `<program>_prepass`), whether it looks different from frame to frame while nothing of it moves (`restless`, [water](#water)'s), and how a [reflection's ray](#reflections-by-rays) reads what it hits of it (`hit`). A material is checked against its program when it loads, not when it draws.
A parameter may declare `range: [min, max]`, the least and greatest of each of its first
`components` (1 to 4, default 4): a material's value, or an animated parameter's `from` or `to`,
outside it, or any component not finite, is refused naming the material file and the parameter
(`ResolveMaterial`), a component that equals the parameter's default excepted so an infinite default
can be restated. A parameter with no range takes any finite value. A range that is not finite or has
its minimum above its maximum, or a default outside it, is refused when the program is read. The
shipped programs' ranges (`mesh.program.yaml`'s `ior`: `components: 1`, `range: [1, 1000]`) are those of the cook's checks of a glTF material (`Geometry::GltfFile`), for
the factors that have an upper bound.
Every scene program shares one layout. Its texture slots, up to 48 (`kMaterialTextureSlots`,
the program format's limit), and up to 32 parameters (`kMaxMaterialParameters`) are a block in the frame's material
buffer: an index into the texture table for each slot, then the mesh's sets it reads, the slots' a
nibble each and the vertex stage's in a vec4 after them ([texture coordinate sets](#texture-coordinate-sets)), then the parameters, which
`material_block.glsl` and `material.glsl` read from the draw's offset (`MaterialTexture`,
`MaterialParameter`). A new
program is therefore data plus GLSL, not a new code path.

<a id="a-draws-own-glow"></a>**A draw's own glow.** A mesh's `emissiveScale`
(`Scene::MeshComponent`; rgb a tint, a a scale on the nits, all one by default) multiplies its
material's `emissive` parameter, channel by channel, so a glow a game moves each frame, a nozzle's
say, needs no material or model for each value. It travels with the instance, beside its transform
in the frame's instance buffer (`GpuInstance`), not in the material's block, so draws that differ in
it are still one instanced draw. `mesh.vert` hands it to the fragment stage at location 9, and every
program drawn over it multiplies the parameter that is its glow: `mesh` and `mesh_triplanar` their
`emissive`, `glass` its `emissive`, `planet` its cities' lights (`night`), and `unlit`, which is
all glow, its `color`. A program of a game's over `mesh.vert` takes it there too, since the
validation layer reports an output no stage reads. At the default the frame is unchanged to the
byte.

<a id="the-texture-table"></a>**The texture table** is descriptor set 1, bound with the frame's set:
one array of `kTextureTableSize` (4096) sampled images, partially bound and updated after bind,
and two samplers, the material sampler, which repeats, and `edgeSampler`, the same held to a texture's edges, which a
terrain's weights are read by. A texture takes an element as it is [placed](#placing-textures) and gives it back,
with its image, once no frame in flight can read it, so an element is only written while no
submission reads it; the fallbacks hold elements 0 to 2, by `TextureFallback`. A draw's material
is one for all its instances, so a slot's index is uniform across the draw and needs no
`nonuniformEXT`. A full table fails the texture's load, naming it. The test content's fixture
program `slots` reads all sixteen slots, one a cell of a grid, its index non-uniform, and the
`slots` reference view draws it.

| Program | For |
| --- | --- |
| `mesh` | The default: glTF's metallic-roughness model, lit by the sun, its cascades, the environment and the cluster's lights; its `orm` map's occlusion multiplies the ambient occlusion passes', its `normal` map tilts the surface ([normal maps](#normal-maps)), and the principled BSDF's lobes go over it, each a variant ([the principled lobes](#the-principled-lobes)). |
| `mesh_triplanar` | `mesh` built with `TRIPLANAR`: projects textures along the object's axes in metres, for shapes without texture coordinates. |
| `ground` | A terrain's tile: up to eight materials laid by weights and blended by their relief ([the paint](terrain.md#the-paint)). `mesh` built with `TRIPLANAR` and `GROUND`. The cook writes its materials; none is made by hand. It mirrors nothing. |
| `unlit` | What is a light rather than lit by one: lamps, beacons. |
| `planet` | A body's surface, its maps read by longitude and latitude, with air, rings, clouds and city lights over it. |
| `glass` | A transparent surface ([transparency](rendering-effects.md#transparency)). |

<a id="normal-maps"></a>**Normal maps.** `mesh`'s `normal` slot is a tangent-space map in glTF's convention (+Y up
the image, linear), read through the set its slot names like the others, with `normalScale`
(glTF's `normalTexture.scale`, 1 by default) on its x and y. The tangent is the vertex's, the
cook's (MikkTSpace, on the set the primitive's normal map reads, as glTF has it, its sign turned for
glTF's V down the image, so a Blender export's own tangents agree; a primitive's own tangents are
kept): a vec4 in `Render::Vertex`, in a meshlet page as a `TANGENT` stream,
and through the deform pass posed as the normal is ([the deform pass](#the-deform-pass)); a mesh
with none has zeros. The vertex stage passes the tangent's direction at unit length, its sign turned
over by a transform that mirrors, and the fragment stage makes the bitangent per pixel,
`sign * cross(N, T)`, from the interpolated normal and tangent as they come, as MikkTSpace has it
(`normal_map.glsl`'s `MappedNormal`). A slot holding the flat fallback, which is no map, and a vertex with no tangent leave the
vertex normal as it was, so a model with no normal map draws as before to the byte. The map shapes
the lit pass alone: the depth prepass's normal, which the ambient occlusion reads, is the vertex's;
`mesh_triplanar`, which projects its textures, and `glass` read none. The tangents come from the
first texture coordinate set, so a map read through another set suits a mesh whose sets run the same
way, as the test content's panel's trim set follows its unique one. The `relief` reference view
draws the panel with a normal map, by meshlets and, as `relief-indexed`, by the indexed path.

A variant is a compile-time define on one source, built under its own name by
`jettison_compile_shader_variant`. `PipelineCache` makes a graphics pipeline per program, render
state and set of the program's variants (below), and a compute pipeline per program, finding the
SPIR-V through the asset VFS.

<a id="pipelines-made-off-the-frame"></a>**Pipelines made off the frame.** A driver takes up to seconds to compile a pipeline, so no
frame waits for one ([J171](kanban/03-done/rendering/p1-ft-j171-pipelines-made-off-the-frame.md)).
`PipelineCache::Ask` reads the SPIR-V and hands the pipeline to one of the cache's own threads, half as many as the
[worker pool](architecture.md#threading) has, and the renderer takes those that are made once a frame, before anything reads one
(`PipelineCache::Take`), so what needs one is in every pass of a frame or in none.

- **A material** is ready once its textures are in and every one of its pipelines is made, those of the prepass, the cascades and the motion among them
  (`MaterialCache::AllMade`). They are asked for as its scene, group or cluster loads, with its textures (`MaterialCache::Prefetch`). Until then a draw with
  it is not drawn, and then [fades in](#fading-in-what-loads-late); a [stand-in](#a-stand-in-and-what-it-stands-for) stays. One that is already drawn, and whose definition
  changes, is drawn as it was until its new pipelines are made.
- **The renderer's own passes** are asked for all at once at the start and waited for (`PipelineCache::Require`), so a broken program stops the start with its file's name.
- **One that cannot be made** fails its material, said once, which then falls back to its model's own as any material that fails does. A repaired program is
  taken up as [below](#programs-reloaded).
- **A run by a fixed step** (`RendererOptions::drawEveryFrame`) waits for a material's pipelines as it takes the material up, so its frames are the same every time. A mesh's own material
  is asked for as the mesh is first drawn there, with its model's own until it is in, so what its frames show did not move when this was built.
- **They count as loading** (`IRenderer::Streaming`) in any other run, so a benchmark or a screenshot waits for them.

What the driver made is kept between runs in the user's [cache directory](runtime.md#user-directories), a file a device
(`pipelines-<vendor>-<device>.cache`, `PipelineCacheFile.h`). It is written 2 s after the last new pipeline and at the end, whole and then swapped in,
and only where something was made anew. One that is damaged, by its checksum, or of another vendor, device or driver build, by Vulkan's own
header, is not used and is written over. A run with no such directory, or that cannot write to it, makes its pipelines every time. The log's last line of
them says how many were made, and how many of those the driver found in it: all of them in a second run, and a few in the first, which it tells apart less
finely than `PipelineKey` does.

<a id="program-variants"></a>**Program variants.** A program's descriptor may list `variants`, parts
a material pays for only when it uses them, each naming the parameters and texture slots it reads
(`Geometry::ProgramVariant`, at most 32). A material uses one when it gives any of those parameters a
value other than the default, animates one, or fills any of those slots; `ResolveMaterial` makes
the mask of those it uses, one bit a variant in the descriptor's order, and the material's pipelines,
indexed and meshlet alike, are built with the mask as the stages' specialisation constant 0
(`kVariantsConstant`). The shader tests its bits against constants, so the driver drops what a
pipeline's mask leaves off, and a material using none draws the program as it was; a pipeline is
made for each mask some material uses, once one asks for it. A variant's parameters' defaults
must therefore leave it nothing to do, as glTF's extensions' do. Unlike a define variant, it is one
SPIR-V and one name, so it needs no build rule and no descriptor of its own, and a program's
reload rebuilds every mask's pipelines. A variant may name a `blend`, which a material using it takes
in place of its program's (`Geometry::BlendOf`), as `mesh`'s transmission makes it refractive, and
may be `doubleSided`, which makes the material so (`Geometry::DoubleSided`).
`mesh`'s variants are its lobes ([the principled lobes](#the-principled-lobes)), then its wrinkles
(`wrinkles`, mesh.frag's `kVariantWrinkles`, [characters](characters.md#wrinkle-maps)), whose
parameter `wrinkleMapMasks` and sixteen slots (`wrinkle0` to `wrinkle2`, `wrinkleMask0` to
`wrinkleMask9`, `wrinkleColor0` to `wrinkleColor2`, the last of the block's 32) a face's material fills, then its skin (`skin`, `brdf.glsl`'s `kLobeSkin`,
[skin](#skin)), a lobe again, so a face's material takes wrinkles and skin together, then the eye
(`eye`, `kVariantEye`, [eyes](#eyes)), glTF's `BLEND` (`alphaBlend`, `kVariantAlphaBlend`,
whose blend is transparent, [transparency](rendering-effects.md#transparency)), its `MASK`
(`alphaTest`, `kVariantAlphaTest`, whose blend is masked) and its `doubleSided` (`doubleSided`,
`kVariantDoubleSided`), the last two under [alpha-tested materials](#alpha-tested-materials).

<a id="alpha-tested-materials"></a>**Alpha-tested materials and back faces** ([J59a](characters.md#j59a-alpha-tested-materials-and-doublesided)).
A material using `mesh`'s `alphaTest` (x the cutoff, glTF's `alphaCutoff`) is masked
(`ProgramBlend::Masked`, under a transparent blend, whose alpha blends it instead, and under a
refractive one, which picks the pass but keeps the cut-out: a material with glTF's `MASK` and
transmission refracts where it is covered and leaves what is behind its holes as it was, cut out at half its
coverage by `mesh.frag` itself, and drawn in the refractive pass alone, neither in the depth prepass nor in
the cascades, as nothing that lets light through casts a shadow): opaque where its base colour's alpha, times the colour set's, reaches
the cutoff, and absent elsewhere, everywhere for a cutoff past 1, which no alpha reaches (the cook
keeps glTF's past 1, at most 2, rather than drawing an alpha of 1 at half its coverage). Unless refractive, it is drawn
with the opaque surfaces, cut at the cutoff by the prepass (`alpha_test.glsl`'s `MaskedCoverage`; glTF's test is
inclusive, so an opaque card's alpha of 1 at a cutoff of 1 is opaque), with no dither, and the jitter of
[temporal anti-aliasing](rendering-effects.md#temporal-anti-aliasing) smooths the edge
([J59d](kanban/03-done/characters/p6-ft-j59d-the-alpha-dither-with-j49.md)). Where `alphaTest`'s y is above 0, for hair, whose strands are thinner than a pixel, the
coverage is the alpha times it (`SoftCoverageOf`). Where that is all but whole (`kWholeCovered`) the strand is laid with
the opaque surfaces, with depth; the rest of it, its fringe, is blended over what is behind it among the
[transparent draws](rendering-effects.md#transparency) (`MaterialBinding::fringePipeline`), so a strand thinner than a
pixel is a faint line, unbroken, and not a row of dots (J59c). The depth prepass draws it by a program of its own, `depth_prepass_masked`, which
computes its coverage, `precise`, which the opaque pass is then cut out by, and the
cascades by `shadow_depth_masked`, which draws where the coverage is at least a half, or a fifth where it
is soft, since strands thinner than a texel still stop their share of the light; both compute
`mesh.frag`'s coverage from `mesh`'s base colour slot and parameter and `alphaTest`, so only `mesh`
can be masked (`Geometry::kMaskedProgram`: the material cache refuses a masked program of another
name, whose fragment stage nothing holds to their coverage, and a material of it falls back), it
must lay them out as they read them (`Geometry::ReadProgram` refuses it otherwise), and `mesh.frag` takes
its coverage from the texel they read, where the eye's refracted coordinates would move it. The pairing
holds for one build: `mesh`'s descriptor, its vertex and fragment stages and the two depth programs'
stages come from one asset mount, and `mesh.frag` declares the bit it tests as specialisation constant
2 (`kAlphaTestVariant`, `kAlphaTestVariantConstant`), the bit of the descriptor's masked variant
(`MaterialCache::UnpairedCoverage`). Otherwise, as for a mod that replaces `mesh.frag.spv` or
`mesh.program.yaml` alone, `mesh`'s masked materials are drawn opaque, whole in every pass, and a
warning names the files and their mounts; a change to any of the files makes the program again. Each
material's own (`MaterialBinding`'s `prepassPipeline` and `shadowPipeline`) is bound for its
primitives, the renderer's for the rest, the texture table bound in both passes. The opaque pass draws it cut out by the prepass's depth
alone, its coverage off ([the depth prepass](#the-depth-prepass)); only a refractive one is cut out
in its own pass. A masked material has no meshlet variant, so its draws are indexed. A material's back faces are culled, opaque or
transparent, unless it is double-sided (`Geometry::DoubleSided`): its program says so (`glass`, so a
canopy is seen from inside) or a variant it uses does (`mesh`'s `doubleSided`, glTF's), and then
both faces are drawn in the opaque or transparent pass and the prepass, and `mesh.frag` turns a back
face's normals over, the mapped one and the clear coat's and skin's alike, so it is lit from its own
side. A refractive material's are culled whatever it says ([refraction](rendering-effects.md#refraction)).
The cascades draw both faces of everything, as before, and rays hit both. A double-sided draw by meshlets has cones of
none in its instance, so its meshlets are not culled by their cones. Blender's exporter writes
`doubleSided` for a material whose Backface Culling is off, its default, so a model from it is
double-sided unless its material turns culling on or its library file sets `doubleSided` to 0: the test
content's crate, arm and material balls are, their frames changed by a pixel at most. The `hair-cards`
and `hair-cards-back` reference views draw the generated tuft (`models/characters/hair-cards.glb`,
`scene/hair-cards.yaml`), its cut-outs shadowed on a deck.

<a id="programs-reloaded"></a>**Programs reloaded.** A developer who edits a shader rebuilds
(`cmake --build` compiles the changed programs' SPIR-V into the build tree's `assets/shaders`, the
directory the shell mounts) and sees the change in the running program; a mod's SPIR-V changed,
added over the base's or taken away is seen the same way. The engine carries no shader compiler, so
it is the SPIR-V that is read again, not the GLSL. `ProgramFiles` records each program file as it
was read, and the shell's `render.reload` looks every 500 ms where the resources hot-reload
(development builds, never with `--frame-step`), before the frame is recorded
(`IRenderer::ReloadChangedPrograms`). A changed file is read only once it has settled: two looks in
a row, 500 ms apart, find the same size and time, so a file glslc is still writing in place is never
read half done, and one that keeps changing waits; and nothing is given while any file is still
changing, so a build that writes several stages, or the task stage every meshlet program shares, is
read once all of it has settled. Every pipeline of a program a changed file
belongs to is built again on the cache's threads, and no other, while the frames go on with the old; they are
replaced together once all of them build, and the old ones destroyed after the device is idle. Holders keep a `PipelineRef`, read through the cache's
slot, so the passes, the materials, the overlay and the environment's bakes bind the new pipeline
from that frame on. Behind that, a file that is not SPIR-V, is cut short in an instruction or has no
`main` for its stage, or a pipeline that does not build, leaves the program's pipelines as they
were, logged once, naming the file, and is tried again when it changes again. A program's descriptor
(`shaders/<name>.program.yaml`) is read again as its SPIR-V is: `ProgramFiles` records it, a change
is given once it has settled, and `MaterialCache` replaces the program's definition, defaults and
pipelines where they are, so every named material and model material that draws with it resolves
again on its next use (`MaterialCache::ReloadChangedPrograms`). A descriptor that is refused leaves
the program as it was, logged once, naming the file; a material the new one cannot draw, a parameter
gone or out of the new range, falls back as a material that fails to load does, logged once. A
material that failed on a stage or a descriptor resolves again once the program is rebuilt from its
stages or its descriptor changes, even where no pipeline or program of it had been made, so a repaired
shader draws without the material changing. A bake's program is seen through what it bakes: the
split sum's or skin's lookup table rebuilt is baked again at once, and the sky capture or a prefilter
rebuilt makes the next frame bake the cubes, whatever has moved (`Environment::ProgramsRebuilt`). The
clusters' bounds are computed again, and the world's screens drawn again, when a program they are made
with is. The dev tools' own shader (`imgui.frag`) is not read again.

`MaterialCache` loads materials and their textures through the resource manager, and takes a
texture's new element into the material's block when it reloads. A material that cannot be drawn (its program missing,
a parameter its program lacks, or a variant whose pipeline does not build) is logged once, and the draw
falls back to the model's own; a reload that fails so keeps the textures the material held, taking
none, until a reload draws. A
draw with no material of its own draws its model's, each primitive's in a block of its own: a cooked
model's library materials (below), and a model that was not cooked, or a procedural shape, the
default program with its own base-colour texture.

<a id="the-material-library"></a>**The material library.** A cooked model's look is the library's.
Each glTF material's name binds the material file of that name, `<name>.material.yaml` anywhere
under `materials/` (`materials/props/crate-sides.material.yaml` for `crate-sides`, as the [art
standards](../../manifest/docs/art-standards.md#names) lay the library out), and the file's values
stand over the glTF's, so a shared material, a trim sheet's, changes in one file
([decided](decisions.md#rendering)); what the file leaves unset the glTF gives: its base colour,
metallic, roughness and emissive factors, its normal map and its extensions ([the principled
parameters](#the-principled-parameters)), but not its core's textures. The cook refuses, naming the model and the name, a material with
no name, or whose name the library has no file for or more than one; and, naming the model, the file
and the role, a file that does not read as YAML, or whose texture's `uv` or whose `vertexColor`
names a role the primitive it is on lacks, checked per primitive as glTF's own textures are
([texture coordinate sets](#texture-coordinate-sets)); a default role a primitive lacks is read as
nothing; and a file the material cache would refuse, which the cook reads as the cache does
(`Geometry::ReadMaterial`). For a texture naming a source image it writes that image's `.ktx2`
([the cook](dense-geometry-and-ray-tracing.md#the-cook)), and cooks the image loose though a model
references it too. A library material a model refused this cook binds keeps its last
cooked file, logged, so the GLB the model keeps and the material it names stay of one cook. The file's virtual path goes into the material's extras ([the cooked
model](#the-cooked-model)), and the files each of a model's names finds, and their bytes, into its cook
key, so a library file edited, added or removed cooks the models that name it again. The model loader
takes the path for each primitive (`ModelPrimitive::material`), refusing one that is not a virtual
path, and the material cache draws it as a named material bound to the model's sets, at the
presentation time. A mesh's `material` still overrides it for the whole draw. A transparent one is
drawn in the transparent pass, sorted with the other transparent draws by its draw's centre, and
casts no shadow: a draw whose level has primitives of both passes has a batch in each, and each
records that pass's primitives alone (`Render::BatchPrimitives`), the opaque ones in the prepass,
the cascades and the opaque pass. The library materials a model binds, and their textures, are asked
for as the model loads, so a scene's wait for its models (below) waits for them; once one has
failed, its primitives draw the default program at its defaults. A model that was not
cooked draws each primitive's base-colour texture through `mesh` as before, logged as a warning that
names `jettison_cook`. Each mesh of a file binds its own primitives' (`Render::ModelSet`). The test
content's crates, arm, asteroids, station kit, figure and window (on the transparent pass's bench, a
frame round a pane of glass in one mesh) bind theirs
(`source/test/content/materials`), the crates' and the arm's with the images their glTFs carry, and
the reference frames are the same to the pixel as when they drew those images themselves.

<a id="the-principled-parameters"></a>**The principled parameters.** Blender's Principled BSDF reaches the
engine as glTF's metallic-roughness core and its `KHR_materials_*` extensions, and `mesh` holds what
the extensions say as parameters and texture slots of its own (`mesh.program.yaml`, which lists
each one's channels), at the specification's defaults, so a material that sets none draws as it did.
A material file sets them by those names: `normalScale` and the `normal` slot (the core's
`normalTexture` and its scale), `emissiveStrength` (`KHR_materials_emissive_strength`), `ior`,
`specular` and the slots `specular` and `specularColor`, `clearcoat` and its three slots,
`sheen`, `anisotropy`, `transmission`, `thickness` and `volume` (`KHR_materials_volume`): thirteen
parameters, and fourteen slots, each through the texture table like
any other; and `skin` ([skin](#skin)). The cook reads a model's
glTF material for them, and for its core's factors (`baseColor`, `metallicRoughness` and `emissive`,
each where it is not the program's default), (the cook tool's `Cook::MaterialValues`, and `Geometry::MaterialTextures`, which the reader and the cook share) and
gives what the library file leaves unset: for each parameter the file does not name and each slot it does not fill, the
glTF's value, and its image as the KTX 2 the cook makes of it loose (the glTF's image must be a file
beside the model, not inside it; its `texCoord` is the `uv` role `uvSets` names for that set), the
normal scale going only with the glTF's own normal map, and the clear coat's normal scale only with
its own coat normal map (1 beside the file's, the coat's weight and roughness given either way). The file and what it was given are one
library material the cook writes beside the model's GLB, `<model>--<name>.material.yaml`, which the
GLB's extras name in place of the library file, so a shared file is never changed by one model's
glTF and a material the glTF gives nothing binds its file as it was. No source's name holds a double
hyphen, which the [naming rule](coding-standards.md#content-files) forbids, and neither name does, so
no source and no other model's material writes that path; two materials of one name in one
model share it, and are refused if they give it different values. A file naming another program
than `mesh` takes nothing. Other material extensions (iridescence, unlit, and the like) are still
refused. Blender's subsurface comes another way, since its exporter writes none of it (5.4.23, read
2026-12-01): as the material's extras, which the Blender add-on writes from the node
([authoring in Blender](characters.md#authoring-in-blender)) or a material's custom properties give
with Custom Properties on, `subsurfaceWeight`, `subsurfaceRadius` (three numbers) and `subsurfaceScale`
by the Principled BSDF's sockets, each left out Blender's default (`GltfFile::Subsurface`; a weight
outside 0 to 1, or a radius or scale negative, not numbers or whose product is past a float, refused
naming the file). A factor outside the range glTF's schema gives it is refused too, naming the field
([what a loader checks](files-and-mods.md#what-a-loader-checks)). A weight above
0 gives `skin`: the radius times the scale by colour, and the weight ([skin](#skin)). A material whose
`alphaMode` is `BLEND` gives `alphaBlend`, so it is drawn blended
([transparency](rendering-effects.md#transparency)); `MASK` gives `alphaTest`, its `alphaCutoff`
(glTF's 0.5 where none is given, 0 giving nothing, as `OPAQUE`; one past 1 is 1), and `doubleSided`
gives `doubleSided` ([alpha-tested materials](#alpha-tested-materials)). It is skin's
profile whatever the material, so it suits faces; general subsurface (wax, marble) is not drawn. The normal map and its scale ([normal maps](#normal-maps)) draw as they are, and
`emissiveStrength` multiplies the emissive's nits; `ior`, `specular`, `clearcoat`, `sheen`
and `anisotropy`, with their slots, are the opaque lobes, and `transmission`, `thickness` and
`volume` transmission (below). `KHR_materials_diffuse_transmission` gives `through` and `throughColor`
([light through a leaf](#light-through-a-leaf)), the base colour losing what comes through; one that lets
more than half through is as one of a half, and its textures are not read. `mesh_triplanar` has none of them.

<a id="the-principled-lobes"></a>**The principled lobes.** `brdf.glsl` layers the extensions'
lobes over the metallic-roughness base as their specifications' informative mixing does
(`EvaluatePrincipled`, the direct light; `lighting.glsl`'s `EnvironmentLighting`, the
environment), each in a `Lobes` field that `mesh.frag` fills from its parameter times its map's
channels:

- **Specular and IOR** (`KHR_materials_ior`, `_specular`): a dielectric's reflectance at normal
  incidence is the IOR's, ((n - 1) / (n + 1))², tinted by the specular colour, capped at one and
  scaled by the specular level, which is its reflectance at grazing too; a metal's is its base
  colour, at one. The base's diffuse takes what the Fresnel term leaves, as before; under the
  environment, what a dielectric's split-sum reflectance, compensated as the specular lobe's is, leaves
  (`EnvironmentBase`), so a white dielectric under a white sky sends back the sky's light and no more
  at any reflectance, where it had sent back that light and its reflection too.
- **Clear coat** (`KHR_materials_clearcoat`): a dielectric of IOR 1.5 with a GGX lobe of its own
  roughness, over its own normal (its map's, or the vertex's, not the base's map); it takes, of the
  light the base would send, the share `clearcoat` times its Fresnel term at the view and that normal.
  Its map is turned by the vertices' tangents where it reads the set they were made on (the base
  normal map's, or set 0), and elsewhere by a frame of its own set's derivatives across the pixel
  (`GradientTangent`, `gradient_tangent.glsl`), made as the cook's MikkTSpace tangents would be on it.
- **Sheen** (`KHR_materials_sheen`): Estevez and Kulla's Charlie distribution with their fitted
  visibility, over the base, which keeps one less the sheen colour's peak times the sheen's albedo
  at the view.
- **Anisotropy** (`KHR_materials_anisotropy`): GGX rougher along a direction in the surface, the
  tangent's ([normal maps](#normal-maps)) turned by `anisotropy`'s rotation, or its map's in the
  tangent space; a vertex with no tangent draws isotropic.
- **Transmission and volume** (`KHR_materials_transmission`, `_volume`): the base's diffuse lobe
  gives the share `transmission` to the light let through from behind, by what the Fresnel term
  leaves of it. For a light behind the surface that is GGX about the light mirrored through it, as
  the Sample Viewer evaluates it (`TransmissionBtdf`), times the cosine of its angle, which the
  Sample Viewer leaves out, and nothing for a light in front, which its `abs` lets a little of (read
  in its `punctual.glsl` and `pbr.frag`, 2026-12-01), at the roughness the IOR leaves (`TransmissionRoughness`: none at 1,
  the surface's from 1.5); for the environment it is the opaque copy where the refracted view leaves
  the volume (`VolumeTransmissionRay`). Both are attenuated by Beer's law over the thickness
  (`VolumeAttenuation`), and neither by the ambient occlusion, which is of the surface behind. The
  variant makes the material refractive, drawn over the copy
  ([refraction](rendering-effects.md#refraction)).
- **Multiple scattering** (Turquin, 2019): the base's specular lobe is scaled by
  1 + F0 (1 / E - 1), E its albedo under a white Fresnel term, the split sum's scale and bias added,
  so a rough lobe gives back the light single-scattering GGX loses between microfacets, all of it
  for a white mirror. It applies to every program that shades through `lighting.glsl`, as
  Blender's multiscatter GGX, the Principled BSDF's default, does; it moved the reference frames by
  at most two levels of 255 (five on a few pixels of `models`), since their materials are rough
  dielectrics and smooth metals.

The layers weigh the base alike on either side of the terminator: what skin carries round past it
keeps the share transmission leaves the diffuse lobe, and the sheen scales it and the light let through
as it scales the base in front. `BrdfTests` checks the environment's base under a white environment at
no, IOR 1.5's and full reflectance, and the lobes combined across the terminator.

The environment adds the coat's second specular sample (along its own reflection, at its own
roughness, with its own split sum), the sheen's (the specular cube at the sheen's roughness, by its
albedo, the lookup table's third channel, `IntegrateSheenBrdf`), and for an anisotropic surface
the reflection about the bent normal the glTF Sample Viewer uses. Each lobe is one of `mesh`'s
[variants](#program-variants), in `brdf.glsl`'s `kLobe*` order, so a material pays only for the
lobes it uses, by meshlets as by the indexed path. The render suite checks each lobe's source
against `scripts/brdf-reference.py` (the BTDF's, too, against the split sum's albedo, which it lets
through of light from every direction behind), and the `lobes` reference view draws a row of material balls,
plain, coat, sheen, anisotropy, specular tint and IOR 2.4 (`scene/lobes.yaml`, the generated
`models/props/material-ball.glb`, `materials/debug/lobe-*.material.yaml`), and `lobes-indexed` the
same with meshlets off, which differs only at the silhouettes; `transmission` draws a row of
refractive ones ([refraction](rendering-effects.md#refraction)). Left as the Sample Viewer has them:
the sheen's albedo scaling reads the view's albedo alone, not the light's too; the sheen's
environment is the GGX-prefiltered cube's, not a Charlie-prefiltered one; and the coat is not
compensated for multiple scattering.

<a id="the-comparison-with-blender"></a>**The comparison with Blender.** `scripts/make-principled-balls.py`
builds eight balls in Blender, each with one lobe set on the Principled BSDF as an artist sets it
(transmission with an absorbing volume, clear coat, sheen; a plain dielectric, a metal, specular tint
and IOR; anisotropy and emission), exports them and the wall behind them to glTF with the add-on
([authoring in Blender](characters.md#authoring-in-blender); `models/props/principled-balls.glb`),
binds each to a library material that sets nothing (`materials/debug/principled-*`: the cook takes
every value from the glTF), and renders
them with Cycles from where `scene/principled.yaml` puts the engine's camera
(`source/test/frames/principled-blender.png`, [decided](decisions.md#rendering)). The `principled`
reference view draws them, and `scripts/compare-principled.py` compares that frame with Cycles' ball
by ball: each ball's mean colour within 85% of its radius, in sRGB levels of 255, within 6 in every
channel. Measured on 2026-12-01: the base, the metal and emission 0.5, the clear coat 0.2, specular
tint and IOR 1.9, anisotropy 1.2 and transmission 2.3. Sheen is a named exception, allowed 12 at the
11.4 measured: Blender's sheen is a microfiber model, the engine's glTF's Charlie. Subsurface has no
ball, since skin is for faces ([skin](#skin)).

<a id="skin"></a>**Skin.** Pre-integrated skin (Penner and Borshukov, *GPU Pro 2*, 2011) is `mesh`'s
seventh variant, `skin` (`brdf.glsl`'s `kLobeSkin`), for faces: light that enters skin comes out
further on, more for red than for blue, so its terminator is soft and warm. Its parameter `skin` holds
the scattering radius by colour in metres and the share of the diffuse lobe that scatters, which the
cook gives from Blender's subsurface ([the principled parameters](#the-principled-parameters)). Three
parts, all in the lit pass:

- **The diffusion.** For a light, the diffuse lobe's cosine, n.l, is replaced by what a ring of skin of
  the surface's curvature scatters out at n.l (`IntegrateSkinDiffusion`): the clamped cosine round the
  ring, weighed by d'Eon and Luebke's six-Gaussian profile of skin (*GPU Gems 3*, chapter 14), each
  Gaussian its marginal along the ring. It reaches past the terminator, where `EvaluatePrincipled`
  gives the diffuse lobe that alone. Each colour's distances are in its own radius, the profile's
  root-mean-square distance by colour (1.663, 0.369 and 0.223 mm, near Blender's default radius's
  proportions), so the material's radius by colour scales its colour of the profile: at a radius of
  those millimetres it is d'Eon and Luebke's skin.
- **The lookup table.** `skin_lut.frag` integrates it once, as the environment's split sum is, into a
  64-square half-float table (frame set binding 19): n.l across, from -1 to 1, and down the square root
  of the curvature in scattering radii, to 1, so faces' curvatures, a few hundredths, get the most
  rows. Each light reads it three times (`lighting.glsl`'s `SkinDiffusion`), at each colour's n.l
  and curvature, mixed with plain n.l by the share.
- **The curvature and the softened normal.** The curvature is how fast the vertex's normal turns across
  the pixel over how far the surface moves across it, `length(fwidth(N)) / length(fwidth(P))`, times
  each colour's radius ([decided](decisions.md#rendering)): the deformed surface's, so a face's
  curvature follows its shapes. Each colour's normal is softened from the mapped normal towards the
  vertex's by its radius over the widest, red's the vertex's own, so a normal map's and the wrinkles'
  detail shows least in the colour that scatters furthest.

The diffuse lobe is weighed by Burley's diffuse (Disney, 2012) in place of what a Fresnel term leaves.
The specular lobe is two GGX lobes where the material's `skinLobes` says so (each one's roughness over
the surface's, and the second's share; a Subsurface Profile's), one by default, masked from the light's
side and the viewer's by the pores the normal map only tilts (`SkinPoreMasking`), so it does not flare
white edge-on, and the environment's as it was. The slot `skin`, linear, scales the radius by the pixel, 0 for a garment painted on the skin.
The sun's shadow on skin is by colour: sharp, and lightened towards one whose taps spread by the widest
radius, at most two texels, by how far each colour scatters, so a shadow's edge bleeds red. The sun past the terminator, which skin carries
round, is shadowed by what blocks it there, looked up in the cascades by the normal mirrored to face
the sun (`lighting.glsl`), so a crease in a face's own shadow (an eyelid, a lip, an ear's folds) stays
dark. Both are the cascades' way; [rays](#sun-shadows-by-rays) have their own, and [a local
light's](#local-shadows-by-rays) is by one ray, its edge uncoloured.

<a id="light-through-skin"></a>**Light through skin** (J105). Thin parts in backlight, ears and nostrils,
let the light behind them through, red the furthest (`brdf.glsl`'s `SkinThrough`), from the sun and
from every local light. The cook bakes the thickness behind each vertex of a mesh whose library
material is skin that scatters (its `skin` parameter's weight above 0), a colour set of its own, its
role `thickness` (`Geometry::BakeThickness`, [the cooked model](#the-cooked-model)): the harmonic
mean of the distances to the mesh along 32 rays into it within 45 degrees of the inward normal, up to
5 cm, so a slab reads within a sixth of its depth. The material block names the set
(`MaterialSets::thickness`), and the vertex stage hands it to the fragment stage, -1 where none was
baked, which lets nothing through. The light inside the skin comes out as a Subsurface Profile's
transmission does in Unreal ([skin](metahuman-shading.md#skin)): `skinTint`, its Transmission Tint Color
(a MetaHuman's skin's by default), times the diffuse colour, the share that scatters, a phase function of
the light against the view refracted into the skin (g 0.5) and what its way through leaves, with no
cosine. That is all of it where the surface faces the light, so lit skin has a little red over its
diffuse light, about a tenth of a lit face's red; and where it faces away, d'Eon and Luebke's slab
transmittance, `SkinTransmittance`, at the baked thickness in units of the widest scattering radius.
It fades out towards the terminator, where neither way is the light's, but for a backlit silhouette's
rim, seen edge-on: there the light grazing by glows a little past it, by how far the surface, taken as a
ball of its curvature, has dropped below that light (`SkinBelowLight`, `kSkinRimFalloff`), as much as
the light is behind, its shadow looked up past the ball's chord (`SkinCrossed`). Skin more than four of those
radii thick lets none through and costs nothing more. Facing the light it is shadowed as the surface is;
facing away, the sun's share takes one comparison. That comparison is in the
point's cascade, looked up past the flesh towards the sun, so skin in another's shadow lets none
through; a local light's is not. With Betty's face filling a 1920 × 1080 frame under a backlight on
the 5060 Ti, it costs about 0.08 ms of the opaque pass (2.685 ms without it, 2.764 ms with it, medians
of four runs of 300 frames, 2026-12-06, when light reached some fourteen times deeper); the shadow's nine taps, as the surface's,
cost 0.14 ms more at a third of that depth ([decided](decisions.md#rendering)). The thickness is the rest pose's,
which a face's expressions barely change; it is the flesh's within a cone about the normal, so a cheek
over the mouth reads thinner than the head the light crosses, which the shadow, looked up only just
past the flesh, keeps dark. The curvature is
constant across a triangle, so it steps from one to the next on a coarse mesh; on the generated face,
48 segments round, the steps do not show. The `skin` and `skin-backlight` reference views draw three
of the generated face, without skin and at 2 mm and 8 mm in red (`scene/skin.yaml`,
`scene/skin-backlight.yaml`, `materials/debug/skin-*.material.yaml`); the variant costs 0.060 ms of
the opaque pass with a face filling a 1920 × 1080 frame on the 5060 Ti (0.632 to 0.692 ms, the sun
alone). `BrdfTests` checks the diffusion and the BSDF with it against `scripts/brdf-reference.py`.

<a id="eyes"></a>**Eyes.** An eyeball's material is `mesh`'s eighth variant, `eye` (`eye.glsl`), built
to MetaHuman's eye: one surface, the cornea's, bulging over the eye's front, its base colour map the
iris and the sclera painted flat about the map's centre, with the eye occlusion and the tear line over
it as blended materials of their own. Its parameters are `iris` (the iris's radius in texture
coordinates and in metres, and the cornea's height above it at its centre) and `limbus` (the ring's
half-width and strength), with `ior`, the cornea's (1.376), which the specular lobe reflects at too:

- **The iris under the cornea**, by parallax ([decided](decisions.md#rendering)): the view, refracted
  into the cornea at its IOR, is followed down to the iris's plane, taken parallel to the surface at
  the cornea's height above the iris (`CorneaHeight`, a dome from the height at the centre to
  nothing at the iris's rim), and the iris is read that far along the surface (`IrisParallax`), in
  texture coordinates by the tangent frame and the iris's radius in each unit. Seen from the side, the
  pupil moves towards the viewer, off where it is painted. A vertex with no tangent sees the iris
  where it is painted.
- **The limbal ring** (`LimbalDarkening`): the colour darkened about the iris's rim, where it is
  read.
- **The sclera's soft diffuse**: the material's `skin` ([skin](#skin)) on the sclera alone, faded
  out across the ring's width over the iris.
- **The wet specular**: the base's own, at the cornea's IOR and the material's roughness, over the
  iris and the sclera alike.

The iris is lit as the dish it is beneath the cornea (`IrisNormal`: the cornea's normal less the dome's
slope and the dish's), so a light from one side is brightest on the other, in a material with `skin`. The `eye` and `eye-angle` reference views draw the generated eye
(`models/characters/eye.glb`: the eyeball, lids, occlusion and tear line; `scene/eye.yaml`) square
on and from 34 degrees to the side, where the pupil has moved. With the eye filling a 1920 × 1080
frame's width on the 5060 Ti (the sun alone), the variant costs 0.014 ms of the opaque pass (1.012 to
1.026 ms) and the two overlays 0.177 ms (0.849 ms without them)
([transparency](rendering-effects.md#transparency)). `BrdfTests` checks `eye.glsl` against
`scripts/brdf-reference.py`.

<a id="hair"></a>**Hair.** A hair card's material is `mesh`'s twelfth variant, `hair` (`brdf.glsl`'s
`kLobeHair`), which shades each pixel as a fibre in place of every principled lobe
(`HairScattering`): Marschner et al.'s three paths (2003) as Karis fits them for real time (2016),
R, the white reflection off the surface, peaking towards the root; TT, through the fibre, bright with a
light behind it; TRT, a second, tinted highlight, towards the tip; each a Gaussian in the sum of
the light's and the view's sines along the fibre (Karis's; Marschner's half angle drew them twice as
wide), widened by the roughness, times a lobe round it, R's shift and width following the way round
(d'Eon et al., 2014), and no n.l; and Kajiya and Kay's
diffuse for the light scattered among the strands (`HairMultipleScattering`), after Zinke et al.'s
dual scattering (2008): from the viewer's side of the strand the hair's colour, which is a mass of
fibres' albedo, and from behind it a fibre's, the colour's square root, so dark hair glows its own hue
with a light behind it. The sun's shadow, which the cascades cast from strands cut out whole, leaves
the scattered light what comes through the casters forward, a fibre's colour for each fibre crossed
(`HairScatteringShadowed`, after Zinke et al.'s global transmittance): within the
[close map](#close-map) the fibres are counted from the depth between the point and the nearest of its
casters, read unfiltered (frame set binding 20, `SunDepthPastCasters`; [by rays](#rays-through-cut-outs),
`ReachByRays`), one a millimetre as in loose hair
(`kHairFibreSpacing`), so hair a few strands deep glows its hue and hair behind a head stays dark;
past it, one fibre is assumed. With the light straight behind, R narrows to a line, whose peak stops
rising at a width of 0.01 (`kHairPeakWidth`) and keeps 0.3 of its strength (`kHairReflectionBehind`), and
no colour is darker than 0.0001 (`kHairMinColour`), so black hair glows pink inside a grey rim
([the backlit hair](metahuman-shading.md#hair-cards)). The base colour is the hair's, which TT and TRT are
tinted by through the fibre. Its parameter `hair` holds R's and TT's strengths, 1 as a fibre gives
them, and the share of the light among the strands, R's weighed strand by strand by the `orm` map's
blue, which a fibre has no metal to read it for (white, and so whole, without a map); its slot `hairTangent` the strands' directions in
the card's tangent space, root to tip, as Unreal's card atlases hold them, up the texture without one.
The sky lights it from across the fibre towards the viewer through the same scattering, its lobes
widened to a sheen (`HairEnvironment`), with no mirror to sample; the sun's shadow is looked up on
the sun's side of a card facing either way. A MetaHuman's grooms take it with their melanin's colour
([grooms](characters.md#a-metahuman-from-its-dna); what is left to match Unreal:
[hair cards](metahuman-shading.md#hair-cards)). The `hair-cards` and `hair-cards-back` reference
views draw the generated tuft so. With Betty's face filling a 1920 × 1080 frame on the 5060 Ti, her
hair's cards cost the opaque pass 0.24 ms more shaded so (1.305 to 1.545 ms; 1.001 ms bald).
`BrdfTests` checks `HairScattering` against `scripts/brdf-reference.py`.

### A screen in the world

A [screen](glossary.md#screen-in-the-world) is an image drawn as the game runs, shown on a model: a
[document](ui.md#a-document-on-a-screen). Three parts name it:

- **The material** names a place where it would name a texture, `{slot: emissive, screen: face}`
  (`Geometry::MaterialTexture::screen`), in the `emissive` slot alone. The screen's light is that
  slot's, so it is the `emissive` parameter's colour and nits times the picture, whatever light
  falls on the surface; a dark `baseColor` is its glass. The default is 0 nits, so the material
  sets one (`materials/props/display.material.yaml` in the test content has 2).
- **The entity** says which screen each place shows and how bright (`Scene::ScreensComponent`), so two
  entities of one model and material show two screens. The brightness scales the nits, moves
  with nothing redrawn, and at 0 is off.
- **The frame's screens** are given to `IRenderer::Render` as `Render::ScreenSource`s
  (`render/Screen.h`): a handle, a size, an overlay to draw, its revision and a picture under it. At
  most 16 of up to 3840 pixels a side. What a camera draws onto one ([views](#views)) is under its overlay, in place of the picture. A screen is as large as whoever makes it asks: 3840 x 2160 is 42 MiB with its
  levels, for one that fills a 4K frame, as [a recording](recording.md) may have; 2048 x 1152 is 12, and enough for a 1080p one.

A place with no screen, a screen that is gone, or an entity with no component, is off: black, and lit as
its glass is. A handle is generational, so one to a screen destroyed never shows the next in its
slot. Bloom, the tonemap and glass in front treat a screen as any surface that glows. It lights nothing
round it; a game that wants that gives it a light.

**Drawing one.** Each screen has one image (`R8G8B8A8_SRGB`), every level, in one element of the texture
table, and a stencil (`ScreenRenderer`). The `screens` pass, first in the frame, draws it when its
revision is not the one the image shows *and* a draw of the frame's view shows it; then makes the levels
by blits, which with the table's anisotropic filter keep it still in the distance. "In the view" is
inside the frustum and not behind a horizon: a screen behind a wall is drawn again. One at rest, or out
of view, records nothing. The exception is an overlay list that saves a layer as a texture (a box
shadow), drawn whether seen or not, since the lists after it draw that texture. `FrameStats::screensDrawn`
counts them. One image does however many frames are in flight: every frame goes to one queue, and the
barrier before a redraw waits on the fragment stage, the earlier frames' reads included. The
specification requires every device to render to, blend, blit and filter that format, so there is no
fallback.

**Binding one.** A draw that shows a screen has a material block of its own, with the screen's element and
the brightness in it (`MaterialCache::ResolveScreen`); every other use of the material reads the shared
block, where the place is the black fallback. So whatever does not go through the draw's block shows the
screen off, never white or another texture: the depth, shadow and masked programs read no emissive slot,
and the environment's capture draws bodies by their colour. A ray's hit is given the draw's block, so
[a mirror](#reflections-by-rays) shows what the screen does.

**Limits.**

- A model file's mesh that shows a screen has one material, as its batch binds one; with more it stays
  off, logged once. An exporter's mesh of one material is enough, and a model has a mesh a display. An
  entity whose `MeshComponent::material` names the screen has no such limit.
- A model's texture coordinates run 0 to 1 over the display, the first row of the picture at V 0, as
  glTF has it. A `box` shape's run the other way up (`scene/screens.yaml` mirrors it).
- The table's sampler repeats, so from far off, where a pixel takes in a coarse level, what touches one
  edge of a document shows in a line at the opposite one: keep its margin plain.
- A material that is loading, or does not resolve, falls back to the default surface as any does.
- The images count in [the texture budget](#the-texture-budget)'s fixed share.

**Measured** 2026-12-13, one run each, a 1020 x 360 document with a shadow and three gradients redrawn
every frame, beside the same one at rest, at 1920 x 1080: the `screens` pass takes 0.038 ms on the RTX
5070 Ti (a frame's wall time 0.883 ms against 0.843, so the layout on the CPU does not show), and 2.0 ms on
lavapipe. At rest it is 0.000 ms on the card.

**A picture under the overlay.** A `ScreenSource` may carry a `Picture` too, a [film](video.md)'s: its
three planes are copied to `R8_UNORM` images of the screen's own, through a staging buffer per frame in
flight, and a pass of ours (`screen_picture.frag`) turns them to colour by the picture's matrix and range
into the image's first level, after its black clear and before its overlay, fitted with black bars
where its shape differs (`FitPicture`). Vulkan's YCbCr samplers are not used: they must be fixed in a
descriptor set's layout, which the texture table's is not. A screen may have a picture and no overlay.
The renderer says which screens its last frame saw (`IRenderer::SeenScreens`), so a film no one sees
decodes no picture. The levels, the binding and the rest stand. The `screens` reference view shows the
bench, made with the console's `display` ([the app shell](app-shell.md#the-console)).

### Decals

A decal is a marking laid over whatever surfaces it falls on: a stripe over several deck plates, a number on one door of many, what a shot
leaves (J133d). A model's own markings stay in its mesh, by its `decal` [coordinate set](#texture-coordinate-sets).

```yaml
  - id: number
    parent: leaf
    transform: {translation: [0, 1.5, 0.034], scale: [0.36, 0.36, 0.02]}
    decal: {material: materials/decals/door-number.material.yaml, order: 1}
```

- **Its box** is the entity's transform, as a [room's](audio.md#rooms) is: from -1 to 1 along each axis, so the scale is half its size. The picture lies across X
  and up Y, and is laid on what faces +Z. It moves with its parent, so give the box of what is on a thing that moves only
  the depth of that thing's surface.
- **Its material** is one of the program `mesh`: base colour, whose alpha is how much it covers, normal map, `orm` and glow, animated or not. The
  other lobes are not read. A material of another program is refused in the log.
- `order` (0) puts one over another; `repeats` ([1, 1]) is how many times the picture goes across the box and up it.

**How it is laid** (`decal_marks.glsl`). `mesh`, `mesh_triplanar` and `ground` mix it into the surface before any light is added, so it is lit, shadowed, occluded
and mirrored as the surface is. The colour, roughness, metalness and glow go over to the decal's by its cover. Its normal map's slopes are
added to the surface's, whose relief shows through paint. The decals in view are listed by cluster in the order they are laid
(`cluster_decals.comp`), as the lights are, and a cluster whose list does not fit walks them all.

- **No line shows round a box**, as the texture's level is found from the plane the surface lies in at the pixel and not from the pixels beside it. A box's sides are
  smoothed over a pixel, and its two ends over the last 30% of its depth.
- **What faces away takes none**: it goes from whole at 60° between the surface and the box's axis to none at 75°. So a box set at 45° to a corner marks both its sides, and one on a
  deck does not smear down a step.
- **What refuses them**: a material whose `decals` parameter is 0, as what walks over a marked deck should have, or by a share where it is less than 1. Skin, eyes, hair and what is
  blended or lets light through never take any. Nor do `glass`, `planet`, `unlit`, plants and particles.
- **What a ray hits shows them**, so a mirror has them too, and [probes](#rooms-lit-by-probes) are filled with what bounces off them. The clusters hold the view alone, so a hit finds them by slabs: the box about them all is cut into 128
  across each axis, each with a bit a decal, and a place's are those in all three of its slabs (`SlabDecals`).

**Put down in play:** `Scene::LayDecal` lays one on a point of a surface, on the entity that was hit, which it then goes with. Past the most (256 unless the
call says otherwise) the oldest fades over 3 s and is gone. They are no part of the scene's file. The console's `decal` does it by hand.
A material used only in play is loaded as it is first laid, and that decal shows once it is in.

**What it costs**, on the opaque pass at 2560 x 1440, as the scenes of `scripts/make-decal-benchmark.py` have it. On a quiet machine (2026-12-29):

| | RTX 5060 Ti | RTX 5070 Ti |
| --- | --- | --- |
| a hundred in view, over half of it | 0.37 ms | 0.19 ms |
| one over the whole view, with all three maps | 0.42 ms | 0.22 ms |
| none in view, once the scene has had one | 0.09 ms | 0.05 ms |
| a mirror as large as the view, a hundred in it | 0.39 ms | 0.19 ms |

**A scene with none pays nothing**: the code is compiled in at the first decal, as that for the [lights' shapes](#light-shapes) is (`PipelineCache::FitLights`), and stays for the rest of the run.

**Limits.** The [ambient occlusion](rendering-effects.md#ambient-occlusion) reads the vertices' normals, so not a decal's. A decal's textures are held whole while it is in the scene
and not [streamed](#streaming-textures) by its size. It marks all that is in its box, whatever it is on, but for what refuses it.

The `decals` reference view has a stripe over the decks of a corridor, a number on a door that slides and a scorch over a corner (`source/test/content/scene/decals.yaml`,
its pictures `scripts/make-decal-textures.py`'s).

### Models and textures

`MeshComponent` names a model file by virtual path (`models/crate.glb`), so a
[mod](glossary.md#mod) can shadow it, or a procedural shape sized by the transform's scale.
`ModelCache` resolves either. A glTF file is read and parsed once, through fastgltf on the I/O
worker, for both its geometry and its [rig](animation.md#a-gltf-models-rig): the parse is
`Geometry::GltfFile`, cooked or not ([the cooked model](#the-cooked-model)), its loader registered by
the animation module, and the model and the rig are each a resource made
from it (`Resource::DerivedLoader`, [resources](files-and-mods.md#resources)). The model is a
`Render::Model` for each of the file's meshes that a node draws (`Render::ModelSet`), each with its
own levels, bounds, sets and buffers, and shared by every node that draws that mesh; a shape is a set
of one.
One read on a change makes both again. The model is uploaded by its loader's `finish` on the main
thread. The scene asks for a model's rig as it loads, and the renderer for the model straight after
(below), while the rig's read is in flight, so the model is made from that read once it lands, an
`Update` after the rig. The parse is dropped once the two have it, so the file is not held in
memory beside them; a model first asked for after that reads the file again.

A model's levels of detail are its file's (`GltfFile::Levels`), chosen by `SelectLod`
(`render/Culling.h`); a cooked file's levels share their source primitive's vertices, read once,
and their materials are the finest level's. A file's authored levels ([the cooked
model](#the-cooked-model)) are each a mesh of its own, and each member's `Model` carries its group's
errors (`m_groupLods`): of an entity's draws of one group, `SelectAuthoredLevels`
(`SceneDraws.h`) leaves the one `SelectLod` picks over those errors at its finest member's bounds,
kept in the hysteresis band of the level it wanted last frame, before anything else reads the draws;
where that level's draw is missing, the nearest finer level drawn is kept, or where none is, the
finest drawn; the others are neither deformed, drawn nor
shadowed. The draw left is keyed by its group, not its node (`kLevelGroupPart`), so a change of
level is one draw changing model. The finest level an entity's groups are drawn at
(`FinestDrawnLevels`, `IRenderer::DrawnLevel`) is what its control rigs evaluate at the next frame
([the level drawn](characters.md#riglogic-in-the-engine)). Each member is a model of one level, so the geometry budget keeps
every level of a group loaded, and the deform pass rests a member past its cap rather than taking it
coarser. A file that was not cooked is one level, exact, and is
logged as a warning naming `jettison_cook`. A model's own base-colour image, which a primitive that
binds a library material does not read ([the material library](#the-material-library)), is a KTX 2
file where its texture names it through `KHR_texture_basisu`, as a cooked file's does, and otherwise
decoded by stb_image (below). The deform pass reads all eight of a vertex's joint matrices whatever their
weights, so a joint of no weight is read as the skin's first, and one weighed past the skin's
joints is refused: for a mesh several nodes draw, past the fewest of their skins' joints, and a mesh
with joints that a node draws with no skin is refused too.

A procedural shape (`render/Procedural.h`: UV, ico and cube spheres, rings, cylinders, boxes) is
made on first use, each with five levels of detail but the box, which has one.

A model, file or shape, that no draw or prefetch has asked for in `ModelCache::kModelIdleFrames` (300
frames, five seconds at 60) is idle: it stays loaded, as the camera may turn back to it, until memory
needs its room (`ModelCache::EvictIdle`). Then the idle models are released, the one unresolved
longest first: before a model loads whose pinned pages the page pool has no free slots for, so a
scene that spawns and removes many different models still draws the new ones by meshlets; one a frame
while the view wants pages the pool has no room for; and while the budget's fixed share is over the
budget. One asked for again after it went loads again. A replaced scene releases the models its new
contents do not name at once, after the frame that resolved theirs (`ModelCache::ReleaseUnresolved`).
A file's handle is released, so a load still in flight is dropped and a model another handle holds
stays, and the models' buffers and meshlet slots wait out the frames in flight as any retired model's
do.

A scene's models are asked for as it loads (`IRenderer::PrefetchScene`), not the first frame that
draws each, and the shell holds the scene behind a full fade until every model file it names, and
the library materials those bind with their textures ([the material library](#the-material-library)) and
[pipelines](#pipelines-made-off-the-frame), has loaded or failed and every mesh shown is posed by its rig, which a model file's mesh is drawn
after, `App::kPrefetchSeconds` (5 s; with `--frame-step`, 5 s of the run's own frames) at most, so the first frame shown draws complete. The first scene
is held from the frame the renderer is made, which is after it loads, and is not ready
(`Shell::SceneReady`) from its load, the game's `SceneLoaded` included. Under the hold the frame shows the stronger of the game's fade and a playing
sequence's (`Application::ApplyFade`), each kept as it was asked for. Past the wait, the scene is shown as it stands and the wait is logged. A game can wait on the same
(`Shell::SceneReady`), holding its own effect over a change of scene.

#### Fading in what loads late

A draw first drawn after its scene is shown fades in from nothing to whole over
`Render::kDefaultFadeInSeconds` (0.3 s), set by `IRenderer::SetFadeInSeconds` and the console's
`fade_in [seconds]`, 0 for none: a model that loads past the prefetch's wait, or whose material does, an entity a game adds,
or one shown again after it was hidden (a layer, `HiddenComponent`). A draw is known by its entity and
part (`DrawKey`) and the model it draws, as its level of detail's hysteresis is
(`Renderer::SelectLods`), so a part whose place draws another model starts afresh; a level group's
draw is known by its group alone, so a change of level does not fade. It fades from the
first frame it is drawn, by presentation time, so a fade looks the same at any frame rate; one culled
by the view stays drawn, so turning back to it does not fade it again. One once whole stays whole
whatever `fade_in` is set to later, and one still fading keeps how far it has come and takes the new
length for the rest. What is first drawn on its scene's first frame, under a whole
screen fade (`SetFade` at 1, as the shell holds a scene's first loads), or on the frame after one,
which shows what loaded while the fade held, is whole from its first frame. At [a cut](rendering-effects.md#what-goes-over-a-cut)
everything loaded is a new shot's: each fade under way, a draw's, a level's, a meshlet cut's or a texture's, is done, and a
level the new distance picks is drawn at once (`Renderer::NoteCut`); what loads after the cut fades in as ever. A scene's contents are
known by `Scene::Generation`, unique to every scene of the process, so a renderer given another
scene forgets the last one's fades and levels.

An opaque draw fades by a dither: each pixel past the share it has faded in is left out
(`assets/shaders/include/fade_in.glsl`, the R2 lattice on the pixel in integer arithmetic), so it
needs no sorting and its depth stays right. The depth prepass and the opaque programs leave out the
same pixels, to the bit in every pipeline: the opaque pass's depth test passes at what the prepass
laid down or nearer, so where the prepass left a hole, an opaque program that did not leave it out
too would draw colour over what is behind with no prepass ID or normal there. A program says it
leaves them out with `fades: true` (`ProgramDefinition::fades`), as the engine's do; a draw any of
whose materials' programs does not is whole from its first frame, in both passes. Glass fades by the
same dither, so a model of glass and other materials fades as one. Until a draw is whole it has no
outline and writes no outlined stencil bit, since the outline passes would read its holes as edges,
and it hides nothing behind it from the horizon culling. The fragment is demoted to a helper once its
colour is made (`shaderDemoteToHelperInvocation`, required of every 1.3 device), so the
derivatives its quad takes are whole. The fade rides in the instance as the range of the dither's
values it draws (`GpuInstance::fadeFrom` to `fadeIn`, [0, 1) whole), so instances of one batch fade
apart, by meshlets and by the indexed path alike. The shadow pass has no
fragment stage, so a fading draw's shadow is whole from its first frame. [Temporal
anti-aliasing](rendering-effects.md#temporal-anti-aliasing) does not smooth the dither, whose pattern stands still on the screen.

The [reference frames](build-and-gates.md#reference-frames) are captured with `fade_in 0`, so they stay
the same to the byte; the `fade-in` and `fade-in-indexed` views turn it back on, with the depth
prepass, to catch the generated asteroid half faded in by meshlets and indexed (`scene/fade-in.yaml`),
the indexed one cross-fading its finer levels as they load.

##### A stand-in and what it stands for

A mesh whose entity has a `Scene::StandInComponent` stands for the meshes under it, as a [far model of ground](terrain.md#clusters) does for its tiles. The one is drawn or the
others are, by the component's `near`, and never before every mesh under it is loaded with its materials and their pipelines (`CollectDraws`, `StandIn`). They change places over `fade_in`'s
time by the same dither, the stand-in drawing the values above the share it has given and the others those below, so together they leave no hole. While they do, the
stand-in casts no shadow in the cascades and no ray meets it. What is under a stand-in does not fade in for itself, and its model is let go once no frame
has asked for it (`ModelCache::ReleaseStoodInFor`), without waiting for memory to be short, with the library materials that it alone had.

A draw on the indexed path whose level changes, by its distance or as a finer level loads,
cross-fades from the level it drew last frame over the same time (`Renderer::SelectLods`,
`ChangeLevel`, `LevelRange`): its new level draws the dither's values below the share it has come in, and the
old one, an instance of its own in the view, the rest, so each pixel both levels cover is drawn once
between them, in the prepass as in the opaque pass, and the old level is wanted, so kept loaded, till
it is done. Where their silhouettes differ, a pixel only one covers is drawn at that one's share
alone, so the background shows through the rest of it till the change is done: a dither cannot draw
a level where it has no surface. A change back to the level being faded from keeps the pixels each
draws, the fade run backwards with the new level at the top of the dither's values, and a change to a third level waits, the pair drawn on, till the change under way is done
(`ChangeLevel`), unless the level drawn is no longer loaded; one on a frame drawn whole (above) does
not fade. A level group's draw whose level is another model's does not cross-fade, as their levels
are not one model's. A draw by meshlets takes no indexed cross-fade, though its model's levels may
have one under way for an instance drawn indexed; a frame past the instance cap that keeps only one
of a change's two instances draws that one whole; and the horizon culling takes the coarser of the
two levels' silhouettes till it is done. Both instances carry the draw's object ID, so an outline sees one shape;
the shadow is the new level's from the change. A deformed draw, which the deform pass poses at one
level, a draw whose materials do not fade, and one with a transparent primitive at either level,
which is not dithered, change level at once. The `level-fade` view raises the level-of-detail
threshold at 2 s, once the asteroid's finer levels have loaded and settled, and catches it 0.3 s
into the change, with the depth prepass.

A model file's meshes are not drawn until the library materials its primitives bind, and their
textures, have loaded or failed (`ModelCache::Resolve`), as the prefetch waits for them, so a model
that loads late fades in whole rather than showing its own materials and then snapping to the
library's; it is held once, so a reload that binds other materials draws its own for a primitive
until they load. The prefetch looks at what its models bind every time it is asked
(`ModelCache::Prefetch`), so a scene shown again waits for a material's texture changed since.

A draw by meshlets whose model's cut changes as its pages come cross-fades the same way, a model at a
time (`MeshletResidency`, `MeshletStreamer::Stream`): its group table marks each group's residency
now (`error.y`) and before the change (`error.z`), the task stage keeps a meshlet in either cut in
the camera's view and hands on which (`MeshletVisibleCuts`), and the mesh stage gives a meshlet of
the new cut alone the dither's values below the share come in (`GpuInstance::cutFade`,
`Model::m_meshletFade`), one of the old cut alone the rest, and one in both the whole. The pages
placed during a fade wait out of the group table, held from eviction while they are wanted, and start
the next fade when it ends, timed from the frame that draws it (`MeshletResidency::FadeBegan`), so a
model refining in several steps takes the fade's time more a step; they are held before the pool's
room is counted, and a read counts the holds it sets off, so no page is asked for that they would
leave no slot for. A change of `fade_in`
places a cut's fade back in time as it does a draw's (`RetimeFade`).
A page evicted leaves both cuts at once, its slot another's; a shadow cascade draws the new cut
alone, the shadow pass having no fragment stage to dither; a draw whose materials do not fade takes
the new cut whole, its task stage keeping no meshlet of the old cut alone (`cutFade` 1). The
silhouettes of the two cuts differ as two levels' do (above). A fade is not waited on as streaming is (below), as a fixed-step run's clock holds
while it streams. A texture's finer levels fade in as they stream ([the texture fade](#the-texture-fade)).

Textures decode on the I/O worker with no device (`render/Texture.h`):

- **KTX 2** files transcode from Basis Universal to BC7, or to RGBA8 on a device without block
  compression, keeping the file's colour space. One of half floats (RGBA16F) is data 8 bits are too coarse for, as [where a road
  lies](terrain.md#roads-as-built), and is read as it is, with no levels made for it.
- **PNG and JPEG**, through stb_image, are for development. They get a mip chain built on the CPU by
  the cook's own box filter (`Geometry::HalveImage`), averaged in linear light for sRGB data. The name's map word sets the colour space, as it does in
  the cook (`Geometry::MapWord`): `color` and `emissive` sRGB, the rest linear (`panels-normal.png`),
  and a name with none sRGB.

A file's header claims the size its decoder allocates, so either is refused, naming the file, before
anything is allocated: a KTX 2 file past 16,384 texels a side (lavapipe's `maxImageDimension2D`),
an stb_image one past 4,096, since its mip chain is built here. A KTX 2 file's index is held to the
file, and its levels to the bytes it has before libktx loads them, and each to the data it is given
before it is copied ([what a loader checks](files-and-mods.md#what-a-loader-checks)).

A CPU device is given RGBA8 rather than BC7, and its material sampler takes no anisotropy. Lavapipe
decodes BC7 and filters anisotropically in software at every fetch, each of which multiplied the
opaque pass's cost (measured 2026-11-11 and 2026-11-12, [decided](decisions.md#rendering)).

Nothing a frame in flight may read is freed on the spot. A model, or a texture and its element of
the table, that a reload replaced waits in a queue for `kFramesInFlight` frames.

#### Placing models and ray structures

What is copied or built once, a model's buffers, its pinned pages and its [ray structures](#ray-tracing), is recorded as it is made into one command buffer (`DeviceContext::Ahead`), and
submitted in front of the next frame's own by the frame's one submission. Nothing waits for it, and what it read is freed with the frame. A wait for the queue is a wait for the frame the
device is drawing, 1 to 4 ms then, and a submission for each model some 0.7 ms (J199). Only where what one more reads would make it over 64 MiB together are those before it submitted and waited for (`DeviceContext::kMostAhead`), which
a scene that loads whole comes to and a camera that travels does not. Work that has to be done before the next line, a texture past the staging area or the sky's bake, has a
submission of its own, which takes along what is ahead of it. Where the device refuses that submission, the work fails by itself, and what was ahead of it stays ahead of the next: a
texture that is not placed leaves the models made before it their copies.

#### Placing textures

A camera that jumps can have hundreds of textures read at once. No texture waits for the queue, and a frame places only some of them (J174):

- **Its image is made and its bytes are staged** as its load is finished (`TextureStaging`, `TextureUpload.h`), before the frame. The frame's command buffer begins
  with the copies, all together, ahead of everything that samples them, in fragment and compute shaders alike.
- **One staging buffer is made and kept,** with an area of 24 MiB for the next frame and one for each frame in flight. What does not fit waits for the frame
  after. The images' memory is VMA's blocks: the 5,232 textures of the ground of `scripts/make-wide-ground.py` were flown over with some 40 allocations of the driver's.
- **Loads are finished for 4 ms a frame** (`kFinishingAFrame`), models' and materials' among them, in the order they were asked for
  ([resources](files-and-mods.md#resources)). [Clusters](terrain.md#clusters) are asked for nearest first. The rest are still loading: a stand-in stays, and a model is not
  drawn before its textures are in.
- **What waits for all of them:** a run by a fixed step and a scene held behind its fade take no limit. A screenshot and a benchmark wait while anything is loading. There, textures past
  the area are copied at once and waited for, 24 MiB at a time, as is any texture larger than that.
- **A texture let go, reloaded or given finer levels before its copy is recorded** takes its copy with it.
- **The interface's textures** are uploaded and waited for one by one (`UploadTexture`), as a frame may ask for one while it is recorded.

Finer levels, below, are placed the same way, after the frame's new textures. The [meshlets' pages](#streaming-meshlets) keep a limit and a buffer of their own.

#### Streaming textures

A material texture's finer levels stay in its file until a draw is near enough to show them
([J79](characters.md#j79-texture-streaming)). A cooked KTX 2 file larger than
`kStreamedLevelTexels` (128) a side is read by range from the mount it is found in
(`Resource::Loader::load`, which reads a file itself in place of the resource manager's whole read):
its header, then its index, data format descriptor and key/value data, then its levels of 128 a side
and smaller, one range, as the file holds the smallest first (`Render::Ktx2HeadBytes`,
`ReadKtx2Levels`, `Ktx2LevelRange`). Those levels are a KTX 2 file of their own to libktx, its
header and index rewritten for them (`DecodeKtx2Levels`), so they decode to the bytes the whole
file's same levels do, and to no more: a run of one RGBA8 level is given no chain of its own, as a
whole file of one level is, so it takes the bytes the budget counts for it. A file read whole instead: BasisLZ (ETC1S), whose levels share one global
table; one whose levels are not laid out smallest first; one no larger than 128; and one whose level
of 128 is not its largest halved exactly, since a device samples a smaller base image at other
weights. PNG and JPEG are read whole, as are a model's own embedded images: decoded as the model loads, on
the I/O worker, and uploaded with its buffers (`MaterialCache::PlaceBaseColors`), so a frame only reads
the slot each was given. Every range is of the file first found (`FileSystem::ReadRangeOf`): one put in its
place is refused, logged, and the texture keeps the levels it has until it reloads. One refused (past the decoder's limits, not an image, or with no element of the
texture table left) is logged, naming the model and the primitive, and its primitive draws white.

Each frame, every draw in the view of a named material, or of a library material its model binds,
says which level of each streamed texture it samples at its finest (`MaterialCache::Resolve`,
`WantLevels`): the most pixels a unit of the model covers anywhere in its bounds, at their nearest
depth, no nearer than the near plane, stretched as the frustum's corners stretch a surface square to
the ray, by the transform's largest scale, so a unit along its most stretched axis is counted at its
most (`Render::TexelPixelsOf`); a draw of a masked material, in the view or out of it, wants for its
base colour, the one map its shadow samples, the finer of that and what the finest cascade it casts
into draws:
the cascade's texels a metre, by the same scale (`Render::CascadeTexelPixels`), at any distance
sunwards, since a cascade is orthographic and keeps a caster however far towards the sun it is
(`CastsInto`), the cascades fitted before the materials resolve (`Renderer::FitShadows`); over the fewest texture
coordinates a unit of the model's surface spans, as a device's level of detail reads them, for the
set the slot reads (`Model::m_texCoordDensity`: over the triangles at rest, the shorter axis of the
map from a triangle's plane to its coordinates, or the longer over the material sampler's 16x
anisotropy times the root of two, whichever is more; 0, the finest, where a triangle's coordinates
meet at a point), times the texture's shorter side, along which a unit of coordinates spans the
fewest texels; then one level finer than that bound (`kStreamedLevelMargin`,
`WantedTextureLevel`), for a device's own arithmetic and a shape weighed past its rest. A program
whose fragment stage reads a slot through another coordinate, projected (`mesh_triplanar`), by
longitude and latitude (`planet`) or moved further than a level, has every level wanted for any
draw; one that reads each slot through its set as it is says so with `streams: true`
(`ProgramDefinition::streams`), as `mesh`, `unlit` and `glass` do. `ground` lays its textures by the metre along the
model's axes: a slot's `repeats` names the parameter that has its repeats a metre
(`ProgramTexture::repeats`), which stand in for the coordinates' density, less what the steepest slope stretches them. A texture's want is
its draws' finest in the last frame that drew it; what it is given is the
[texture budget](#the-texture-budget)'s.

`MaterialCache::BeginFrame` asks the I/O worker for the levels the budget gives each texture and all coarser,
four textures at once, by one ranged read of the mount it was loaded from, decoded there; the next
frame after a read lands makes the texture an image with them, [placed](#placing-textures) as any texture is,
gives it a new element of the table, so a frame in flight reads the old one, and retires the old
image. A read that fails is logged, and the texture keeps what it has until it reloads. While a
texture's levels are being read, or given and not yet asked for, the renderer is streaming (`IRenderer::Streaming`), so a
fixed-step run's clocks hold and its screenshot waits for them, as for meshlet pages. `GetFrameStats`
gives what the material textures hold on the device, every level (`FrameStats::textureBytes`), as do
the Renderer panel and `--benchmark`; the run's last line from the material cache gives the reads
placed, the most the textures held and the budget. The reference frames are drawn with every level
a view samples streamed in, within the default budget, so they are the same to the pixel as with every
texture read whole.

#### The texture fade

A finer level that arrives sharpens over `fade_in`'s time rather than snapping
([fading in what loads late](#fading-in-what-loads-late)): the texture's draws sample it no finer
than its old image's finest level, as a level of the new one, eased to the new one's finest
(`TextureStream::lodFrom`, `lodClamp`), from the first frame that draws the new image, by
presentation time. A frame shown whole begins it whole, a change of `fade_in` retimes it
(`MaterialCache::RetimeFades`), a read that lands during a fade starts it again from where the clamp
stands, and a texture given fewer levels takes them at once. The clamp rides in the slot's word of
the material's block, above the element, in 256ths of a level (`MaterialCache::SlotWord`,
`material_block.glsl`'s `MaterialTextureMinLod`), so it needs no binding of its own:
`MaterialTexture` and `MaterialTextureGrad` give it to the sample as its least level of detail
(`textureClampARB`, `textureGradClampARB`: SPIR-V's `MinLod` operand, the device's
`shaderResourceMinLod`), so the level the sampler takes, anisotropy and all, is clamped where it is
taken, on any device, however it rounds its anisotropic rate. The clamp is the draw's, so the branch
on it is the whole quad's. Vulkan leaves derivatives undefined where a quad's pixels part, so
`mesh.frag` reads every map before a pixel's own values decide anything: the wrinkles and the
anisotropy's direction map before the interpolated tangent, which can cancel at one pixel of a
quad, decides whether they are used. The lighting takes no derivatives at all, its single-level
irradiance and lookup table read at that level (`textureLod`), so a pixel whose blended surface only
darkens skips it on its own. A slot with no clamp samples as it always has. A draw wants a level
finer than it samples (`kStreamedLevelMargin`), so the clamp passes what most of its pixels sample
before the fade ends, and a material sharpens in the fade's earlier part. A fade is not streaming: a fixed-step run's
clock runs through it.

The reference frames are captured with `fade_in 0`, so they are unchanged; the `texture-fade` view
(`scene/texture-fade.yaml`, a box of one level, so nothing else changes as the camera nears it)
catches a board's floor grid half way through its sharpening.

#### The texture budget

What the material textures hold on the device is bounded by one budget
(`RendererOptions::textureBudget`, `--texture-budget <MiB>` or the setting `render.textureBudget`,
in MiB, fractions too; 2 GiB, `kDefaultTextureBudget`, a best guess: an eighth of the 16 GiB of the
smallest card measured, about twenty MetaHuman heads at 2048 a side, every level), in
`GetFrameStats` (`FrameStats::textureBudget`), the Renderer panel and `--benchmark`. It is planned
as [the geometry budget](#the-geometry-budget) is, by the same planner (`PlanLevels`), a streamed
texture's levels counted from its coarsest loaded as a model's are, its bytes for each count from its
levels' sizes in the format it is given (`TextureLevelBytes`, `TextureSource::bytes`):

- **Fixed share.** What is not streamed (a texture read whole, a model's embedded images, the
  fallbacks) and each streamed texture's levels of 128 and smaller are held whatever the budget says;
  the finer levels give way to them, and the Renderer panel says by how much they pass it.
- **Order.** Once a frame's draws have resolved their materials (`MaterialCache::PlanTextures`), the
  textures are planned in the order of their paths, so the same wants give the same levels. A
  texture its draws want finer than it is given gains a level a plan, the one furthest short of its
  want first, which is the one whose draws see the most pixels a texel (`LevelOrder::MostShort`);
  planned again until nothing gains, the shortfalls even out a level at a time, and each texture is
  read once, to where it settles. Room is made from the finer levels of textures no draw wanted that
  frame, the least recently wanted first, and of those wanted coarser than they hold, down to their
  want, only where that makes room enough. Over the budget, those go first, then the wanted, a level
  at a time from the one least short of its want, so a farther head's give way before the nearest's.
  Screen area is not weighed: a texture's shortfall counts the same on a face close up as on one
  far off.
- **Reading.** A texture given coarser levels is read again from its file, its coarser levels alone,
  before the reads that take the room it makes, and a texture given finer levels is read only once the
  budget holds them beside what the textures hold now and what the finer reads in flight will add: the
  room a coarser read makes is spent once it has landed, since one that fails keeps the levels it has,
  and the texture waiting on it waits for the next plan, which plans around them. Finer levels that
  land where the budget no longer holds them beside what the textures hold, a new texture's coarsest
  levels having arrived while they were read, are let go, and the texture's next plan starts from what
  it has: a new texture's coarsest levels come first. A texture being read, or whose read failed, holds its
  levels as they are: a plan neither takes any of them nor gives it more (`LevelUse::fixed`), so the
  others make room around it, and it keeps its share until its read lands; the image it replaces waits out the frames in flight uncounted, so the textures can pass the
  budget by a replaced image for those frames, as geometry can, and the most the run's last line
  gives includes them.

Four copies of the MetaHuman Betty, at 0.6, 2, 5 and 10 m on the RTX 5060 Ti (2026-12-03), hold
141.9 MiB of the 219.8 MiB their textures take whole: in a budget of 142 MiB the frame is the same
to the pixel as unbounded, in 100 MiB 7 pixels differ, the farther heads' finer levels given up, and
in 60 MiB the nearest gives way too (1,347 pixels).

### Texture coordinate sets

A model's texture coordinate sets (`TEXCOORD_n`) and colour sets (`COLOR_n`), up to eight of each
(`Geometry::kMaxVertexSets`), are streams of their own rather than part of the fixed vertex
(`Render::Vertex`), which keeps the position, the normal, the tangent and the skin for the indexed path; a
meshlet page's table carries the position, normal and tangent as three streams more ([drawing
meshlets](#drawing-meshlets)). A set is named by a role, so a material written for one asset
reads the right set on another whose sets differ in number and order
([decided](decisions.md#rendering)); the roles are Manifest's art standards'
([texture coordinate sets](../../manifest/docs/art-standards.md#texture-coordinate-sets)).

- **Roles.** An asset's cook settings name its sets in their order, `uvSets: [unique, trim]` and
  `colorSets: [base, wear]` ([the cook](dense-geometry-and-ray-tracing.md#the-cook)). A mesh's only
  set of a kind, named by none, plays the default role, `unique` for texture coordinates and `base`
  for colours; a model that was not cooked has its first of each so, and the rest unnamed
  (`Geometry::GltfFile::Sets`). A procedural shape's texture coordinates are `unique`, and its colour
  `base`.
- **Reading them.** A material's texture slot names the role it reads, `uv: trim`, `unique` when it
  names none, and its `vertexColor` the colour set its program multiplies by, `base` when it names
  none. When a material binds to a model, the material cache finds its roles among the model's
  (`Geometry::ResolveSets`) and writes what it found into a block of its own for each set of roles the
  material is drawn on: each slot's set, the sets the vertex stage fetches, and the colour set. A role
  the material names and the model lacks makes the draw fall back to the model's own material,
  logged once, naming the material and the model; the default role the model lacks is read as zeros,
  or white for a colour, as a mesh without the attribute always was. A model's own material reads
  the set its glTF texture names (`texCoord`) and its `base` colour set, as glTF's `COLOR_0` is
  read. Triplanar programs read no set.
- **On the device.** Each model has a stream buffer: a table of sixteen entries, its texture
  coordinate sets and then its colour sets (`Render::GpuVertexStream`, `mesh_vertex.glsl`'s
  `VertexStream`), each the set's offset from the table, its stride, components, type (float, or 16
  bits unsigned normalised) and, for a texture coordinate set, the offset and scale that take a value
  back to its range; then each set's values, as the cooked GLB stores them, so a meshlet page's
  streams ([below](#the-meshlet-page-file)) are read through the same entries at their own address.
  A texture coordinate set that some of the mesh's primitives lack is the exception: it is taken back
  to its range as it is read and stored as floats, so the zeros of a primitive without it stay zeros
  rather than reading as the range's least value. The buffer is allocated at the 16 bytes
  `VertexStreams` declares (`Render::kStreamTableAlignment`), every stream's offset rounded up to
  them, and its address is checked against them.
  A draw pushes the table's device address (`draw.glsl`), and `mesh.vert` fetches, by
  `GL_EXT_buffer_reference`, only the sets the material's block names, handing them on two to a vec4;
  a fragment program reads a slot's through `MaterialTexCoord` (`mesh_tex_coords.glsl`). Device
  choice refuses a device without buffer device addresses.

The `trim` reference view draws the generated station panel with
`source/test/content/materials/trims/panel-trim.material.yaml`, its floor grid through the panel's trim
set and its glow through its unique set; the render suite resolves one material's roles on meshes
whose sets differ in number and order.

### The deform pass

The frame's first pass ([the frame](#the-frame)), in compute (`assets/shaders/deform.comp`), poses
each skinned or morphed draw's vertices once for every pass after it, so the vertex stages do not skin: the
cascades, the depth prepass and the opaque pass read one pose, and [ray tracing](#ray-tracing)'s
refits read it too. It is the characters track's
([characters](characters.md#the-deform-pass)), where blend shapes join it ([J52](kanban/00-epics/characters/p0-ep-j52-blend-shapes-in-four-steps.md)).

- **What it reads.** The draw's joint matrices, from the frame's skin palette, and its model's
  vertices (`Render::Vertex`) by their device address, `render/Mesh.h` asserting the offsets the
  program reads them at. Each vertex's eight joints are weighed and summed in the order the vertex
  stage summed them when it skinned, so every reference frame held to the pixel when the pass came in.
- **Shapes** ([J52a](characters.md#j52a-blend-shapes)). A draw whose pose weighs any of its model's
  morph targets (`SceneDrawCommand::morphed`) is morphed before it is skinned, as glTF has it, and
  one with no skin is deformed for its shapes alone, placed by its node as before. Its model's targets
  are read by vertex (`Render::MorphTargets`) and laid out on the device by target
  ([J81c](kanban/03-done/characters/p2-ft-j81c-deform-pass-reads-weighed-shapes-only.md), `PackMorph`), after its sets in its stream buffer: a word saying where the
  deltas start, each target's run's start and one past the last, then the deltas
  (`Render::MorphDelta`, a vertex and its position, normal and tangent deltas, ten words), each
  target's rising by vertex; a level's buffer holds its own vertices' deltas. The draw's weighed
  shapes, those of a weight not 0, ride in the frame's skin palette after its joints, each its target
  as bits and its weight, eight to a matrix's place (`DeformRange::weighed`, `firstWeight`), so the
  pass binds nothing new and reads no delta of a shape not weighed. Each invocation of a workgroup
  finds one weighed shape's first delta for the group's 64 vertices by a binary search, and the group
  adds each shape's deltas for its vertices in shared memory, a shape at a time in target order with a
  barrier between, a vertex at most once a shape: no atomics, and each vertex's sum in the order the
  pass summed by vertex before. A draw that weighs no shape is not morphed, so it costs what its
  skinning does. Each delta is added at its weight to the position, the normal and the tangent's xyz,
  which the vertex stages normalise. Weights below 0 or past 1 are taken as they are. A wrinkle region's own channel
  (`wrinkle.<region>`) has no deltas and its pose's weight is 0, so it deforms nothing.
- **Wrinkles' weights** ([J52b](characters.md#wrinkle-maps)). After the deformed draws', the palette
  holds, three matrices' places each (`kWrinkleMatrices`, 48 floats since J81g), the wrinkle region
  weights (`Animation::MeshPose::regions`) of every draw, deformed or not, that weighs any
  (`DeformRange::wrinkles`, one more than the first matrix, 0 for none, in `GpuInstance::wrinkles`); the palette is bound to the fragment stage too, which reads them
  by the instance (`wrinkles.glsl`), never by the material, so faces of one material stay one draw.
  A draw past the palette's limit draws without its wrinkles.
- **What it writes.** Each deformed draw's share of the frame's deformed vertices
  (`Render::GpuDeformedVertex`, `Render::PlanDeforms`): the vertices of the level it is drawn at,
  which, its model's levels laid out coarsest first ([the geometry budget](#the-geometry-budget)),
  are the first of its model's and every coarser level's too (`Model::DrawnVertices`), as a
  position, a normal and a tangent in the model's space (the normal by the blended skin's inverse transpose, so it stays square to a face a joint stretches, the linear part itself for a collapsed one; the tangent's xyz by the linear part, as a direction, its w the vertex's), ten floats a vertex, at the model's own vertex indices. The draw's instance says where its share starts (`GpuInstance::skin`),
  and `mesh.vert` reads the position, normal and tangent there in place of the vertex's, through the model's
  indices and stream table as they are; a triplanar program still projects the rest pose. One
  dispatch a draw, 64 vertices a workgroup.
- **Its limits.** The plan keeps within what every Vulkan device takes, the specification's least
  limits: a draw of at most 65,535 workgroups (`kMaxDeformDrawVertices`, 4,194,240 vertices), the
  frame's deformed vertices and its joint palette each within a 128 MiB storage binding
  (`kMaxDeformedVertices`, `kMaxPaletteJoints`), so their buffers grow no further while what is asked
  fits (`GrownCapacity`), a morphed draw's weights counted in the palette. A deformed draw past a
  draw's or the palette's is drawn at rest, logged once; so is one whose pose has fewer joints than its
  model's vertices name, or not a weight for each of its targets (then it is not morphed), as the rig before a reload
  leaves for a frame. Past the frame's, the draws give way as to the budget
  ([what does not fit](#the-geometry-budget)). A
  reload publishes a model's geometry and its rig apart, so a part is drawn only when its pose and
  its model are of one version of the file (`Geometry::GltfFile::Stamp`, a hash of its bytes), and waits a frame or
  two otherwise. A skinned mesh's joints are in the model's space, its node's own transform
  ignored as glTF has it, so a node scaled to nothing still draws what its joints place.
- **Shaped for what reads it next.** A position is three floats at a 40-byte stride, which an
  acceleration structure's build and refit read as it is (`VK_FORMAT_R32G32B32_SFLOAT`); the
  position, normal and tangent sit together, as hit shading ([J47](kanban/03-done/geometry-and-ray-tracing/p6-ft-j47-sharp-ray-traced-reflections.md)) fetches them; and nothing
  of the texture coordinate or colour sets is copied, since the indices are the model's
  ([decided](decisions.md#rendering)). Skinned and morphed draws stay on the indexed path ([drawing
  meshlets](#drawing-meshlets)).
- **Synchronisation.** The deformed vertices are a buffer of the pass list (`deformed-vertices`),
  written by `deform` and read by the vertex stages of `sun-shadows`, `depth-prepass` and
  `opaque`, so the plan puts the barrier between them. It is bound as a storage buffer, not read by
  address, so the smoke test's synchronisation validation sees it. There is one a frame in flight, in
  the device's memory, grown as the instance buffer is, after the slot's fence, so no growth rewrites
  a set a frame in flight still reads. The instance buffer itself holds at most what one storage
  binding does on the device (at 128 bytes each, about a million instances in the 128 MiB every device
  has): a frame of more, skinned parts never being culled, draws the batches that fit, logged once.
- **Checked.** The render suite runs `deform.comp` on a device and compares every position, normal and
  tangent it writes with a CPU calculation, skinned, morphed and both
  ([characters](characters.md#how-it-is-tested)).
- **Bounds.** A morphed draw with no skin is culled by its model's bounds widened by each target's
  longest position delta times the absolute value of its weight (`MorphedRadius`), which holds at any
  weight.
- **Its cost.** `GetFrameStats` reports the draws deformed, their vertices and the bytes the
  deformed vertices hold, every frame in flight's buffer together, which the dev tools' Renderer
  panel and `--benchmark` print. Ten of the generated figure (`scene/figures.yaml`: 20 skinned draws
  of 86,440 vertices) take 0.028 ms on the RTX 5060 Ti at 1920 × 1080, and hold 6 MiB, 3 MiB a frame
  in flight (2026-11-29). A MetaHuman's head of 737 shapes deforms in 0.029 ms with none weighed and
  0.053 ms with forty ([its deform cost](characters.md#a-metahuman-from-its-dna)). Deforming a coarser level, and drawing the farthest at rest, are the
  geometry budget's steps ([memory](dense-geometry-and-ray-tracing.md#memory)), from
  [J43](kanban/00-epics/geometry-and-ray-tracing/p6-ep-j43-geometry-streaming.md).

The `figures` reference view draws the ten, each a body and a head deformed by skins of their own
and a visor its neck's node carries, at its own point in its clip.

### The cooked model

The cook's model file (`Geometry::CookModel`, `geometry/Cook.h`), a binary glTF 2.0 that any
glTF reader with these extensions opens, which `Geometry::GltfFile` reads, and the model and rig
loaders with it ([models](#models-and-textures)). The reader refuses any glTF, cooked or not, that
fastgltf's accessor tools would read outside its buffers from, or that would make its readers
allocate for what its bytes merely claim: an accessor outside its view or buffer, or with no view
and neither sparse nor a morph target's (all zeros, of no use to a reader but as a target that does
not move an attribute, which the cook writes so); a sparse accessor that is not a morph target's
(Blender writes shape keys sparse; nothing else is read so), or whose indices or values lie outside
their views, or whose indices do not rise within its count; a morph target's attribute of a count not
its primitive's, primitives of one mesh with different numbers of targets, weights not one a target,
and target names (`targetNames` in the mesh's extras) not one a target; an accessor of a type or component type its use does
not allow (glTF 2.0's tables, with `KHR_mesh_quantization`'s); an index naming what the file lacks,
or nodes that are not trees; a primitive's attributes of different counts; primitives that give the
readers more than 22,369,621 vertices or 67,108,864 indices together (a 256 MiB view's worth, each
primitive counted for every node naming its mesh, each of its targets' attributes as many again, and
primitives that share their vertices,
`Geometry::FirstSharing`, as a cooked file's levels do, counted once for them, as the renderer and
the bake read them); clips whose channels give the rig reader more than 16,777,216 keys together,
each channel's sampler's times and values counted; a compressed view outside its buffers, against
the extension's limits on stride and count, decoding to more than 256 MiB, or to more than
meshoptimizer 1.3's codec can make of its bytes (1,024 times them for attributes), or into fallbacks
that reach past 1 GiB together, each made only as long as its views reach and none before every
view is checked; compressed views that name the same bytes of a stream, which would multiply that
bound; a `.gltf`'s buffer files declared longer than 1 GiB together, each read once
and only as far as its buffers declare. It also refuses a material's factors outside the ranges
glTF's schemas give them (the IOR 0 or from 1, the attenuation distance above 0) or its extras'
library material, subsurface and wrinkle regions malformed, pose drivers malformed or that no weights
solve ([correctives](characters.md#correctives-driven-by-the-pose)), a clip's events and velocity malformed
in its extras, and level groups of more than `Geometry::kMaxGroupLevels` (16) levels; its rules
for levels and level groups follow below. This section is the list; `GltfFile::Parse` gives callers the limits they
may meet and what a file it returns guarantees.

- **Extensions.** `EXT_meshopt_compression` and `KHR_mesh_quantization`, used and required, beside
  the source's own ([decided](decisions.md#rendering)). `asset.generator` is `Jettison's cook
  (jettison_cook)`.
- **Buffers.** Buffer 0 is the binary chunk, every stored byte. Buffer 1, when any view is
  compressed, is the fallback: a length and no bytes, into which the compressed views decode. Views
  are aligned to 4 bytes in both.
- **Vertices.** Each source primitive's vertices are stored once, every level reading them: normals
  where it had none (each vertex's face normals summed over the mesh's primitives that share its
  vertices, `Geometry::FirstSharing`, as the renderer makes them for an uncooked file), tangents by MikkTSpace where it has normals and no tangents, on the set its normal map reads (its library material's normal map's role, or the glTF's `normalTexture.texCoord` uncooked; `TEXCOORD_0` with no map), where it has that set (which splits
  vertices on seams), in vertex-cache order and then in the order they are first fetched. One view
  per attribute, in the codec's attribute mode, its stride padded to whole words:

  | Attribute | Stored as |
  | --- | --- |
  | `POSITION` | float, with its bounds |
  | `NORMAL`, `TANGENT` | 16-bit signed, normalised |
  | `TEXCOORD_n` | 16-bit unsigned, normalised, over the set's own range across the mesh, which the mesh's extras give |
  | `COLOR_n` | 16-bit unsigned, normalised, where every value is within [0, 1]; float otherwise, kept exactly |
  | `WEIGHTS_n` | 16-bit unsigned, normalised, clamped to [0, 1] as glTF requires, with a warning naming the file, mesh, primitive and attribute |
  | `JOINTS_n` | 8-bit unsigned, or 16-bit past joint 255 |
  | any other | float |

- **Morph targets.** Each primitive's targets are kept on every level, as its vertices are, their
  `POSITION`, `NORMAL` and `TANGENT` deltas remapped with the vertices wherever the cook moves them,
  a sparse source's read whole. Each is written sparse where that is less for a reader to hold (its
  moved vertices' indices and their deltas packed, not compressed, with no view below them), dense
  otherwise, and the reader counts it by what it holds, so a MetaHuman's 737 shapes, an eighth of its
  head's vertices each, fit ([a MetaHuman from its DNA](characters.md#a-metahuman-from-its-dna)). A
  target without tangent
  deltas, as Blender exports by default, is given them where the primitive has tangents: MikkTSpace's
  tangents of the target's shape less the base's, both made over the primitive's vertices as they are,
  a vertex MikkTSpace would split on the shape alone taking the first. A target's `POSITION` is float,
  with its bounds, since 16 bits would need a scale only a node's transform carries, which a skinned
  mesh's glTF ignores; its `NORMAL` and `TANGENT` 16-bit signed, normalised, where every delta is
  within [-1, 1], float otherwise, a difference of unit vectors reaching 2. Where the cook made the
  base's normals, a target has no normal deltas (Blender exports both). The mesh's `weights` are
  kept, and its target names written to its extras as `"targetNames": ["jawOpen", ...]`, the
  convention Blender's exporter follows, beside the `jettison` object (`GltfFile::TargetNames`; a
  file whose targets have none is read with `"0"`, `"1"` and so on, and a warning).

- **Clips.** Each clip's events and ground velocity are written to its extras, the source's with the
  foot contacts and velocity the cook finds where it has none of its own:
  `{"events": {"cycle": [0], "foot.left": [0.117]}, "velocity": [0, 0, 1.2]}` ([clip
  events](animation.md#clip-events), [sync markers and clip
  speed](characters.md#sync-markers-and-clip-speed)).
- **Levels.** A mesh's primitives are its levels in turn, finest first, each holding every source
  primitive in its order with its material: level `k`'s primitive `p` is primitive `k × P + p`.
  Each level's indices are a view of their own in the codec's triangle mode, 16-bit up to 65,535
  vertices (glTF forbids the index 65535) and 32-bit past them. A level is simplified from the finest (`meshopt_simplifyWithAttributes`, borders
  locked so primitives that meet stay joined, and [normals weighed](#light-on-the-levels) with the shape) to `reduction` of the level before it's triangles
  (`LodSettings`, a half by default), within `maxError` of the mesh's extent (5%), at most
  `maxLevels` (5); one that keeps more than 90% of the last level's ends them. A mesh whose morph
  targets move any vertex keeps its finest level alone, since the simplifier and the error measure
  only the rest positions and a level could drop the triangles a shape moves. A primitive that
  would vanish keeps the last level's triangles. Its error is the largest of its primitives', in
  the mesh's units, never less than the finer level's. That is the simplifier's reckoning, which a level
  is chosen by; its `stray` is measured, as an authored level's error is, the furthest any vertex of it or the finest lies from the
  other's triangles: two or three times the error in the test content, eight at worst. [Shadow rays](#sun-shadows-by-rays)
  start that far off, since an error taken for a bound left patches of a surface in its own shadow. The mesh's extras say so:
  `{"jettison": {"levels": [{"primitives": 2, "error": 0, "stray": 0}, {"primitives": 2, "error": 0.0039, "stray": 0.0051}]}}`,
  a level with no `stray` read as straying by its error;
  levels that are empty, a finest level's error that is not 0, or an error past a float's range or
  less than the finer level's, are refused as malformed. Beside them, `rayTracingLevel` is the level
  [rays](#ray-tracing) are traced at: the coarsest whose error is within `rayTracingError` of the
  mesh's extent, left out where it is the finest, and refused past the last. The default is a
  ten-thousandth, 3 mm of a 30 m hull, chosen on [shadows' edges](decisions.md#rendering): the test
  station's hab is traced at a quarter of its triangles, its flat panels at a sixteenth, a rock whole. A
  mesh whose shadow is never seen from close by takes a coarser one in its settings file.
- **Authored levels.** A node that draws a mesh and has `_lod<N>` in its name, at its end or before an
  `_`, is level N of the group its name less that mark names (`head_lod0_mesh` is level 0 of
  `head_mesh`; Blender's object names give node names), among the nodes with its parent, of those
  the default scene draws (`Geometry::FindLevelGroups`, `SceneNodes`): a preview scene's nodes are
  none. Each level is a node, mesh, skin and shapes of its own, which glTF
  needs, a mesh's primitives sharing their targets. A group has each level from 0 to its last once, at
  most `Geometry::kMaxGroupLevels` (16), in nodes of one local transform, none drawing a mesh another node draws too; the cook and the reader
  refuse one that does not, naming the file and the group. The cook makes each member's mesh one level,
  not simplified, and measures its error against the finest level's: the furthest any vertex of either
  mesh lies from the other's triangles at rest, over every primitive, raised to the finer level's where
  it is less. The default scene's extras list the groups beside the key, with the cooked file's node
  indices, in name order and then the order found, each group's nodes finest first:
  `{"jettison": {"cookKey": "...", "levelGroups": [{"name": "head_mesh", "nodes": [3, 9, 15], "errors":
  [0, 0.0004, 0.0011]}]}}` (`GltfFile::LevelGroups`; left out where there are none). The reader holds
  them to what a reader can rely on: at least two nodes, in range, in no other group, each drawing a mesh
  of one level, an error each, the first 0, each within a float's range and none less than the one
  before, and the groups the node names make. A file that was not cooked has its groups from its names,
  each coarser level's error the largest float, so its finest is the one drawn. The renderer draws
  one member of each group ([models and textures](#models-and-textures)); the collision bake takes a
  group's finest level alone ([a model's collision shape](physics.md#a-models-collision-shape)).
- **Thickness.** A mesh any of whose primitives' library material is skin that scatters has the
  thickness behind each vertex baked for every primitive, one colour set more, its role `thickness`,
  in metres in red ([light through skin](#light-through-skin)); a mesh with eight colour sets already
  is refused, naming it.
- **Sets.** The mesh's extras name its sets by role ([texture coordinate
  sets](#texture-coordinate-sets)), each texture coordinate set with the offset and scale that take its
  16 bits back to its range, `offset + scale × value`:
  `"uvSets": [{"role": "unique", "offset": [0, 0], "scale": [1, 1]}], "colorSets": ["base"]`. More
  than eight of a kind, a role that is not a string, an offset or scale that is not two floats, or
  not as many sets as the mesh has, is refused. The cook refuses, naming the model and its settings
  file, a mesh with more than eight sets of a kind or with more than one and fewer roles than sets, a
  glTF material whose texture reads a set the primitive it is on lacks (glTF's rule, whatever the
  mesh's other primitives have; a primitive with no set may read set 0, which draws as zeros), and a
  texture coordinate that is not finite; and a library material reading a role its primitive lacks
  ([the material library](#the-material-library)). A material file a scene binds to a mesh is checked
  by the material cache when it draws, since the cook reads no scene.
  The range is in the extras, not in `KHR_texture_transform` on each material's texture as
  `KHR_mesh_quantization` suggests, so another glTF viewer shows a set outside [0, 1] squeezed into it
  ([decided](decisions.md#rendering)).
- **Materials.** Each material's extras name the library material it binds,
  `{"jettison": {"material": "materials/props/crate-sides.material.yaml"}}`
  (`GltfFile::LibraryMaterial`, empty for a material with none); one that is not a string, or is
  empty, is refused as malformed. The glTF material itself is copied as it was, for other viewers.
- **The cook key.** `{"jettison": {"cookKey": "..."}}` in the default scene's extras, what the cook
  record names the source by (`GltfFile::CookKey`, empty for a file that was not cooked), and the
  groups of authored levels above.
- **The rest, as it was.** Nodes, materials, textures, samplers, cameras and lights are copied. A
  skin's matrices and a clip's times and values are float accessors with their bounds, stored
  uncompressed, a shared one once. A primitive that is not triangles is refused, naming the file.
- **Images.** Given KTX 2 files for them, as the cook gives every model's, each image is stored in
  the binary chunk as `image/ktx2` and every texture names it through `KHR_texture_basisu`, used and
  required, with no fallback image. Given none, images are copied into the binary chunk with their
  MIME type, and one in a file of its own is refused.

The same source, settings and key give the same bytes. The geometry suite cooks a rock of 5,120
triangles into five levels of 5,120, 2,560, 1,280, 640 and 320 with errors 0, 0.0039, 0.0079,
0.0158 and 0.0300 on its 2 m, 113 KB into 84 KB; the arm with its skin, clip and image as they were;
the crate's two primitives into every level; and a face of two targets, one sparse, whose cooked
vertices morph as the source's at weights below 0 and above 1.

### Light on the levels

Every level the cook makes, of a mesh or of its meshlets, is simplified by its normals as well as its shape: a normal turned by its whole length counts as a tenth of the size of what is simplified
together (`kNormalWeight`). By shape alone a flat plate with rounded edges is two triangles, right in shape, over which the edges' light is drawn out, and at no error, so that it was drawn from close by.

How far each weight's picture is from that of the finest triangles, in the mean of a pixel's 255, and what it costs, at 2560 x 1440 on an RTX 5060 Ti on 2026-12-29, by the cards' own times on a machine in use:

| Weight | Station kit | Polished plates | Rocks from close by | Triangles in view, kit and 10,000 rocks | Frame, that scene | Frame, a wood |
| --- | --- | --- | --- | --- | --- | --- |
| None | 1.15 | 2.55 | 1.61 | 741,000 | 3.28 ms | 6.44 ms |
| 0.02 | 0.96 | 1.59 | 1.54 | | | |
| 0.05 | 0.58 | 0.52 | 1.29 | | | |
| 0.1 | 0.20 | 0.30 | 1.12 | 827,000 | 3.28 ms | 6.49 ms |
| 0.25 | 0.10 | 0.14 | 0.86 | 1,178,000 | 3.38 ms | 6.63 ms |
| 0.5 | 0.06 | 0.11 | 0.44 | 2,067,000 | 3.61 ms | 6.87 ms |

- **What it takes from the shape:** a level of as many triangles strays further, by a tenth to a quarter on rocks and up to two thirds on the station's hab, and its error says so, so a finer one is drawn. The kit has half as many triangles
  again in view, for 0.02 ms. Rays, whose level is chosen by the same error, take the hab, the truss, the panel and the corridor one level finer: 1.9 MB more of structures and 6.4 MB of levels.
- **Where the simplifier is stuck,** at edges between normals, which it keeps, it may give up the edge for what that does to the light (clusterlod's permissive fallback). The seams of the
  texture coordinates it still keeps. The test content's crate, hab and truss and the ground sample's lander need it; without it the hab's coarsest cut is 5,800 triangles, and with it 62. The sloppy kind that did this before never sees a normal, and its
  error is of shape alone: from 150 m the hab had shards and black plates, and ground had a fold's light all down one side.
- **Texture coordinates are not weighed.** At 95 places in 100 they slip no further than the shape strays: at the hab's coarsest level by 0.13% of their range, where it strays by 0.14% of its size.
- **Far off** the truss's thinnest struts go from some 300 m, sooner than before, and the hab's plates by 600 m.

### The meshlet page file

The cook writes `<name>.meshlets` beside each model's GLB, before it (`Geometry::CookMeshlets`, then
`WriteMeshletFile`; `geometry/Meshlets.h`), read back by `ReadMeshletFile` and a page by
`DecodeMeshletPage`. The model loader reads it with its GLB, on the I/O worker
(`ReadModelMeshlets`, `render/vulkan/Model.h`) where the meshlet path is on (it reads no page file
where it is off), by range and never whole: the file's size from the VFS, its first 12 bytes (the
magic and the head's length), the head (`ReadMeshletHeadSize`, `ReadMeshletHead`), and then its
pinned pages, those holding a meshlet of a group simplified no further, the pages that follow one
another in the page data in one read, each decoded only as large as it decodes to and all of them at
most 4 GiB (`DecodePinnedPagesByRange`). A model of hundreds of megabytes is so read in the head and
the pinned pages, not held whole for a moment on the I/O worker. The head's length is where the page
data starts (`dataOffset`), whence the rest are read by range as the view wants them
([streaming meshlets](#streaming-meshlets)), and the loader packs each mesh's for the meshlet stages
([drawing meshlets](#drawing-meshlets)). The render suite counts the bytes the load reads
(`Vfs::FileSystem::BytesRead`) and finds them the head and the pinned pages, no more. Whatever reading the page file throws (a loose file that
will not open, a pack entry that will not decompress), a page stream the stages cannot read (a set's
stream of other than two components for texture coordinates, three or four for a colour), or a
meshlet buffer that does not fit on the device leaves the model drawing indexed, never unloaded.

- **The pair.** A page file is used only when it is `<name>.meshlets` in the GLB's own mount
  (`Vfs::FileSystem::FindInMount`, `ReadRangeOf`), its cook key is the GLB's, and each of its parts is a primitive
  of the GLB's with no joints and as many vertices. Otherwise the model draws on the indexed path,
  with a warning naming both files: a mod's GLB over the base game's never draws the base's
  meshlets, and a hot reload that sees half a cook (the page file is written first) draws indexed
  until the GLB lands. A file that was not cooked has no page file, and the warning that it was
  not cooked says so. The two mounts are found apart, so one changed between them could give a page
  file of another mount; its cook key then being the GLB's, it is the output of the same inputs
  (the key holds the cook's version, the source's bytes, every file it references and every library
  material it binds), and so the same bytes.

- **Parts.** One for each primitive of each mesh's finest level that has triangles and no
  `JOINTS_0`: a skinned primitive is deformed each frame, so it has none
  ([the deform pass](#the-deform-pass)). A model with no such primitive has a file of no parts.
- **The hierarchy.** clusterlod (`demo/clusterlod.h` of meshoptimizer v1.3, by its author, MIT)
  cuts the primitive into meshlets, groups them, simplifies each group and cuts it again, depth
  after depth, to one group: its defaults for rasterising, but simplifying as the cooked levels do,
  keeping attribute seams and [weighing normals](#light-on-the-levels), with the permissive simplifier where that gets stuck. A vertex where another
  of the mesh's primitives' triangles meet this one's is locked, so the primitives stay joined at
  every cut; so is every vertex on a [terrain](terrain.md) tile's edge, so that tiles do. Over each depth's groups is a tree of 8 children a node. A group's error is its
  simplified meshlets'; a meshlet is drawn at a threshold when its group's error is over it and
  its refined group's (the finer group it was simplified from) is not, or it has none. A model whose settings say that
  it is `leaves` has its borders pushed out as it is simplified (clusterlod's `simplify_dilate_borders`), so fewer leaves
  cover as much; those meshlets' vertices are moved ones.
- **Cones.** Each meshlet has the cone its triangles face within, from
  `meshopt_computeMeshletBounds`: a unit axis and a cutoff, the sine of the widest angle between a
  triangle's normal and the axis (0 for a flat meshlet, 1 for one facing too widely to cull). A
  viewer at `v` sees only the backs of its triangles when `dot(centre - v, axis) >= cutoff *
  |centre - v| + radius`, with its sphere's centre and radius, so the task stage leaves it
  out ([culling meshlets](#culling-meshlets)).
- **Vertices.** A meshlet's vertices are its own, every attribute of the primitive's as the GLB
  stores it (the same component type, normalisation and count, each vertex's value padded to whole
  words), so one fetch serves a page and the GLB's streams alike ([texture coordinate
  sets](#texture-coordinate-sets)); its triangles are three local indices a byte each.
- **Pages.** A part's meshlets fill pages in group order, a meshlet never split, each page decoding
  to at most 128 KiB (`kMeshletPageBytes`), the pool page [J43](kanban/00-epics/geometry-and-ray-tracing/p6-ep-j43-geometry-streaming.md) streams into: for
  each stream in turn, the page's vertices at its stride, then each meshlet's triangles, the whole
  padded to 4 bytes. Encoded, a page is a block for each stream (meshoptimizer's vertex codec) and a
  block for each meshlet's triangles (its meshlet codec), each after its size as a word and padded
  to one. A pack stores the file as it is, its pages being read in ranges
  (`PackOptions::storedSuffixes`).
- **Layout.** Little-endian words, every record 4-byte aligned:

  | Field | Words |
  | --- | --- |
  | `JMLT`, then the head's length (two words): the bytes from the file's start to its page data | |
  | The cook key (its length, its bytes padded to a word) | |
  | The settings: `maxVertices`, `maxTriangles` | 2 |
  | Parts: a count, then each part's mesh, primitive, vertices, and its first and count of streams, nodes (with its depths), groups, meshlets and pages | 14 each |
  | Streams: a count, then each one's name (as the key), glTF component type, components, normalised and stride | 4 and its name |
  | Nodes: a count, then each one's bounds (centre, radius, error), group (-1 for an inner node), first child and children | 8 each |
  | Groups: a count, then each one's bounds, depth, first meshlet and meshlets | 8 each |
  | Meshlets: a count, then each one's bounds, cone axis and cutoff, refined group (-1 for the finest), group, page, first vertex, vertices, first triangle and triangles | 16 each |
  | Pages: a count, then each one's offset in the page data (two words), size, vertices, first meshlet and meshlets | 6 each |
  | The page data: its length (two words), then its bytes, which the head ends before | |

  Every index is the file's, into its tables, and within its part's range. The reader refuses
  what does not hold what it claims (`ReadMeshletFile` lists each refusal), the writer the same
  through one check, and a page's decoder a triangle past its meshlet's vertices. The head reader
  (`ReadMeshletHead`) is given the file's size, makes every check of the head the whole reader makes,
  with the page table's ranges against the page data the size says the file holds, and refuses a head
  length that is not where the head's records end. The format has no version: a change to it is a change to the cook's
  code, whose record then cooks every source again ([the cook](dense-geometry-and-ray-tracing.md#the-cook)), and a file
  of the old layout that is met is refused by the head reader, the model drawing indexed with a
  warning.
- **The size**, 128 vertices and 128 triangles by default, a setting (`meshlets: {maxVertices,
  maxTriangles}`, at most 256 each) measured over the test content's dense meshes on 2026-11-29 in
  Debug, the three sizes the plan named:

  | Size | Fill of the finest meshlets | Meshlets, all depths | Page file | Cook |
  | --- | --- | --- | --- | --- |
  | 64 and 124 | 74 to 78% | 1,829 | 2.78 MB | 182 ms |
  | 128 and 128 | 99% | 1,348 | 2.68 MB | 185 ms |
  | 128 and 256 | 78 to 82% | 840 | 2.51 MB | 197 ms |

  The meshlets, file and cook are the 81,920-triangle asteroid's; the fills range over all five
  meshes. 128 and 128 fills its meshlets where the others leave a fifth to a quarter empty, its file
  4% smaller than 64 and 124's and 7% larger than 128 and 256's. Drawn, on 2026-11-30 in Release,
  each size cooked and its mesh stage declared to match, the benchmark scene
  ([benchmark](build-and-gates.md#benchmark)) took this mean GPU time a frame, the median of runs
  alternated between the sizes:

  | Size | RTX 5060 Ti, 640 x 360 | RTX 5070 Ti, 1920 x 1080 | Lavapipe, 640 x 480 | Meshlets kept in view |
  | --- | --- | --- | --- | --- |
  | 64 and 124 | 0.713 ms | 1.055 ms | 316 ms | 7,292 |
  | 128 and 128 | 0.651 ms | 1.075 ms | 290 ms | 5,511 |
  | 128 and 256 | 0.688 ms | 1.079 ms | 343 ms | 3,841 |

  None is the 15% faster the plan asked of a change, and 128 and 128 is the fastest on two of
  the three, so it stays.

The geometry suite cuts a closed rock and finds every cut closed, each edge two triangles', fewer
triangles at a higher threshold and the finest cut the rock whole; two primitives of a grid joined
at every pair of their cuts; errors that never shrink towards a root, and bounds that hold their
children's; the file the same bytes twice and read back as written; each of the three sizes within
its bounds; no part for the skinned arm; and a file cut short or long, not one, or with a meshlet,
refined group, page, node, error, stride or part out of range refused, naming it.


### Culling meshlets

Which of a draw's meshlets a view draws, in `assets/shaders/include/meshlet_cull.glsl`, which the
cull pass runs and the CPU reference (`render/MeshletCull.h`) compiles as C++, as the cluster grid's
source is. A draw is first culled whole on the CPU, in double precision, as every draw is
([collecting and culling](#collecting-and-culling)): the frustum, the horizon, too small to see,
and for a cascade `CastsInto`. Its meshlets are then tested in float, in render space, each on its
own: a meshlet is drawn when all three hold.

- **The cut.** Its own group's error, scaled by the draw's largest scale and projected at the
  group's sphere as `ProjectedError` projects a level's, covers more than the threshold, so nothing
  coarser draws in its place; and the group it was simplified from, whose error is its own, does
  not (a meshlet of the finest level has none). Every meshlet of a group reads that group's entry,
  and a group's sphere holds its finer groups' with an error no less than theirs, so the cut is
  whole: no crack, no overlap. A group refines only where it is also resident (`MarkResidentGroups`):
  its meshlets' pages are in the [pool](#the-meshlet-page-pool), and so is every coarser group a
  meshlet simplified from it is in. The resident groups are then closed towards the root as the
  refining ones are, so the cut stays whole with pages out, drawing a missing group's coarser
  meshlets in its place; a part's coarsest group is always resident. It is the threshold's rule for
  levels of detail (`SelectLod`), per
  group, without the hysteresis, which a meshlet's swap does not need. The cooked asteroid's coarser
  cuts pinch an edge or two to four triangles, by the errors alone as well: the simplifier's, and
  invisible.
- **The planes.** Its sphere is inside each of the view's five planes, facing in: the camera's
  frustum's near plane and sides, or a cascade's map's four sides and its far side, which hold the
  prism `CastsInto` tests without its rounded corners, so the planes keep every sphere it keeps.
- **The cone.** The meshlet does not face wholly away from the camera ([its cone](#the-meshlet-page-file)),
  its axis through the draw's transform, not flipped where the transform mirrors, since the front
  face turns with the winding there. A cone holds only under a scale the same along every axis with
  no shear (`MeshletCones`, within a ten-thousandth), so any other draw is not culled by cone. A cascade
  culls by none, since a meshlet facing away from the camera may face the sun.

A cascade draws the camera's cut, so a shadow is the geometry the view draws. The meshlets are tested
one by one, not by walking each depth's tree, residency included
([decided](decisions.md#rendering)). Each test takes a slack, a share of the distances it compares,
keeping more when positive and fewer when negative; the GPU's is zero, and the meshlet check uses
one to tell a disagreement from rounding.

### Drawing meshlets

Where the meshlet path is on ([its capabilities](dense-geometry-and-ray-tracing.md#device-capabilities-and-paths),
`--no-meshlets` turning it off), a draw goes by meshlets when its model has them, it is at rest
(not skinned), and every primitive of its finest level draws with an opaque material whose program
has a mesh stage; any other draw is indexed, as before. Its batch is then of the finest level
(`BatchKey::meshlets`), whose cut stands for the level of detail. The prepass, the opaque pass and
the cascades draw it, each through its program's meshlet variant: the shared task stage
(`meshlet.task`) and the program's mesh stage, `meshlet.mesh` built under the program's name
(`mesh`, `unlit`, `mesh_triplanar`, `depth_prepass`, `shadow_depth`), with its fragment stage.
A program with no `.mesh.spv`, such as a game's own, draws indexed.

- **The task stage** takes 32 of an instance's meshlets a workgroup, the dispatch's X the draw's
  meshlets and its Y the batch's instances, in as many dispatches as keep each within every device's
  least limits (65,535 workgroups along an axis, 2^22 in all: `MeshletDispatches`), and tests each against the draw's view
  (`frame.meshletViews`, the camera's and each cascade's) with `meshlet_cull.glsl`. What it keeps
  it hands on in index order, each invocation's place the count kept before it, not appended with
  atomics, so the meshlets draw in one order every frame and the image does not depend on which
  thread finished first where depths tie. An instance's largest scale and cones are in its
  `GpuInstance`: the largest is its longest axis, or for a sheared transform (a turned child of a
  parent scaled unevenly), which can stretch further between its axes, the root of its nine entries
  squared (`MaxScale`), so a sphere so scaled still holds what it bounds.
- **The mesh stage** draws one kept meshlet a workgroup, at most 128 vertices and 128 triangles: its
  position and normal from its page, through the page's stream table, and every output through the
  vertex stage's own code (`mesh_stage.glsl`, which `mesh.vert` includes too), so the two paths
  compute `gl_Position`, invariant, the same way. A model cut into larger meshlets draws indexed.
- **What the vertices hand on is what a small triangle costs,** drawn or hidden, more than what is worked out at its pixels, so a fragment stage reads only what its material needs. The driver leaves out what
  no stage reads. A material's pipelines for meshlets are made for what it reads on the meshes it is drawn on (`Geometry::VertexReads`, `include/vertex_reads.glsl`): a colour, sets past the
  first, a glow's scale, tangents; and the prepass's for whether shadows are soft. The picture is the same, and drawn with the full pipelines until these are made. A vertex colour, a second set or a normal map is
  thus worth leaving off a mesh seen by the thousand. A leaf (a material with `through`) keeps its normal map, and finds its tangent at the pixel from how its place and coordinates change there (`GradientTangent`).
- **What can be had without them is not handed on** (J136d). The prepass's pixels have the instance's object ID and history in one number, and look the instance up only where it is fading or outlined
  (`include/prepass_instance.glsl`): in the wood four values cost 0.13 ms more than the one. `mesh.frag` finds where a surface is from its depth (`RenderPositionHere`), 0.3 ms there.
- **Tried and dearer (J136d):** the prepass's values a primitive (`perprimitiveEXT`) and not a vertex, and a tree's wind worked out in the task stage and handed to the mesh stage.
- **Tried and dearer (J173):** leaving out in the mesh stage, by `gl_CullPrimitiveEXT` or by packing what is left, the triangles that cover no sample or that the depth pyramid hides, on the RTX 5060 Ti. What it saves is
  less than the shared memory and the second look at each vertex take.
- **The meshlet buffer**, one a model (`PackMeshlets`, `render/vulkan/Model.h`), made with its
  other buffers and read by device address: a header, the cull, group and draw tables of its
  meshlets, and a page table, the address of each of its pages' slot in the
  [pool](#the-meshlet-page-pool). A slot holds its page's stream table and its decoded bytes. A
  page's table places each texture
  coordinate and colour set as the model's stream table does, and its position and normal after
  them, so the sets are fetched through the one decoder; a set the page lacks reads 0, a colour 1,
  as the loader reads them.
- **One push-constant range** serves both paths, the task and mesh stages' included, so pipelines of
  either path take the sets bound with the other (`MeshletPushConstants`).

**The meshlet check** proves the task stage's culling right, as the cluster check proves the light
assignment. With `RendererOptions::meshletCheck` on, as in the smoke test, each instance of a meshlet
batch takes a run of bits, one a meshlet of its model, its first in its `GpuInstance`; the task
stage sets the bit of each meshlet it keeps, the depth prepass in a run of bits of its own so a
meshlet one of the camera's passes dropped is not hidden by the other's, a barrier after the last
pass makes them the host's,
and once the frame's fence is waited on each instance is compared, in the view it was drawn in, with
`CullMeshlets` (`CheckKeptMeshlets`): every meshlet the CPU keeps at `kMeshletCheckSlack` less must
be kept, and none it leaves out at that slack more. The smoke test's asteroid field
(`scene/field.yaml`) compares about 200 instances a frame, in the view and each cascade, and a run
with the path on whose check compared none fails.

### Occlusion culling

A meshlet hidden behind what the view draws is left out, in two passes against a
[depth pyramid](glossary.md#depth-pyramid) (J41), and the frame is the same to the byte as with none
left out. It is on wherever the meshlet path is; the console's `occlusion_culling off` draws every
meshlet the view keeps, for comparing. It is the camera's meshlets alone: indexed draws are drawn
whole, and hide meshlets as any surface does, and a cascade's casters are not tested, as none of them
is in the camera's depth.

```mermaid
flowchart TD
    kept["The meshlets the view keeps<br/>(culling meshlets)"]
    last{"Hidden by the last<br/>frame's pyramid?"}
    early["depth-prepass:<br/>indexed draws, and these"]
    build["depth-pyramid: this frame's,<br/>from the depth so far"]
    now{"Hidden by<br/>this frame's?"}
    late["depth-prepass-late"]
    out["Left out, and counted"]
    opaque["opaque: every meshlet<br/>this frame's does not hide"]
    kept --> last
    last -- no --> early --> build
    last -- yes --> now
    build --> now
    now -- no --> late --> opaque
    now -- yes --> out
```

- **The pyramid** (`depth_pyramid.comp`, `render/DepthPyramid.h`) is a buffer a frame in flight. Its
  finest level holds, for each two by two pixels, the farthest depth of any of their samples, the least
  since depth is reversed; each level after it the farthest of two by two texels of the one before, down
  to one texel. A level's size is half the one before's rounded up, so a texel of any level covers whole
  texels of the one before and an odd last row or column is never missed.
- **The test** (`assets/shaders/include/depth_pyramid.glsl`, which the render suite compiles as C++).
  The meshlet's sphere, grown by a ten-thousandth of its distance and radius, is boxed on the screen with
  a pixel's margin, and read at the finest level where two texels along each axis hold the box: at most
  four reads. It is hidden where its nearest point is farther than the farthest of them, strictly, so a
  surface level with the one in front of it is still drawn. One that reaches the near plane, or is off
  the pyramid's screen, is not hidden.
- **Nothing visible is missing, whatever the last frame was.** The last frame's pyramid, read through
  that frame's camera with what stands in the camera's own frame (`CameraView::frameOrigin`) taken to
  have stood still, only chooses which pass draws a meshlet. What it hides is tested again against
  this frame's own depth before it is left out. A camera cut, an object moved or gone, a page evicted or
  a cut changed costs the late pass more meshlets, and the image nothing. A first frame, one after a
  resize, and one after a frame that built none have no pyramid from before, so the early pass draws all.
- **The opaque pass** draws what this frame's pyramid does not hide, in the batches' order: what the
  early pass drew and this frame hides is behind the depth it tests for equal at every sample.
- **Streaming is not told.** A hidden meshlet's page counts as used and its finer group as wanted, as
  with no occlusion culling, so both draw the same cut from the same pages, and what comes out from
  behind something is as fine as what hid it.
- **The counts.** `FrameStats::viewHiddenMeshlets`, beside `viewMeshlets`, the ones drawn, in the dev
  tools' Renderer panel and the benchmark's report. The [meshlet check](#drawing-meshlets) compares the
  tests before this one, and says how many this one hid over its run; the smoke test fails where that is
  none.

Down the corridor of `scene/interior.yaml` at 960 x 540 (lavapipe, 2026-12-24), 429 of the 1,201
meshlets the view keeps are hidden, and at 2560 x 1440, whose cut is finer, 1,017 of 1,942. More are
behind the walls: the generated hab's meshlets there have spheres 8 m in radius on average, about a hab
4 m in radius, as its coarser levels' meshlets gather triangles from all round it, so many reach in
front of the wall that covers them. It saves no time there yet
([measured](dense-geometry-and-ray-tracing.md#performance-budgets)).

Where two surfaces tie in depth at a sample, the prepass keeps the first drawn's normal and object ID.
A meshlet left to the late pass is drawn after the rest of the frame's, so in the one frame it is
uncovered such a tie can go the other way; what is shaded cannot, as the opaque pass keeps the batches'
order. No frame compared has shown it.

`scripts/occlusion-check.sh` draws every reference view with it on and off, and a flight through the
interior a frame at a time from the run's first, with camera cuts and the bulkhead that hides half the
scene gone and back between frames, and compares each pair byte for byte
([build and gates](build-and-gates.md#other-scripts)).

### The meshlet page pool

Every model's meshlet pages are in one buffer of slots (`MeshletPagePool`,
`render/vulkan/MeshletPagePool.h`), each `kMeshletSlotBytes`: a page's stream table, the colour a
set it lacks reads, and the 128 KiB a page decodes to at most. Which page is in which slot is
`MeshletResidency`'s to say (`render/MeshletResidency.h`), on the CPU. A model's pinned pages are
placed as its buffers are made, in the lowest free slots, or in evicted ones, through one staging
copy [ahead of the next frame](#placing-models-and-ray-structures), after those queued before it, and its meshlet buffer is made with its groups
marked resident as those alone make them. Streamed pages give way to pinned ones, the least recently
used first, in use or not, their models' group tables copied in before the slots are written, so
every model draws its coarsest cut (`MeshletResidency::Add`). A model retired gives its slots back
once no frame in flight reads them, with its buffers. An upload that needs those slots, the pool having
too few others, first waits for the device to be idle and frees all that is retired. A reload uploads the new models before it
retires the old ones (the resource manager publishes, then retires), so a new model whose pinned pages
the pool has no room for yet keeps its meshlets and draws indexed until a frame's start finds the slots
the old revision gave back, and then by meshlets (`Model::PlaceMeshlets`). So does one that came into
view as another left it: the idle model unresolved longest is released each frame until there is room
(`ModelCache::Stream`). A model whose pinned pages
are more than the whole pool holds draws indexed, with a warning. The pool takes `kMeshletPoolShare`, an eighth, of the
[geometry budget](#the-geometry-budget), 1,019 slots (128 MiB) of the default, unless
`--meshlet-pool <slots>` gives another count (`RendererOptions::meshletPoolSlots`), and at most what the
device gives one buffer (`DeviceContext::LargestBuffer`).

### Streaming meshlets

The rest of a model's pages are read as the view wants them (`MeshletStreamer`,
`render/vulkan/MeshletStreamer.h`), so a model first draws its coarsest cut and refines frame by
frame to the one its distance takes.

- **Feedback.** Each model's meshlet buffer ends in its feedback, a word a page and then a word a
  group. The task stage writes the frame's stamp, a push constant, to the page of each meshlet whose
  group refines with its sphere in the view, as that page is in use (`MeshletPageUsed`: a group's
  sphere holds its finer groups', so a coarser group of one in use is in use too, and a group's
  pages are used together), and to the group a meshlet in the cut and in the view was simplified
  from where that group is not resident and the meshlet is too coarse (`meshlet_cull.glsl`'s
  `MeshletWants`; `WriteMeshletFeedback` is the same on the CPU). Every invocation that writes a
  word writes the same stamp, atomically, as other instances' workgroups write the same words, and
  nothing is cleared between frames. Last in
  the frame, the models' feedback is copied to a readback buffer of the frame in flight, read once
  its fence is waited on.
- **Asking ahead.** A recording draws nothing its view wants more of, so its frames ask before they want: in the same pass
  each meshlet and its groups are tested again with their spheres grown by a tenth of their distance
  (`kRecordedPagesAhead`, `MeshletAheadSphere`), which is as near, and as far into the view, as they may soon be, and what
  only that would use or want has the stamp with a bit of its own (`kMeshletAhead`). A draw by meshlets just outside the view, a still thing the GPU chooses among them,
  is dispatched too, and draws nothing: all it asks for is ahead, even where a coarse meshlet's sphere, larger than the whole of the draw, reaches into the view. These pages are asked for after all that the view wants, take
  only slots that neither uses, and give way to the view's; nothing waits for one, and the pool is not said to be
  full for them. The cut drawn is the same. No other frame asks ahead.
- **Reading.** A wanted group's pages are asked for together with those of every coarser group its
  residency waits on, the coarsest wanted first, and only when the pool has room for all of them:
  free slots and pages the last feedback did not use, less those being read and those of its own
  that are in, which it holds as used until the rest are placed. A group read in part
  would draw nothing finer, and in a pool too small for the view its pages, unused, would be evicted
  for the next read, frame after frame. At most 64 pages are read at once, each on the I/O worker by
  a ranged read of the very page file its model's head was read from (`Vfs::FileSystem::ReadRangeOf`),
  whatever a mount above it holds, decoded, and put behind its stream table; one that fails leaves
  its groups out, with a warning. A page file a cook has replaced since is refused, not read
  against the old head, and the model draws the cut it has until the GLB's reload brings the pair.
- **Placing.** At most 32 pages a frame are placed, once the frame is sure to be drawn: in a free
  slot, or in the slot of the least recently used page the last feedback did not use, which is
  evicted. A page placed counts as used in its frame, as do a group's pages already in while the
  rest are read, so a group read across several pages is not evicted before it is whole, nor one a
  pinned page took a page of evicted, a page for the other, in a pool that cannot hold it whole.
  Each model whose pages came or went has its groups marked again (`MarkResidentGroups`): its
  tables for the meshlet check, and the group table on the device, a change of its cut cross-fading
  from the one before ([fading in what loads late](#fading-in-what-loads-late)).
- **The copies.** First in the frame's commands, after a barrier on everything queued before, since
  a frame in flight may still read an evicted slot: the pages into their slots through the frame's
  staging buffer, each one's page table entry, and the group tables. One queue orders every frame,
  so a frame draws with the residency it was recorded with, and the meshlet check compares it with
  the same tables.
- **Settling.** While pages are being read, or wanted past the reads in flight, and until the
  feedback of a frame drawn with the last pages placed, or the last model added, has been read, as
  that frame's cut may want more, the renderer is streaming (`IRenderer::Streaming`), which the
  shell counts as loading: a fixed-step run's clocks hold and its screenshot waits. Pages wanted
  that the pool has no room for are not waited on: they draw coarser, and the pool's being full is
  logged once. The run's last line from the streamer says how many pages were read and evicted, and
  the most slots in use. Two reference views fly through the asteroid field, the second in a pool
  of 20 slots of the 33 the flight uses, and end on the same frame.

### The geometry budget

What geometry holds on the device is bounded by one budget (`RendererOptions::geometryBudget`,
`--geometry-budget <MiB>` or the setting `render.geometryBudget`, in MiB, fractions too; 1 GiB,
`kDefaultGeometryBudget`, measured below). Its shares, as each frame begins, are in
`GetFrameStats`, the dev tools' Renderer panel and `--benchmark`'s report: the page pool, whole,
with its slots in use; the models' meshlet buffers; their indexed levels' vertex, index and stream
buffers; the deformed vertices; and the [acceleration structures](#ray-tracing), where rays are traced. The
run's last line from the model cache gives the most they came to.

- **Levels coarsest first.** A model's levels are laid out coarsest first (`Model::Finish`): each
  level's indices after the coarser ones', and the vertices in the order they are first named, so
  the coarsest n levels are a run from the start of each buffer, and of the stream table's sets. A
  model is uploaded with its coarsest level alone, which stays (`Model::LevelBytes` gives each
  count's bytes), and keeps the CPU copy of the rest.
- **Wants.** A draw on the indexed path takes the level `SelectLod` chooses, its hysteresis kept on
  that level, at the finest its model has loaded, and wants its model's levels down to the one
  chosen, or to the one it is cross-fading from where that is finer (`ModelCache::WantLevels`). A draw by meshlets wants none: its model's finer levels never
  load.
- **Loading.** Once the next frame is sure to be recorded, each model wanted finer than it has gets
  one level more, the fewest loaded first, while the budget holds (`PlanLevels`) and for
  `ModelCache::kModelsGrownAFrame` models a frame at most, and its buffers are made again with them; room is made by giving up the finer levels of models the last frame
  did not want, the least recently wanted first, only where that makes room enough, and over the
  budget the same go until it holds. The buffers replaced wait out the frames in flight, uncounted,
  and the deformed vertices are planned for as the last frame had them, so the budget can be passed
  for a frame by what a level change or a pose adds, and holds again the next. A frame
  that loaded a level, or follows a model's upload, is streaming (`IRenderer::Streaming`), so a
  fixed-step run's screenshot waits for its levels as for its pages. A model whose levels would not load,
  the device having no memory for them, is logged and kept at what it has for `kModelIdleFrames`, and is
  not streaming meanwhile, so such a run goes on.
- **What does not fit.** The coarsest levels, the pool, the meshlet buffers and the deformed vertices
  are the budget's fixed share (`ModelCache::FixedBytes` gives it less the deformed vertices); the
  finer levels give way to it first: over the budget, `PlanLevels` unloads those no draw wanted,
  then the wanted ones, a level at a time from the model with the most loaded. The deformed vertices
  take what the rest of the fixed share leaves, a buffer each frame in flight; once grown, a buffer
  keeps its room, so the finer levels do not come and go with each pose. Past it, the skinned draws
  give way in the [overflow order](dense-geometry-and-ray-tracing.md#memory)'s steps for animated
  instances, farthest first by their bounds' centre (`PlanDeforms`): each deforms, and is drawn at,
  a coarser level, down to its coarsest; then, farthest first again, they are drawn at rest. The
  renderer logs each model's draws that gave way as they change, and the Renderer panel and
  `--benchmark` count them (`FrameStats::deformedCoarser`, `deformedAtRest`). Where the fixed
  share passes the budget without the deformed vertices, every skinned draw is at rest, an error
  names what the share takes, logged as it comes to be, and the Renderer panel says by how much the
  geometry is over. In a frame that traces rays, [their structures](#ray-tracing) take a share too.

**The default, measured** on the RTX 5060 Ti in Release (2026-11-30): the benchmark scene, the station
kit in 10,000 rocks, holds at most 130.8 MiB of the 1 GiB, 128 of it the page pool reserved whole,
of whose 1,019 slots it uses 43; 4.1 MiB with meshlets forced off; and 10.8 MiB in a 64 MiB budget,
at the same GPU time a frame. 1 GiB keeps the test content far from giving way, and is a sixteenth of
the 16 GiB of the smallest card measured, leaving the rest to textures and targets; Manifest's own
cooked models ([L58](../../manifest/docs/kanban/03-done/graphical-client/p2-ft-l58-manifests-model-drawn-by-meshlets.md)) are the next measure of it. The
pool is a fixed eighth of the budget, so a budget too small for the pool's share starves it while
the rest goes unused: 16 MiB gives 15 slots, too few for the scene's 43, with 11 MiB spare. The
smoke test runs in a small budget, so the gate exercises eviction
([headless render test](build-and-gates.md#headless-render-test)).

The `field-budget` reference view draws the asteroid field with meshlets off in 0.5 MiB of the
0.9 MiB its levels take: every rock, the large asteroid coarser than in `field-indexed`. The
`figures-budget` view draws the figures' bench from 3 m in 0.38 MiB (0.3 before the vertex held a tangent): their finer levels gone, the
farthest figures at rest, unposed.

### Ray tracing

Where the device has ray queries and the [ray-tracing path](#the-device-and-its-capabilities) is on, a
program can trace rays against the scene: `rays.glsl`, included in it, binds the frame's
[acceleration structures](glossary.md#acceleration-structure) as its descriptor set 2. [The sun's
shadows](#sun-shadows-by-rays), [the local lights'](#local-shadows-by-rays) and [ambient
occlusion](rendering-effects.md#ambient-occlusion-by-rays) do, and the debug view and the ray
check below; and so do [reflections](#reflections-by-rays). Nothing is built, held or bound in a
frame that nothing traces in, as one with no sun, no light that casts, no ambient occlusion and no reflections by rays, whose image is what it is
on a device without the path (J42; `Render::RayScene`, `Render::AccelerationStructures`).

- **What is traced.** Every mesh draw whose bounds come within `kRayTracingRange` (2 km) of the camera,
  in view or not, each an instance in render space naming its draw's index. Transparent primitives that
  [tint light](#coloured-shadows) are traced by the rays towards lights alone; the rest are left out, and so are bodies, which are spheres to whatever traces, in a buffer of the set. Every geometry is
  opaque but [what is cut out](#rays-through-cut-outs). A ray passes through back faces as the raster culls
  them, an ambient-occlusion ray excepted; a draw with a double-sided material is hit from both sides.
- **The models' structures.** A draw at rest shares its model's bottom-level structure, a geometry a
  primitive, built from the model's [ray-tracing level](#the-cooked-model) ahead of the first frame that
  traces it. It is traced as it was built until that frame is done, which is when the device has said how
  small it compacts, and the copy of that size takes its place: always as many frames after, so that a run's
  frames are the same every time. A material that makes other primitives transparent has a structure of its own. The
  level's vertices and indices stay loaded, since a hit reads them. One no draw uses goes once its
  model has been idle as long as the model cache keeps one, or sooner where the budget is short.
- **The deformed draws' structures.** A draw that [deforms](#the-deform-pass) has its own, at the level it
  is drawn at, read from its share of the deformed vertices: refitted in place each frame, and built
  again when its level changes, since an update may change no count.
- **The top level** is built every frame, after the refits, a barrier of the pass's own between them. The
  structures are one set for every frame in flight, as the shadow map is; what is replaced waits out
  the frames that read it.
- **On the processor,** but for [still things the GPU chooses](#still-things-chosen-by-the-gpu), one thread gives each instance its place, in the draws' order, and the worker pool
  writes them and the draws' records (`WriteRayInstances`, `WriteStructureInstances`), so they are the same to
  the byte on any number of threads. All are written every frame: the transforms are in render space, so a
  camera that moves changes each. The instances are sorted by distance only where the budget leaves some out.
- **At a hit,** `rays.glsl` finds the draw's record by the instance, its geometry's first index and
  material block by the geometry, and fetches the vertices, sets and deformed vertices by address
  (`vertex_streams.glsl`, shared with the vertex stages) and the textures from the one
  [table](#materials-and-programs).
- **In the [budget](#the-geometry-budget)** the structures and their scratch take what the fixed share
  leaves, before the finer levels, and give way in the
  [overflow order](dense-geometry-and-ray-tracing.md#memory): the [micromaps](#opacity-micromaps) go; a model is traced at a coarser level, the
  one that takes the most first (`PlanRayLevels`); the deformed draws take coarser levels; and instances
  leave, the farthest first (`PlanRayInstances`), before any draw stops deforming. Each is logged by
  model as it changes, and `FrameStats`' `ray` fields count them and give the bytes held.

**The ray check** (`RendererOptions::rayCheck`, on in the smoke test) proves the structures right, as the
meshlet check proves the culling. A pixel in each 8 by 8, another each frame, traces the ray through
the prepass's first sample and compares the draw and the depth it hits with the object IDs and the
depth. A draw the view draws whole from the same triangles, at the level it is traced at, must be hit
where the raster has it, and must not be hit where no pixel about has it; one drawn by meshlets, cross-fading, or
drawn at another level is passed over. A failure names the draws and depths and fails the run. With the
refits left out, a figure's sway fails it by a centimetre.

The `rays` [debug view](#the-debug-views) draws what the rays hit; the `rays`, `rays-budget`, `rays-kit` and
`rays-mirror` reference views are of it.

#### Rays through cut-outs

A ray meets an [alpha-tested](#alpha-tested-materials) surface only where its texture is there: a grille's shadow has
its holes, and hair's its strands (J59c). Shadows, reflections, the `rays` view and the ray check all do so; ambient
occlusion takes [a share of it](rendering-effects.md#ambient-occlusion-by-rays) without looking.

- **Only what is cut out costs anything.** Its geometry alone is built without the opaque flag
  (`StructureSource::cutOut`), and only its triangles come to a query's loop (`TraceRay`), those that
  [micromaps](#opacity-micromaps) leave undecided where there are any; the device takes the rest itself. A draw partly cut
  out is two instances, that part's structure and the rest's, told apart by their masks and by their
  records' offsets, which say too where each one's geometries start among the draw's.
- **Whether it is there** (`CutOutStops`) is the raster's rule, of the base colour's alpha with the vertices' and the
  parameter's, for one sample: a cascade's texel's, half covered. With soft coverage a light's ray goes on through it,
  less the share it stops (`StoppedShare`), till too little is left to follow; any other ray is stopped by a fifth.
  The hit's own vertices give the coordinates, deformed ones too, and either face counts.
- **The level read**, by the density of the geometry's coordinates over its surface as a whole
  (`RayGeometry::density`), has texels as broad as the ray: as a pixel is where it starts, and broader with the way it goes
  but for a light's. None finer than what is loaded and faded in; a texture not loaded is traced as it is drawn, as
  its slot's fallback.
- **At most 64 are looked into** (`kMostCutOutsCrossed`), not counting what a micromap answers for; the next a ray meets stops it, there or not. Hair's cards lie
  dozens deep, and what has come through so many is taken as dark.
- **Hair and skin by rays** are as follows for a local light, which has no map, and for the sun past the
  [close map](#close-map-with-rays)'s end.
- **Hair in the shadow of hair** counts its fibres (`ReachByRays`) by two more rays, only where its first was stopped by
  something cut out: one that only what is whole stops, since behind a head it is dark, and one back from 3 cm
  towards the light, which meets the outermost strand. A blended strand of everyday hair does with its first
  ([below](#two-qualities-of-hair)). Rays to hair and skin are at least 1.6 mm broad (`kHairShadowBreadth`),
  twice the [close map](#close-map)'s texel, or they pass between strands and light hair a sixth brighter than the map
  does, and a strand's shadow on skin is a row of steps.
- **Skin in the shadow of strands** has the share of its one ray that they let through. A solid caster's edge keeps
  the sun's second ray lifted over it: over strands that lie on the skin it is lit, and drew each one's shadow in
  orange.

##### Opacity micromaps

A map of small triangles over each cut-out one, by which the device itself says whether a ray's hit is there
(`VK_EXT_opacity_micromap`): the shader looks into the texture only where the map leaves it undecided, along the
cut-out's edges. The picture is the same without one, and the rays dearer
([measured](kanban/03-done/characters/p6-ft-j59c-alpha-tested-geometry-for-ray-queries.md)); ambient occlusion alone
differs a little in hair, since its [share](rendering-effects.md#ambient-occlusion-by-rays) is taken only of what is undecided.

- **The cook bakes them** (`Geometry::BakeOpacity`) into `<name>.opacity` beside a model that a library material cuts
  out: `mesh`'s `alphaTest` by a base colour texture, neither animated. It is a source of its own in the cook's record, made of
  the cooked GLB, material and texture, and made again when one of them changes. A model with no such material has no file.
- **There, or not,** is said only where every place in the micro-triangle agrees, at every level a ray can read there: from the
  finest to the one whose texels are 1.6 mm, hair's least breadth, and 4 steps of 255 off what stops a ray whole or not at all, for what the
  device's compression and filter may differ by. A micro-triangle is about a texel of that coarsest level, 4096 at most
  to a triangle; one broader than 64 of the finest's texels is left undecided. A primitive whose vertex colours thin it is not baked.
- **What a bake is good for.** The model's own cook, read from its GLB's mount (`ReadModelOpacity`), and a material that cuts
  out by the same values and a texture of that mount (`MaterialBinding::cutOut`). Any other, a mod's texture, a draw's own
  material, or a texture edited while the program runs, is looked into. A malformed file is warned of and not used.
- **On the device** (`Micromap.h`) each is built once, with the first structure that has it, and lives as long as one does:
  a deformed draw's refits are given the same. Betty's hair, 43,220 triangles, takes 3.4 MB. They count with the models'
  structures in the budget, and are the first to give way in it, all together. Each build and each giving way is logged.
- **The path** is on where the device has it, off by `--no-opacity-micromaps` or `render.opacityMicromaps`. Lavapipe has none, so
  the reference views and the gate draw without, and the test of their refits runs only on a device with them.

##### Two qualities of hair

`IRenderer::SetCinematicHair` draws hair for a close-up; without it, the default, hair is everyday's, which is much the
cheaper and all but the same from portrait range (J59c). It is the whole scene's, and changes from one frame to the next:
one number in the frame that the same programs read, so nothing is loaded, made or waited for.

| | Everyday | Cinematic |
| --- | --- | --- |
| A blended strand's rays towards a light | One, which looks into four cut-out triangles at most, fewer from further off and none past a pixel of 1 mm, and is stopped by the next (`kStrandLooks`) | One of its own, and two more that count its fibres |
| How deep a strand lies in hair | As far as what its one ray met lies off, seldom the outermost strand | By the two more, to the outermost |
| A strand is drawn from | A twentieth of its pixel (`kFaintCovered`) | A hundredth (`kLeastFringe`) |
| A light's ray ends with | A tenth of the light left (`kLeastThrough`), a strand's with three (`kLeastThroughToStrand`) | A fiftieth (`kLeastThroughAtBest`) |
| The close map on a strand | Four taps | Nine |
| Occlusion's rays | One in two passes by all that is cut out, the other is stopped the more by it (`kCutOutShareOfHalf`) | None does |

In both the blended strands give way to a harder edge as a pixel grows from 3.5 to 5 mm broad on them, and past that are
not drawn (`kFringeFades`, `kFringeEnds`): 6.5 to 9.5 m off at 1080 lines and a field of view of 32 degrees. The two
are fitted to Betty's hair; coarser hair may want them further.

Everyday hair by a lamp is a little less smooth than cinematic in the shade between locks, which shows in fair hair;
dark hair in the two can hardly be told apart.

A game turns it on by `Shell::SetCinematicHair`, a sequence's shot by [`cinematicHair`](animation.md#sequences), a player by
the setting `render.cinematicHair`, and a run by `--cinematic-hair` or the console's `cinematic_hair`.

The `cutouts` reference view has a grille and the hair cards before a mirror, under the sun and a lamp;
`hair-cards-sun-rays` and `hair-cards-occlusion-rays` the generated tuft; `soft-hair` and `soft-hair-cinematic` a dark
tuft and a fair one of soft coverage, in the two qualities.

### Plants

A [terrain's plants](terrain.md#plants) are placed, culled and drawn by the GPU, from nothing kept for any one of them (J172;
`src/vulkan/PlantRenderer.h`, `render/Plants.h`).

- **The CPU** chooses the patches of each kind's grid, 8 cells square, that are near enough and in the view, and which of the model's levels of
  detail each is drawn at (`SeePatches`). It has some hundreds of them, and never a plant. A level is [a mesh of its own](#the-cooked-model) in the model's file, so the patches at
  each are drawn together (`PlantModelLevels`).
  Where a terrain has [biomes](terrain.md#biomes), a patch is passed over if none of the blocks of 16 m it lies on has a biome its kind grows in (`PatchHas`), which [takes 0.1 to 0.2 ms less](decisions.md#rendering). Past 16,384 patches the furthest of the last kinds
  are left out, and the log says so, once.
- **`plant-placement`** (`plant_place.comp`, a workgroup a patch) works out each cell's plant: whether it is there, by the tile's cover, the
  clumps and how far off it is; its height, lean, colour and size; and whether it is in the view and not
  [hidden](#occlusion-culling) by the frame's depth so far. It packs those that are, in the cells' order, into the patch's own 64 places, and
  writes the patch's indirect draws. So a frame's plants do not depend on the order the groups run in.
- **`plant-prepass`** and the opaque pass draw them (`plant.vert`, `plant.frag`): real triangles, not cards, so depth, motion and
  anti-aliasing are as any mesh's.
- **Thinning.** Each plant has a rank, and goes as the share left at its distance falls to it, shrinking into the ground over
  the last of it, while those left grow broader. As it goes its colour, normal and shine go over to the ground's from [far off](terrain.md#far-off).
  So there is no distance at which grass ends.
- **Light.** Coloured by the ground beneath, all of it at the root; darker at the root; its normals rounded in the model, so a field is not noisy;
  and lit through where the sun is behind it. It takes the sun's shadow and casts none: the ground beneath is darkened by how much grows there
  (`ShadeUnderPlants`), which costs one or two reads of a texture. No ray hits a plant, so a mirror shows the ground without them, as dark as beneath them.
- **Wind** is one field over the scene (`include/wind.glsl`), by place and time alone: gusts 14 m across carried along by it, and a flutter of each plant's own. The
  vertex stage asks it for this frame and the last, for the motion. A plant under 4 pixels tall does not sway, and asks for none. Every scene has the same breeze
  until a game wants weather.
- **Two levels**, and off: `--plants`, or the setting `render.plants`. `on` is what the kinds' files ask for; `high` has half as many again, half as far again. Off, or with
  nothing planted, no buffer is made and the passes record nothing.

**Measured** at 2560 by 1440 on the RTX 5060 Ti, in Release (2026-12-28), the whole frame in milliseconds with the seven kinds the sample had then and no lake, medians of three runs, the machine
not quiet (`--plants off --benchmark 400 --run 'sequence grass-eye'`, and the rest):

| Where | `off` | `on` | `high` |
| --- | --- | --- | --- |
| In the grass (`grass-eye`) | 4.06 | 4.40 | 4.74 |
| At its edge, looking along it to the sun (`grass-sun`) | 3.82 | 4.22 | 4.65 |
| Among the shrubs and the poppies (`grass-cover`) | 4.02 | 4.42 | 4.91 |

### Trees

A [tree](trees.md#a-trees-file) is one draw on the CPU, of the one mesh it is far off, and its parts are placed by the GPU (J173).

- **Near, it is drawn by its parts.** Each part of each such tree is an instance in a batch of the part's model, whose `GpuInstance` is the tree's. The batch is drawn
  by [meshlets](#drawing-meshlets) with a row of workgroups for each time the part stands in each tree. The task stage culls a row's meshlets, and the mesh stage
  puts them, by the place it reads from the part's own meshlet buffer (`TreePlaceAt`). So nothing is kept a branch for each tree, and the order drawn is fixed. Their cut is twice
  as coarse as other models' (`kTreeCut`), and so is the one mesh's: among so many leaves it is not seen from within, and from far off they are a little larger.
- **Far off, by [its pictures](#pictures-of-trees),** a square a tree. They take over where the one mesh's leaves would be 4.7 to 3.5 pixels across (`TreePartsShare`), 36 to 47 m off
  at 1440p, the two dithered into each other as [levels](#fading-in-what-loads-late) are.
- **Rays and the cascades meet the one mesh** at any distance: one structure a kind, one instance a tree. It goes on simplifying as a tree of leaves (`leaves`) down to a few triangles.
  What rays start from a part or a picture is lifted by how large the mesh's leaves are (`Model::m_grain`), or the tree would shade itself where the two differ.
- **Where meshlets are off** a tree is its one mesh at any distance, and still. So is a tree with an outline once it is far off, as a picture marks no stencil.
- **The wind** is [the grass's](#plants), field and moment, and one rule of a place in a tree (`TreeCarried`, `include/wind.glsl`) that every vertex of every part asks, so nothing comes apart: the whole leans by
  its height and comes back slowly, and a limb swings by how far it is from the trunk, by a phase of the side it is on. A branch's own vertices flutter besides (`LeafFlutter`). A tree's turn about its trunk sets it
  apart from its neighbours. The last frame's place is the same rule with the last frame's wind. A meshlet is culled where the wind has it, its bounds let out by the most it is stretched (`TreeSlack`). It sways from
  15 pixels a metre and whole from 30, some 80 and 40 m off at 1440p, and a leaf flutters where that is more than half a pixel from end to end, to some 30 m. Rays meet it at rest, so its shadow is still where they trace it.
- **Light comes through a leaf** by its material's `through` ([below](#light-through-a-leaf)).

**Measured** at 2560 by 1440 on the RTX 5060 Ti, in the sample's [wood](sample-game.md#the-wood) of a thousand in the wind, in milliseconds on the GPU, on 2026-12-28. The passes are the whole frame's, ground
and grass included:

| View | Triangles | Prepass, both halves | Opaque | Sun's maps, where not by rays | Ambient occlusion |
| --- | --- | --- | --- | --- | --- |
| Standing in it | 4.6 million | 3.6 | 8.4 | 4.1 | 5.1 |
| From 30 m up at its edge | 1.6 million | 2.8 | 5.8 | 2.9 | 3.1 |

The same views with no trees are 0.4 and 1.6 of the two passes. The wind is 0.4 ms of them. The first of it took 4.8 and 17.8 within, and 7.2 and 28.8 at the edge: what a vertex hands on
([above](#drawing-meshlets)) was the most of that, then the cut. On the CPU a thousand trees are some 1 ms. The aim within is 4 ms of prepass, opaque and shadows together
([J173](kanban/03-done/rendering/p2-ft-j173-trees-from-parts.md)); trees past the swap have [a budget of their own](#pictures-of-trees).

Since then (J136d, 2026-12-28), the medians of five runs in turn with the base's, by the sample's views of the wood:

| View | Prepass | Opaque | Frame |
| --- | --- | --- | --- |
| Within (`wood`) | 2.29 to 2.10 | 7.43 to 6.69 | 13.19 to 12.27 |
| Its edge (`wood-edge`) | 2.55 to 2.36 | 6.86 to 6.57 | 11.66 to 11.25 |
| Its corner (`wood-corner`) | 0.83 to 0.80 | 3.16 to 2.93 | 6.73 to 6.47 |

The leaves' tint is in their texture and no longer a colour a vertex, 0.3 ms within and 0.1 from the edge; the rest is [what is not handed on](#drawing-meshlets), and normals turned by the transform's cross products and not its inverse.

#### Light through a leaf

A leaf, a curtain or a paper shade is one sheet of triangles, seen from both sides, that lets some of the light on its back come through. `mesh`'s `through` is that share, for what the surface sends back
of the light on its front, and `throughColor` its colour over the surface's own: a leaf's is yellower than the leaf.

```yaml
parameters:
  - {name: doubleSided, value: [1, 0, 0, 0]}
  - {name: through, value: [0.5, 0, 0, 0]}
  - {name: throughColor, value: [1.4, 1.2, 0.5, 1]}
```

- **Lamps** (J133e): a lamp behind the surface lights it by the cosine to its back, as evenly as one before it does (`EvaluateThrough`, `brdf.glsl`), and a lamp with [a shape](#light-shapes) by the part of it that is on that side. Its shadow is by a ray from the
  side the lamp is on. A soft shadow's mask is of what faces the lamp, so light from behind keeps the hard ray.
- **The sun** has a rule of its own (`include/through.glsl`, which the ground's [plants](#plants) are by too): the leaf is lit on whichever side faces the sun, is brighter seen against it, and does not mirror it from behind. That is for a wood, whose light was
  matched to a path tracer's with it. The normal it turns to the sun is for the sun and the sky; lamps and probes have the leaf's own.
- **Probes** (`SurroundingsAt`): a leaf in [a room with them](#rooms-lit-by-probes) is lit on both its sides, the back's light by the same share. With `render.plants` at `high` it reads the probes itself for both, 0.2 ms at 2560 x 1440 on an RTX 5060 Ti where the planter
  fills the view. Everyday it takes the light [laid](#rooms-lit-by-probes) for its front as other opaque surfaces do, and its back is taken to be as bright (`SeenSurroundings`). The sky comes through
  [under trees](#light-under-trees) alone.
- **What a ray hits** is lit by all of that, so a mirror shows a leaf glow, and light comes through leaves into the probes (`kHitLeaf`).
- **A material without it** is not built with any of this. A ray's hit asks it of every surface it lights.
- **Its shadow** is an opaque thing's: what is behind a leaf is not lit by what comes through it.

The `leaves` reference view (`scene/leaves.yaml`) has a ball, a panel and a lamp with no shape, each with a leaf before it and one behind it, beside the same that let nothing through, and a mirror behind them all.

#### Pot plants

The lounge's planter (`groups/planter.yaml`, J133e) has a weeping fig on three plaited stems, a peace lily and three of one sword fern at different sizes. `scripts/make-pot-plants.py` makes them.

- **A leaf's outline is its triangles'**, and its surface a cell of its plant's texture, eight cells to a plant, some of them old and yellow or brown at the tip. Leaves arch, fold along the rib and wave at the edge, each by its own
  chance. Nothing is cut out, so there is no alpha to test, no edge to dither and nothing to thin out with distance.
- **They sway** by a rig and one looping clip, `Sway`, twelve seconds of what a vent does. Each stands at its own `speed` in the scene, so no two keep time. The [deform pass](#the-deform-pass) gives the motion, the shadows and the mirrors.
- **Light comes through the leaves**, [as above](#light-through-a-leaf). None is so smooth that it is given a sharp mirror's ray.
- **A plant of your own** wants a rig and a clip as these have, `doubleSided` and `through`. Cut out its leaves only where they are far or many, and then give the colour texture's settings file the material's
  [`cutoff`](dense-geometry-and-ray-tracing.md).

- **Two levels** (J205), by `render.plants` or `--plants`: everyday, and `high`, which `--best` and films have. They are of the same triangles, so nothing changes shape as the camera comes up. Everyday,
  [ambient occlusion's rays](rendering-effects.md#ambient-occlusion-by-rays) meet a plant half the time and leave none from it, and a leaf takes [the light by probes](#light-through-a-leaf) that is laid for other surfaces.

What the five add to the frame at 2560 x 1440, taken by the [benchmark](build-and-gates.md#benchmark) with the planter bare and full (2026-12-30).

| | 5060 Ti, bare | everyday adds | `high` adds | 5070 Ti, bare | everyday adds | `high` adds |
| --- | --- | --- | --- | --- | --- | --- |
| Close up, the planter over the frame | 12.0 ms | 1.9 ms | 3.6 ms | 6.2 ms | 1.0 ms | 2.0 ms |
| Across the room | 13.6 ms | 1.4 ms | 1.7 ms | 7.1 ms | 0.8 ms | 1.0 ms |

Everyday close up, 1.5 ms of it is the opaque pass and 0.2 the prepass; occlusion takes nothing. Of the leaves' whole shading, 3.1 ms, the lamps' rays are 0.3 and the normal map 0.1, so neither is worth taking away. With no leaf
in sight nothing is drawn or shaded slower for them, but posing them and refitting their ray structures still take 0.09 ms, since a mirror or a shadow may show them.

#### Pictures of trees

What the cook drew of a tree from all round it, far off (J136d). `picture.vert` puts one square a tree before the ball the tree stands in, and `include/picture.glsl` finds at each pixel what is seen there.

- **The pictures** are 16 by 16 of 256 texels a side, over the upper half of an octahedron (`include/picture_frames.glsl`, which the cook compiles too). One texture has the colour, and in its alpha whether a leaf is seen,
  a limb or nothing. The other has the normal, and how high the surface stands towards who looks.
- **A texel is one sample of the tree and never a mean** (`Pictures.cpp`), at every level, and is read alone (`texelFetch`). The mean of a crown's normals faces whoever looks, and is lit as a wall: far
  trees made so were a flat dark band. Limbs under 3 cm are left out, as the parts' own cut leaves them out there.
- **A pixel takes one of the three pictures round its way,** by their shares and by a noise that temporal anti-aliasing changes, so none is blurred by another. It guesses the height twice, from coarser
  levels, and the wind (`TreeCarried`, with no flutter) has the still tree looked up the other way.
- **Two passes.** The program [lays its own depth](#materials-and-programs) (`laysDepth`): `picture_prepass.frag` writes depth, normal, object and motion, and `picture.frag` lights a pixel where the object IDs, which the
  opaque pass samples for this, say that its tree is what is seen.
- **They stream** as [other textures](#streaming-textures) do: all the wood's textures are some 50 MiB from its edge, 12 from a kilometre off and 5 from two.
- **Rays** from a picture start 0.25 m further off it than from the one mesh, or the sunlit side is in its own shadow by a tenth.

Mean brightness against the same trees drawn whole by their parts, on 2026-12-28: within 1% from the side at the swap, 2% from the wood's edge, and from 45 m over ten thousand trees within 3.4%,
but for the furthest strip, a few hundred metres off, which is 6% too bright. The one mesh was up to 26% too bright there.

**Measured** as above, the two passes together; "coarser" is the one mesh cut twice as coarsely, which was the other choice:

| View | No trees | One mesh | Coarser | Pictures |
| --- | --- | --- | --- | --- |
| A thousand, from 30 m up at the edge, the near ones by their parts | 1.8 | 10.3 to 10.5 | 6.8 | 8.6 |
| A thousand, all past the swap | 1.7 | 6.3 | 3.9 | 4.7 |
| A thousand, 400 m off | 1.5 | | | 1.7 |
| Ten thousand, from 45 m up | 1.4 | 15.1 | 10.5 | 5.8 |

- **The budget** is 2.5 ms over no trees, for trees that are all past the swap. **They take 3.0.** The edge, 6.7 over, is not within it either, and most of that is trees near enough for their parts.
- **Where the 3.0 goes:** 1.1 is the prepass, 1.6 the sun's rays, and the rest the light. Each lit pixel traces one ray, at no more cost for the way it starts. Pictures of means took 2.05, being smoother to
  trace from and to read, and looked wrong.
- **On the CPU** ten thousand trees are under 0.1 ms a frame for the view, [chosen by the GPU](#still-things-chosen-by-the-gpu), and since J192 no draw for the rays or the cascades either.

#### Light under trees

What is under trees or among them is lit by what their leaves let down, and not by the open sky (J177). Why, and what else was tried, is in [how a wood is lit](forest-light.md).

- **The canopy** (`Render::Canopy`) is an image of how much leaf stands over each place, in square metres over a square metre, and between what heights: two squares about the camera, of 256 texels a side, one of 2 m
  texels and one of 16, so 512 m and 4 km across. The renderer draws it on the CPU from the trees each frame has, seen or not, by what `Model` measured of each kind (`MeasureCanopy`). A tree that comes or goes
  changes the light with it, faded as the tree is, and nothing is cooked. It is drawn again only when the trees change or the camera has gone 16 m: 0.9 ms of the CPU for a thousand
  trees, 5 for ten thousand, and 0.02 and 0.1 in a frame that needs none.
- **One function** (`ShelterAt`, `include/light_reach.glsl`) reads it where a place stands and to its four sides, and `SurroundingIrradiance` and `SurroundingRadiance` are the one way to the sky's cubes by what it says.
  Ground, plants, trunks, leaves, vehicles, figures, particles and what a ray hits all ask them. The arithmetic is `include/canopy.glsl`, which the tests compile as C++.
- **What it works out:** the sky's light from about the zenith and from each side, dimmed by the leaves there by Beer-Lambert's law; the sun's that leaves send on; what comes from the leaves beside and from the ground
  below; and, at an edge, the open ground outside. A leaf takes it on both its sides.
- **What is seen from the open is lit from the open.** A leaf that can be seen from outside a wood is one that few others stand before, so it has more light than the mean at its place. The way to the camera is
  opened by as much as the camera itself has no leaves over it (`SeenShelter`). Without it a wood from above and from outside is darker than paths have it.
- **Occlusion** there is [by the screen's samples](rendering-effects.md#ambient-occlusion) at a shorter reach.
- **With no trees** nothing is drawn, copied or read, and the frame is the same to the byte.
- **Limits.** Every tree's leaves send on a beech's colour (`kLeafSends`). A place is lit by the leaves over the 2 m about it, so one bright gap is not told from the shade beside it. Trunks and what is not a tree
  stop nothing.

**Measured** in the sample's wood on 2026-12-28, as [the trees](#trees) were, single runs with other work on the machine:

| View | Occlusion, before and after | Opaque | Copying the canopy | Frame |
| --- | --- | --- | --- | --- |
| Standing in it | 5.1, 1.0 | 7.2, 7.5 | 0.08 | 16.9, 13.2 |
| Low, at its corner | 4.9, 1.0 | 2.9, 3.1 | 0.08 | 10.4, 6.7 |
| From 30 m up at its edge | 3.1, 0.4 | 5.9, 6.9 | 0.08 | 13.3, 11.7 |
| From outside, across the ground | 1.3, 0.6 | 3.6, 3.9 | 0.08 | 7.7, 7.3 |
| No trees | 0.8, 0.8 | 1.8, 1.8 | none | 4.3, 4.3 |

"After" has the mended merged tree in it too (J178).

### Water

A lake is an entity with a mesh whose top is level, a flat box say, and a material of the `water` program (`assets/shaders/water.frag`, `include/water.glsl`): there is no
component for it, and a scene without one draws and costs what it did. It is [refractive](rendering-effects.md#refraction), so it is drawn among the transparent draws and reads the
copy of the opaque surfaces and their depth. Its surface is seen from above; what a camera [under it](#under-water) sees is below.

- **Waves** are 384 plain ones, from the longest to a 47th of it, about the way they go, the shorter the further to either side of it and the steeper (by the 0.15 power of their length). Their
  lengths, ways and starts are drawn at random, the same ones every time (`WaterWaves`), so that they are in no step with each other: 14 that crossed evenly stood in the picture as a grid of diamonds. Each
  goes at the speed deep water gives its length, brought to whole times in the slow turn of 24 s that trees swing by, so nothing jumps as that comes round. They turn the normal
  and move no vertex, so on water without a swell the line where a post stands in it is straight.
- **A swell** lifts the water itself, if its material asks for one: `swell` has its height from trough to crest in metres (four times the root mean square of how high it stands), 0 unless it is given; its longest wave's length; and the way it
  goes. It is 16 waves, the longest to a sixth of it, whose lengths are no multiples of each other (`SwellAt`), each at the speed deep water gives it, brought to whole times in 600 s. It dies away over the last 4 m before the mesh's edge, and knows
  nothing of the bed: it does not steepen, break or run up a shore. The highest tried that looks right is a fifteenth of its longest wave. The console's `render.swell <height> <spacing>`, or the Renderer panel's sliders, multiply it as they do the ripples; water
  whose material has none stays flat whatever they say.
- **The swell's sheet** is not the mesh, whose bounds alone are used, but six square rings of cells about the eye (`SwellRings`, `SwellPlace`), each ring's cells twice as broad as the last's: the first's are the power of two metres nearest to
  a 25th of the longest wave. They stand on the water by whole cells, so a vertex stays where it is as the eye moves, and a ring's cells go over to the next's before its edge, so nothing pops and no gap opens. A wave too short for the
  cells is left out of the vertices and lights the pixels instead. The sheet writes no depth: its triangles are in order from the furthest in, so a crest is drawn over what it hides. A camera [in the water](#under-water) sees its back.
- **It is a variant of the program**, built apart, so flat water is the same to the byte and costs what it did. It remembers nothing of a frame before: where the water was then is worked out from the time, for the motion.
- **Its author's controls** are the material's. `waves` has the ripples' spacing, the longest wave's length in metres; their strength, how steep they are altogether, as a root mean square slope; and the way they go. `surface`'s second number is
  the breeze. A wider spacing makes broad calm crests, and more strength shows more of the bed and spreads the sun's glitter, which dims it. To find them by eye, the console's `render.ripples <strength> <spacing>`, or the Renderer panel's two
  sliders, multiply what every water's material says at once, for the run; the product goes into the material.
- **A breeze** makes the water rougher in some patches and calmer in others, about 3 m broad, as cat's paws are: by 0.3 of its strength either way unless the material says otherwise, 0 being alike all over. They are the wind's own field
  (`GustAt`), three times as fine as the gusts that bend the grass, and drift with it; that comes round after 768 m. At 0.6 the calm patches mirror so much sky that they read as mist lying on the water, and a ragged edge makes them cloud.
- **Their tiles** are summed once a frame by `water-waves` (`water_waves.comp`, `WaterTiles`): three, each of 128 waves in 256 x 256 texels, 16, 4.6 and 1.37 times the longest wave across. A wave goes whole times across its
  tile, 16 to 64, so the tile joins up; the tiles' sizes do not go into each other and no two lie the same way, so the three together do not come round. Each longest wave the frame's materials have takes three of its own, as speed
  goes by length, up to four of them; a fifth goes at the speeds of the one nearest it. They take 8 MiB, from the first frame with water.
- **Far off** a pixel reads a smaller level of the tiles, which keeps the mean of the slopes and of their squares: what the first has lost of the second is added to the roughness instead, so the sun's path widens and nothing
  shimmers.
- **What it mirrors** is the room's or the sky's cube, or the scene by [rays](#reflections-by-rays) where they are traced. How much is by the Fresnel term alone at the waves drawn (`WaterScaleBias`), and not by the split sum's table: that takes the waves too fine to draw for facets that hide each other. Without rays the far bank is not in it. A ray goes by the waves left when they are read over 1.5 times as many pixels as those drawn, and by
  one of the slopes that the rest have together, which blurs what it meets: by a wave a few pixels broad the side of a tower was printed in dots. It leans towards the waves that turn from the eye, since those reflect the most.
- **Those slopes** are shared out evenly over each small square of pixels, and what the rays of a square meet is averaged over just as many (`WaterScatter`), so the pattern they are shared by is not in the picture. Taken from the pattern
  that soft shadows use they showed as a grid, as the four frames of water's history are too few to average it away. Everyday every square has the same ones, and the mean is by a tent two squares broad, in which each slope has the same share wherever it stands: with
  others in each square the far water was mottled where a dark bank stands before a bright sky, and by a mean over one square alone it was a mosaic of eight pixels when the camera moved. At its best the mean is over each square alone, and there it has a grain yet.
- **Two levels**, where shadows are by rays. Everyday the rays, for what it mirrors, the sun's shadow and the lamps, are traced for one pixel in four (`laid-rays`, in the images that bloom and depth of field use later in the frame) and averaged by a tent over
  eight by eight of those (`laid-across` and `laid-down`), while the waves, the bed and the light are worked out at every pixel. At its best (`--fine-water`, `render.fineWater`, `--best`) every pixel has its own, averaged over two by two, and the waves are read a little clearer far off (at 16 to 1 for 4, seen edge on), which is all there is between the two without rays. The half-size pixels ask the sun's ray by the water's level and not by their wave: a wave that faces away asks none, and said "lit" to its neighbours, which was sparkle in full shadow.
- **Against the truth,** 32 rays a pixel with every wave whole, a tower takes 0.73 to 0.94 as much of the light from the water that mirrors it, and is as broad (2026-12-31, by the 14 waves it had then).
- **What lies in it** is read where the view, bent into the water, meets the bed. That place is looked for in four reads of the depth at most, the first by how deep it is straight behind and the rest by how
  far the last two missed, until one is within a centimetre, so that a post is as short under water as it should be and its shadow starts at its foot. Where they end over 0.3 m from any bed, for the nearer bed or a thing before the water hides the place on the screen,
  six reads more halve in on it from both sides, and the closest is taken. Past the frame's edge it is the edge that is read.
- **Its colour** is the light left by colour over a distance (`volume`), by the way down for the sun and the way back for the view, with the water's own (`deep`) coming in as the bed goes.
- **The shore** comes in over the first centimetres of depth (`shore`), with no hard line where the water meets the ground.
- **Its history** in [temporal anti-aliasing](rendering-effects.md#temporal-anti-aliasing) is four frames (the descriptor's `restless`), since its waves change it while its mesh is still: kept as long as a wall's, it
  left a grain where the glints had been.

**What it costs** at 2560 x 1440 on the RTX 5070 Ti, in milliseconds: the whole frame less the same view with the lake taken out (2026-12-31, medians of three runs, the machine busy beside them):

| View | Everyday | At its best |
| --- | --- | --- |
| From its shore, water over 55% of the frame | 0.44 | 0.78 |
| The same, no rays traced | 0.23 | 0.25 |
| Looking down, water over all of it | 0.61 | 0.92 |
| The same, no rays traced | 0.34 | 0.34 |
| Inland, the lake behind the camera, by its passes | 0.06 | 0.06 |
| Inland, out of the ball round the lake (2026-12-30) | 0 | 0 |

A swell of 0.5 m adds 0.11 from the shore and 0.05 looking down, everyday, and 0.17 and 0.09 at its best; on the RTX 5060 Ti 0.21 and 0.10, everyday (2026-12-31). Some 0.02 of the first, 0.05 on that card, is temporal anti-aliasing's,
which reads a pixel that moved with nine taps and one that did not with one: under a camera that moves it is paid by flat water too.

Of the first, the copy of the opaque surfaces is 0.02, the waves' tiles 0.04, the rays at half size 0.16 and the water itself 0.16. On the RTX 5060 Ti the four rows were 0.85, 0.55, 1.11 and 0.76 everyday and 1.61, 0.59, 1.90
and 0.77 at its best, while all of the frame was still copied, with its smaller levels, for 0.15 of each. What is not in view is known by a ball round the whole
mesh, and the copy is made for any lake that may be, so a large one is better in several pieces.

The `lake`, `lake-rays` and `lake-fine-rays` reference views draw `scene/lake.yaml`, with a swell of 0.4 m, `lake-under` the same from in it, `lake-stained` and `lake-stained-fine` the same lake with panes of [coloured glass](#coloured-shadows) standing in it, and the sequence `lake` goes over it. `ground-lake` is the ground sample's, flat and [on real ground](sample-game.md#the-lake). What it has still to do is in [J136e](kanban/02-in-progress/rendering/p6-ft-j136e-water.md).

#### Under water

To a camera in it, water is a haze (J136e): `VeilAlong` ([Haze](#haze)) lays it over all that is seen through it, the opaque surfaces, the sky, glass, particles and what a ray meets, up to where the way leaves the water, and the scene's
haze and air from there on.

- **Whether a camera is in it** is worked out on the CPU for each view and frame (`PackUnderwater`): inside the box of the mesh's bounds, down to its bottom, and under its top, or under the swell where that has one. So a lake's mesh is a box as deep as the
  lake, and a tunnel under it is dry. A cellar or a tunnel beside a lake, lower than its level and inside its box, counts as in the water: make such a lake of smaller boxes.
- **Its colours are the lake's own**: `volume` says how much of the light is left by distance, and `deep` what the water sends back. It is in closed form (`haze.glsl`'s `WaterVeil`, checked against sums over 100,000 steps): the light has come down
  through the water to each place, so it goes darker and bluer with depth, and the red goes first from what is far. Straight down into deep water it is as bright from inside as from over it. The light is the sun's and the sky's,
  with nothing before them: a lake in a cave is lit as one outside.
- **How deep the camera is** is taken from the water at rest. By the swell overhead the whole picture would go lighter and darker with each wave.
- **Going in and out,** it is all there in the first frame: nothing of it is kept, and its code is compiled in from the first material that is water. What draws the surface from above is a program without that code, so
  from over the water the frame is the one it was. The picture changes at once as the eye passes the surface.
- **Where the surface is seen, it is not laid** (`ThroughSurface`): the surface is drawn over all that lies past it, and blending is nearly all that the haze costs. That is known from the sides of the mesh's top and the highest the swell rises. It is laid
  there all the same in a frame where a glass is in view, which shows what is behind it without the surface, or where the water fades in. The surface is taken to fill its mesh's bounds, so round water seen from in it would show its corners without haze.
- **The surface from beneath** (`water_beneath.frag`) is the back of the mesh's top, or of the swell's rings. The world above is bent into a round window overhead, brighter by the square of the
  water's index of refraction, and the surface mirrors what is below past the window's edge. One ray a pixel goes the way that shows the most, everyday at half the size, and what it meets is shaded as a matt surface (`MATT_HITS`); the other way shows the sky, or the water's own colour.
  A way starts at least a millimetre to its own side of the water's level (`kOffLevel`): at the level itself rounding said whether it was in the water, and an eye under a crest saw speckle.
- **Without rays** the window is read from the frame, with the environment's cube past its edges, and the mirror is the water's own colour, so a post ends at the surface.
- **Far posts are mirrored in specks.** Each wave shows such a post whole, as a ring thinner than a pixel; a frame with sixteen rays a pixel has the same rings, unbroken.
- **What it costs** at 2560 x 1440, in milliseconds, two runs of each within 1% (2027-01-01, commit 1c86abdb, Release, Ryzen 9 3900X, NVIDIA 620.85.02, the other lanes frozen), `--benchmark 300` of `scene/lake.yaml` by `--ray-shadows --ray-reflections` with `--no-fine-water` or, at its best, `--fine-water`, and
  without rays by `--no-ray-tracing --no-ray-shadows --no-ray-reflections`. The mark is 0.65 on the 5060 Ti for haze and surface together:

| From in the water | Haze | Rays | Surface | Together | At its best | Without rays |
| --- | --- | --- | --- | --- | --- | --- |
| Looking level, 5060 Ti | 0.09 | 0.20 | 0.13 | 0.41 | 0.72 | 0.22 |
| Looking up, the surface over nearly all of the frame, 5060 Ti | 0.03 | 0.29 | 0.28 | 0.60 | 1.12 | 0.32 |
| Looking level, 5070 Ti | 0.04 | 0.11 | 0.06 | 0.22 | 0.38 | 0.11 |
| Looking up, 5070 Ti | 0.02 | 0.16 | 0.14 | 0.32 | 0.59 | 0.16 |

The waves' tiles are besides, as from above: 0.06 and 0.04. Why the mark is not lower is in [J136e](kanban/02-in-progress/rendering/p6-ft-j136e-water.md#the-view-from-below-and-its-mark).

### Cameras

The renderer draws from the scene's active camera (`Render::ActiveCameraView`). Its projection is
reversed-Z with an infinite far plane
([depth](coordinates.md#depth-reversed-z-with-an-infinite-far-plane)), and the [camera
rigs](scene.md#camera-rigs) that pose it are the scene's. `ScreenRay` turns a cursor position into a
picking ray.

### The Vulkan backend

The backend is private (`source/engine/render/src/vulkan`). `CreateRenderer` makes it behind
`IRenderer`, and the shell includes no Vulkan header.

- **`DeviceContext`** holds the instance, the device, the debug messenger (with synchronisation
  validation in Debug builds), object names and the VMA allocator every buffer and image comes from.
- **The device** must report Vulkan 1.4 (`DeviceContext::kApiVersion`; a device that reports 1.3 is
  ruled out with "it is Vulkan 1.3, and the engine needs 1.4") and offer anisotropic sampling, depth
  clamp, dual-source blending, indirect draws by the list with a first instance each (`multiDrawIndirect`, `drawIndirectFirstInstance`), a sample's least level of detail (`shaderResourceMinLod`, which
  [the texture fade](#the-texture-fade) clamps by), separate depth and stencil layouts, dynamic
  rendering and synchronization2, and the descriptor indexing the [texture table](#the-texture-table)
  needs:
  `runtimeDescriptorArray`, `descriptorBindingPartiallyBound`,
  `descriptorBindingSampledImageUpdateAfterBind`, `descriptorBindingUpdateUnusedWhilePending`,
  `shaderSampledImageArrayDynamicIndexing` and `shaderSampledImageArrayNonUniformIndexing`, with
  `kTextureTableSize` sampled images a stage; these are one table (`DeviceChoice.cpp`'s
  `kRequiredFeatures`), which device choice checks and the device is made with. A device without one is
  ruled out naming each it lacks ("it lacks runtimeDescriptorArray"). Lavapipe has them all, so the headless render test
  on lavapipe covers every pass.
- <a id="the-device-and-its-capabilities"></a>**Its capabilities** (`DeviceCapabilities.h`) are read once
  when the device is chosen and logged: the 1.4 features, `multiDrawIndirect`, `drawIndirectCount`,
  `bufferDeviceAddress`, `descriptorIndexing`, `samplerFilterMinmax`, the 64-bit atomics, mesh and task
  shaders with their limits, ray queries and acceleration structures, and
  `VK_NV_cluster_acceleration_structure` with the size of a cluster. `ChoosePaths` turns them into
  optional paths, each logged with why it is off: meshlets (`meshShader`, `taskShader`,
  `multiDrawIndirect`, `drawIndirectCount`), ray tracing (`accelerationStructure`, `rayQuery`,
  `bufferDeviceAddress`), shadows by rays, [the sun's](#sun-shadows-by-rays) and [the local lights'](#local-shadows-by-rays) (the ray
  tracing path), [ambient occlusion by rays](rendering-effects.md#ambient-occlusion-by-rays) (the same), [soft shadows](#soft-shadows) (shadows by rays), [glossy reflections](#glossy-reflections) (reflections by rays), [opacity micromaps](#opacity-micromaps)
  (`VK_EXT_opacity_micromap` of 6 subdivisions, and the ray tracing path) and Mega Geometry (the cluster extension, and that path). The
  player turns one off with `--no-meshlets`, `--no-ray-tracing`, `--no-ray-shadows`, `--no-ray-occlusion`, `--no-ray-reflections`, `--no-soft-shadows`, `--no-opacity-micromaps` or `--no-mega-geometry`, or with
  `false` in the settings `render.meshlets`, `render.rayTracing`, `render.rayShadows`, `render.rayOcclusion`, `render.rayReflections`, `render.softShadows`,
  `render.opacityMicromaps` or `render.megaGeometry` (`RendererOptions`). [The UI's smooth edges](ui.md#the-game-ui) are a path too, which every card has. Shadows, ambient occlusion and reflections by rays are off on a CPU device unless
  `--ray-shadows`, `--ray-occlusion` or `--ray-reflections` turns them on: a setting's `true` does not, since it may have been kept on a graphics card. Each path off has its
  reason as a `PathOff` too, for a game to word ([display settings](app-shell.md#display-settings)): switched off,
  a CPU device nothing asks for rays on, the device's lack, or the path it is drawn on being off. The table holds which stencil formats are attachments, and `ChoosePaths` gives
  the UI's stencil the first of `S8_UINT`, `D24_UNORM_S8_UINT` and `D32_SFLOAT_S8_UINT` the device
  has, or the one `--ui-stencil` forces, so the `clip-masks-d24` and `clip-masks-d32` reference views
  keep the fallbacks drawing. The paths' plan is in
  [dense geometry and ray tracing](dense-geometry-and-ray-tracing.md#device-capabilities-and-paths).
- **`Swapchain`** prefers an sRGB format and owns its image views ([presenting](#presenting)).
- **`Renderer`** runs the pass list. The frame constants, skin palette, deformed vertices, light
  list, material parameters, instance buffer and command buffer exist once per frame in flight. The render targets,
  the shadow map and the cluster buffers are one shared set: the pass list's barriers order each
  frame's first use after the last frame's last.
- **Teardown** is the destructors': `~Renderer` waits for the device, then its members free their
  handles in the reverse of their declaration, each through its owning type (`Owned`, `Buffer`,
  `Image`). `Finish` takes what the last frames left before then: their passes' times, their cluster
  and meshlet checks, and their screenshots.

**Choosing the GPU** (`render/src/vulkan/DeviceChoice.h`). A card kept for compute with no monitor
still claims, on Wayland, that it can present. So the renderer rules devices out for what they
cannot do, the frame's depth, shadow and colour targets included, then prefers the one driving a
monitor, and logs every device and why it was or was not chosen.

```mermaid
flowchart TD
    all["Every Vulkan device"]
    usable{"Presents to the window,<br/>has the version, features,<br/>extensions and targets?"}
    out["Ruled out, reason logged"]
    asked{"--gpu given?"}
    name["First usable device whose name<br/>contains it, or fail"]
    rank["A monitor connected first,<br/>then discrete, integrated,<br/>virtual, CPU, Vulkan's order"]
    all --> usable
    usable -- no --> out
    usable -- yes --> asked
    asked -- yes --> name
    asked -- no --> rank
```

**Offscreen** (`--offscreen`, `RendererOptions::offscreen`). NVIDIA's driver cannot present to
Xvfb, and test runs must not open windows on the desktop. Offscreen, GLFW runs on its null platform:
a window with a size and input callbacks but no display, and no surface. The swapchain then owns two
`B8G8R8A8_SRGB` images it hands out in turn, with no acquire, no semaphores and no present. The
frame is the one the swapchain would show: the `orbit-offscreen`
[reference frame](glossary.md#reference-frame-image) is held to the `orbit` view's image.

### Presenting

**A swapchain out of date** as an image is asked of it is made again and asked again: once, the frame then
skipped, or for a run whose frames must all be drawn up to eight times (`kMaxRecreates`), and then the run fails. One found so as
the frame is presented is made again behind it. One that is only suboptimal is drawn to as it is. Made again, it may have
another format, its surface offering others: the output's, the game UI's and the dev tools' pipelines are made for it, and the
frame is drawn. A layer the game UI [saved](ui.md) as a texture before then, a box shadow, keeps the bytes of the old format until its
element is drawn anew, so where one of the two encodes sRGB and the other does not it is too light or too dark. A lost device says what its
driver knows of it, in the log and the [crash report](runtime.md#crash-reports), and ends the run, wherever it is met.

What a player changes of the renderer while it runs (`IRenderer::SetVsync`, `SetFullscreen`, `SetPaths`,
`SetTextureBudget`; `GetDisplayState` and `Paths` say what it has), which the shell offers a game as the
[display settings](app-shell.md#display-settings):

- **Vsync** is the swapchain's present mode: on is FIFO, which every surface has; mailbox shows the latest
  frame at each refresh, dropping those between; off is IMMEDIATE, which may tear. Unset it is mailbox where the
  surface has it. A mode the surface lacks gives FIFO, and `GetDisplayState` says so. A change marks the
  swapchain stale, and the frame being drawn is presented by the old one before it is made again, as for a
  resize, once the device is idle, so no frame in flight holds an image of it. Each mode is logged as it is
  taken. The surface's own list decides what is offered: lavapipe on X11 has all three; on Wayland,
  IMMEDIATE is there only where the driver and the compositor can both tear; offscreen there is none.
- **Fullscreen** fills a monitor at the mode it is in, so no mode changes, and gives the window its size and
  place back. A run that starts so has its window made at that size on the primary monitor, so no resize
  follows the first frame. While running it is the monitor with the most of the window on it; Wayland does not
  tell a program where its window is, so there it is the primary one. A compositor may give another size, or
  none of it: the frame is then the size it gives. A window that loses the focus is not minimised.
- **The ray-traced paths** a run started with go off and on between frames, since each frame already chooses
  what it traces (`ChooseRays`): their programs and passes stay, and only what is drawn changes, to the byte
  what a run started so draws. A path the run did not start with has no programs or structures, and
  meshlets decide how models are uploaded, so those take a restart rather than a renderer built again.
- **Budgets** are held to the device's memory. The texture budget is read each frame, and the geometry
  budget sizes [the page pool](#the-meshlet-page-pool) as it is made, so it takes a restart.

### The wait before the input

A frame waits for two things of the GPU's: for the last frame of its slot to be done with, and for an image of the swapchain's that nothing draws to.
`IRenderer::WaitForFrame` waits for both, and the shell calls it at a frame's start, before it reads a clock, runs a line or asks the window for the player's
input ([the frame](app-shell.md#the-frame)). Where the card holds the frame back, or vsync does, the input is then as old as the CPU's own work when the frame is sent, and not older by the wait (J236).

- **The image is held until `Render` takes it,** which is once: a second wait before then asks for nothing, as the acquire's semaphore would be signalled twice. A `Render` that nobody waited for waits itself.
- **A swapchain found out of date by the wait** is made again in `Render`, as [above](#presenting). A window resized, or the vsync changed, while an image is held: the frame is drawn to it at the old
  size and presented, and the swapchain is made again behind it.
- **A frame that draws nothing holds no image.** Only a recording has such frames, and it has no input, so the shell does not wait for one. A window with no size is waited for
  behind the frame before, as the swapchain is made again, with no image held.
- **Offscreen** there is no image to wait for but the fence, and a fixed-step run's pictures are the same to the bit, since nothing but the time the wait comes at is changed.

What it gains and costs, before and after, in milliseconds: the mean frame, and the mean age of the input as the frame was sent (`--benchmark`, a Release build,
driver 620.85.02, 2027-01-02). Offscreen, the middle of three runs with the other lanes stopped:

| Scene | Frame | Input's age |
| --- | --- | --- |
| The [two rooms](#two-rooms)' lounge, 5060 Ti, 2560 x 1440 | 18.62 to 18.63 | 18.61 to 1.07 |
| The ground sample, 5060 Ti, 2560 x 1440 | 4.104 to 4.107 | 4.10 to 1.19 |
| The belt benchmark, 5060 Ti, 2560 x 1440 | 2.594 to 2.600 | 2.59 to 2.23 |
| The ground sample, 5060 Ti, 1280 x 720 | 1.539 to 1.542 | 1.53 to 1.14 |
| The ground sample, 5070 Ti, 640 x 360, which holds nothing back | 1.144 to 1.143 | 1.14 to 1.14 |
| The belt benchmark, 5070 Ti, 640 x 360, which holds nothing back | 2.215 to 2.235, within its spread | 2.21 to 2.23 |

Presented, through gamescope's headless compositor, which opens no window; beside other work but for the last, which is the middle of four runs with the lanes stopped:

| The ground sample unless said, 5060 Ti, 2560 x 1440 | Frame | Input's age |
| --- | --- | --- |
| Vsync on, 60 Hz | 16.67 to 16.67 | 16.5 to 3.4 |
| Vsync on, 144 Hz | 6.94 to 6.94 | 6.8 to 2.6 |
| Vsync on, 60 Hz, the two rooms, slower than the refresh | 19.17 to 19.18 | 19.1 to 1.7 |
| Vsync mailbox, 60 Hz | 4.98 to 5.20 | 4.93 to 1.10 |

- **Mailbox is slower by 0.2 ms,** a twentieth. There the swapchain gives back the image of the frame just before, and the frame waits until the GPU has done that one
  (`m_imagesInFlight`), so the GPU has nothing queued: what the CPU does before `Render` came during that wait, and now comes after it. It is taken for the 3.8 ms the input is newer by.
- **Not measured:** when the frame is seen. No extension that tells it is turned on, and offscreen nothing is shown.

Every option was given by name: `--ambient-occlusion --no-fine-occlusion --ray-occlusion --ray-shadows --soft-shadows --ray-reflections --glossy-reflections on --no-fine-water --no-fine-smoke
--no-motion-blur --no-cinematic-hair --probe-updates on --plants on --light-shafts off --bloom 0.04 --no-sound`.

**The CPU's time by phase,** from the same runs, after the change, in milliseconds. Render is less its waits, with what is in no phase:

| Scene | Waits | Input, commands | Simulation | Sync | Presentation | Render | Of it recording |
| --- | --- | --- | --- | --- | --- | --- | --- |
| The two rooms, 5060 Ti, 2560 x 1440 | 17.59 | 0.04 | 0.00 | 0.00 | 0.19 | 0.84 | 0.49 |
| The ground sample, 5060 Ti, 2560 x 1440 | 2.91 | 0.04 | 0.05 | 0.00 | 0.10 | 1.01 | 0.39 |
| The ground sample, 5070 Ti, 640 x 360 | 0.00 | 0.04 | 0.01 | 0.00 | 0.10 | 0.99 | 0.39 |
| The belt benchmark, 5070 Ti, 640 x 360 | 0.00 | 0.02 | 0.00 | 0.16 | 0.95 | 1.10 | 0.23 |

### Measuring the frame

`GpuProfiler` writes a GPU timestamp either side of every declared pass, in a query pool per frame
in flight, and reads them back after the frame's fence. With Tracy compiled in (`JETTISON_PROFILE`),
the same spans are GPU zones named after the passes. `IRenderer::GetPassTimings` gives each pass's
last and mean time, and `GetFrameStats` the frame's counts (meshes, culled draws by reason, batches,
casters, lights listed, emitters, outlines). What the meshlet path draws the task stage chooses, so
it counts the meshlets it draws and their triangles, by view, and those it leaves out as hidden, into a buffer of the frame's with one
atomic a workgroup, read once the slot's fence is next waited on: a meshlet draw's share of the
triangles is a frame or two behind the rest. The dev tools' Renderer panel shows both, and the
[benchmark](build-and-gates.md#benchmark) prints them.

The frame's budget is 4 ms on hardware, a quarter of a 60 Hz frame, leaving the rest to the game
and the UI; on lavapipe at 640 x 480 it is 50 ms, which keeps a smoke run in the tens of seconds.
The gate does not enforce them, since its runners' timings vary too much: a change that may matter
is measured with the benchmark and recorded in [history](history.md).

### The debug views

The debug views make a fault visible rather than inferred. They are of two kinds: a **view** is what the surfaces are
painted with in place of their light, one at a time, and an **overlay** is lines laid over the picture, any number together.
An overlay with a warning (`ViewOverlay::warns`) is a **way of drawing**: the picture is wrong on purpose while it is on, and that is said along
the top of the screen for as long, key or no key. All of them are in one list, `App::ViewList`, its views those of `Render::kDebugViews`, each with its name, its group, what it
shows in plain words, what its colours mean and the path it needs. Everything that shows them reads that list, and a test holds
each to it, so a view added to it is in them all:

- **The Views panel,** which F1 opens with the rest: a drop-down by groups, with next and back, and a box to tick for each overlay,
  with its settings under it while it is on. What this run cannot have is greyed, with why under the mouse: `rays` on a card
  that traces none.
- **F3** (`cycle_debug_view`), through the views in the list's order, then each overlay by itself, then back to the shaded scene.
  What was ticked by hand stays on.
- **The console:** `view <name> [on|off]`, and the [rest](app-shell.md#the-console) of `view`.
- **A run's option:** `--view <name>[,<name>]...`.

**All off** is a press, or `view off`. What is on can be kept as a **set** by a name (`views keep <set>`), in the settings as
`views.sets`, and the last ones are there at the next start only where that is asked for (`views.again`), never in a run by a
fixed step.

**What the colours mean** is written over the lower right of the picture, with the panel shut too, for what is on, unless it is
turned off (`view key off`), as the reference frames have it.

| View | Console | Shows |
| --- | --- | --- |
| `DebugView::Shaded` | `view shaded` | The normal frame. |
| `DebugView::Linear` | `view linear` | The shaded scene exposed and clamped, with no tonemap, for comparing with another renderer's frame. |
| `DebugView::ClusterHeat` | `view clusters` | Lights per cluster as a heat map, in place of the shaded surfaces. |
| `DebugView::ShadowRays` | `view shadow-rays` | How many rays each surface traces for the [local lights' shadows](#local-shadows-by-rays), on the light heat map's colours: dark blue for none, red for the most, and magenta for more, which there never is. |
| `DebugView::ShadowCascades` | `view cascades` | Each surface in its cascade's colour, cyan in the close map, lit by the sun alone and shadowed. The frame draws the cascades, whatever shadows the sun otherwise. |
| `DebugView::SunShadow` | `view sun-shadow` | The share of the sun that reaches each surface, as grey, whatever shadows it. |
| `DebugView::AmbientAccess` | `view occlusion` | The share of ambient light ambient occlusion leaves each surface, as grey. |
| `DebugView::Normals` | `view normals` | The normal each surface is shaded with, its [normal map](#normal-maps) applied, in the world's axes as colour (n * 0.5 + 0.5), unlit. |
| `DebugView::Wrinkles` | `view wrinkles` | Where `mesh`'s wrinkles variant draws, each wrinkle map's weight at the pixel (its masks' regions times their weights) as red, green and blue, unlit, black for none, a blended surface's covering its alpha of what is behind it; other surfaces shaded ([wrinkle maps](characters.md#wrinkle-maps)). |
| `DebugView::Rays` | `view rays` | What a ray through each pixel [hits](#ray-tracing): its material's base colour, brighter the squarer it is seen, all of it fetched through the hit; dark blue for nothing. The shaded scene where the ray-tracing path is off. |
| `DebugView::Texels` | `view texels` | [Texels a pixel](#the-views-of-cost) of each surface's finest texture, by its largest level, loaded or not |
| `DebugView::TexelsAMetre` | `view texels-metre` | Texels along a metre of the surface, the same from anywhere |
| `DebugView::TexelsEver` | `view texels-ever` | How much larger each texture is than anything in the run has wanted |
| `DebugView::Triangles` | `view triangles` | [Pixels a triangle](#the-views-of-cost), at the level that is drawn |
| `DebugView::TrianglesAMetre` | `view triangles-metre` | Triangles on a square metre of the surface, of the finest level there is, the same from anywhere |
| `DebugView::Levels` | `view levels` | The [level of detail](#the-views-of-cost) each thing is drawn at, and white what has one alone |
| `DebugView::Overdraw` | `view overdraw` | [How many layers](#the-views-of-cost) are worked out at each pixel, and which kind of them is the most |
| `DebugView::ShadowCost` | `view shadow-cost` | [Why each thing is drawn again](#the-views-of-cost) into the sun's shadow maps, and how many lamps' rays each place takes |
| `DebugView::Albedo` | `view albedo` | [The colour of each material](#a-surfaces-own-values), with no light on it |
| `DebugView::Roughness` | `view roughness` | [How rough each material is](#a-surfaces-own-values) |
| `DebugView::Metal` | `view metal` | [Which materials are metal](#a-surfaces-own-values) |
| `DebugView::Checker` | `view checker` | [Squares in place of each texture](#a-surfaces-own-values), laid as it is laid |
| `DebugView::Motion` | `view motion` | How far each pixel moved over the last frame, by which [temporal anti-aliasing](rendering-effects.md#temporal-anti-aliasing) finds it there, right as red and down as green: a half is still, and an eighth is a pixel. |

| Overlay | Console | Shows |
| --- | --- | --- |
| Axes and lights' reach | `view lights`, F2 | Each mesh's axes, and how far each light reaches, in its colour |
| Physics shapes | `view bodies`, `bodies` | The bodies as Jolt has their shapes ([physics](physics.md#seeing-the-bodies)), to `distance` metres from the camera |
| Walkers' ground | `view navigation`, `navigation` | Where walkers may go, and their ways ([AI](ai.md#navigation-meshes)) |
| Rooms for sound | `view rooms`, `rooms on` | The [rooms'](audio.md#rooms) boxes and the doors' |
| Bounds of what was clicked | `view picked` | The ball each part of the picked thing is culled by (`IRenderer::DrawnBounds`) |
| Hold the culling still | `view held-culling` | A way of drawing: what is drawn [stays as it was chosen](#the-culling-held-still) from where the camera was, whose view is drawn to `distance` metres |

A game adds its own with `App::Shell::AddOverlay`, in `Game::Register`, and it is then in the panel, F3, the console and `--view`
as the engine's are:

```cpp
shell.AddOverlay({.name = "wells", .title = "Wells", .shows = "Where the water is.",
                  .key = {{{0.1f, 0.4f, 1.0f}, "Water"}}, .settings = {{"depth", "metres down", 10.0f, 1.0f, 50.0f}},
                  .missing = {}, .draw = [this](Render::DebugDraw &draw, std::span<const App::ViewSetting> settings)
                  { DrawWells(draw, settings[0].value); }});
```

#### The views of cost

The views of cost paint each thing by what it costs against what would do: blue for less than is wanted, green for right, red for
more. The key gives each colour's amount, and under it the name, the model, the texture and the amount of what was **at the pointer**
a moment ago, or in the middle of the picture while the pointer is not free: the GPU writes it into a buffer as it draws, which is
read when that frame's fence is next waited on, and nothing waits for it.

What is right, and how many times as much is all red (as many times fewer is all blue), are **marks**, a game's own to set:

```cpp
shell.SetCostMarks({.texelsAMetre = {.right = 256.0f, .span = 2.0f}});  // In Game::Register.
```

The console's `view mark texels-metre 256 2` sets one for the run. The engine's own are 1 texel a pixel with a span of 4, and 512
texels a metre with a span of 2; 16 pixels a triangle, 500 triangles a square metre and 4 layers deep, each with a span of 4.

- **Texels, from here** counts a texture's own texels whether or not its [finer levels](#streaming-textures) are loaded, along a
  pixel's side. Each thing far off is red by right: its levels are what is drawn, and this is about the file.
- **Texels, in the world** is the one to compare things by.
- **Texels, ever** goes by the finest level the draws of the run have [wanted](#streaming-textures) of each texture, kept by its path
  though it is let go and loaded again. Green was wanted whole, and each step to red is a halving of its width that nothing drawn
  would show. The list of them with the memory that would be saved is in the Views panel, and `costs unwanted [how many]` at the
  console. A want keeps a level more than is sampled, so what is named is waste; a texture whose program reads it in a way of its own
  (`streams` in [its descriptor](#streaming-textures)) counts as wanted whole.

- **Triangles, as drawn** is red at 4 pixels a triangle and under, where the card works out more pixels for the triangles' edges
  than are seen. What is red shows a level of detail that is drawn too far off, or a thing with no coarser one.
- **Layers at each place** counts what is worked out at a pixel: one for what is seen there, the sky or a solid thing, and one for
  each layer before the nearest solid thing, of three kinds. *Cut out*: a card of a masked material, or a far tree's picture, the
  holes counted with the leaves, as the card asks each of its pixels whether it is there. It is the most there may be: the device
  skips what is behind a leaf that it has drawn already. *See-through*: glass, water, what is blended and the soft fringe of hair,
  each face that is drawn a layer. *Particles*: each one's whole square, a volume's too. The kind with the most is told by a
  pattern: cut-outs plain, see-through striped, particles dotted; the pointer has the number of each. Solid things behind others are
  not counted, since the depth prepass leaves them no light to work out, nor are the ground's plants, which are solid.
- **Shadows, what they cost** has a colour for why a thing is drawn into the sun's maps: red, it moved since the last frame, or is
  one that is [posed](characters.md), or a tree in the wind; yellow, it stood and the sun moved; blue, neither. The engine keeps no map from one
  frame to the next, so blue is work that would be saved if it did. The pointer has into how many of the five maps, the close one
  with the four, which for a thing the GPU chose is not known. Where rays shade the sun nothing is drawn into the four, and they
  are drawn for this view alone, so that it is of use there too. Over that are dots in the colours of `shadow-rays`, for as many
  lamps as the lit program traces a ray to at the place.
- **Triangles, in the world** is a model's own: its finest level's triangles over that level's surface, by the scale it stands at, so
  a thing that is far more finely made than its neighbours is plain from anywhere. A part with a material of its own is measured by itself.

- **Levels of detail** has a colour a level, from red for the finest to blue for the fifth and any coarser, and white for what has one alone, whose
  every triangle is drawn from any distance. At the pointer it says which, and of how many. An [artist's levels](#the-cooked-model) count as
  they are numbered. What is drawn by [meshlets](#culling-meshlets) changes piece by piece, so its far side may be in another colour than its near one: a
  meshlet's level is how many times what it is of was simplified, and the whole has as many as the deepest. A tree's whole mesh goes on from its parts, which it is changed for.

Of a surface's textures the one that is finest over it is measured, base colour, normal map and the rest alike.

**How they are drawn.** The lit programs know nothing of them. While one is on, the pass `view-of-cost` clears the finished frame to
the dark grey of what is not measured and draws the scene's draws once more with `cost.frag`, at the depths that are there
(`RendererCosts.cpp`); the vertex and mesh stages are the lit ones built with `COSTS`, which hand on which thing it is, and how much of
the picture a triangle covers, or a meshlet's level, is its `gl_PrimitiveID`, from the mesh stage or a geometry stage (`cost.geom`), which is no lit program's.
What has been through that stage is drawn a hair nearer than it is, since a device may not give it the same depth to the last bit. With none on
the pass is not in the frame's plan, no word is written and no program of theirs is made. Temporal anti-aliasing's jitter, bloom,
the lens, the grade and the tonemap are off under one, so a colour is the key's.

The view of layers counts into a buffer of two words a pixel (`overdraw.frag`), by the vertices of each program that draws such a
thing, built under its name with `_overdraw`: first the solid things, whose nearest depth is kept, then what is before that, and
then a full-screen pass shows the count. **What a lit program makes of a surface** is shown by that program itself, built again with
`SHOWS_VIEW` under its name with `_view` (`surface_view.glsl`): in place of its light it gives what a view asks for, so a view has
no second way of working it out. Those are made once a view that needs them is first on. `mesh`, `mesh_triplanar` and `ground`
have one.

**What they cover:** all that is drawn with a mesh's own draws: models whole, instanced, skinned, morphed or of cloth, terrain and its
patches, trees near enough to be models, glass, and what the GPU chooses to draw. The key says what they do not, which is dark:
the sky, water, plants, smoke and fire, and trees far enough off to be [pictures](#pictures-of-trees). Nor are these measured:
another view than the first (a split screen's second half, a camera shown on a screen), and how much was ever wanted of a texture
inside a model's own file, which is not streamed and has no path to be named by. At the pointer, a thing the GPU chose is named by
its model. A device must have geometry stages and let a fragment write to a buffer (`geometryShader`, `fragmentStoresAndAtomics`); on one that
does not they are greyed.

#### A surface's own values

These show what a material comes to at each place with no light on it, by the lit programs' own `_view` builds
([how they are drawn](#the-views-of-cost)), so it is what is lit: after its maps, its tint, its
layers, decals and the blending of the ground's materials. There is no wetness yet; what darkens a surface before its light is worked out
will be in them with no work of its own.

- **The pixel is the number.** `view albedo` has the colour as a picture's file has it, and `view roughness` and `view metal` a grey of
  255 times it. At the pointer are all three, whichever is on.
- **What no real surface has** is striped, and said at the pointer: in `albedo` a colour all of which is under 0.02, blacker than coal,
  or over 0.9, whiter than snow (linear, 39 and 243 of 255), and in `metal` a metal from 0.2 to 0.8 that is the same from one pixel to the next, so
  that no edge or dirt is why. A metal and clear glass may be as white as they like. They are `CostMarks::surfaces`, a game's to set.
  Nothing is refused. Why each of the test content's that is marked is so stands in `SurfaceViewTests.cpp`, which fails at one without a reason; the samples' say so in their own files.
- **`view checker`** lays squares of 128 texels in place of a surface's textures, at the coordinates and the size its program reads each
  at: 25 cm across at 512 texels a metre. Stretched, they are oblong; turned, the arrow in each light one, which points to the top of the
  texture, leans; and beside a neighbour of other texels a metre they are larger or smaller. At the pointer is how wide they are. The colour's texture is
  shown, or if it has none that of the surface's other maps. Far off, where they would be smaller than a few pixels, they run into one colour, and ground so far that it has only its far image is grey.

Not shown, which the key says: in the checker decals, and in all of them windows, water, grass and the ground's other plants, smoke, the sky, trees far enough off to be pictures, and what
only glows. What is blended shows where it covers half or more, whole. `source/test/content/scene/surfaces.yaml` has a texture that is right, stretched, turned and
twice as fine, and balls out of range on purpose.

#### The culling held still

`view held-culling`, or its box in the Views panel, keeps what the window's view draws as it is chosen from where the camera is at that
moment (`IRenderer::HoldCulling`), and the camera flies on. From anywhere else it is then plain what was left out, and what was drawn
though nothing of it showed. Orange lines are the view it was chosen for.

- **What is held:** all that chooses what the view draws. By what is in view, by size on the screen, by a planet's horizon, by level of detail, by which way a [meshlet](#culling-meshlets) faces and by what hides
  what ([the depth pyramid](#occlusion-culling) of the frame it began in), for the CPU's draws and emitters, the [still things](#still-things), the
  [meshlets](#culling-meshlets) and the [plants](#plants). The choice is made afresh each frame as from there, so what moves into that view is drawn, and
  what stood behind a wall then is left out though the wall has gone.
- **What is not:** the sun's shadow maps, lamps, decals, haze, reflections and all else that rays meet go by where the camera is now, so a
  thing that is left out may still throw a shadow or be seen in a mirror. So does what is loaded: textures and terrain. Of other views, a split
  screen's second half and a camera shown on a screen are not held.
- **When it begins and ends.** The programs it needs are made the first time, a moment in which the screen says so and nothing is held yet. Let go, the next
  frame is chosen from the camera again, and the picture is as it was to the bit. Another scene, or a window of another size, has it held anew from where
  the camera then is.

**How it is drawn.** Everything is in [render space](#concepts), the camera at its origin, and each test takes that origin to be where the view is from. While
it is held, each is given the place less where it is held from (`LodSelection::from`), with planes and a pyramid about that. On the GPU the programs that choose,
`meshlet.task`, `still_things.comp` and `plant_place.comp`, are each built a second time with `HELD`, and `PipelineCache::HoldCulling` puts those in
the place of the others between frames. The others are the same as without it to the byte, and no lit program knows of it. Under it the
[meshlet check](#drawing-meshlets) rests, and no finer pages are asked for ahead.

#### The worst first

A picture says where; the panel **What costs most**, which F1 opens with the rest, and `costs` at the console say what to mend first.
Both list what is in the scene, a line for all there is of one model and one material: one by its name, several by how many.
`IRenderer::MeasureScene` works it out from the registry when it is asked, which the panel does twice a second while it is open or a
line is lit, so nothing is counted otherwise.

| Column | Of the line |
| --- | --- |
| Textures | The whole of its textures' files on the device, each once, loaded or not and whoever else has them too |
| Triangles | The finest level's, times how many there are, whatever level is drawn |
| Draws | The last frame's in the first view. What the GPU chooses, as a wood's trees, is the scene's and no draw of the list's |
| For rays | Its [acceleration structures](#ray-tracing), without the micromaps they share; none where nothing is traced |

- **The order** begins with the largest share a thing has of any one of the scene's totals, so the worst for textures and the worst for
  triangles are both at the top; a heading, or the kind named at the console, orders by that alone.
- **The totals** stand over it against what the game says a scene may come to, a bar each, red when it is over. The marks are
  `CostMarks::scene`, set as the views' are, or for the run by `costs mark <kind> <amount>`. The engine's own are 2048 MiB of textures, 1,000 million
  triangles, 2000 draws and 512 MiB for rays. A texture several things have is in the total once.
- **A line clicked lights the thing up,** all there are of it that are in sight, with an [outline](rendering-effects.md#outlines), until it is clicked again or
  something else is; `costs light <line>` is the same. At most 200 are lit. While [still things](#still-things) are lit, the CPU chooses them in the
  GPU's place, and all of one holder's are lit, whatever their model. Among leaves, temporal anti-aliasing lets the line fade for a moment after it is off.

Not in the list: what is hidden or not yet loaded, plants, water, smoke and fire, the sky and decals.

`source/test/content/scene/layers.yaml` has ten panes, a bush of six cards and a fire of twelve flames, which the view of layers has as
11, 7 and 13 deep, and a leaf that sways beside a crate that stands, for the view of shadows.

`source/test/content/scene/costs.yaml` has two planted faults to see them by, a crate of four times its neighbours' texels and a ball of
ten times its neighbours' triangles, made by `scripts/make-cost-fixtures.py`.

`Render::DebugDraw` collects lines (axes, boxes, spheres, circles) any system adds during the
frame, in double precision, their colours in the [display's whites](#light-units). The renderer makes them camera-relative and draws them into the HDR
target, depth-tested or over everything. The dev tools draw the physics bodies' shapes through it
([physics](physics.md#seeing-the-bodies)).

## Using it

### Making the renderer

The shell makes one renderer at start-up, from its arguments
(`source/engine/app/src/Application.cpp`):

```cpp
Render::RendererOptions options;
options.clusterCheck = m_arguments.smokeTest;
options.ambientOcclusion = m_arguments.ambientOcclusion;
options.bloom = m_arguments.bloom;
options.gpu = m_arguments.gpu;
options.drawEveryFrame = m_arguments.frameStep > 0.0;
options.offscreen = m_arguments.offscreen;
m_pRenderer = Render::CreateRenderer(m_assets, *m_pResources, std::move(options));
m_pRenderer->Init();
```

Each frame it calls `m_pRenderer->WaitForFrame()` before it reads the input
([above](#the-wait-before-the-input)), and after presentation has updated the scene
`m_pRenderer->Render(*m_pScene, m_debugDraw, overlay, screens, presentationTime)`. A game on the shell
never calls the renderer; it puts components in the scene ([the app shell and tools](app-shell.md)).

### Lights

A point light from the ground sample (`source/samples/ground/assets/scene/main.yaml`); `range` is
required:

```yaml
  - id: lamp
    transform:
      translation: [0, 30, 10]
    light:
      type: point
      color: [1, 0.95, 0.85]
      lumens: 50265000
      range: 200
      active: true
```

A spot, from `source/test/content/scene/vesper.yaml`, shines along its entity's -Z with half-angles
in radians:

```yaml
    light:
      type: spot
      color: [0.92, 0.95, 1]
      lumens: 1497400
      range: 62.09198
      innerConeAngle: 0.35
      outerConeAngle: 0.62
      active: true
```

A light with `castsShadows: true` (false by default) casts shadows [where the frame traces
rays](#local-shadows-by-rays), and shines through everything where it does not. What is within
0.25 m of its position does not shadow it; a larger housing does, so its light stands outside it. Its `size`, the lamp's
breadth in metres (0 by default), widens the edges of those shadows [where the player asks for soft
ones](#soft-shadows-by-a-lamp). A tube, a panel, a ball, a maker's profile and a picture thrown by a spot are in [light
shapes](#light-shapes).

#### Lights that flicker

A light's `animation` moves its lumens by a wave, or by a `flicker` in its place (`Math::Flicker`):

```yaml
      animation: {flicker: {kind: fault, seed: 7}}
```

| Kind | What it does |
| --- | --- |
| `tube` | Dark until `start`, then strikes, sputters and goes out `strikes` times (0 to 100), the flashes longer each time, and holds |
| `flame` | Sways and shivers, never out |
| `fault` | A bad contact: good for seconds, then drops out up to five times in a row |

It is a function of the `seed` and the presentation time, so it is the same in every run, at any frame rate and in a recording's every
stretch. A [sequence](animation.md#lights) flickers a light the same way, and keys its brightness and its colour. What a light gives at
a moment is `Scene::LightOutputAt`. [Its sound and its sparks](audio.md#a-lights-sound) come of the same function.

**The lamp's glass** goes with its light by one line on the mesh, `glowsWith: bulb`: its glow is scaled by the light's share, and by its colour
against the one the scene gives it.

**On and off at once.** A light is at full in the first frame it shines and leaves nothing in the first it does not. Where one in view changes by more than
a fifth of itself in a frame (`kLightJump`), temporal anti-aliasing keeps no light on thin things, which it otherwise holds to unclipped, and a lamp a sequence has is
in the ray structures while it is dark. Three things take longer: a glossy reflection's history gives up what is left in a few frames (on the hall's
floor it is one or two levels of 255 in the first), a soft shadow starts again from a hard one, and an [adapting exposure](#exposure) moves at its own pace, as an eye does; a shot that must not
move holds its own.

#### Flashing held down

With `render.reduceFlashing` ([settings](app-shell.md#display-settings); `IRenderer::SetReduceFlashing`) nothing the engine moves flashes more than three times a second, the most
that [WCAG 2.2](https://www.w3.org/TR/WCAG22/#three-flashes-or-below-threshold) holds safe: the lights by a wave, a flicker or a sequence, what glows by a material's wave,
and a sequence's fade. Each is eased between what it is at moments a sixth of a second apart (`Math::Calmed`). The moments are one clock's, so many lamps
together flash no more often than one. What factors make together is eased once, a lamp's level, colour and animation, or a glow's
colour, nits and strength, since factors eased apart and multiplied flash twice as often. Where the two are apart, they still are
multiplied: a lamp's glass whose material also moves by a wave, a haze whose density moves under such a lamp, and the whole picture
under a sequence's fade. Zaps and sparks come when they did. What a game changes itself, a cut between two shots, a film and a particle's own light are
as they were.

### Sun and sky

The sun shines from its entity's position (`source/test/content/scene/effects.yaml`), and the sky
both shows and lights the scene (`source/test/content/scene/main.yaml`):

```yaml
  - id: sun
    transform:
      translation: [-6.0e10, 9.0e10, 8.0e10]
    sun:
      color: [1, 0.95, 0.88]
      lux: 3400
  - id: sky
    sky:
      seed: 3
      stars: 4000
      starLux: 0.04
      band:
        normal: [0.2, 0.95, 0.25]
        width: 0.35
        color: [300, 270, 240]
      nebula:
        color: [120, 80, 160]
        scale: 1.5
```

A morning's mist, thickest where its entity is and thinner by e every 6 m up ([haze](#haze)):

```yaml
  - id: mist
    haze:
      color: [420, 450, 490]
      density: 0.02
      height: 6
```

Fog where it is put, mist that lies to a corridor's walls and floor and the start of a leak that comes for half of every six seconds ([fog placed by hand](#fog-placed-by-hand); a whole example is the
test content's `scene/fog.yaml`):

```yaml
  - id: floor-mist
    transform: {translation: [0, 0.2, -2], scale: [1.5, 0.2, 6]}
    fog: {density: 0.6, edge: [0, 1, 0], edgeOpposite: [0, 0, 0], noise: 0.8, drift: [0.05, 0, 0.12]}
  - id: leak
    transform: {translation: [1.17, 1.1, -2.6], scale: [0.23, 0.034, 0.034]}
    fog:
      shape: ball
      density: 110
      noise: 0.25
      noiseSize: 0.14
      drift: [-6, 0, 0]
      animation: {wave: Square, period: 6}
```

An exposure that starts for a lit room and adapts between a dark passage and a sunlit window; `value` alone is a fixed one
([exposure](#exposure)):

```yaml
  - id: exposure
    exposure:
      value: 9
      least: 5
      most: 13
```

### A material

A program's descriptor, `assets/shaders/unlit.program.yaml`:

```yaml
version: 1
parameters:
  # rgb: colour, a: luminance in nits.
  - name: color
    default: [1, 1, 1, 1000]
textures:
  - name: color
    fallback: White
```

A material over `mesh_triplanar` with two textures and an animated emissive glow
(`source/test/content/materials/trims/hull.material.yaml`):

```yaml
version: 1
program: mesh_triplanar
parameters:
  - name: metallicRoughness
    value: [0.45, 0.42, 0, 0]
  - name: triplanar
    value: [0.0625, 6, 0, 0]
textures:
  - slot: baseColor
    path: textures/trims/panels/panels-color.ktx2
  - slot: emissive
    path: textures/trims/panels/panels-emissive.ktx2
animated:
  - name: emissive
    wave: Sine
    period: 7
    from: [1, 0.92, 0.82, 1200]
    to: [1, 1, 1, 2400]
```

A slot reads a texture coordinate set by its role (`uv`, [texture coordinate
sets](#texture-coordinate-sets)), as `source/test/content/materials/trims/panel-trim.material.yaml` does:

```yaml
textures:
  - slot: baseColor
    path: textures/debug/floor-grid/floor-grid-color.ktx2
    uv: trim
```

A mesh names a material by path, as the deck in `source/test/content/scene/main.yaml` does with
`material: materials/trims/deck.material.yaml`.

### A body with air and rings

From `source/test/content/scene/vesper.yaml`, trimmed: a field left out takes its default. The
surface's radius is the transform's smallest scale; the rings' radii are in metres:

```yaml
  - id: corva
    transform:
      scale: [7e+07, 7e+07, 7e+07]
    body:
      body: Corva
    atmosphere:
      height: 4e+05
      rayleighHeight: 27000
      mie: 2e-06
      mieExtinction: 2.2e-06
      mieHeight: 6000
    rings:
      innerRadius: 86800000
      outerRadius: 1.33e+08
      opacity: 0.85
      seed: 5
    mesh:
      shape: sphere
      material: materials/planets/gas-giant-a.material.yaml
```

### Testing without a device

Most of the frame's logic is tested with no GPU, since culling, batching, the cluster grid and the
shadow fit are plain C++. From `source/engine/render/tests/CullingTests.cpp`:

```cpp
CameraView camera;
camera.verticalFov = glm::radians(50.0f);
const LodSelection selection = MakeLodSelection(camera, 480.0, 1.0);
// A painted stroke a metre wide and 180 m long, from a kilometre and a half at 480 lines:
// under a pixel across however long it is. From 300 m, it is seen.
CHECK_FALSE(seen({0.5, 0.02, 90.0}, 1500.0));
CHECK(seen({0.5, 0.02, 90.0}, 300.0));
```

Run the suite, in its [parts](build-and-gates.md#unit-tests), with
`ctest --test-dir build/clang-debug -R '^render' --output-on-failure`.

### Seeing a frame

`scripts/capture.sh` writes a frame on lavapipe under Xvfb, the same every run; a console line given
with `--run` picks a debug view:

```bash
scripts/capture.sh build/clusters.png \
    --scene source/test/content/scene/orbit.yaml --run "view clusters"
```

The [reference frames](build-and-gates.md#reference-frames) hold the renderer's output to
committed images.

## Limits and open work

- Not yet placed, all in [J27](kanban/01-to-do/rendering/p4-ft-j27-rendering-not-yet-placed.md): bodies' shadows past the shadow
  distance (400 m by the cascades, 2 km by rays); a program's descriptor read again as it changes (its SPIR-V is,
  [programs reloaded](#programs-reloaded)); cube maps and texture arrays from files; the capture's planets and a gas giant's bands.
- A spot or point light has no shadow where no ray is traced ([J27](kanban/01-to-do/rendering/p4-ft-j27-rendering-not-yet-placed.md)); by rays, a pixel's lights past the four nearest that cast shine through, so a
  shadow can end along a line where its light stops being one of them. A lamp that casts over the whole view costs 0.15 ms at 1440p on an RTX 5060 Ti (2026-12-28), and four of them at one pixel are not measured
  ([J45](kanban/03-done/geometry-and-ray-tracing/p6-ft-j45-ray-traced-local-shadows.md)).
- The sun's and the local lights' shadows are the only effects that trace rays; the rest are planned in [dense geometry and ray
  tracing](dense-geometry-and-ray-tracing.md). The frame a model is first traced in waits for its
  structure's build.
- [Probes](#rooms-lit-by-probes) stay where the grid puts them: one that is a hair's breadth from a surface can leave a faint edge in the light there. Moving such a one, as the second paper does, waits for a
  room that needs it. At most 32 volumes and 16,384 probes are read; what is over is left out with a warning.
- A reflection's hit walks every light within 2 km of the camera, which a scene of many hundreds would want a grid
  over the world for ([J128](kanban/03-done/geometry-and-ray-tracing/p6-ft-j128-lamps-in-what-is-reflected.md)).
- Occlusion culling tests each meshlet by itself, in both phases of the prepass and in the opaque pass:
  an instance wholly hidden still has its task workgroups run, and shadow casters are not tested.
- The cluster range, shadow distance and level-of-detail threshold are constants of the backend;
  `IRenderer` has no setter for them.
- The [metering](#exposure) does not see the particles that are light alone, which are laid over the frame after its history is made, and its shares and
  speeds are the same for every scene.
- Transparency and the post chain have their own open work ([J27](kanban/01-to-do/rendering/p4-ft-j27-rendering-not-yet-placed.md),
  [J25](kanban/01-to-do/rendering/p4-ft-j25-the-post-chains-leftovers.md)).

## Decisions

The settled choices are in [decisions](decisions.md#rendering); screen-space reflections are under
[transparency, particles and
post-processing](decisions.md#transparency-particles-and-post-processing). How the renderer was
built and measured is in [history](history.md).

## Source

- `source/engine/render/include/jettison/render`: the public, device-free side.
  - `IRenderer.h`: `IRenderer`, `RendererOptions`, `DebugView`, `CreateRenderer`.
  - `DisplayState.h`, `PathSettings.h`: how frames are presented, and the paths asked for and had.
  - `PassList.h`: the declared pass list and its barrier plan.
  - `Camera.h`, `SceneView.h`: `CameraView`, the projection, render space, `ScreenRay`.
  - `Culling.h`, `DrawBatches.h`: culling, levels of detail, batching, back-to-front order.
  - `Clusters.h`, `Shadows.h`, `Atmosphere.h`, `Haze.h`, `DepthPyramid.h`, `Exposure.h`: the shaders' own GLSL compiled as C++.
  - `RayTracing.h`: what gives way of the acceleration structures, and the ray check's totals.
  - `Material.h`, `Texture.h`, `Procedural.h`, `Mesh.h`: materials, texture decoding, shapes.
  - `FrameData.h`, `FrameStats.h`, `DebugDraw.h`, `Screenshot.h`, `Screen.h`.
- `source/engine/render/src/vulkan`: the private backend: `Renderer`, `DeviceContext`,
  `DeviceChoice`, `Swapchain`, `Window`, `PipelineCache`, `PipelineCacheFile`, `PlantRenderer`, `StillRenderer`, `ProgramFiles`, `MaterialCache`,
  `ModelCache`, `ScreenRenderer`, `Environment`, `GpuProfiler`, `PassBarriers`, `RayScene`,
  `AccelerationStructures`.
- `assets/shaders`: the programs and their descriptors; `assets/shaders/include` the shared GLSL
  (`lighting.glsl`, `light_reach.glsl`, `exposure.glsl`, `brdf.glsl`, `clusters.glsl`, `shadows.glsl`, `sky.glsl`, `tonemap.glsl`).
- `source/engine/render/tests`: the `render` suite, device-free but for the tests that run on a device
  (`DeviceFixture.h`: no window or surface, [lavapipe and no card](build-and-gates.md#tests-use-the-defaults), skipped where it cannot be
  made, and failed instead where the runner sets `JETTISON_REQUIRE_DEVICE`, as the gate's lavapipe run does): the deform pass against a CPU calculation, and a model set whose upload fails freeing what it made.
- `source/test/content/scene`: the test scenes the reference frames draw.
