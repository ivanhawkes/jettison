# Jettison documentation

Jettison is a C++20 game engine with a Vulkan renderer, built to serve more than one kind of game.
[Manifest](../../manifest/docs/README.md) is its first production game. These documents describe
the engine as the code has it today. Start with the [guide](guide.md) if you are new, or with
[architecture](architecture.md) for the big picture. Words with a particular meaning here are
defined in the [glossary](glossary.md).

## Start here

| Document | Read it for |
| --- | --- |
| [Guide](guide.md) | Worked how-tos: making and releasing a mod, and composing a game on the engine |
| [Architecture](architecture.md) | The overview: who owns what, the repository's layout, the module graph, the split between simulation and presentation, a frame's order, threads and lifetimes |
| [Glossary](glossary.md) | Every term with a particular meaning in the engine, defined once |

## Features

One document per major feature: what it is for, its concepts, how it works, examples of using it,
its limits and the backlog items that would lift them.

| Document | Covers |
| --- | --- |
| [Simulation](simulation.md) | The fixed step, the world, commands, controllers, events, reasons, snapshots, quiet steps and fast-forward, definitions, the host session (`sim`, `ecs`, `time`, `host`) |
| [Scenes](scene.md) | Scene files, layers, proxies of the simulation, camera rigs and the spatial index (`scene`, `spatial`) |
| [Coordinate frames and units](coordinates.md) | Units, frames and local frames, render space, reversed-Z depth and precision |
| [Physics](physics.md) | Jolt bodies and shapes, frames and rails, gravity, the flight model, contacts, casts and picking (`physics`) |
| [Transit](transit.md) | Travel outside physics: passages, motion profiles, portals, slots and links (`transit`) |
| [Docks](docks.md) | Platforms, berths and vehicles: asking for a berth, the way in, the clamp and leaving (`dock`) |
| [AI](ai.md) | Pathfinding, courses, steering, utility AI, behaviour trees and the helm (`ai`) |
| [Persistence](persistence.md) | Reflection, archives, save games, format versions and migrations, durable writes, settings (`reflect`, `serialise`) |
| [Files, packs and mods](files-and-mods.md) | The virtual file system, mounts, packages, packs, mods, layered definitions and resources (`vfs`, `resource`) |
| [Scripts](scripts.md) | WebAssembly scripts: what they can see and do, their limits, building and hosting them (`script`) |
| [Networking](networking.md) | The server and client over ENet: handshake, tokens, bounds, snapshots and closing (`net`) |
| [Rendering](rendering.md) | The frame, clustered lights, sun shadows, the environment, atmospheres, materials, models, cameras and the Vulkan backend (`render`) |
| [Transparency, particles and post-processing](rendering-effects.md) | Glass, particles, ambient occlusion, bloom, masks, outlines and colour grading (`render`) |
| [Fires of other colours](fire-colours.md) | For artists: the test content's flames, their ramps, and how to make one |
| [Making a HUD mod](hud-mods.md) | For a mod's author: a display over the game with rules and no code |
| [Making a mod for an instrument](midi-mods.md) | For a mod's author: a window that controls a synthesiser by MIDI, from nothing |
| [UI, input and localisation](ui.md) | Input actions and bindings, the game UI (RmlUi), the console and dev tools (ImGui), string tables and languages (`ui`, `console`, `devtools`, `input`) |
| [Tags and cues](cues.md) | What is so and what has just happened, by name, which sounds, animation and a game's code answer (`cues`) |
| [Audio](audio.md) | Buses, sources, positioned sounds, and sounds that answer cues (`audio`) |
| [Video](video.md) | Films on screens in the world: AV1 and Opus from WebM, the clock, colour and untrusted files (`video`) |
| [Recording a run as video](recording.md) | A run written out as a video file, picture and sound in step, and the script that makes one (`app`, `render`) |
| [Animation and cinematics](animation.md) | Clips, rigs, clip files and events, and sequences (`animation`, `scene`) |
| [Runtime: core and platform](runtime.md) | Start-up, logging, assertions, configuration, handles, user directories, the CPU check, crash reports, the I/O worker and profiling (`core`, `platform`, `jobs`, `profile`) |
| [The app shell and tools](app-shell.md) | The rendered shell a game runs in, its command line and console, the render test and the packer (`app`) |

## Working on the engine

