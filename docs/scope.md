# Scope

What the engine builds, what it leaves out, and why, area by area: each row a verdict with one line
of reason. How a capability works is in the feature document linked at the head of each area.

## The test

A capability belongs in the engine when its contract is useful without any particular
[game](glossary.md#game); the game's policy (its rules, prices, content and screens) stays with the
game. So a different genre can use the simulation, physics, scenes and AI without inventing a
galaxy. The boundary itself is in [architecture](architecture.md#responsibility-boundary).

The aim is a fully fledged, highly capable and performant engine, for more games than one (the user's,
2026-12-27; the first verdicts were made for a single space game). Manifest, the first production
[consumer](glossary.md#consumer), still drives what is built next
([game integration](game-integration.md)), so a capability no game needs yet is built later, not ruled
out.

The engine builds what makes things happen, and no more (the user's, 2026-12-27). A game decides which capabilities to
use and pay for, so one it leaves off costs it next to nothing. How people make levels, sound events and the like is
for the game or its editor, and much of it may be better done by an AI agent that knows the engine. So what the
engine reads is text, plainly described and strictly checked, and code that need not be written is not.

Each job has one way in, light and open to extension: a game adds its own kinds by the calls the engine's own use, and may
always go past the data to the code beneath. Data is a convenience over the calls and never the only route, and nothing
dictates how a thing must be authored (the user's, 2026-12-27; [J157](kanban/03-done/audio-and-animation/p2-ft-j157-tags-and-cues-anything-answers.md)
is the first card made by it).

The rows below that are Out only because no game needed them are being judged again
([J141](kanban/01-to-do/process/p3-dl-j141-what-scope-leaves-out-revisited.md)).

## Verdicts

| Verdict | Meaning | Example |
| --- | --- | --- |
| In | Built. Open work on it is a backlog item, linked | Animation, with a camera's blend round an obstacle's shape still open ([J27](kanban/01-to-do/rendering/p4-ft-j27-rendering-not-yet-placed.md)) |
| Open | Accepted but not built yet: a backlog item, linked | A prebuilt SDK ([J18](kanban/01-to-do/runtime-and-platform/p3-ft-j18-a-prebuilt-sdk.md)) |
| Reframed | The need is real, but the usual solution is the wrong one here; the row says what serves it instead | Space's pathfinding: A* over graphs, not over navigation meshes |
| Deferred | Possibly needed, but built only on measured evidence or when a consumer asks | Containers other than the standard ones, until a profile names one |
| Out | Not built | VR |
| Manifest | A game's, not the engine's: Manifest builds it on the engine's neutral parts | Orbital mechanics, on the engine's [rails](glossary.md#rails) |

## Simulation

How: [simulation](simulation.md).

| Item | Verdict | Why |
| --- | --- | --- |
| Deterministic world, fixed step | In | The same seed and commands give the same state, so saves, replays and networking agree ([coding standards](coding-standards.md#simulation-code)) |
| Scheduler | In | Six phases a frame, systems ordered by name, with declared reads and writes |
| Entity component system, queries | In | EnTT 4; queries are EnTT views and groups, with no engine wrapper |
| Commands and events | In | [Commands](glossary.md#command) carry their sender into the step; [events](glossary.md#event) flow one way, in one ordered queue, to presentation |
| Snapshots for presentation | In | Presentation reads copies of simulation state, never the world itself |
| Definition registry | In | Typed, reflected [definitions](glossary.md#definition) loaded from data, which mods change in layers |
| Finite state machines | Deferred | A game keeps its own; the unused `Ecs::StateMachine` was deleted on 2026-11-26, to be written again when one is shared |
| Time | In | A wall clock for presentation; a simulation clock counted in fixed steps |
| Quiet steps and fast-forward | In | A world with nothing due skips steps it can prove do nothing |
| Time of day, seasons | Reframed | Bodies turn and move on rails driven by simulation time; seasons are a game's |
| Host and session | In | A [session](glossary.md#session) runs a game's start-up phases over its [packages](glossary.md#package), and fails naming the phase and the source |
| Prediction by rewind and replay | In | Manifest's [L81](../../manifest/docs/kanban/03-done/graphical-client/p0-ft-l81-piloting-a-ship-by-hand.md) asks for it (2026-12-10): a client steps its world ahead of the server's on its own commands and goes back to the server's state as it arrives ([prediction](simulation.md#prediction)) |

## Scenes, cameras and spatial queries

How: [scenes](scene.md).

| Item | Verdict | Why |
| --- | --- | --- |
| Scene management | In | One scene loaded at a time, replaced by the game; the simulation persists across scenes |
| Groups placed as one | In | [A thing of several entities](scene.md#groups), authored once and placed many times |
| Scene layers | In | Environment, traffic and effects layers, shown and hidden as a whole |
| Proxies of simulation entities | In | A scene shows the simulation's entities through [proxies](glossary.md#proxy) the game makes |
| Spatial queries | In | An octree per [frame](glossary.md#frame-coordinates) for in-range and in-volume queries, apart from Jolt's broadphase |
| Frustum culling | In | Draws and lights outside the view are skipped |
| Horizon culling | In | A large sphere hides what is behind it, and the test is cheap |
| Occlusion culling | In | [Two passes against a depth pyramid](rendering.md#occlusion-culling), for station interiors and dense fields of instances |
| Orbit, chase and cockpit cameras | In | Camera rigs that follow their target exactly, in double precision |
| Map camera | In | A logarithmic zoom over a reference plane, from close by to a whole system; the map screen is the game's |
| Cinematic camera | In | A [sequence](animation.md) takes the camera from the rigs and hands it back |

## Coordinates, large worlds and mathematics

How: [coordinate frames and units](coordinates.md).

| Item | Verdict | Why |
| --- | --- | --- |
| Double-precision positions in frames | In | Metres in a [frame](glossary.md#frame-coordinates), in double precision: dangerous to retrofit |
| Camera-relative rendering, reversed-Z | In | Float precision is spent near the camera, and an infinite far plane holds a cockpit and a planet in one frame |
| Vectors, matrices, quaternions | In | GLM, configured on its target, with `dvec3` and `dmat4` for simulation positions |
| Bounds and intersection | In | AABBs, OBBs, spheres, rays and frustums in double, with the tests their callers use: culling, the dock's berths, the octree's queries |
| Splines and easing | In | Camera rails and transitions |
| Random numbers | In | The engine's seeded PCG32 and its own distributions, because the standard ones differ between libraries |
| Tangents | In | MikkTSpace, which glTF specifies, when a model omits them |
| Orbital mechanics | Manifest | Kepler orbits and transfer timing are Manifest's, on the engine's rails |

## Physics

How: [physics](physics.md).

| Item | Verdict | Why |
| --- | --- | --- |
| Rigid and static bodies | In | Jolt, in double precision and deterministic across builds |
| Box, sphere, capsule, cylinder, convex hull, mesh | In | Shapes are definitions that bodies name, so a save holds no geometry; a compound places several, each by an offset and a turn |
| Joints between bodies | In | Fixed, hinge, slider and distance joints, with limits, springs, motors and breaking; swing-twist comes with ragdolls |
| Wheeled vehicles | In | A vehicle by data, on rays and springs that keep no state, in parts a game takes singly ([physics](physics.md#vehicles-on-wheels)). Jolt's own, with gears and tracks, waits for a game about driving |
| Contacts | In | Began and ended events, in entity order, for the simulation to read |
| Sensors | In | Bodies that report overlaps and push nothing: zones, doors, gates |
| Flight model | In | Thrust as accelerations, with an assist that holds a demanded velocity |
| Rails and moving frames | In | The game's `FrameModel` moves a frame's bodies and gives its gravity |
| Ray queries and picking | In | Jolt ray casts; picks against the snapshots, paused or not, and under the cursor each frame |
| Character controller | In | Walking, steps, slopes and moving decks over Jolt's `CharacterVirtual`, in the simulation ([physics](physics.md#characters), [J56](kanban/03-done/characters/p2-ft-j56-the-character-controller.md)) |
| Ragdoll | Out | No consumer asks for characters that fall limp |
| Water, wind | Out | No consumer has them as forces; a game can apply its own. [Plants sway](rendering.md#plants) in a breeze that is drawn only, and [fields](rendering-effects.md#fields) push particles alone |
| Physical particles | Out | Particles are a render effect |

## Transit

How: [transit](transit.md).

| Item | Verdict | Why |
| --- | --- | --- |
| [Passages](glossary.md#passage) | In | An entity leaves physics and is carried along a way the game gives: a lift, a train, a fast crossing |
| [Portals](glossary.md#portal) | In | An entity leaves its frame for a time and comes out at a named exit: a door, a teleporter |
| [Slots](glossary.md#slot) | In | One holder at a time and a first-come queue: a bay, a lane, a gated portal |
| [Motion profiles](glossary.md#motion-profile) | In | Acceleration-limited travel times, so a game can price a journey |
| [Links](glossary.md#link) | In | Two places joined while the world runs, saved with it, and the quickest route over them: a ferry route, a bridge |
| Jump lanes, cruise, stargates | Manifest | Manifest's space travel, built on passages, portals and slots |

## Docks

How: [docks](docks.md).

| Item | Verdict | Why |
| --- | --- | --- |
| [Platforms](glossary.md#platform), [berths](glossary.md#berth) and [berth classes](glossary.md#berth-class) | In | Who holds a berth is authoritative state, given by commands in queue order; the layout is data |
| Docking and undocking | In | A vehicle is reserved a berth, flies to it and is held there |
| The way in to a berth | In | A corridor down the berth's normal, flown without stopping; covered berths flown to among the decks |
| Berth prices, landing rights | Manifest | A game's rules |

## AI

How: [AI](ai.md).

| Item | Verdict | Why |
| --- | --- | --- |
| Behaviour trees | In | Sequences such as undock, fly, dock, trade, as data, saved where each entity is, with reactive and parallel nodes, subtrees, a blackboard and trees ticked less often |
| Utility AI | In | Choices that are scoring problems (which trade, which route), as data |
| Pathfinding in space | Reframed | A* over graphs, and courses round spheres; not over navigation meshes or grids |
| Steering | In | Seek, arrive, avoidance and separation, so automated vehicles keep clear; courses round spheres and among a structure's boxes |
| [Helm](glossary.md#helm) | In | A player takes an entity's controls and its behaviour stands down |
| Navigation meshes | In | For whoever goes on foot: baked by the cook with Recast, cut round doors as the world runs, and walked with others ([AI](ai.md#navigation-meshes)) |
| Trader policies, faction strategy | Manifest | A game's rules |

## Persistence

How: [persistence](persistence.md).

| Item | Verdict | Why |
| --- | --- | --- |
| Reflection | In | EnTT's meta, with attributes that drive saves, definitions, the console and scripts |
| Authored content | In | YAML archives, written by reflection |
| [Saves](glossary.md#save) | In | A versioned binary format with its own [migrations](glossary.md#migration), written durably |
| Settings and key bindings | In | Layered configuration in the user's settings file, apart from saves |
| A save and a changed level | In | Things named by the content that made them, so a load takes the level's still parts and keeps the rest ([J160](kanban/03-done/simulation/p1-ft-j160-authored-things-known-by-name.md)) |
| What a save holds beyond the world | Manifest | The game's state, in a format of the game's, which the save carries unread |

## Files, packs and mods

How: [files, packs and mods](files-and-mods.md).

| Item | Verdict | Why |
| --- | --- | --- |
| Virtual file system | In | Ordered mounts (the engine's assets, the game's content, mods, the user's directory), each a directory or a pack |
| [Packs](glossary.md#pack) | In | One file per package for shipping, each file its own zstd frame, so one is read alone |
| [Mods](glossary.md#mod) | In | Mounts over the base that replace files by path and [patch](glossary.md#patch) definitions, scenes and stylesheets; a pack is hot-reloaded in development |
| Resource manager | In | Typed handles, loads on the I/O worker, reference counts, hot reload in development builds |
| Streaming | Reframed | Assets load when a scene is entered, behind a transition; an open world's is [designed](streaming-a-world.md) and waits for a game that needs it ([J13](kanban/03-done/rendering/p2-ft-j13-a-scenes-models-asked-for-as-it-loads.md)) |
| Geometry streaming | In | A model's meshlet pages read as the view needs them, within a scene, under one geometry budget ([J43](kanban/00-epics/geometry-and-ray-tracing/p6-ep-j43-geometry-streaming.md)) |
| Zip archives | Reframed | Packs instead: a mod is a directory or a pack |
| Signed packs | In | A pack signed as a whole and checked as it mounts, a mod's key pinned in the player's list ([signed packs](files-and-mods.md#signed-packs)) |
| Storefront integration | Out | A game may integrate a storefront's SDK; the mounts stay storefront-agnostic so it can |

## Scripts

How: [scripts](scripts.md).

| Item | Verdict | Why |
| --- | --- | --- |
| Wasm scripts | In | Sandboxed mod behaviour on WAMR's interpreter, in C or Rust, against bindings generated from reflection: handlers that read the snapshot, and inputs; reloaded as they change. Tree tasks a script answered were removed, unused, on 2026-12-10 |
| Visual scripting | Out | Whoever extends a game writes Rust or C (the user's, 2026-12-27) |
| Native C++ plugins | Reframed | Game logic is native C++ in the game's repository; mods get none, being unsandboxed and ABI-fragile |
| What a script may do | Manifest | The game grants each script its commands and events |

## Networking

How: [networking](networking.md).

| Item | Verdict | Why |
| --- | --- | --- |
| Transport, connections, sessions | In | ENet over UDP, so the same stack serves an idle game and real-time combat |
| Authentication handshake | In | Bearer tokens on libsodium; the server keeps digests only |
| Snapshot replication | In | The server encodes each session's view through a visibility hook the game supplies |
| Records by priority | In | Things sent one by one within a budget, by rates the game gives, beside the whole view |
| Encryption | In | Every message sealed to keys made with the server's pinned key, on libsodium; TLS does not run over UDP |
| A script's sender under networked play | In | The game names a handler's sender per event, and every controller in its command is stamped ([scripts](scripts.md#who-a-scripts-commands-are-from)) |
| Local server | Reframed | The in-process split of simulation and presentation, with commands through a queue, serves |
| Dedicated server, protocol, accounts, authorisation | Manifest | A game's |

## Rendering

How: [rendering](rendering.md), and
[transparency, particles and post-processing](rendering-effects.md).

| Item | Verdict | Why |
| --- | --- | --- |
| Clustered forward on Vulkan | In | Material variety and lit transparency without a G-buffer, on dynamic rendering and a declared pass list |
| Deferred shading | Out | Clustered forward serves the same lights without a G-buffer |
| Physically based materials | In | glTF metallic-roughness, lit by image-based lighting from the sky's capture; the principled BSDF's further lobes (coat, sheen, specular, anisotropy, transmission, and subsurface as skin) as Blender exports them to glTF ([J74](kanban/00-epics/rendering/p6-ep-j74-the-principled-bsdf.md)) |
| Materials as data | In | Parameters and texture sets in YAML, some animated over time (pulses, blinks) |
| Point and spot lights | In | Finite ranges assigned to clusters, so a scene can carry hundreds; the shadows of those that ask for them by [rays](rendering.md#local-shadows-by-rays) alone, where the device can |
| Directional sun and its shadows | In | Traced by [rays](rendering.md#sun-shadows-by-rays) where the device can; cascaded shadow maps, stable under a moving camera, otherwise |
| Ray-traced shadows and ambient occlusion | In | By ray queries where the device has them; cascades and screen-space occlusion stay the fallback. The [sun's shadows](rendering.md#sun-shadows-by-rays), [the local lights'](rendering.md#local-shadows-by-rays) and [ambient occlusion](rendering-effects.md#ambient-occlusion-by-rays) |
| Atmospheres and rings | In | Scattering shells and rings seen from orbit |
| Sky | In | A procedural sky of stars, a band and nebula, per scene |
| Reflections | In | Image-based lighting, and sharp reflections of the scene by [rays](rendering.md#reflections-by-rays) where the device can; screen-space reflections are out, needing most of a G-buffer |
| Anti-aliasing | In | [Temporal AA](rendering-effects.md#temporal-anti-aliasing), at one sample a pixel; MSAA was the first and is gone ([decisions](decisions.md#rendering)) |
| Colour space | In | Linear workflow, HDR targets and an sRGB swapchain; expensive to retrofit |
| Triplanar mapping | In | Surfaces without authored texture coordinates |
| Textures | In | KTX 2 with Basis Universal or BC7 for shipping; stb_image for development; cube maps and arrays are [J27](kanban/01-to-do/rendering/p4-ft-j27-rendering-not-yet-placed.md) |
| Instancing and levels of detail | In | Draws that share a model, level and material become one instanced draw |
| Meshlets and GPU-driven drawing | In | Models cooked into a meshlet hierarchy, culled on the GPU and drawn by mesh shaders, the indexed path the fallback ([J39](kanban/03-done/geometry-and-ray-tracing/p2-ft-j39-the-meshlet-hierarchy-and-page-file.md), [J40](kanban/03-done/geometry-and-ray-tracing/p2-ft-j40-gpu-culling-and-mesh-shader-drawing.md)) |
| Visibility buffer, software raster | Open | Temporal AA makes one sample a pixel enough ([J50](kanban/01-to-do/geometry-and-ray-tracing/p6-ft-j50-visibility-buffer-and-software-raster.md)) |
| Virtual shadow maps | Out | Ray-traced sun shadows serve, with the cascades as the fallback |
| Procedural geometry | In | Spheres, cubes and cube-spheres at levels of detail |
| Debug draw | In | Lines, boxes and spheres in world space, for any system |
| Fonts | In | TrueType through FreeType, for the game UI and the dev tools |
| Collision-only meshes | In | A model's `collision-` nodes, baked into its collision file ([physics](physics.md#a-models-collision-shape)) |
| Multiple texture coordinate sets | In | Up to eight a mesh, and eight colour sets, named by role and fetched by vertex pulling ([rendering](rendering.md#texture-coordinate-sets)) |
| Light units, exposure | In | Lumens, lux and nits, and a scene's exposure value, fixed or adapting ([rendering](rendering.md#light-units)) |
| Light shapes, beam profiles, patterns | In | Balls, tubes and panels, makers' IES files, and pictures thrown by a spot ([rendering](rendering.md#light-shapes)) |
| Decals | In | Boxes that lay a material over the surfaces in them, authored or put down in play ([rendering](rendering.md#decals)) |
| Sounds by surface type | In | A surface named on a shape or a part of it, and a step's sound by it ([surfaces](physics.md#surfaces), [J142](kanban/03-done/audio-and-animation/p4-ft-j142-footsteps-by-surface.md)) |
| Terrain, foliage, water | Open | Terrain is [built](terrain.md), with [grass](terrain.md#plants) on it, and [water](rendering.md#water) is seen from above; the rest is for the games after Manifest ([J136](kanban/00-epics/rendering/p6-ep-j136-ground-plants-and-water.md)); a few pot plants first ([J133e](kanban/03-done/rendering/p4-ft-j133e-pot-plants.md)) |
| Skin and eyes | In | Pre-integrated skin ([skin](rendering.md#skin)); an eye material, for portraits ([J58b](kanban/03-done/characters/p2-ft-j58b-the-eye-material-and-its-overlays.md)) |
| Hair | Open | Alpha-tested cards, the engine's first alpha-tested materials ([J59](kanban/00-epics/characters/p6-ep-j59-hair-cards-and-alpha-tested-materials.md)); strands out |
| Cloth | In | Coats, skirts and capes on characters, for the picture alone, by a solver of our own ([clothes](characters.md#clothes)); two layers at once are open ([J218](kanban/01-to-do/characters/p8-ft-j218-clothes-what-was-left-for-later.md)) |
| Bounced light | In | [Probes in rooms](rendering.md#rooms-lit-by-probes), filled as a scene loads and kept up by rays ([J135](kanban/00-epics/rendering/p4-ep-j135-bounced-light.md)); global illumination for any scene at any scale is out |
| Ray tracing | Open | Ray queries on plain KHR acceleration structures, which every vendor and lavapipe run: [the structures](rendering.md#ray-tracing) are built, and the sun's shadows trace them; RTX Mega Geometry on NVIDIA where present ([J42](kanban/03-done/geometry-and-ray-tracing/p6-ft-j42-ray-tracing-foundation.md), [J48](kanban/01-to-do/geometry-and-ray-tracing/p6-ft-j48-mega-geometry.md), [the plan](dense-geometry-and-ray-tracing.md)) |
| More than one view | In | Security screens, previews and split screen ([views](rendering.md#views), [J146](kanban/03-done/rendering/p4-ft-j146-more-than-one-view.md)) |
| A screen in the world | In | A UI document drawn on a model's surface, for a cabin's instruments and a station's boards ([rendering](rendering.md#a-screen-in-the-world)) |
| Video playback | In | AV1 and Opus from WebM on a screen in the world, decoded on the CPU ([video](video.md)); on the GPU is open ([J124](kanban/01-to-do/rendering/p5-ft-j124-video-decoded-on-the-gpu.md)) |
| Video written out | Open | A run recorded at any size, picture and sound in step, encoded by a tool outside the engine ([J159](kanban/01-to-do/rendering/p3-ft-j159-a-run-written-out-as-video.md)) |
| VR | Out | No consumer asks for it |

### Effects

| Item | Verdict | Why |
| --- | --- | --- |
| Transparency | In | Glass as thin tinted panes and refracting surfaces, sorted back to front; they [tint the light through them](rendering.md#coloured-shadows) where shadows are by rays |
| Particles | In | Simulated and drawn on the GPU among the transparent draws, a smoky emitter sorted within itself and a soft one faded at the surfaces it meets, each a dot or a picture from a sheet that plays, carried by the wind and by fields that push them, and stopped by what the camera sees; ribbons and debris are open ([J145](kanban/00-epics/rendering/p4-ep-j145-richer-particles.md)) |
| Fog and light shafts | In | One haze by distance and height and a planet's air, [over everything](rendering.md#haze), which the sun and the lamps [shine through](rendering.md#light-shafts), and [fog placed by hand](rendering.md#fog-placed-by-hand) |
| Post-processing | In | HDR, tonemapping and a chain of passes, bloom first; more is [J25](kanban/01-to-do/rendering/p4-ft-j25-the-post-chains-leftovers.md) |
| Ambient occlusion | In | From the depth prepass, darkening the image-based light only |
| Stencil masks, object IDs, outlines | In | Crisp outlines, and post-processing kept off masked areas |
| Colour grading | In | A 3D lookup table from a `.cube`, after the tonemap, so a graded screenshot is the graded frame ([J22](kanban/03-done/rendering/p4-ft-j22-cinematics-and-grading-leftovers.md)) |

## UI, input and localisation

How: [UI, input and localisation](ui.md).

| Item | Verdict | Why |
| --- | --- | --- |
| Game UI | In | RmlUi with data binding to presentation's snapshots, read through the VFS so a mod restyles it; its layers, filters and gradients are drawn ([J23](kanban/03-done/ui-and-localisation/p4-ft-j23-rmluis-layers-filters-and-shaders.md)) |
| Dev tools and console | In | ImGui, with commands and console variables bound through reflection |
| Input | In | Actions, stacked contexts, rebinding saved in settings, gamepads read a player each, joysticks named by device |
| MIDI input | In | Notes, pedals and all else with their times, by the kernel's sequencer, or fed ([J207](kanban/02-in-progress/audio-and-animation/p1-ft-j207-instruments-by-jack-and-midi.md)) |
| Following another's MIDI clock | In | Its tempo and place out of ticks that jitter, with start, stop, continue and song position ([UI](ui.md#following-anothers-clock)) |
| MIDI output | In | Parts for instruments, and a clock for gear to follow, each at its own time by the kernel; system exclusive messages of any length, sent and asked for, by a game and by a [mod's panel](midi-mods.md) ([UI](ui.md#midi-output)) |
| Localisation | In | String tables per language through the VFS, with formatting and plurals; more is [J15](kanban/01-to-do/ui-and-localisation/p3-ft-j15-right-to-left-scripts-steams-language.md) |
| Subtitles and captions | In | Speech, sounds and films in words, cut and timed by the engine and drawn by a game's document ([J150](kanban/03-done/ui-and-localisation/p3-ft-j150-subtitles.md)) |
| Rumble | In | Shakes as data that answer cues, on the gamepad of the player it happened to ([J149](kanban/02-in-progress/ui-and-localisation/p3-ft-j149-rumble.md)) |
| Input methods | Open | [J151](kanban/01-to-do/ui-and-localisation/p3-ft-j151-typing-in-japanese-and-chinese.md) |
| Right-to-left and shaped scripts | Open | With the rest of localisation's open work ([J15](kanban/01-to-do/ui-and-localisation/p3-ft-j15-right-to-left-scripts-steams-language.md)) |
| Screens, flows, the mod menu | Manifest | A game's |

## Audio

How: [audio](audio.md).

| Item | Verdict | Why |
| --- | --- | --- |
| Positional sound, buses, music decoded as it plays | In | miniaudio behind an engine interface, listener-relative in double precision |
| Doppler, sounds that follow a drive, and occlusion | In | [J21](kanban/03-done/audio-and-animation/p4-ft-j21-doppler-vehicle-sounds-and-occlusion.md): an engine's, a thruster's or a door motor's loop as data; how far sound carries is the game's, but for a vacuum about [what carries sound itself](audio.md#a-vacuum-outside) (J189) |
| Tags and cues | In | One way to say what is so and what happens, which sounds and the rest answer ([J157](kanban/03-done/audio-and-animation/p2-ft-j157-tags-and-cues-anything-answers.md)) |
| Ducking | In | Music gives way to speech, by rules a game writes as data ([J147](kanban/03-done/audio-and-animation/p3-ft-j147-music-lowered-under-speech.md)) |
| Reverb | In | By the [rooms](audio.md#rooms) the listener is in or hears through a [door](audio.md#doors), three at most, boxes in the scene or a model and how each sounds as data ([J148](kanban/03-done/audio-and-animation/p4-ft-j148-the-sound-of-a-room.md), [J181](kanban/03-done/audio-and-animation/p4-ft-j181-a-room-heard-from-outside-it.md)); outdoors, air that dulls what is far and two echoes ([J184](kanban/03-done/audio-and-animation/p4-ft-j184-air-and-echoes-outdoors.md)); reflections and headphones by [the epic after it](kanban/00-epics/audio-and-animation/p4-ep-j180-environmental-audio-of-our-own.md) |
| Where the music was as a note was struck | In | [One clock](audio.md#the-time-of-a-note) for both, and a tempo that may change under it ([J207](kanban/02-in-progress/audio-and-animation/p1-ft-j207-instruments-by-jack-and-midi.md)) |
| Sounds at a set time | In | A tick or a count-in, given ahead by a time or a place in the music and heard to the sample ([audio](audio.md#sounds-at-a-set-time)); a sequencer of them is a game's (J207) |
| Recorded music at another tempo | In | [By a clock](audio.md#music-by-a-clock), the game's or other gear's, its pitch going with its speed, or kept by [a game's own stretcher](audio.md#a-games-own-stretcher): the engine has none (J207) |
| Microphones on any sound card, to speak into | In | To be built ([J232](kanban/01-to-do/audio-and-animation/p3-ft-j232-everyday-microphones.md)) |
| Instruments and microphones, live | In | [By JACK](audio.md#live-input), on Linux: judged as they came, and heard with a game's effects in the block they came in. The effects are the game's (J207) |
| Sounds for cues | In | A game maps events, clips' events and any cue of its own to sounds as data |

## Animation and cinematics

How: [animation and cinematics](animation.md).

| Item | Verdict | Why |
| --- | --- | --- |
| Clips | In | glTF clips and clip files that keyframe scene entities, with events a game gives meaning to |
| Skeletons | In | glTF skins for mechanical rigs |
| A vehicle's moving parts | In | Landing gear and hatches driven by the simulation and shown by the model's clips, a foot carrying weight while it is out ([J20](kanban/03-done/audio-and-animation/p4-ft-j20-a-vehicles-own-rigs.md)) |
| Transform animation | In | Keyframed position, rotation and scale tracks on any scene entity |
| Poses, forward kinematics | In | The hierarchy evaluation the sampler already does; not a public system |
| Cinematics | In | Shots on camera rails, cut or blended, with a fade, letterbox and events, as data a mod replaces ([J22](kanban/03-done/rendering/p4-ft-j22-cinematics-and-grading-leftovers.md)) |
| Camera moves | In | Pans, tilts, dolly zooms, handheld, framing, loops and a camera animated in Blender, beside the rails there were ([J158](kanban/03-done/audio-and-animation/p3-ft-j158-every-camera-move-a-film-uses.md)) |
| ozz-animation | Out | The engine's own sampler, extended to blends and layers, serves its characters; its two-bone IK is its own too ([J60](kanban/03-done/characters/p6-ft-j60-two-bone-ik-and-look-at.md)) |
| Tag-based animation control | In | Tags on an entity choose clips, layers, shape and wrinkle weights through a control file ([J52d](kanban/03-done/characters/p2-ft-j52d-tag-based-control.md)) |
| Animation authoring tools | Out | Shapes, rigs, clips and wrinkle weights are made in Blender, lip sync in Unreal first; the engine replays them (decided 2026-12-01 and 2026-12-24) |
| Blend shapes | In | glTF morph targets, driven by clips and by the game's code by name ([J52a](kanban/03-done/characters/p2-ft-j52a-blend-shapes.md)), and wrinkle maps weighted from them ([J52b](kanban/03-done/characters/p2-ft-j52b-wrinkle-maps.md)), and by tags ([J52d](kanban/03-done/characters/p2-ft-j52d-tag-based-control.md)) and lip sync ([J52c](kanban/03-done/characters/p0-ft-j52c-lip-sync-replayed-with-the-voice.md), [characters](characters.md)) |
| Cross-fades, layers | In | Local poses blended, a changed clip faded from the current pose, and layers by joint mask ([J53](kanban/03-done/characters/p2-ft-j53-poses-cross-fades-and-layers.md)) |
| Blend spaces | In | 1D and 2D blend spaces of the locomotion velocity, kept in step on sync markers at a rate matched to speed ([J54](kanban/03-done/characters/p2-ft-j54-clip-events-sync-markers-and-speed.md), [J55](kanban/03-done/characters/p2-ft-j55-blend-spaces.md)) |
| Root motion | Out | Animation never moves the simulation; locomotion plays in place, its rate matched to the controller's speed |
| Animation state machines | In | Beside the rules by tag, in the same file, opened by the user on 2026-12-27; presentation alone ([a character's moves](character-moves.md), [J155](kanban/03-done/audio-and-animation/p3-ft-j155-animation-state-machines.md)) |
| Lip sync | In | Made in Unreal first and Blender second, as a clip, replayed in step with the voice ([J52c](kanban/03-done/characters/p0-ft-j52c-lip-sync-replayed-with-the-voice.md)); the export not yet tried on a real line ([J125](kanban/01-to-do/characters/p4-ft-j125-lip-sync-checked-on-a-line-from-unreal.md)) |
| Correctives driven by the pose | In | A mesh's shapes weighed by a joint's rotation, from poses authored in Blender, so blends and IK keep them ([J78](kanban/03-done/characters/p6-ft-j78-correctives-driven-by-the-pose.md)); a MetaHuman's are its DNA's |
| Two-bone IK, look-at | In | Feet on the ground physics finds, hands on targets, and a neck, head and eyes that follow, as presentation ([J60](kanban/03-done/characters/p6-ft-j60-two-bone-ik-and-look-at.md)) |
| Crowds of animated characters | Out | Each animated instance has its own vertices: dozens, not hundreds |

## Runtime: core and platform

How: [runtime: core and platform](runtime.md).

| Item | Verdict | Why |
| --- | --- | --- |
| Assertions | In | `JETTISON_ASSERT` (debug builds), `JETTISON_VERIFY` (every build), `JETTISON_NOT_IMPLEMENTED` (throws) |
| Logging | In | Severity, categories, and sinks to stderr, a file and the console |
| Core types | In | Generational handles, hashed string IDs, durable file writes, file locks, the engine's version |
| Configuration | In | Layers of defaults, the user's file and the command line, by dotted key |
| Paths | In | Saves, settings, logs and caches where the XDG specification puts them |
| Crash handling | In | A report of the stack and the log's tail on a fatal signal or a lost device, the last five kept with their whole logs; more is [J11](kanban/01-to-do/runtime-and-platform/p3-ft-j11-crash-reports-sent-and-minidumps.md) |
| Linux | In | Wayland on the desktop, X11 for headless runs |
| Windows | Deferred | Built near the end of this development phase (the user's, 2026-11-25); until then code is written for Linux with no design compromise made for Windows, and dependencies stay portable ([decisions](decisions.md#build-and-platform)) |
| Android | Deferred | Not intended now; if ever, high-end phones and tablets only ([J221](kanban/01-to-do/runtime-and-platform/p6-ft-j221-android-on-high-end-phones-and-tablets.md)) |
| CPU baseline | In | x86-64 with AVX2, checked before any static initialiser runs ([decisions](decisions.md#build-and-platform)) |
| Profiling | In | Tracy, compiled in on demand, with GPU zones per pass |
| I/O worker | In | One thread reads and decodes assets, so loading does not stall the frame |
| Work over threads | In | A frame's loops over items are shared out to a worker pool (`Jobs::WorkerPool`, 2026-12-01); a world runs whole systems side by side on their declared reads and writes where it asks (2026-12-22), off by default, since Manifest's world, profiled, gained nothing ([J31](kanban/03-done/simulation/p3-ft-j31-a-parallel-scheduler.md)) |
| Containers | Deferred | Standard containers until a profile names one |
| Allocators | Deferred | Until a profile shows allocation in a hot path |
| GPU memory | In | Vulkan Memory Allocator |

## The app shell and tools

How: [the app shell and tools](app-shell.md).

| Item | Verdict | Why |
| --- | --- | --- |
| The [shell](glossary.md#shell) | In | The `app` library, which the ground sample and the render test link: a game's hooks composed over the engine, with console commands and arguments |
| The packer | In | `jettison_pack` writes a directory as a pack |
| The collision baker | In | The cook bakes a collision file for every model it cooks, through the collision library; the baker's own tool, unused, was removed on 2026-12-10 ([physics](physics.md#a-models-collision-shape)) |
| The asset cook | In | `jettison_cook` cooks models and textures from a source tree into a game's asset folder, once or watching the tree as the artists' daemon ([the cook](dense-geometry-and-ray-tracing.md#the-cook)) |
| An editor | Reframed | Each game makes its own, or has an agent do the work; the engine gives a description of what may be written, a check, and a way in to a running game ([J153](kanban/03-done/runtime-and-platform/p3-ft-j153-what-agents-and-editors-work-through.md)). Flotsam, an empty entry point kept for one, went on 2026-12-27 |
| Logging in the shell | In | The run's log in the state directory ([runtime](runtime.md#logging)) |

## Testing and packaging

How: [build and gates](build-and-gates.md).

| Item | Verdict | Why |
| --- | --- | --- |
| Unit tests | In | doctest with CTest, one suite per module |
| Smoke test and reference frames | In | The render test on a GPU or lavapipe, judged on validation output and exit status; reference frames on lavapipe |
| Engine package | In | A game builds the engine from source with `FetchContent` and links its CMake targets |
| Prebuilt SDK | Open | An installed engine for `find_package` ([J18](kanban/01-to-do/runtime-and-platform/p3-ft-j18-a-prebuilt-sdk.md)) |