| Document | Read it for |
| --- | --- |
| [Scope](scope.md) | What is in the engine, what is out, and what belongs to a game, area by area |
| [Game integration](game-integration.md) | How the engine serves Manifest: the capability map, provisioning a capability, the boundary's checks |
| [Samples and test consumers](sample-game.md) | The engine's own consumers: the ground sample, the sound lab, the test content and the consumer project |
| [Coding standards](coding-standards.md) | Naming, comments, ownership, errors, determinism, dependencies, testing and commits |
| [Module reviews](reviews/README.md) | What the weekly review of each module found, and suggests |
| [Model policy](model-policy.md) | Which model and effort a task or a review gets, reviews in stages, and what each round cost |
| [The faults of others](faults-of-others.md) | What was wrong in a library, a driver or a tool, the patch or the way round, the test that fails without it, and what to do when a pin moves |
| [Build and gates](build-and-gates.md) | Dependencies, building, presets and options, consuming the engine, the gate, tidy, sanitisers, the smoke test, seeing the app, reference frames, the benchmark, profiling, cross-review and CI |

## Plans and records

| Document | Read it for |
| --- | --- |
| [Kanban](kanban/README.md) | The work as cards, numbered from J01: the backlog by priority, what is being delivered, and what is done with its record |
| [Dense geometry and ray tracing](dense-geometry-and-ray-tracing.md) | The plan for meshlets, the asset cook, streaming and ray-traced shadows, ambient occlusion and reflections (J36 to J50): decisions, design, stages, budgets and risks (agreed 2026-11-25) |
| [Streaming a world](streaming-a-world.md) | The design for a world too large to load at once (J154), built for ground alone (J136g): pieces, what the simulation holds, saves, the network, far views and mods |
| [Terrain](terrain.md) | Ground from heights: its files, its paint and what both cost, as built (J136a, J136f), the plants that grow on it (J172), how it is sculpted and painted in Blender (J136q), its roads (J136m) with their bridges and what stands beside them (J168), its far colour and its clusters (J136h, J136g), and the design for the rest (J136b, J136i to J136s, J162): what others shipped, what is recommended, large worlds, roads, the options, the work in Blender, its cost and the order to build in |
| [Clothes](clothes.md) | The guide for artists: making a coat in Blender or bringing one in from a file, painting how free it is, choosing and tuning a cloth, and what to do when something goes wrong |
| [Painting ground](painting-ground.md) | The guide for artists: shaping and painting ground in Blender, seeing it in the running game, making a material, and what to do when something goes wrong |
| [Rooms and doors](rooms-and-doors.md) | The guide for artists: making a place ring, and be heard through its doors, with empties in Blender; seeing and hearing it; what the game does; what to do when something goes wrong |
| [Tuning how a room sounds](tuning-rooms.md) | The guide for artists: what each control of the sound lab's panel does, what to listen for, twenty common rooms to start from, and what to move when it sounds wrong |
| [A character's moves](character-moves.md) | The guide for artists and designers: what a character plays and what follows what, in one file, seeing it work, and what to do when something goes wrong |
| [Trees](trees.md) | How trees are to be made and drawn (J173, J136d): the technique, the tools an artist has with their licences, and the way chosen |
| [How a wood is lit](forest-light.md) | Why the sample's wood looks dark, against path-traced references; what bounced light, rays, probes, a height term and a volume of light would each cost; what is recommended (J177 to J179) |
| [How far the sound of a place can go](environmental-audio.md) | What shipped games, engines and papers do for reverb, reflections, doors and distance, with sources and costs; where our reverb stands by measurement; tiers, an acoustics module, how to judge by ear, and the order to build in (J180 to J191) |
| [Characters](characters.md) | The plan for blend shapes, blend spaces, layers, lip sync, a character controller, skin, eyes and hair cards (J51 to J60): decisions, facts checked, design, stages and risks (agreed 2026-11-25) |
| [MetaHumans: what our shaders must match](metahuman-shading.md) | How Unreal 5.8 draws a MetaHuman's skin, eyes and hair, read from its source for the principles; our skin's colour against Unreal's frames; the way to Unreal's hair on cards; what strands would cost |
| [Decisions](decisions.md) | Every settled engine decision, by feature, with its date and why |
| [History](history.md) | The records that are not tasks: the system catalogue, archived plans, audits and retired decisions |

A change that alters a decision, a contract or a behaviour described here updates its document in
the same commit.
