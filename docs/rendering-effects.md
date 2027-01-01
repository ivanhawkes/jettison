# Transparency, particles and post-processing

The renderer draws most of a frame as opaque surfaces, each pixel the nearest surface shaded once.
This document covers what is drawn after or over them: transparent surfaces such as glass, which
show what is behind them; particles, many small sprites such as smoke, sparks and an engine's
plume; and post-processing of the finished image: ambient occlusion, bloom, outlines, a
cinematic's depth of field and a colour grade. All of it is in the `render` module, within the frame [Rendering](rendering.md) describes.
Every effect is [presentation](glossary.md#presentation): nothing the
[simulation](glossary.md#simulation) decides waits on one, and none is saved with the world.

## Concepts

| Term | What it is |
| --- | --- |
| Program blend | How a shader program's surfaces meet what is behind them: `Opaque`, `Transparent`, `Refractive` (a transparent draw that reads a copy of the opaque surfaces, [refraction](#refraction)) or `Masked` (opaque where its alpha passes a test, [alpha-tested materials](rendering.md#alpha-tested-materials)) (`ProgramBlend`, [`geometry/Material.h`](../source/engine/geometry/include/jettison/geometry/Material.h)). A program's descriptor (`shaders/<name>.program.yaml`) names it. |
| Transparent draw | A draw, or the primitives of a draw, whose material's program is transparent, or a particle emitter's sprites. Drawn after the opaque surfaces, furthest first. |
| Transmissive blending | The one blend every transparent draw uses: it writes the light it adds and, as a second colour, the share of what is behind that it lets through, by colour (`BlendMode::Transmissive`). |
| Particle emitter | An entity that sends out sprites (`Scene::ParticleEmitterComponent`, a scene file's `particles`). |
| Particle pool | The GPU buffer of particle slots that every emitter shares, and its CPU bookkeeping (`Render::ParticlePool`, `render/Particles.h`). |
| Particles' frame | The entity whose position and turn the particles are at rest in: by default the emitter itself. |
| Field | An entity that pushes light things about it, within a reach (`Scene::ForceFieldComponent`, a scene file's `forceField`; the shaders' `fields.glsl`): a wind, a pull, a whirl or a turbulence ([fields](#fields)). |
| Post chain | The full-screen passes that run on the frame's HDR image after the temporal resolve and before the output pass's tonemap. |
| Stencil mask | One byte per pixel in the depth target's stencil, written by every opaque draw: which pixels are the cockpit, outlined, left alone by post-processing, or marked by the game (`Scene::MaskComponent`). |
| Object ID | A number per pixel, written by the depth prepass, naming the draw and the outline on it (`Render::ObjectId`, `render/PostProcess.h`). |
| Outline | A line or a glow drawn on the screen round a mesh and everything under it (`Scene::OutlineComponent`). |
| Depth of field | A sequence's shot drawn as a lens draws: sharp at its focus, blurred before and behind it by a thin lens's circle of confusion (`SequenceShot::fNumber`, `post.glsl`'s `DofCircle`). |
| Motion blur | What moves over the screen blurred along its way, as through a shutter open for a share of the frame: a sequence's shot's, or in play where the player asks (`SequenceShot::shutter`, `render.motionBlur`). |
| Lens flares | The ghosts, halo and streak of a bright light in a camera's lens, for a shot or a camera of the scene that has them (`SequenceShot::flares`, `CameraComponent::flares`). |
| Colour grade | A 3D lookup table, read from a `.cube` file, that maps each displayed colour to a graded one (`Render::ColourLut`, `Scene::ColourGradeComponent`). |

## How it works

### Where the effects sit in the frame

The diagram shows this document's passes in frame order. The whole pass list, why a pass the frame
does not need stays in the plan, and the depth prepass are in
[the frame](rendering.md#the-frame).

```mermaid
flowchart LR
    prepass["depth-prepass<br/>depth, normals, object IDs"]
    particles["particles<br/>(compute: step the pool,<br/>sort the smoky emitters)"]
    ao["ambient-occlusion,<br/>-half-blur and -blur"]
    opaque["opaque<br/>surfaces, sky, air,<br/>then transparent draws"]
    copy["opaque-copy<br/>(a refracting frame)"]
    transparent["transparent or soft-transparent<br/>(a refracting or soft frame)"]
    bloom["bloom-down-1..5<br/>bloom-up-4..1"]
    outlines["outline-seeds,<br/>outline-flood-16..1,<br/>outlines"]
    temporal["temporal-depths to<br/>temporal-resolve,<br/>motion-sweeps to motion-tiles<br/>(a shutter),<br/>lens-layers (a shot's lens),<br/>particle-light"]
    dof["depth-of-field-circles,<br/>depth-of-field-tiles,<br/>depth-of-field<br/>(half size, a shot's lens),<br/>depth-of-field-mix"]
    blur["motion-blur<br/>(half size, a shutter),<br/>motion-blur-mix"]
    flares["flare-bright, flare-discs,<br/>lens-flares, lens-flares-up<br/>(a lens that flares)"]
    output["output<br/>bloom mix,<br/>tonemap, grade, fade, bars, UI"]
    prepass --> particles --> ao --> opaque --> outlines --> temporal --> dof --> blur --> bloom --> flares --> output
    opaque -.-> copy -.-> transparent -.-> outlines
    opaque -.-> transparent
```

### Transparency

A transparent draw must show what is behind it, so it cannot write depth or be drawn before what is
behind it. The renderer takes a transparent material's draws out of the opaque batches, and a draw of a model's own materials whose level has primitives of both passes is a batch in each ([the material library](rendering.md#the-material-library)). It sorts
them, with the particle emitters in view, furthest first by the centres of their bounds
(`BuildBackToFront`, `render/DrawBatches.h`). Ties are broken by kind and index, so a scene sorts
the same way every frame.

The [fringe of hair](rendering.md#alpha-tested-materials) is among them, though the rest of it is opaque. It is sorted
behind any emitter whose particles reach about it (`FringeDistance`): drawn over the mist it stands in, it was dark
against the rest of the hair, which has the mist over it.

Neighbours in that order with the same model, level of detail and material become one instanced
draw, its instances still furthest first. That holds only for a level of one primitive. An instanced
draw lays down each primitive for every instance before the next primitive, so a far instance's
second primitive would land over a near one's first. A level of more primitives is therefore one
draw per instance.

The transparent draws are recorded last in the opaque pass's own rendering, after the sky and the
air, for the reason the sky is ([the frame](rendering.md#the-frame)); in a frame with a refractive draw or a soft emitter in view they are a pass
of their own after it ([refraction](#refraction), [particles](#particles)). They test the opaque depth and write none. They draw both
faces, so a canopy is seen from inside. They cast no shadow and are not in the depth prepass, but
for an outlined one's object ID ([outlines](#outlines)).

**Transmissive blending.** Each transparent fragment writes two colours: the light it adds, *A*, and
what it lets through, *T*, by colour. Dual-source blending (the device's `dualSrcBlend`, which the
renderer requires) then sets the target to:

```
result = A + T × behind
```

Premultiplied alpha has one opacity for all three channels, so it cannot tint; with *T* per channel,
amber glass lets red and green through and stops blue. Where *T* is near white, as through clear
glass, the order of two surfaces hardly matters: swapping them changes only how much of the far
surface's reflection the near one tints. So the two faces of a closed shape come out alike in either
order.

**Glass** (`assets/shaders/glass.frag`, `glass.program.yaml`) is a thin dielectric pane, shaded
through the shared lighting include with a black base colour, so only the specular lobe is left: the
sun's highlight, the clustered lights and the environment's reflection. It lets through its tint
times what the split-sum approximation says it does not reflect (`SpecularReflectance`), so it lets
less through and reflects more towards its edges. **A sheet of the mesh is a whole pane**, both of its surfaces: where one
sends back *r* of the light, the two send back 2*r* / (1 + *r*), and the tint is the pane's from one side to the other. So
model a window as one sheet and not a slab. A slab is two panes: its tint is taken twice, it mirrors twice, and it is drawn and
[its rays traced](rendering.md#reflections-by-rays) twice for every pixel. A closed thing of glass, a jar or a ball, is two sheets, as its walls are. Nothing bends on its way through; glass that bends
is `mesh` with transmission ([refraction](#refraction)). The program's parameters are `tint` (with a texture of the same
name), `surface` (x is the roughness) and `emissive`.

**Blended surfaces.** A glTF material whose `alphaMode` is `BLEND` is drawn by `mesh`'s
`alphaBlend` variant ([program variants](rendering.md#program-variants)), which the cook gives it
([the principled parameters](rendering.md#the-principled-parameters)) and which makes it
transparent, its back faces culled unless it is double-sided, as glTF's `doubleSided` makes it
([alpha-tested materials and back faces](rendering.md#alpha-tested-materials)). It is shaded as any `mesh` material and covers its base colour's alpha, times its
colour set's where it has one, of what is behind it, as glTF has it: its light times the alpha is *A*,
and one less the alpha, in every colour, *T*. One that lets light through as well
(`KHR_materials_transmission`) is blended, not refractive (`Geometry::BlendOf`: a blend over a
refraction), and still reads the opaque copy (`Geometry::ReadsOpaqueCopy`), so its frame takes the copy
([refraction](#refraction)) and it covers its alpha of what is behind it with what it refracts. One that reflects nothing, a black dielectric with no specular, only darkens what is behind it,
and gathers no light, which would come to none: MetaHuman's eye occlusion shell is such, darkening the
eye towards the lids. The generated eye's occlusion and tear line are blended so
([eyes](rendering.md#eyes)), the shell's centre deeper than the tear line's, so it is drawn first;
lit, the two cost 0.626 ms of the opaque pass with the eye filling a 1920 × 1080 frame's width on the
5060 Ti, and 0.177 ms with the shell gathering none. The `blend` reference view draws three over a
striped wall (`scene/blend.yaml`): a ball of amber glass at half its alpha, refracting; the generated
fade sheet (`models/props/fade-sheet.glb`), its colour set's alpha falling from one to none across it;
and the generated face with its wrinkles at half its alpha. `blend-wrinkles` is the same in the
wrinkles debug view, whose weights a blended surface covers its alpha with as it does its light.

A scene's haze and a planet's air are over a transparent draw as they are over an opaque one ([haze](rendering.md#haze)).

### Refraction

A surface that lets light through bends it, and a rough one blurs it. `mesh` does both for a
material with `KHR_materials_transmission` (its `transmission` variant, [the principled
lobes](rendering.md#the-principled-lobes)), as the glTF Sample Viewer does: what the surface lets
through is read from a copy of the opaque surfaces, where the view, refracted into the surface at its
IOR, leaves the volume, `thickness` metres in (`KHR_materials_volume`; zero is a thin surface, read
where it is entered), at the copy's mip level its roughness picks, and attenuated by Beer's law over
that way (`volume`'s colour left after its distance).

Such a material is **refractive** (`ProgramBlend::Refractive`, a variant's `blend`): it is drawn
among the transparent draws, sorted with them, testing the depth and writing none and casting no
shadow, but with its back faces culled, so a closed shape is seen through its front alone, and with
no blending, since what is behind it is already in what it draws. A frame with one runs a second
plan of the pass list (`Renderer::CreatePassList`), with three passes the first leaves out:

1. **`opaque`** draws the surfaces, the sky and the air.
2. **`opaque-copy`** (transfer) copies the colour into an image of the frame's size with a
   mip chain down to one texel, each level filtered from the one above. Where [water](rendering.md#water) is all that refracts it copies
   no more than the rectangle water is in (`ScreenBounds` of its mesh's box) and 64 pixels about it, and makes no smaller levels, which water does not read.
3. **`laid-rays`** (graphics) traces at half size what [water](rendering.md#water) mirrors, where there is any and it is by rays, and **`laid-across`** and **`laid-down`** (graphics) take its mean, in the same rectangle.
4. **`transparent`** loads what `opaque` left and draws the transparent draws, refractive or
   not, then the debug lines.

A frame without a refractive draw runs the plan without all but the first of these, recording the opaque pass as
before, so it costs no GPU time, and a pass left out of a plan keeps its place in it with no barriers
(`PassList::Compile`). The copy's image, 8 bytes a texel and its mips (21.1 MiB at 1920 × 1080,
84.4 MiB at 3840 × 2160), is made by the first frame with a refractive draw (`EnsureOpaqueCopy`),
which the [smoke test](build-and-gates.md#headless-render-test) checks, and kept until the swapchain
is recreated, each slot's frame set pointed at it after that slot's fence; until then the sets name the split sum's table in its place, which no draw reads. On the 5060 Ti (`render_test --offscreen --gpu 5060 --benchmark 300`, the
`transmission` scene, 2026-12-01), the copy and its mips take 0.070 ms at 1920 × 1080 and
0.028 ms at 640 × 360; the transparent pass's six refractive balls 0.226 ms and 0.047 ms. In the
`lobes` scene, which has none, the two passes read 0.000 ms.

The copy holds the opaque surfaces alone: a glass pane, a particle or another refractive surface
behind a refractive one is not seen through it. The sun behind a surface that lets light through is
looked up in the cascades by the surface's back (`ShadeSurfaceSunlit`), so what blocks the sun on that
side shadows the light let through; the `backlit` reference view (`scene/backlit.yaml`) draws a frosted
pane with the sun behind it and a plate shadowing its left half. The `transmission` reference view draws a row of
balls over a striped wall: thin and thick, smooth and rough, clear and tinted.

### Particles

An emitter sends sprites along its entity's -Z axis, as a spotlight shines, within a cone
(`spread`), from anywhere inside a sphere (`radius`). It emits at a `rate` per second while
`active`, and in a `burst`: once when first drawn active, and again each time the game raises its
`pulses` count, or each time the [cue](cues.md) it names as `burstOn` comes, from its own entity, one it is beneath, or none. Each particle lives its `lifetime`, is slowed by `drag` and moved by `pull` (metres a second squared along the axes
of [its frame](#particles), 0 unless given: `[0, -9.81, 0]` in an upright room's for sparks that fall), and mixes its size and
colour from its birth values to its death values. A `warm` emitter starts as if it had been
running: its first frame active is born a lifetime of its rate, or as much as its `capacity` holds,
spread through that time and moved on as each would have been, so a smoke column is whole in the
first frame shown. Its first burst is spread with them. That is its first frame active even when a
pulse drew it before, and the particles such a pulse left are stepped by the frame's seconds, not
the lifetime; an emitter whose slots all fill is born exactly its `capacity`.

A sprite adds its colour times its luminance (the colour's alpha), in [nits](rendering.md#light-units).
It hides its `opacity` share of what is behind it. With a non-zero `albedo` it is also lit, as a
small dusty sphere would be: by the sun through its shadow cascades, the clustered lights and the
sky (`ShadeVolume` in `lighting.glsl`, by Lambert's phase law for a sphere).

**The pool.** The particles live on the GPU, in one device-local buffer of 2^17 slots, 32 bytes each
(4 MiB, `kParticleSlots`), kept from frame to frame and shared by the frames in flight. Each frame,
`particles.comp` steps every live emitter's slots in place, one invocation per slot. The CPU never
reads the buffer back: `ParticlePool` keeps each emitter's share of the pool and a count of what it
has made, and tells the GPU each frame how many particles are born, from which slot, and the serial
number of the first.

```mermaid
flowchart TD
    scene["Scene: ParticleEmitterComponent<br/>and its entity's transform"]
    pool["CPU: ParticlePool::Update<br/>allocate share, count births"]
    emitters["GPU: per-emitter data<br/>(GpuEmitter)"]
    step["GPU: particles.comp<br/>births, steps and landings, in place"]
    sort["GPU: particles_sort.comp<br/>a smoky emitter in view, furthest first"]
    draw["GPU: particle.vert / .frag<br/>in the transparent draws"]
    scene --> pool --> emitters --> step --> sort --> draw
```

The pool's rules, from `render/Particles.h`:

- An emitter's share is a ring of its `capacity` slots, starting at a multiple of the compute
  workgroup (64). A birth past the capacity takes the oldest particle's slot.
- A new emitter empties its share before its first births, so the pool is never cleared whole.
- An emitter keeps its share while every frame lists it, and loses it in a frame that does not.
- An emitter with nothing alive keeps its slots but is neither stepped nor drawn. Nothing is alive
  once the longest lifetime any of its births was given has passed; the step that would have ended
  the last of them is not dispatched, so its share is emptied again before its next births.
- An emitter that does not fit is left out and counted (`Refused()`); the renderer logs it once.
- A frame longer than a quarter of a second counts as a quarter, so a hitch does not release a flood
  of births.

**Determinism.** A frame's births are spread through its seconds, each born where the emitter was at
its moment, then moved on, so a moving emitter leaves an even trail rather than a clump per frame.
Each particle's random draws are a hash of the emitter's `seed` and the particle's serial number,
and drag and pull are applied in closed form. A burst on a cue is all born at the cue's own moment (its `age` before the frame), so it is the same however frames fall. So a capture whose clocks advance a fixed step is the same every
run. The shader arithmetic is `assets/shaders/include/particles.glsl`, written in the subset of GLSL
that GLM also compiles, and the render suite runs it as C++.

**The wind** carries them by the share an emitter's `wind` gives, from 0, which is the default, for what is indoors, to 1 for smoke: their `drag` slows them to the
wind where they are and not to rest, so one with no drag is not carried. (`pull` is along the emitter's own axes: smoke sent up by an emitter turned to face up is lifted by `[0, 0, -0.9]`.) It is the [plants' own](rendering.md#plants), gust and lull, at the same place and moment, so the
smoke leans as the grass under it lies down. Drag towards a wind is drag towards rest with a pull beside it, so the step stays closed;
a gust is taken as it is at each frame's moment, so a capture is the same every run, and between frame rates a path differs by as much as the gust changes in a frame.
A flame's bed holds it, so a [picture](#particles-with-pictures) that stands leans instead: `windLean` is how far its top goes over its foot by a metre a second of the wind, as a share of its height.
The draught of a fan or a vent is a [field](#fields). In a `frame` that moves the wind blows as if it stood.

**The particles' frame.** Particles are at rest in one entity's frame: its position and turn,
without its scale (`EmitterInput::frame`, `render/Particles.h`). By default that is the
emitter itself, so a nozzle's glow keeps to the nozzle as it moves and turns. An emitter can name
another entity (`frame` in the scene file). Its particles then stay where they were left in that
entity's frame, and an emitter moving through it leaves a trail. An emitter is culled by where its
live particles can be in that frame, kept in runs of births that are dropped as their last particle
dies, so a trail stays drawn while it lasts however far the emitter goes from it. Either way a particle's position is
a small number of metres from its frame's origin, so it keeps its precision as a float wherever the
frame is.

**Drawing.** Each emitter is one draw in its place in the transparent order: one instance per slot,
six vertices making a quad that faces the camera. With `stretch`, the quad is drawn out behind the
particle along the last `stretch` seconds of its path, in perspective, for streaks and sparks. A
sprite fades as (1 - r²)² from its middle to its edge. A streak's light is spread along its length,
as a moving light's is in a photograph.

**Sorting.** An emitter that hides what is behind it (an `opacity` above 0) is drawn furthest
first, so smoke is right seen through itself; one of light alone is drawn in slot order, since
additions come to the same in any order. After the step, the `particles` pass sorts each such
emitter in view on the GPU (`particles_sort.comp`), and its draw reads its slots through the
order. The sort is a bitonic merge sort of (depth in view space, slot) pairs, equal depths by slot,
so a capture is the same every run; an empty slot goes last. Its form puts every pair in ascending
order, so an emitter's slots short of a power of two are taken as past the last and nothing is
padded. Each run of 512 slots is sorted in one workgroup's shared memory; an emitter of more then
merges its runs, a dispatch for each step across runs and one for the steps within each run
(`ParticleSortPasses`, `render/Particles.h`). The frame's sorted emitters are sorted side by side,
a step of each between barriers, since a longer list starts with a shorter one's steps. The order is
a buffer as large as the pool, 8 bytes a slot (1 MiB, `particle-order`), each emitter's share where
its slots are. The arithmetic is in `particles.glsl`, which the render suite runs as C++ through the
same passes, checked against a library sort for emitters of 1 to 65,536 slots. The quads face the view plane, so
the order is by their centres' depths, not their distances.

**Soft particles.** With `soft`, a particle fades over that many metres where it nears the opaque
surface behind it, by the difference of the two view depths (Lorach, 2007), so smoke meets a floor
or a wall as a haze rather than a seam. That depth is the opaque pass's, which it is still writing
while the transparent draws are recorded in it; so a frame with a soft emitter in view draws its
transparent draws in a pass of their own after it, `soft-transparent`, which reads the depth the
opaque pass left, copied (`depth-copy`), as a refracting frame's `transparent` does
([refraction](#refraction)). The particles there are drawn by `particle_soft`, `particle`'s
`SOFT` variant. A frame with neither runs the plan without the pass, at no cost. The `particles`
reference view holds both (`scene/particles.yaml`): a smoke column of 1,500 slots from a fire in
the deck, its grey older puffs over its orange core where they are in front of it, and two mists
blown along the deck into the wall, the left soft and the right hard.

A game drives an emitter from its simulation's state. The flight model writes each vehicle's
`Physics::Thrust` every step (`physics/Flight.h`): the share of each axis's thrust that changed its
velocity. A snapshot carries it, and a game can light a plume from it; see [Physics](physics.md).

#### Fields

An entity with a `forceField` pushes the particles within its `reach`, whatever emitter they are of, less and less to nothing at the edge. Fields that overlap add up.

| `kind` | What it is | `strength` |
| --- | --- | --- |
| `wind` | Air along the entity's -Z, as a vent blows: fastest at the entity, half that halfway out, and back round the sides at a quarter of it or so | Its speed at the entity, metres a second |
| `whirl` | Air round that axis, as a right hand's fingers go about its thumb; fastest a quarter of the reach off | Its speed there, whole within half the reach; below 0, the other way round |
| `turbulence` | Air in eddies, the largest `size` metres across, that change as they stand | The most its speed comes to; some two fifths of that is usual |
| `pull` | Towards the entity, whatever a thing weighs | Metres a second squared; below 0, away |

```yaml
- id: vent
  transform: {translation: [3.1, 1.1, -0.9], rotation: [0, 1.5707963, 0]}
  forceField: {kind: wind, reach: 1.7, strength: 1.1}
```

- **Air carries what has `drag`,** as the scene's [wind](#particles) does, and nothing without: dust with a drag of 4 a second is at its speed in half a
  second, a spark at 0.8 hardly turns. An emitter's `wind` is its share of the scene's wind alone. A whirl throws out what it carries, as air does: a pull in the same place holds it in.
- **How it is worked out.** Particles are stepped on the GPU, each frame's step in closed form: drag, the emitter's own `pull` and what else holds for the frame. A field goes by place, so no
  closed form holds past a step: it is taken where the particle is halfway through one, as an air to drag towards and a pull (`StepPushedParticle`), so an orbit neither winds in nor out by the
  frame rate. A step is a twentieth of a second at the longest, which matters to a `warm` emitter's first frame alone.
- **Air goes round.** A wind that only faded would heap dust up where it ends, as the first one built did. So it comes back round its sides, as a jet's air does in a room; a whirl turns about its axis
  and ends nowhere. A pull does gather.
- **A turbulence** is six waves of air, each turning about its own way (`EddiesAt`), so it neither gathers dust nor thins it, needs no texture and is the same every run.
- **What it costs what it does not reach: nothing.** The CPU tells an emitter of the fields that reach where its particles can be (`ParticlePool::Push`), and lets its bounds out by how far
  each can push them. One that none reaches is stepped by the program it always was, to the byte.
- **Where it lives.** A field knows nothing of particles: `include/fields.glsl` and `scene/Fields.h` answer what the air does at a place, from whatever frame the
  reader keeps its places in. Particles read it, and [clothes](characters.md#clothes) on the CPU. [Grass and leaves](rendering.md#plants) bend to the scene's wind alone, and are to add `PushAt` to it when they read fields.

#### Particles that land

What a particle does where it meets a surface is its emitter's `landing`: `pass`, the default, goes through; `die` goes out there;
`bounce` skips off it, scatters and dies on it; `slide` goes on along it; `stick` lies where it touched for the rest of its life. The surfaces are those the camera sees, opaque and as they are drawn, with no
collision shape of their own.

- **Finding the surface.** The step comes after the depth prepass, so it reads this frame's depth and normals, by this frame's camera and jitter,
  and a camera that moves puts no surface where one was. The pixel a particle ends the frame in gives a plane; it has met it if it was before that plane
  and is now behind it, and if what is seen where it crossed is that plane too (`StepLandingParticle`). One behind a pillar was behind the pillar's plane
  all along, and one falling past a table's edge crosses the table's plane where the table is not: neither is turned.
- **The bounce** is by shares of its speed into the surface and along it, and a scatter by its own seed and serial number. Each landing takes
  a share of the life it has left, without a step in its colour. One whose next hop would be over in a twentieth of a second lies where it is, quite still,
  and glows until it goes out; where nothing pulls it onto the surface, it goes on. The numbers are named in `particle_landing.glsl`
  ([decided](decisions.md#transparency-particles-and-post-processing)).
- **The slide** loses 0.4 of what presses it to the surface, as a thing with that friction does: it stops on the level and on a slope of less than 22 degrees, and
  lies there; down a steeper one it goes on, and falls off the edge. It slows by the time it slides, not by the frames.
- **What it does not know.** A particle that is off the screen or behind something falls on as if nothing were there: a heap that slides down a chute falls through it while the camera looks away. So does one that comes down
  close to the edge of a thing seen nearly edge on, where what is seen of the place it ends the frame in is the thing's side: let it fall from no height, or look from higher. It meets one surface a frame, so one
  can slip through a corner at speed; and the births a `warm` emitter's first frame makes up for are one step each, so they land once at most. Surfaces are taken to be
  at rest in the particles' own frame: name the lift as the `frame` for sparks that land on a lift.
- **The cost.** An emitter that lands is stepped by a program of its own, `particles_land`, in the pass `particles-landing`, which waits for the prepass. One that a field reaches, or that leaves particles, is stepped by `particles_pushed` or `particles_pushed_land`. A
  frame with none runs the plan and the program it ran before.
- **The same each time.** Its draws are by the life it has left and not by when it landed, so a landing seen a hair sooner scatters the same way, and a recording begun
  later has the same sparks to a few millimetres once its lead is as long as they live, all but the odd one whose last hop is a hair too short at one frame rate and not at
  another. What is narrower than a spark goes in a frame, 8 cm at 5 m/s, is met or missed by how the frames fall: throw them from clear of the lamp they come from. A frame drawn again with its time standing lands nothing. While a
  [recording](recording.md) waits for a level of detail, a landing on that very mesh has been by the coarser one.

The `sparks` reference view (`scene/sparks.yaml`) has ten thousand on a deck, a ramp and a block, and a pillar they pass behind; `hall` has the dying tube's.
They take 0.003 ms of an RTX 5060 Ti, as the same ones passing through do (2026-12-28). To time them, on a quiet machine:

```bash
content=build/clang-release/source/test/content
sed '/landing:/d' $content/scene/sparks.yaml > $content/scene/sparks-pass.yaml
for scene in sparks sparks-pass; do
    build/clang-release/source/test/render_test --offscreen --gpu 5070 --window 1920x1080 --frame-step 1/60 \
        --scene $content/scene/$scene.yaml --benchmark 600       # the passes particles-landing and particles
done
rm $content/scene/sparks-pass.yaml
```

#### What a particle leaves

An emitter that names another as `leavesIn` leaves one of that emitter's particles where each of its own lands, or goes out with `leavesAt: death`: a spark, a wisp of smoke.

```yaml
- id: sparks
  particles: {landing: bounce, leavesIn: wisps, capacity: 1000, ...}
- id: wisps
  transform: {rotation: [1.5707963, 0, 0]}      # sent up
  particles: {rate: 0, capacity: 250, ...}      # one spark in four leaves one
```

- **A slot each.** The births are the GPU's, which alone knows where one landed, and the CPU reads nothing back. So each of the first emitter's slots has a slot of the other's for its own
  (`LeftSlot`), and nothing is counted or waited for between them: the same are left every run. Where the other has fewer, they are shared out evenly.
- **A wisp is left to itself** until it is gone: a spark that lands again before that leaves none. Its slot's spark may by then be another.
- **It is born as that emitter's own are,** in its `speed`, `spread` and `radius`, along its entity's -Z, and at rest whatever left it; up to a frame older than it is.
- **What is left into** is stepped after all the rest, behind a barrier. It sends none of its own, leaves none itself, and is left into by one emitter: a scene file that says otherwise is refused.

#### What fields and landings cost

Milliseconds of an RTX 5060 Ti at 2560 x 1440 for all of the step (2026-12-29), the median of three runs, and of two for the larger number; other work ran on the
machine. Ten thousand cost too little to tell apart, so twelve times as many are beside them.

| Particles | 10,000 | 120,000 |
| --- | --- | --- |
| No field, no landing | 0.003 | 0.016 |
| In a wind, a pull, a whirl or a turbulence, each | 0.003 | 0.018 |
| In all four at once | 0.003 | 0.019 |
| That die, bounce, slide or stick, each | 0.003 | 0.016 |
| That bounce in all four | 0.001 | 0.020 |
| That bounce, each with a wisp of its own: as many wisps again | 0.008 | |
| The same, 60,000 and 60,000 wisps | | 0.018 |

To time them again, add a `forceField` to `scene/sparks.yaml`, or change its `landing`, and run it as [above](#particles-that-land).

#### Particles with pictures

An emitter whose `material` names a material of the `particle` program draws each particle as a picture in place of the dot: one, or a sheet of
frames that play in turn. [How to write one](#a-particle-with-a-picture) is below. An emitter without one is drawn by the programs that drew it before.

- **The sheet** is frames in rows from the top left. The material's `sheet` says how many across and down, how many there are, and how many
  times a second they go round; at 0 they play once over each particle's life. A particle is always between two frames and shows both, mixed, so there is
  no step from one to the next, nor from the last to the first of a sheet that goes round. Each particle of those starts at a place of its own.
- **Its textures** are `mask`, which is data (red and green the way the surface faces, as a normal map; blue
  the square root of the glow, or the [heat](#the-colour-of-fire); alpha the cover), and `color`, which tints both and whose alpha is a cover too. Either is enough alone. Without a mask the puff is taken to be round.
- **Its edges.** A frame is read half a texel inside its own cell, and at no level where a cell is less than four texels, a block of BC7, so no frame
  shows its neighbour (`particle_sheet.glsl`, which the render suite runs as C++).
- **The way up.** The top of the picture is the way its emitter sends, as it lies on the screen, or along the streak with `stretch`. The material's
  `turn` turns each by a random angle up to the first number, either way, goes on turning it by up to the second a second, and mirrors the share of them its third says.
- **Over its life.** `overLife` gives two to six points, each the size, colour and opacity so far through the life, in place of the two ends. It works
  without a picture too.
- **Close to the camera** a picture fades out, from its own radius off to nothing at its middle, so smoke is flown into without a plane cutting the view.

**Its light.** With an `albedo` a picture is lit by the way its surface faces, so a puff beside a lamp has a dark side. Everyday the light is worked out once
for the whole puff, in the vertex stage: how much comes from all round and how much more from each side, with its shadows the mean of four points in it, and
each pixel takes its share by its normal (`puff_light.glsl`). The sky's comes [past the trees](rendering.md#light-under-trees), as any surface's does. A lamp
inside a puff lights it from all round. Light worked out at the quad's four corners was tried and left: a lamp inside a large puff fell between them, and one
beside it showed the quad's diagonal as a hard line. `--fine-smoke`, `render.fineSmoke` and `--best` work it out at every pixel, for a shadow's edge
or a lamp's glow within one puff.

A picture is drawn after the opaque pass, as a [soft](#particles) particle is. One still loading, or refused, is stepped and not drawn.

#### Flames with depth

A flat picture of a fire is right from one side, and stands wholly before or wholly behind whatever is in it. A sheet whose frames are **volumes** holds the
[heat](#the-colour-of-fire) of every place in a drum in place of a picture, so a pan stands in its fire: some of it before the iron and some behind, from
level, from above and all the way round. [How to make one](#a-flame-round-what-it-heats) is below.

- **The sheet.** Each frame is a block of tiles, and each tile four levels of the drum from its foot up, one in each of its channels; a tile's top is the
  drum's back. The material's `volume` says how many tiles a frame has across and down, how high the drum is, and how deep a flame gives the whole of its heat's
  light, the last two as shares of how wide it is. The particle's size is the drum's width, and its place the drum's middle.
  The flame has to be out by the drum's side and top, or they cut it.
- **What is drawn** (`particle_volume.vert`, `.frag`): the drum's rectangle on the screen, and at each pixel samples along the ray through it, ten texels
  apart, as far as the opaque surface there. So what stands in the fire cuts it out by its own depth, whatever its shape, and there is no
  plane to see. Each heat is coloured as it is met, so blue shows through orange. The four pixels of a quad take their samples between one another's and share the light they find, and every other quad
  takes its own halfway between those: ten texels show thin flames as ladders of stripes else, and samples a fifth as far apart cost four times as much. Beside an edge a pixel takes them all itself, for no fire
  to be laid over what is before it. The board changes over each frame, which [temporal anti-aliasing](#temporal-anti-aliasing) averages. No ray has more than twelve samples, or 48 beside an edge.
- **What it costs** goes by the share of the frame it covers: 0.15 ms at a twentieth, 0.3 at an eighth and 0.86 right up against it, on a 5060 Ti at 2560 x 1440, and a sheet is 9 MiB on the card.
- **At its best** (`--fine-smoke`, `render.fineSmoke`, `--best`) each pixel takes all four's samples: steadier in a still, with the same light, for near three times the cost, until a texel is 16 pixels wide, from where it shares as everyday.
- **`soft`** fades it over that many metres before a surface: 1 to 2 cm keeps what the texels smear through a thin wall off its other side.
- **What it does not do.** It gives light and takes none, so it has no `albedo`; `turn`, `heatEnd` and `windLean` are for flat pictures. The flame was burnt round
  one thing and does not know of another: put in another pan, it is cut out by it and does not part round it. For what moves, see
  [J145c](kanban/03-done/rendering/p4-ft-j145c-particles-pushed-and-stopped.md).

#### Ribbons

An emitter with a `ribbon` draws one strip through the places it has been, in place of a sprite for each: a wing's trail, an exhaust, a thread of smoke.

```yaml
particles:
  ribbon: {repeat: 0.6}        # seconds of trail the material's picture covers before it is laid again
  material: materials/effects/ribbon.material.yaml
  frame: stage                 # what the trail is at rest in; its own entity, the default, would carry it along
  rate: 40                     # joints a second
  speed: 0
  lifetime: 3                  # how long the trail is, in seconds
  size: [0.16, 0.05]           # how wide, at the emitter and at its end
  capacity: 128                # at least rate * lifetime
```

- **Its joints are its particles,** born, moved, pushed and lit as any are, each joined to the one born after it and the newest to the emitter itself, so nothing is
  added to the pool. `size`, `color`, `opacity` and `overLife` go along the strip as they go through a life. Where the emitter was off for more than three
  births' time there is a gap. Light is worked out once a joint.
- **It does not fold.** At each joint the two parts beside it share one line across, halfway between their ways and square to the view (`ribbon.glsl`), so there is no
  seam. On the inside of a turn that line takes no more than 0.4 of the shorter part, so two of them never cross. Where it turns back, more sharply than a square corner, the
  parts share no line and each ends square: shared, it was drawn out to a spike. Each part is cut into its two triangles by the diagonal that leaves both the right way round.
- **The picture** lies along it with its bottom to the emitter, and stays on the trail as it was laid. It is a material of program `particle` whose texture repeats top to bottom
  (`scripts/make-ribbon-texture.py` makes one), of one frame: a sheet of more, depth, heat and shimmer are refused with a line in the log. With no material it is brightest along its middle.
- **What it gives up:** its joints are born with the emitter's `speed` alone and not with what it is moving at, or the trail would be carried along. No `burst`, `stretch` or
  `lifetimeJitter`, and a `capacity` that would cut its end off is refused. It is not sorted within itself, so smoke seen through its own loop may be laid the wrong way round, and
  one that goes straight at the camera has nothing to show across it and is thin there.

The `ribbons` reference view (`scene/ribbons.yaml`) has an exhaust round a ring, a lamp that turns back on itself, and smoke bent by an eddying air.

#### Debris

An emitter with `debris` throws small models in place of dots: chips, shards, splinters.

```yaml
particles:
  debris: {model: models/shards.glb, tumble: 22, sizeJitter: 0.7}
  frame: stage                 # upright, so that they fall
  rate: 0
  burst: 1000
  burstOn: tile.break
  pull: [0, -9.81, 0]
  landing: bounce
  lifetime: 5
  speed: 5.5
  spread: 0.95
  size: [0.12, 0.12]           # how far across a piece is; or overLife, to shrink it away at its end
  capacity: 1024
```

- **The model** is a file of one mesh or several, which are shared out among the pieces at random. Each is modelled about its own middle and lying as it would on a floor, Y up, and drawn
  by its own materials. `tumble` is the most any turns as it flies, in radians a second, and `sizeJitter` the most of its size any is without. `color` and `opacity` say nothing of a model;
  `material`, `ribbon`, `stretch`, `soft` and `albedo` are refused.
- **They are draws like any other.** The GPU steps and lands them as it does every particle; their slots are then copied out, and read once that frame is done, two frames on (`DebrisChips`).
  Each becomes one of the frame's draws, by its emitter and its serial number, so the culling, the levels of detail, the instancing, the prepass, the shadows, the motion temporal
  anti-aliasing reads and the rays are the ones every model has. The price is that a piece is drawn two frames after a dot would be, everywhere alike.
- **Landing.** A piece keeps its time as it lands, where a spark loses some of it. It stops as far over a surface as its first mesh is thick, and one that comes to lie turns onto the nearer of its flat sides. Pieces do not land on one another: in a frame
  where particles land, debris is laid in the depth after they have (`debris-prepass`), or each would land on its own picture. One that slides goes on turning until it stops.
- **What rays see:** every piece, as they see any draw within their reach. They have to: where the sun's shadows are by rays there are no maps, and a piece left out would cast none.
- **What does not:** a room's bounced light does not follow them.
- **In a [recording](recording.md) of many samples a picture,** the first two samples of each show the pieces as the last two of the picture before had them. With few, a picture drawn again while
  something loads has them up to two frames further on.

The `debris` and `debris-rays` reference views (`scene/debris.yaml`) are a thousand pieces in the air, with their shadows by maps and by rays, and `debris-lying` the same once they are down.

#### What ribbons and debris cost

On an RTX 5060 Ti at 2560 x 1440, 2026-12-29: the whole frame's GPU time over the same scene with no emitter, the middle of three runs of 600 frames each. Other work shared the processor, so these are
rough; the runs were within 0.013 ms of one another. The debris is in the air for the first two seconds or so of the ten, and lies from then on.

| What | Added | Where it goes |
|---|---:|---|
| The exhaust of `scene/ribbons.yaml`, three seconds long | 0.05 ms | 0.033 drawn, 0.004 stepped |
| All three of its ribbons | 0.07 ms | 0.041 drawn, 0.016 stepped |
| A thousand pieces of `scene/debris.yaml`, the sun's shadows by rays | 0.29 ms | 0.12 opaque, 0.08 the rays' structure, 0.05 ambient occlusion, 0.03 prepass |
| The same, the sun's shadows by maps | 0.22 ms | 0.08 the rays' structure, 0.055 ambient occlusion, 0.04 opaque, 0.03 prepass, 0.005 the maps |

A thousand pieces are also a thousand more draws for the processor to place, cull, sort and write: about 0.6 ms of its time a frame on a 3900X, over the mark of 0.3. That is worked out and to be taken on a quiet machine: the first build took 3.1 million cycles a frame at its calmest,
0.77 ms at 4 GHz, and this one takes a quarter less than it beside the same other work (3.05 million for 4.1, by ten runs of each in turn). No one thing takes it: some fifteen steps that every draw goes through take 30 to 250 cycles each. Nor does the
worker pool shorten it at this size, where handing the memory between cores costs what the sharing saves.

What would is for the GPU to choose the pieces, as it does [still things](rendering.md#still-things-chosen-by-the-gpu), ten thousand of which take the processor under 0.1 ms: it would only turn the pieces, about 0.05 ms, and send
their places. That is a second path for debris, and not built. It needs places sent each frame, and the last frame's kept for the motion, where a still thing's are on the device once; a prepass of their own after the particles have landed; and models with meshlets, which is all that pass draws.

```bash
# The debris to last the run: lifetime 200 and lifetimeJitter 0 in a copy of the scene; without it, active: false on the emitter.
render_test --offscreen --no-sound --gpu 5060 --window 2560x1440 --frame-step 1/60 --ray-shadows --scene <copy>.yaml --benchmark 600
```

### Temporal anti-aliasing

The one anti-aliasing there is. The scene is drawn with one sample a pixel, at another place
in the pixel each frame, and each pixel is averaged with where its surface was in the last frame, so a
highlight, a reflection, a texture's detail and a strut thinner than a pixel are smoothed as a silhouette is. Its arithmetic is
`assets/shaders/include/temporal.glsl`, which the render suite runs as C++, and what the renderer gives it
is `render/Temporal.h`.

- **The jitter** is `TemporalJitter`: eight places over the pixel (the Halton sequence of 2 and 3), taken
  into the projection. It goes by how many frames the history has run, never by a clock, so a capture is the
  same to the byte every run.
- **Motion** is laid down by the depth prepass for every opaque pixel (the target `motion`): how many pixels it moved over the last frame, the ratio of its two depths, and how many frames
  of history it may keep. The vertex or mesh stage gives how far the point moved in render space, last less
  now, from the instance's last transform and, of a skinned or shape-blended mesh, its last deformed
  vertices; the fragment stage adds the camera's movement from its depth. Both frames' positions are
  camera-relative, so a move of the render origin is only more of the camera's movement and a planet is as
  exact as a cockpit. The sky's is worked out in the resolve. `view motion` shows it.
- **The history** is the last frame's own HDR image: there is one for each frame in flight, and each
  frame reads the other's. Its alpha is how many frames are in it. There is none at the first frame of a
  scene or a target's size, with another camera entity, after a [cut](#what-a-cut-is), or while the
  presentation clock is held; nor for a pixel that was off the screen or behind
  something. The last is found by `temporal-depths`, which takes this frame's depths back to where they
  were: a surface behind the nearest there was covered. What is no longer in view is not among those depths,
  so it takes a cut to say that the last frame is of somewhere else.
- <a id="what-a-cut-is"></a>**A cut** is a sequence's, or a camera that was put where it is and did not go there (`Renderer::CutTo`): faster than
  `kCutSpeed` or turned faster than `kCutTurn` (`PictureCut`), or more than `kLeap`, a metre, from where its last step would have
  taken it (`CameraLeapt`), as a door that leads elsewhere does. A camera that flies on at 300 m/s, stalls or changes vehicle is
  not cut. The passes that keep something of their own from frame to frame, [soft shadows](rendering.md#soft-shadows),
  [glossy reflections](rendering.md#glossy-reflections) and [light shafts](rendering.md#light-shafts), run on over one: of a surface they begin again, as of
  any that has come into view. So the frame of a cut is whole, but its edges are one frame's samples.
- **The resolve** (`temporal.frag`) filters the frame's nine nearest samples about the pixel's middle, reads
  the history by a cubic, texel for texel where nothing moved, and keeps it within the spread of those
  nine. A thing a pixel or less across (`IsThin`), which some frames' samples miss, holds its history
  for a turn of the jitter, where it moves with what is round it: whole if it is a thing by its depth, a strut or
  a star; and within all the nine show if it is painted on a surface (`IsLevel`), a letter or a thin shadow,
  which is never finer than a pixel, so a shadow that has moved on leaves no specks. Nothing is held where the last
  frame drew what this one does not draw at all, hidden or removed (`GpuMotions::gone`: the bounds on the screen of
  the eight largest, each its own, so that debris going in two corners does not end the hold of a strut between
  them; the rest go over a turn of the jitter), nor on a surface that keeps fewer frames than that turn, whose look has changed by the next: held, a wave's edge left rings and dots a pixel wide where it had been. Nor where light is now laid over it: the line of a rim seen before a flame came would stay in it as dark dots. A screen's surface keeps one frame of history in a frame that draws it again, so
  a reading changes at once, and [water](rendering.md#water) keeps four.
- **What a mirror shows** moves as its image does and not as its surface: where the
  [rays](rendering.md#reflections-by-rays) trace a reflection and the surface shows more of it than of its own
  colour, the opaque pass leaves in the frame's alpha how far behind the surface the image stands, by the
  mirror equation (`MirroredBehind`), so nearer behind a round mirror than a flat one, and the resolve
  follows a point that far on; of a [rough surface's](rendering.md#glossy-reflections), the less of that way the rougher it is. What is mirrored of the environment's cube alone moves with the surface.
- **How it averages**: colours are compressed as the display will show them (`Compressed`), so one bright sample
  is not all of its pixel. What is a thousand times the display's white or more is averaged as the light it is
  (`CompressionExposure`), or a sun's edge, a tenth dark, would lose nine tenths of the light its glare is made of.
- **What is drawn over a surface** and lays no depth moves as itself where its movement is written over the
  surface's, after `temporal-depths` has read that: the fringe of soft coverage and a refractive surface
  (`overlaid-motion`), and the outlines, as their shapes do (`outline-motion`). A still refractive surface keeps
  some of its history past the bounds, since the copy it shows changes with the jitter over a wide patch of it.
- **Sparks** are drawn after it. A particle sent at fifty of its own widths a second or more is somewhere else by the
  next frame, so averaged it would go thin and faint, and leave what it passed over to be averaged afresh. An
  emitter of such, that only adds light, is drawn unjittered over a copy of the frame it made (`particle-light`),
  which the passes after read in its place, so the history never sees it. One with glass or smoke before it on the
  screen has to be drawn before that, and so before the resolve: its light is marked (`PassingLight`), and such a
  pixel is this frame's alone. A plume or a glow is averaged as any surface: after the resolve, or marked, a large
  one shimmers where a strut cuts it, by the jitter in the depths it is tested against.
- **What it does not move**: other transparent draws, particles and debug lines have no motion of their own and
  take that of the opaque surface behind them. They add to the same alpha how much light they lay over it, and
  where that is most of a pixel's, a glint sliding over a glass, it is not held as a thin thing is,
  or it would leave specks, and keeps one frame of history while what is behind moves. The outlines are drawn before
  the resolve, so their edges are smoothed as the rest, and bloom with it. What a game draws over the scene, its
  waypoints and its UI, comes after the tonemap and is untouched.

#### What goes over a cut

Everything that keeps something from one frame to the next, and what it does at [a cut](#what-a-cut-is) (J220, 2026-12-31). A feature that keeps something says so here. *Measured* is by the cuts of
[J220](kanban/02-in-progress/rendering/p2-ft-j220-what-goes-over-a-cut.md), or by a test; *read* is by the code alone.

**Held.** `render.cuts` cuts between two small rooms, a lamp's and the sun's, that have something for each history to keep: soft shadows of both, rough reflections, bars a pixel wide, shafts in a haze. It cuts to the other room and back, a step and a half
aside, by a turn on the spot, and turns too little for a cut. The first, second, fourth and eighth frames are measured against what the view settles to (`Stage::AfterCut`), over the whole picture and by the pixels that are far off, each with a bound.
A feature with a history adds what shows it to those rooms, or measures its own scene by the same.

| What is kept | At a cut | Is that right | Known by |
| --- | --- | --- | --- |
| Temporal anti-aliasing: the last frame, its depths | Dropped | Yes; the edges are of one frame's samples, and settle in some eight | Measured (J219) |
| Soft shadows, the sun's and the lamps' | Runs on, each pixel afresh | Yes; its noise is blurred away for the first frames | Measured |
| Glossy reflections, and the noise their tiles have | The light afresh, and a tile's noise with it | Yes; it is the last to settle, a third of what is left at the eighth frame | Measured |
| Sharp reflections, hard shadows, occlusion, by rays or samples | Nothing is kept | Yes | Read |
| What water mirrors, and the probes' light at half size | Nothing is kept: made of this frame | Yes | Read |
| Light shafts and fog, by cells | Kept, by where each cell stands in the world | Yes, held to this frame's samples; a cell out of the last view begins again | Measured: no worse than the same rooms in clear air |
| Probes in a room | Kept: they are of the room and not of the view | Yes; a room not filled yet takes 0.8 s, one whose light changed while it was out of the rays' range follows after | Measured at rest; read for the rest |
| The last depth pyramid | Kept, to choose which pass draws what | Yes: what it hides is asked again of this frame's | Measured, the same to the byte |
| Motion blur | Left out for the frame | Yes | Read, and a test |
| Bloom, lens flares, depth of field, the sorted lights | Nothing is kept | Yes | Read |
| The exposure | Settled at once on the new view, whose first frame is metered before it is [shown](rendering.md#exposure); a shot may ask to have it adapt as an eye does | Yes, the user's choice (2027-01-01) | Measured |
| A level of detail that changes, a draw, meshlets or a texture coming in | Whole at once: every fade under way is done at the cut (`Renderer::NoteCut`) | Yes: it is the shot before's distance that chose the old level | A test |
| **Finer meshlets, levels and textures not in yet** | **Come as they are read, and then fade in over 0.3 s each** | **Coming late cannot be helped where the cut was not foreseen; that each then fades is meant, so that nothing pops** | Measured |
| A draw first drawn after its scene is shown | Fades in; whole where a cut's own frame is its first, or comes upon it as it fades | Yes | A test |
| The environment's cube, with the bodies in it | [Baked again](rendering.md#the-environment) in the cut's own frame where what it shows has moved; else no more than every 16 frames, in a row of cuts too, as a camera flown very fast is | Yes | Measured, and a test |
| The canopy's shade, terrain's clusters, structures for rays | Made again about the new place, the clusters as they are read; ground [foreseen](terrain.md) is in | Yes, but for a cut nobody foresaw | Read |
| Plants, the wind | A function of the time and the place | Yes | Read |
| Water's waves, and its swell with the rings it is drawn by | A function of the time and the eye's place | Yes | Measured: four frames after a leap of 3 m, one of 2 km and a turn in place are what a fresh start draws, to the byte |
| [Water the camera is in](rendering.md#under-water), whose haze lies over all it sees | Nothing is kept: made of this frame | Yes | Measured: four frames after a cut into it, and four after one out of it, are what a fresh start draws, to the byte |
| Screens in the world | Kept, and drawn at once when seen and out of date; one that a camera draws goes by its own rate | Yes; a camera's picture may be one of its frames old | Read |
| Particles, ribbons and debris | Go on, seen or not | Yes; one that fell unseen fell through what the screen does not show | Read |
| Clothes | Any cut, a leap of a metre too, chooses at once who has them worked out (`ViewCut`, the history's own rule). Those of someone [set down elsewhere](characters.md#clothes) go along as they hang, and are put on anew by the next frame if they stand there or go otherwise | Yes, but that someone who was carried or fell has them streaming still in the one frame they are put there | Measured, and a test |
| A camera's springs, a chase or an orbit | Kept by the rig, which goes on under the sequence | Yes | Read |
| Sound: rooms, first reflections, Doppler | The old place's ring dies away in 50 ms; reflections fade and come up; the new speed's shift at once | Yes | Read; the audio suite tests a step |
| Sound: far echoes | Looked for all round at once, where the listener is put [over a metre](audio.md#outdoors) from where they were going, and heard whole from that frame | Yes; what sounded before the cut still comes back as it was sent | Measured, and a test |
| Sound: what stands before one | Asked of four sounds a frame, and eased | Late by a few frames where many sound | Read |

### Post-processing

Each pass of the post chain draws one full-screen triangle into one target, reads its images
through its own descriptor set (`post-set`), and takes a few numbers as push constants. They work
on the single-sampled targets the opaque pass resolves as it ends.

All their arithmetic is one file, `assets/shaders/include/post.glsl`, in the GLM-compatible subset
of GLSL, which the render suite runs as C++ through `Render::Post` (`render/PostProcess.h`). It
checks the view position recovered from reversed depth, the occlusion of a flat surface and a
corner, the bloom filters, the jump flood against a search of every seed, and depth of field's
circle of confusion.

A cinematic's depth of field, and then motion blur, are mixed over the frame before the bloom chain reads it, so a lamp out of focus glows as wide as it is drawn; the
colour grade and its letterbox bars belong to the output pass after both.

### Ambient occlusion

Ambient occlusion estimates how much ambient light reaches each pixel's opaque surface, darkening
corners the sky's light would otherwise fill: where crates meet a deck, or between hull modules. It
is computed before the opaque pass shades, so it dims the image-based light alone
(`EnvironmentLighting` in `lighting.glsl`) and leaves the sun and the clustered lights to their own
shadows. It scales the diffuse ambient light directly, and the specular by Lagarde and de Rousiers'
fit (2014), so a smooth surface seen face on still mirrors its surroundings.

The estimator is Scalable Ambient Obscurance (McGuire, Mara and Luebke, 2012). It reads the depth
prepass's depth and view-space normals.

**What is left of the light** (`AccessLeft`, `post.glsl`) falls as fast as what is kept out for a little of it, and comes to nothing only where every way is shut.
What is near also sends on a part of what it hides, by the surface's own colour (`BouncedAccess`, `probe.glsl`; Jimenez et al., "Practical Real-Time Strategies for
Accurate Indirect Occlusion", 2016). Within a sheet bent about a post, as a coat is about a leg, Cycles has 0.38 to 0.41 of the open sky's light, 0.23 to 0.26 of it with no
bounce, and this about 0.33 and 0.25 to 0.26. Taken straight off, as it was until 2026-12-31, the light there was 0.14 to 0.17 and a coat's lining black. Where
[probes](rendering.md#rooms-lit-by-probes) light the surface it counts for less.

It costs nothing to be measured. The whole frame at 2560x1440 before and since, medians of three on a machine in use, and the lounge on the RTX 5060 Ti within its spread:

| Card | Red room, by rays | By samples | Lounge, by rays | By samples |
| --- | --- | --- | --- | --- |
| RTX 5070 Ti | 1.419, 1.417 ms | 1.406, 1.379 | 5.967, 5.952 | 5.909, 5.881 |
| RTX 5060 Ti | 2.613, 2.606 ms | 2.522, 2.483 | 12.128, 12.067 | 12.273, 12.172 |

| Setting | Value (`post.glsl`, `Renderer.h`) |
| --- | --- |
| Samples per pixel | 12, on a spiral of 7 turns |
| Reach | 2 m (`kAoRadius`), falling off to nothing there. A sample past the frame's edge is not taken: what is there is not known |
| Per-pixel turn | One of 16, in a 4 × 4 pattern the blur averages out |
| Blur | Neighbours weighted by how near their depth is, so it keeps to a surface; at half size, by how near they lie to its plane |
| Cut-off | No occlusion where 2 m spans under three pixels, or past 1 km (`kAoDistance`), fading over the last fifth |

Transparent draws and particles are not occluded: the image is of the opaque surfaces. A
[debug view](rendering.md#measuring-the-frame) shows it. Where the device traces rays,
[rays](#ambient-occlusion-by-rays) take the samples' place in the same pass, but under trees.

**Under trees** it is the samples on any device, reaching 0.6 m (`kTreesReach`, `ssao.frag`): what stands further off is in [the light there](rendering.md#light-under-trees), and a ray among leaves costs five times
what it does in the open. The two are dithered into each other where 0.3 to 1.5 m² of leaves stand over a square metre, so a wood's edge has no line. The one level serves every quality setting:
a costlier one is [J179](kanban/01-to-do/rendering/p6-ft-j179-a-volume-of-light.md)'s.

Ambient occlusion is on by default, except on a CPU device such as [lavapipe](glossary.md#lavapipe),
where the prepass it needs costs too much
([decided](decisions.md#transparency-particles-and-post-processing)). `--ambient-occlusion` and
`--no-ambient-occlusion` override the default, and the dev tools switch it live
(`IRenderer::SetAmbientOcclusion`).

#### Two levels of ambient occlusion

By rays or by samples (J25). **Everyday** it is found for one pixel in each two by two and spread over them all. **Fine**, by `render.fineOcclusion` or `--fine-occlusion`, as `--best` and films have it, it is found for every pixel.

- **The half size** is `ssao.frag` built with `HALF_SIZE`. A texel takes the nearest of its four pixels and the furthest by turns, as [the light by probes](rendering.md#rooms-lit-by-probes) does, so that of two surfaces that meet each has a place near by: with
  the same pixel of every four, a seam a pixel wide came out as dashes. It keeps the depth, the access and which pixel it was in 32 bits (`AoSeen`).
- **The spread** (`ssao_spread.frag`) is in two passes. `ambient-occlusion-half-blur`, still at half size, takes the mean of the texels about each, over which the pattern repeats. `ambient-occlusion-blur` then gives each pixel its own out of the four about it. In one
  pass at the full size it took over twice as long.
- **The surfaces are kept apart** by weighing each texel by how far its surface is off the plane of the pixel's own, in breadths of a pixel (`AoSpreadWeight`). So a gap between two boards stays dark, and what is before a wall takes nothing from it. A pixel with none near its plane, as a wire's, has the nearest's.
- **Nothing is kept from frame to frame,** so nothing trails behind what moves, and a still camera's image is still.
- **What it loses** is detail finer than some four pixels: a groove a pixel wide in a panel is fainter.

Occlusion's passes and the whole frame, in ms at 2560 x 1440 in Release, everyday against fine (2026-12-30). Medians of three runs of 300 frames, on a quiet machine for the RTX 5060 Ti. All of its but the corridor by rays are of a later build, with the probes filled in two steps and the shadows of far hills.
The rooms are `scene/two-rooms.yaml`.

| View | 5070 Ti: occlusion | Frame | Frame without | 5060 Ti: occlusion | Frame | Frame without |
| --- | --- | --- | --- | --- | --- | --- |
| The corridor, by rays | 0.52, fine 1.65 | 3.42, fine 4.55 | 2.92 | 0.98, fine 3.24 | 6.29, fine 8.56 | 5.34 |
| The lounge, by rays | 0.30, fine 0.80 | 7.51, fine 8.01 | 7.21 | 0.56, fine 1.57 | 14.47, fine 15.47 | 13.90 |
| The lounge's plants, by rays | 0.37, fine 1.04 | 6.61, fine 7.31 | 6.28 | 0.69, fine 2.00 | 12.90, fine 14.29 | 12.18 |
| The ground sample, by rays | 0.22, fine 0.62 | 2.46, fine 2.86 | 2.23 | 0.43, fine 1.24 | 4.24, fine 5.05 | 3.79 |
| Its wood | 0.26, fine 0.61 | 3.88, fine 4.24 | 3.61 | 0.45, fine 1.03 | 6.68, fine 7.23 | 6.20 |
| The corridor, no ray tracing | 0.26, fine 0.59 | 2.12, fine 2.46 | 1.88 | 0.44, fine 0.96 | 3.80, fine 4.33 | 3.38 |
| The ground sample, no ray tracing | 0.18, fine 0.44 | 2.76, fine 3.02 | 2.57 | 0.32, fine 0.74 | 4.91, fine 5.33 | 4.58 |

Of 255 levels, a still frame of the rooms is 0.3 to 0.8 off the fine one in the mean, and one pixel in twenty thousand at most is over 24 off. As the camera moves, a frame changes from the last no more than a fine one does.

#### Ambient occlusion by rays

Four short rays a pixel, from the prepass's depth and normal, through the same blur to the
same image (J46). `ssao.frag` is built a second time with `RAY_QUERY`, as `ssao_rays`.

- **The path** is `DevicePaths::rayOcclusion`, on the ray-tracing path: `--ray-occlusion` and
  `--no-ray-occlusion`, or the setting `render.rayOcclusion`, and off on a CPU device without the first, as
  [the sun's shadows by rays](rendering.md#sun-shadows-by-rays) are. It says how ambient occlusion is found,
  not whether: that stays `--ambient-occlusion`'s. The log says which a frame has as that changes, and why;
  `FrameStats::rayOcclusion`, the Renderer panel and the benchmark's report say it too.
- **Its look is the samples'.** The rays are as long as the samples reach, 2 m, with the same cut-offs. What
  one hits counts by `(1 - d²/r²)⁵`, times `kAoRayStrength`, fitted so that a floor before a wall is as
  dark as the samples make it, over the directions it may be seen from (a render suite test holds it). The
  same number is the power of what is left, so one is enough.
- **Where it differs.** What is off the screen or behind something occludes. Nothing in front of a surface and
  far from it does, so there are no haloes, and no black patches where a surface turns away from the camera.
  Contacts and narrow gaps are darker, and thin things occlude by what they are. A flat face whose vertices'
  normals are bent is no darker for it. Far corners, which the samples lose, keep a thin line.
- **The rays' directions** are one set of 64, spread as a cosine is over the hemisphere, that a 4 × 4 of
  pixels shares out, so the blur over the same 4 × 4 adds up each once. A pixel's own four are about a
  quarter turn apart. They are the same every frame, so a still camera's image is still. Close by a point of
  contact the 64 show as faint spokes.
- **Where a ray starts.** Off the triangle's plane, found from the neighbouring pixels' depth, by how far the
  triangles traced may stray from those drawn (as [a shadow ray](rendering.md#sun-shadows-by-rays) does) and
  a pixel's breadth, by the draw the prepass's object ID names. A direction that would go into that
  plane is mirrored out of it. A ray is stopped by either side of a triangle, so one that starts inside
  a neighbour, where the two touch, is dark and does not leak.
- **What occludes** is [what is traced](rendering.md#ray-tracing), figures as they are posed, but not bodies: a
  planet's surface is not a corner at 2 m. An instance the geometry budget leaves out is occluded and
  occludes nothing.
- **What is cut out** ([J59c](characters.md#j59c-alpha-tested-geometry-for-ray-queries)) is not looked into, as [the other rays](rendering.md#rays-through-cut-outs) do, which
  close by hair took more than half the pass: each triangle of it, where no [micromap](rendering.md#opacity-micromaps) answers for it, stops two of the 4 × 4's sixteen pixels'
  rays, and the blur adds them up (`TraceOccluder`). The share, `kCutOutShare`, is one for every material, fitted to the
  access the looked-into cards of Betty's hair let in. The strands' own contrast is a little softer by it. A
  cut-out hit within a tenth of the radius ends its ray, since nothing nearer would be more than a twentieth darker.
  Every other ray passes by all that is cut out, and the rest are stopped the more by it (`kCutOutShareOfHalf`), unless
  [hair is cinematic](rendering.md#two-qualities-of-hair): the time goes on the way through the cards.
- **An everyday plant** ([J205](rendering.md#pot-plants)), any draw with a [leaf's](rendering.md#light-through-a-leaf) material and nothing cut out, is passed by for every other ray, and what the rest meet of
  it counts twice (`kPlantCounts`), so the earth under a pot's leaves is as dark. The plant's own pixels take the samples of the screen in place of rays (`PassedBy`): a ray that starts among leaves
  crosses the bounds of hundreds. With `render.plants` at `high`, as `--best` has it, every ray meets them, and their pixels trace theirs. What the GPU places, as a wood's trees, is met by every ray at both levels.
- **What it adds.** The [structures](rendering.md#ray-tracing) are built and held in every frame with ambient
  occlusion on, those with no sun and no light that casts too, which built none before. The pass takes longer
  than the samples' where surfaces fill the frame from close by
  ([measured](dense-geometry-and-ray-tracing.md#performance-budgets)).

The reference views `traced-occlusion-everyday` and `traced-occlusion-everyday-rays` are of the everyday level; the rest that show the occlusion alone are fine. The views `post-rays`, `kit-occlusion`, `traced-occlusion` and `eye-occlusion`, each of these
three with its `-rays`, are of both kinds.

### Bloom

Bloom spreads a little of the frame's light about bright things, as a lens does. It is Jimenez's
chain (2014). Five levels below the frame, each half the size of the one above
(`Render::BloomExtents`), are filtered down in turn by thirteen bilinear taps as five overlapping
boxes. The first step weighs each box by the inverse of its brightness (Karis's weighting), so a
star or a glint spreads no more light than a few pixels would. The chain then comes back up, each
level adding a tent filter of the one below.

The top level holds the sum of all five levels. The output pass mixes it with the frame by the
bloom's strength *s*, over the levels: `frame × (1 − s) + top × s / 5` (`ApplyBloom` in
`post.glsl`). Nothing gets brighter for being blurred: what bright things spread is taken from them.
There is no threshold, since light in a lens has none. The strength is 0.04 by default, set by
`--bloom <0..1>` or live by `IRenderer::SetBloom`; 0 turns it off. A pixel the stencil marks as
unprocessed has no bloom added.

### Masks

Some passes must treat some pixels differently: keep post-processing off an in-world display, or
outline one shape. The stencil gives each pixel a byte for that, beside the float depth reversed-Z
needs (`D32_SFLOAT_S8_UINT`).

Every opaque draw writes its stencil byte, whatever was there (`Render::StencilBits`). Draws that
differ in it cannot share a batch (`BatchKey::stencil`). A mesh takes its nearest mask and outline,
its own or an ancestor's.

| Bit | Constant (`render/PostProcess.h`) | Set by | Used for |
| --- | --- | --- | --- |
| 0 | `kStencilCockpit` | `MaskComponent::cockpit` | The cockpit the camera sits in; outlines are not drawn over it |
| 1 | `kStencilOutlined` | An `OutlineComponent` on it or an ancestor | The selected line's edge test |
| 2 | `kStencilUnprocessed` | `MaskComponent::unprocessed` | Left as shaded: no bloom, no outline, as a display drawn in the world wants |
| 3–7 | `kStencilGameShift` | `MaskComponent::game` (0 to 31) | The game's own passes |

The depth and the stencil are separate resources in the pass list, each with its own layout (the
device's `separateDepthStencilLayouts`, which the renderer requires). So ambient occlusion can read
the depth while the post passes test the stencil. Both are copied as the opaque pass ends (`depth-copy`), and the post passes test the
copied stencil read-only, so the hardware skips masked pixels before shading them.

### Outlines

A game outlines what the player selects or targets. An `OutlineComponent` outlines a mesh and every
mesh under it as one shape. Both styles are measured in pixels, so they read at any distance:

- **Selected:** a line one pixel wide just outside the shape. A pixel gets it if it is not outlined
  but has an outlined neighbour, by their object IDs. Its colour is the outline named by that
  neighbour's ID.
- **Targeted:** a soft glow that fades as a square over its `width`, up to 24 pixels
  (`kMaxOutlineWidth`). It is found by Rong and Tan's jump flood (2006). The targeted shapes' pixels
  are *seeds*. Five steps, with strides from 16 down to 1 pixel, give every pixel within 31 pixels
  its nearest seed. So the glow's 24 pixels fall well inside the flood's reach.

One pass draws both over the frame: the line covers what is there, the glow adds to it. It tests the
stencil, so the hardware skips the outlined shapes' opaque pixels, the cockpit and the unprocessed
pixels; a transparent part's pixels, whose stencil is the surface's behind them, it leaves by their
ID.

**Object IDs.** The depth prepass writes each pixel's object ID; no material program has to know of
it. The ID packs the draw's index plus one in its low 16 bits and the outline's index plus one in
the 8 bits above (`Render::ObjectId`). So a frame tells apart up to 65,535 draws (`kMaxObjectIds`)
and 255 outlines (`kMaxOutlines`); past those, the ID is 0, as the sky's is. The ID is stored as a
whole number in a float target, exact to 2²⁴.

A transparent part of an outlined shape, such as a canopy, is not in the depth, so after the opaque
surfaces the prepass lays its ID over theirs where it is in front of them, in a rendering of the IDs
alone (the `object_id` program), furthest first, so the outline runs round it too. It writes no
depth and no normal, which ambient occlusion reads of the opaque surfaces. A rendering of its own,
since on lavapipe a pipeline that kept the normals, by its write mask or its blend, lost its ID
writes as well. The `canopy` [reference frame](build-and-gates.md#reference-frames) holds it.

The shell outlines what the player picks (`Application::MarkScene`). It is selected by default, and
targeted when the game's `PickIn` says it is targeting (`app/Game.h`). The cockpit and unprocessed
marks are the game's to set.

### Depth of field

A [sequence](animation.md#sequences)'s shot may draw as a camera's lens does: sharp at a distance,
blurred before and behind it. A shot names its lens as a cinematographer sets one: an `aperture`,
the f-number, and a `focus` in metres, or, left out, the distance to what it looks at. The lens is a
camera's with a full-frame sensor, 24 mm high (`kDofSensorHeight`), whose focal length gives the
frame's vertical field of view: 33 mm at 40 degrees. So f/2.8 focused at 5 m blurs a point at
infinity to a circle 3.5 pixels across on 1080 lines, as such a camera does; a narrower field of
view, a wider aperture or a nearer focus blurs more.

The lens is one a real camera has, and no other is drawn. The f-number is from f/0.7, Zeiss's
Planar 50 mm, the fastest lens a film was shot through, to f/64, a large-format lens's smallest
stop; the focal length from 9 mm, the widest rectilinear full-frame lens, to 1200 mm, the longest
sold, a vertical field of view from about 106 degrees to 1.15; the focus from two focal lengths, a
macro lens's at life size, to 10⁹ m, past which the circle at infinity is under a thousandth of a
pixel on 4320 lines (`Scene::kLeastFNumber` and the rest, in `scene/Sequence.h`). A sequence's
loader refuses a shot's aperture or focus outside them. The field of view, and a focus left as the
distance to what the shot looks at, are known only as the frame is drawn, so the renderer checks
the whole lens then (`Post::LensSupported`): a frame whose lens is outside them is drawn sharp, and
the log says why as it is first refused. A focus on a target past 10⁹ m is no error: it is drawn
as 10⁹ m (`kDofFarthestFocus` in `post.glsl`), which is focused at infinity to the eye. Within them every factor of the circle is finite, and the
render suite holds the circle at the range's corners to a double-precision thin lens's, within a
hundredth of a pixel or 10⁻⁴ of it, the focus itself under a hundredth.

The circle is a thin lens's. A point at view depth *d*, with the lens of focal length *f* focused
at *s* and stopped to *N*, blurs to a circle `f² / (N (s − f)) × |1 − s / d|` across on the sensor
(`DofLens` and `DofRadius` in `post.glsl`); the depth's reversed z gives *s / d* as
*s* × depth / near. The lens is kept as three factors, `f² / N`, `1 / (s − f)` and
`s / (s − f)`, multiplied by the depth's term last. There is none at the focus; behind it
the circle grows towards the one at infinity, which the sky has, and before it without bound, to a
radius of 16 pixels (`kDofMaxRadius`). Six passes draw it:

- **`lens-layers`**, at the frame's size, after the temporal resolve: [what is transparent](#what-is-transparent) drawn again for its depth alone.
- **`depth-of-field-circles`**, at half the frame's size, after the outlines: the frame's colour and its circle, signed, below zero before the focus.
  Of the four pixels each stands for it takes the nearest, so a wire a pixel across is not lost, and those blurred as it is (`DofAlike`).
- **`depth-of-field-tiles`**, a texel to 16 × 16 pixels: the widest circle of what is before the focus in the tile and the eight round it. No circle
  is wider than a tile, so nothing that reaches a pixel is missed, however thin, and a tile that nothing reaches gathers nothing.
- **`depth-of-field`**, at half the frame's size, 32 taps on Vogel's spiral, into two images. The first is each pixel's own blur, over its own circle:
  each tap counts as far as its own circle reaches the pixel, so a sharp surface in front does not smear over what is blurred behind it, and what is nearer by
  more than two pixels of circle does not count (`DofSpreads`). The second is the near field: over the tile's reach, how much of the pixel is covered by the surfaces
  before it, each of whose pixels a lens spreads over its own circle (`DofNearCover`), and their colour. A pixel that is itself before the focus is of the near field by the
  share of its circle its surface fills, and the first image has there what is guessed to be behind it, from round about, the nearest by far the most, so it goes on from what is sharp beside it, and the brightest the
  least, so a lamp beside a wire is not seen through it. The near field is drawn into bloom's first level, which bloom has not reached yet.
  Two by two, neighbours share out a spiral of 128 taps.
  The render suite holds the cover of an edge to a disc's blur of it, half at the edge and none past the circle, and of a strip two pixels wide to its area in the disc.
- **`depth-of-field-mix`** lays both over a copy of the frame: the first by each full-size pixel's own circle, from none at a radius of half a pixel
  to the blur alone at one and a half (`DofBlend`), and the near field over that by its cover. Of each it takes the mean of nine samples,
  as far apart as the circle is wide (`DofFillSpread`), which fills in between the taps: a small bright light is a filled disc and not a ring of dots.
  An edge in focus keeps the frame's own pixels. A pixel the stencil marks as unprocessed is left
  sharp. The copy is the one the particles that are light alone are drawn over, since the frame itself is what temporal
  anti-aliasing goes on from; bloom and the output pass read it in the frame's place.

On an RTX 5060 Ti at 2560 × 1440, over the lens bench and with other work on the machine, all of it is about 0.77 ms, of which `lens-layers` is 0.24, and 0.19 ms more
than the blur by opaque depths alone took: cheap enough that there is one level of it.

The shell gives the renderer the playing sequence's lens each frame (`IRenderer::SetDepthOfField`):
its focus, its f-number and how much of its blur is shown. That amount is blended as the camera is:
in over the first shot's blend, out over the blend out, and between a shot with a lens and one
without, the share of the blend that is the shot with one; between two lenses the focus and the
f-number are blended. Outside a sequence the amount is 0, no pass of it records anything and what follows reads the frame, so the frame is the same to the bit. The render suite holds the arithmetic to
a 50 mm lens at f/2 worked by hand, and the `depth-of-field` reference frame draws the far field: the
test content's focus sequence, a 15-degree lens at f/1.4 on the orbit scene's shuttle, sharp, with
the station and Ostra behind it blurred. The `depth-of-field-near` frame draws the near field: the
near sequence's 40-degree lens at f/0.7 on the post bench's wall, the top crate before it spreading
its blur past its silhouette. The `lens` frame draws the lens bench (`scene/lens.yaml`): what is transparent on both sides of the focus,
lamps behind it, and two thin rods before it.

#### What is transparent

It lays no depth, so `lens-layers` draws it again, back to front, with a program that leaves its own depth and how much
that counts (`include/lens_layer.glsl`, each program's `_lens` variant), one blended over another as their colours are. It takes the
image the frame's motion was in, which nothing reads after the resolve. A second target beside the colour would
have spared the second draw, but every such draw blends by two outputs, what it adds and what it lets through, and a device that
does so has one target.

What counts is the more of how much a draw covers and its share of the pixel's light, what is behind it taken for middle grey
(`DofLayerCounts` in `post.glsl`). Below a quarter the pixel is blurred by the circle of the surface behind, from three quarters by the
transparent draw's, and between them by a radius between the two (`DofLayeredCircle`): of the radii and not of the depths, since smoke
before the focus and a wall behind it, mixed by depth, would come out sharp.

| What | The depth it counts by |
| --- | --- |
| Glass (`glass`) | The pane's, by what it reflects and gives out. Its tint does not count: what is seen through dark glass is still what is behind it |
| A refractive surface (`mesh`'s transmission) | Its own, by its own light and by as much as it is rough, since what a frosted pane scatters is seen at the pane. What a clear one shows counts by the surface behind |
| A blended surface, and the fringe of hair | Its own, by its coverage |
| Smoke | Each puff's middle plane, by its cover, the nearer over the farther |
| Sparks and other light | Each particle's, by its light |
| A flame with a picture | The picture's plane, by its light and its cover |
| A flame with depth | The mean depth of the light along the pixel's ray |
| A ribbon | The strip's, by its light and its cover |
| Haze, light shafts and fog placed by hand | The surface's behind them. Their light is spread over all the way there and has no edge of its own: the edges seen in it are the surface's, and by a depth half way a hill in focus would be blurred by the air before it |
| A game's own program | Its own if it has a `_lens` variant beside it; without one, the surface's behind it, and a debug line says so |

A pixel has one colour and is blurred by one circle, so where a transparent draw counts for the most, what is seen through it is blurred
with it, and a pane that counts for little is not blurred itself.

### Motion blur

What moves over the screen while a camera's shutter is open is drawn along its way. A sequence's shot asks for it by `shutter`, the share of
the frame the shutter is open for ([animation](animation.md)): a film camera's is half. In play it is the player's to turn on, by
`render.motionBlur`, `--motion-blur` or `IRenderer::SetMotionBlur`, with a shutter of a half (`kPlayShutter`), and off as it comes; a shot with a wider one
keeps its own. It follows what the [prepass](rendering.md#the-depth-prepass) says each pixel moved by, so by a camera that turns and by a thing that does.

**Its place** is after depth of field and before bloom. A lens chooses each pixel's circle by the depth at that pixel, so it needs a frame in which each thing is still where
its depth is: were the shutter first, the streak of a truss in focus would lie over pixels whose depth is the far wall's, and be blurred again as the wall is, with a seam along
the truss's edge. Both come before bloom, so that a lamp glows as the streak it is drawn as.

| Pass | Does |
| --- | --- |
| `motion-sweeps` | At half the frame's size, how far each pixel sweeps to each side of its middle (`SweepOf`), and its depth, of the nearest of the four pixels it stands for. Before `lens-layers`, which draws over the image the motion is in |
| `motion-tile-sweeps`, `motion-tiles` | The longest sweep of each tile, and then of it and the eight round it. A tile is as wide as the longest sweep there is, a thirty-second of the frame's height to each side, so nothing that reaches a pixel is missed, and a tile where nothing moves is passed by |
| `motion-blur` | At half the frame's size, into two images: a pixel's own blur, 8 taps along its own sweep; and what passes before it, 8 along its tile's, each counted for as much of the time as its surface is over the pixel (`SweepCover`) |
| `motion-blur-mix` | Both over the frame, at its own size: the blur by how far the pixel sweeps, from none at half a pixel, and what passes over that |

**What stands still before a thing that moves stays clean.** A tap of something nearer than the pixel, that moves apart from it, never counts in the pixel's own blur, and one of
something behind it never counts as passing before it (`SweepBefore`). What moves with the pixel is blurred with it whatever its depth, as the picture it is. Behind a thing that moves there is
nothing to be seen but what is round about it, which its own blur takes in as it leaves the pixel.

The sweeps are longer than the taps can fill, so four neighbours share out four times as many (`SweepTurn`), and the mix takes the mean of four pixels along the sweep, which has each share once.
A sweep of up to eight pixels of the half-size image each way has no gaps, and its taps are not shared out. At an edge the mix takes only
the half-size pixels of the same surface as its own, by how near they are.

**Not blurred:** the first frame, a [cut](#what-a-cut-is) or a change of view, a screen's view, the debug views, and what the stencil marks as unprocessed. **A recording of many samples**
has the shutter's blur by itself, as [the mean of its frames](recording.md#many-drawn-for-each-written), and this one is left out of it: the two never add. With `--samples 1` it is
drawn as in play. Transparent draws and particles have no motion of their own and are blurred as what is behind them is.

On an RTX 5060 Ti at 2560 × 1440 with the whole frame moving, and other work on the machine, its passes take about 0.39 ms, 0.18 of it the mix, and the copy of the frame they are laid over 0.06, which is
shared with depth of field and sparks. There is one level of it, as of depth of field. The best there is is the recorder's.
Off, no pass of it records anything and the frame is the same to the bit.

### Lens flares

A bright light in a camera's lens is mirrored between its glasses. A shot has them by `flares`, how strong they are from 0 to 1, and a camera of the scene by the same field ([scene](scene.md#camera-rigs)):
a lens belongs to a camera, a security camera's or a film's, never to a pilot's eye, so they are off as they come and are no setting of the player's.

`flare-bright` takes, at an eighth of the frame's size, what of the light is past four of the display's whites (`FlareLight`), over every pixel, so a light half behind a wall
flares by half. `flare-discs` spreads each to the disc of the lens's opening. `lens-flares` makes of them:

- five **ghosts**, on the line from the light through the frame's middle, each of its own size and colour, red and blue a little apart;
- a **halo**, a ring about the light, red without and blue within;
- a **streak** across, blue as a coated wide lens's.

`lens-flares-up` adds that to the light bloom has spread, so the output pass lays it over the frame with bloom's, after both blurs, and not over what the mask says is unprocessed: a cockpit's screens stay
clean. **Nothing pops.** A light is followed by what of it is in the frame, so it fades as something comes before it, and one near the frame's edge
fades before it is there (`FlareWithin`). A light out of the frame does not flare, and with bloom off nothing does.

On an RTX 5060 Ti at 2560 × 1440 the four take about 0.12 ms.

The bench of both is `scene/shutter.yaml` with the sequence `shutter`, which the `motion-blur` and `lens-flares` [reference frames](build-and-gates.md#reference-frames) draw.

### Colour grading

A colour grade gives a scene its look. It is a 3D table, from 2 to 65 entries a side, read from a
`.cube` file (`Render::ReadCubeLut`, `render/ColourGrade.h`). A scene has at most one
(`Scene::ColourGradeComponent`), with a `strength` from 0 to 1 mixing the graded colour with the
ungraded, and a `blend`, in seconds, over which a change of its table or strength is cross-faded.

The output pass applies it after the tonemap, before the fade, the letterbox bars and the UI. It
looks the table up with the displayed colour encoded sRGB: what a screenshot holds and what a
grading tool shows. So a grade made in Resolve or Photoshop from a capture of the frame grades the
frame the same way. The `graded` [reference frame](glossary.md#reference-frame-image) checks this:
the orbit scene graded by `grades/cold-light.cube` is held to its ungraded capture put through the
table on the CPU (`Render::SampleLut`). The device's trilinear filter samples the table at its
texels' centres (`LutCoordinate` in `post.glsl`), which the render suite holds to the CPU lookup.

The table is a [resource](files-and-mods.md#resources), parsed on the I/O worker and uploaded as a
3D image of half floats; a reload is uploaded over the old one. Nothing waits for the queue: the
table is staged, and the next frame's command buffer copies it in before its passes. The output pass
has a descriptor set for each frame in flight, so a frame names its new tables in its own set while
the frame before still reads the old ones from the other, and a table replaced waits out the frames
in flight before it is freed. Until the table is in, and without one, the grade's strength is 0 and the frame
is shown as tonemapped. A table that fails to load is logged once as a warning.

**Blending grades.** The output pass holds three tables: the scene's "from" (descriptor binding 3)
and "to" (binding 4), and the sequence's own (binding 7). It shows `mix(scene(c), grade_seq(c), w)`,
where `scene(c)` is `mix(grade_from(c), grade_to(c), t)`, each `grade_X(c)` being the colour mixed
with the table's lookup by that table's strength, and `w` is the sequence's weight; with `t` of 1,
no "from" and no sequence it is the grade above, to the bit. The strengths, `t` and `w` ride the
push constants (`output.frag`'s `settings.w`, `frame.y`, `frame.z` and `sequenceGrade`);
`Render::BlendGrades` is the scene's arithmetic on the CPU, which the render suite holds to the
cases. A "from" strength or a weight of 0 reads no table.

- **A scene's change of grade.** When the scene's table or strength changes and its `blend` is above
  0, the renderer moves the table shown to "from", uploads the new one as "to" and raises `t` from 0
  to 1 over `blend` seconds of the frame's own time, linearly. A change of strength alone uploads
  nothing: mixing two strengths of one table is that table at the mixed strength, so "to"'s strength
  moves over the blend with `t` held at 1, and the pass reads one table. The old grade keeps showing while the new table loads. A grade with no `blend`
  changes at once, and a reload of the same table is uploaded over it, never blended. A scene's
  first grade blends from no grade, and one taken away fades to none over the blend it had. A grade
  changed again part-way through a blend between two tables blends on from what was shown: the two
  tables' mix at that moment is baked on the CPU into one table, at the finer of their sizes, and
  uploaded as "from" at strength 1. On one grid the bake is exact, since mixing two trilinear lookups
  is the lookup of the mixed entries; across two sizes the coarser is resampled.
- **A sequence's own look.** A [sequence](animation.md#sequences) may name a grade; the shell gives
  it to the renderer each frame with the sequence's weight (`IRenderer::SetSequenceGrade`). The
  table is uploaded to the sequence's binding once it is in, and from a weight above 0 it is mixed
  over the scene's grade by the weight: in over the first shot's blend, out over the blend out, as
  the camera is. Another sequence's grade that takes over replaces that table alone. The scene's
  grade goes on under it: a cross-fade under way when the sequence arrives keeps its own time, a
  change while the sequence shows is blended to over the scene's blend, and when the weight is 0
  again the scene's grade is shown where its fade has got to, with no upload and no wait. The
  renderer's `GradeBlend` (`source/engine/render/src/GradeBlend.h`) holds these rules, which the
  render suite steps through frame by frame. The `grade-mix` reference frame draws all three tables
  at once: the post bench's scene grade half way from `cold-light` to `ember`, under the test
  content's `tinted` sequence's `verdant` at about half its weight.

## Using it

### A glass material

A material names the glass program and sets its tint. From
`source/test/content/materials/effects/glass-amber.material.yaml`:

```yaml
version: 1
program: glass
parameters:
  - name: tint
    value: [0.95, 0.62, 0.18, 1]
  - name: surface
    value: [0.02, 0, 0, 0]
```

A mesh in a scene uses it as any material (`source/test/content/scene/effects.yaml`):

```yaml
  - id: amber-pane
    parent: bench
    transform:
      translation: [-1.8, 0.4, -1.2]
      rotation: [0, 0.35, 0]
      scale: [1.4, 1.8, 0.02]
    mesh:
      shape: box
      color: [0.6, 0.4, 0.1]
      material: materials/effects/glass-amber.material.yaml
```

A new transparent program says so in its descriptor, as `assets/shaders/glass.program.yaml` does
with `blend: Transparent`, and writes its second output for the transmissive blend.

### A particle emitter

An engine's plume, light alone, stretched along its path (`source/test/content/scene/effects.yaml`).
The entity is turned so its -Z points along +X:

```yaml
  - id: nozzle
    parent: bench
    transform:
      translation: [3.4, -1.6, 0.5]
      rotation: [0, -1.5707963, 0]
      scale: [0.25, 0.25, 0.25]
    particles:
      rate: 300
      lifetime: 0.6
      lifetimeJitter: 0.3
      speed: 9
      speedJitter: 0.3
      spread: 0.07
      radius: 0.06
      drag: 1.5
      size: [0.35, 0.9]
      stretch: 0.03
      color: [0.55, 0.75, 1, 0.7]
      colorEnd: [0.25, 0.35, 1, 0]
      capacity: 256
      seed: 3
```

The same file has lit smoke (`opacity: 0.6`, `albedo: [0.55, 0.55, 0.56]`, no light of its own),
which its opacity sorts, and sparks (many nits in `color`'s alpha, a short `stretch`). A
mist that fades into the deck and the wall it meets adds `soft: 0.5`
(`source/test/content/scene/particles.yaml`). Every field, its unit and its
default are in `Scene::ParticleEmitterComponent` (`scene/Components.h`).

A game fires a burst by counting pulses up. From `source/engine/render/tests/ParticleTests.cpp`, an
inactive emitter with a burst of 5, pulsed twice, makes ten particles in the next frame:

```cpp
ParticleEmitterComponent emitter;
emitter.rate = 30.0f;
emitter.burst = 5;
emitter.capacity = 100;
// ...
emitter.active = false;
emitter.pulses = 2;
auto draws = Step(pool, {At(1, emitter, {})}, 1.0);
CHECK(draws[0].gpu.slots.w == 10u);
```

Sparks need no code where a cue has their moment. The dying tube of `source/test/content/scene/hall.yaml` throws a shower each time it
strikes:

```yaml
    particles:
      active: false          # nothing but the bursts
      burst: 110
      burstOn: tube.strike   # the light's own cue, as its sound: tube
      frame: hall            # upright, whatever they are thrown from
      pull: [0, -9.81, 0]
      landing: bounce        # off the deck, and the crates
      stretch: 0.03
      color: [1, 0.75, 0.42, 45000]
      colorEnd: [1, 0.1, 0.01, 60]
```

### A particle with a picture

With a sheet of your own, the least is a material and one line. Eight frames across and eight down, all 64 played once over each particle's life:

```yaml
# materials/effects/puff.material.yaml
version: 1
program: particle
parameters:
  - {name: sheet, value: [8, 8, 64, 0]}
textures:
  - {slot: color, path: textures/effects/puff-color.png}
```

```yaml
    particles:
      material: materials/effects/puff.material.yaml
```

The rest of the emitter is as any other's: its `opacity` and `albedo` for smoke, or the nits in its `color` for fire. The picture's transparency is the
file's alpha. A single picture needs no `sheet`. Then, each if it is wanted:

- **Light from one side:** a `mask` beside the colour, or alone, named `-mask.png` so that it is cooked as data.
- **Round and round:** the sheet's last number, as 0.5 for once in two seconds. The last frame has to lead into the first.
- **Not all alike:** `{name: turn, value: [3.14, 0.1, 0.5, 0]}` for smoke: any way round, turning slowly, half of them mirrored. Fire has a way up: `[0.06, 0, 0.5, 0]`.
- **In and out:** `overLife`, as the smoke of `source/test/content/scene/fire.yaml` has it:

```yaml
      overLife:
        - {at: 0, size: 0.6, color: [1, 1, 1, 0], opacity: 0}
        - {at: 0.12, size: 0.95, color: [1, 1, 1, 0], opacity: 0.12}
        - {at: 0.3, size: 1.5, color: [1, 1, 1, 0], opacity: 0.45}
        - {at: 0.5, size: 2.4, color: [1, 1, 1, 0], opacity: 0.6}
        - {at: 1, size: 3.8, color: [1, 1, 1, 0], opacity: 0}
```

A side of the texture has to divide by the frames along it, best into a power of two each. A sheet that cannot be played is refused with the
file named in the log: no frames, more than fit, a part of one, or a rate that is no number.

That scene is a camp fire and its smoke. `scripts/make-particle-sheets.py` made its sheets, in Blender 5.3.1.

### The colour of fire

A flame's sheet says how **hot** each place in it is, in the mask's blue, and holds no colour. The material says what a heat looks like, so one sheet is an
orange fire, a blue one or a green one, and a colour is changed by editing a line, with the game running:

```yaml
# materials/effects/camp-fire.material.yaml, after its sheet and its texture
heat:
  - {at: 0.1, kelvin: 1000, nits: 5}
  - {at: 0.35, kelvin: 1500, nits: 90}
  - {at: 0.65, color: [1, 0.38, 0.045], nits: 260}
  - {at: 1, color: [1, 0.62, 0.12], nits: 380}
```

- **`at`** is the heat, from 0, the flame's faintest edge, to 1, where it is hottest. Below the first stop its light falls away to none. Up to eight stops.
- **`kelvin`** is the colour a thing so hot glows with: 1,000 a dull red, 1,900 a candle's orange, 6,500 white. Or give a **`color`**, linear, for what
  is no black body's: a gas flame's blue, copper's green.
- **`nits`** is how bright. The emitter's own colour multiplies it, so `[1, 1, 1, 1]` there is the flame as the ramp has it, and its last number brings it in and out.
  Far above what the exposure shows as white, any colour goes to white: a torch's core should, a camp fire should not.
- **`heatEnd`** is a second ramp, for a particle as it ends; each goes from the first to it over its life. With `{name: heatSpread, value: [1, 0, 0, 0]}`
  each goes a share of the way of its own, from none to all, so that a few licks of a blue flame turn orange and the rest do not.
- **What it hides** is apart from what it gives out: the emitter's `opacity`, over the mask's alpha. A camp fire is thick with soot, 0.8, which also keeps flames
  that lie over one another from adding up to white; a gas flame is all but clear, 0 to 0.1.

**The light it throws** is an ordinary lamp. It names the flame's material, `flame: materials/effects/camp-fire.material.yaml`, in place of a `color`, and takes the flame's mean
colour (`Geometry::FlameColor`): the light of both ramps over the even heats, the low ones counting for more, its brightest channel 1. It is worked out once, as the scene is read, so
a ramp edited with the game running colours the lamp at the scene's next load. Its `lumens` stay its own. With `glowsWith: <the lamp>` the emitter's light goes with the lamp's
`animation`, so fire and walls swell as one.

[Fires of other colours](fire-colours.md) has the ramps of a torch, a jet, a wok's burner and a green fire, and how to make one's own.

A stop with neither a colour nor a kelvin, or both, stops that do not rise, a kelvin outside 800 to 40,000, or a light that is no number is
refused with the file named, and the flame stays as it last was.

### A flame round what it heats

The wok of `source/test/content/scene/fires.yaml` is `models/wok.glb`, and its flame was burnt round that model by `scripts/make-particle-sheets.py`
(`make_wok_fire`), in Blender. For another thing:

1. **Burn it.** Copy `make_wok_fire` under a new name: the model its `obstacle` takes, the cube's side in metres, where the thing's origin and the burner's ports are in it, and the drum that is
   kept of the cube, as narrow and low as holds the fire, since all of it is paid for. A thin wall is felt by the simulation at any thickness. No two ports are alike: where two even flames meet they stand as a flat sheet.
2. **Colour it**, a `heat` ramp as any flame's, with the sheet's `volume`:

```yaml
# materials/effects/wok-fire.material.yaml, before its texture and its ramp
parameters:
  - name: sheet
    value: [8, 8, 64, 0.35]
  - name: volume
    value: [4, 3, 0.7273, 0.09]   # 4 by 3 tiles are 48 levels; the height and the depth are shares of the width
```

3. **Place it** by the same measures: the emitter is the middle of the drum, turned to send up, its size the drum's width. One particle is the whole fire. Each lives a minute and the next comes in as it goes, so
   it burns for ever:

```yaml
  - id: wok-fire
    transform: {translation: [1.75, 0.92, 0], rotation: [1.5707963, 0, 0]}
    particles:
      material: materials/effects/wok-fire.material.yaml
      rate: 0.0167
      lifetime: 61
      lifetimeJitter: 0
      speed: 0
      radius: 0
      overLife:
        - {at: 0, size: 1.1, color: [1, 1, 1, 0], opacity: 0}
        - {at: 0.0164, size: 1.1, color: [1, 1, 1, 1], opacity: 0.93}
        - {at: 0.9836, size: 1.1, color: [1, 1, 1, 1], opacity: 0.93}
        - {at: 1, size: 1.1, color: [1, 1, 1, 0], opacity: 0}
      soft: 0.02
      capacity: 2
      warm: true
```

### Outlines and masks

From `source/test/content/scene/post.yaml`, a selected crate, a targeted pod (its child fin is
outlined with it, as one shape), and a lamp panel that post-processing leaves alone:

```yaml
  - id: crate-selected
    mesh:
      shape: box
    outline:
      style: selected
      color: [1, 0.75, 0.2, 4]
  - id: pod-targeted
    mesh:
      shape: icosphere
    outline:
      style: targeted
      color: [1, 0.15, 0.1, 3]
      width: 14
  - id: panel-unprocessed
    mesh:
      shape: box
      material: materials/effects/lamp.material.yaml
    mask:
      unprocessed: true
```

(Transforms and parents are cut here.) From C++, a game places an outline as the shell does in
`Application::MarkScene` (`source/engine/app/src/Application.cpp`):

```cpp
Scene::OutlineComponent outline;
outline.style = Scene::OutlineStyle::Targeted;
outline.color = {1.0f, 0.2f, 0.1f, 2.0f};
outline.width = 14.0f;
registry.emplace<Scene::OutlineComponent>(proxy, outline);
```

### A colour grade

The console's `grade <name> [strength] | off` grades the current scene. A bare name is a table in
`grades/`; a name with a `/` is a path. It sets the scene's grade on its active camera, so a scene
saved from the Scene panel keeps it. The `graded` reference view runs it at start-up
(`source/test/frames/views.txt`):

```
graded --scene $PWD/source/test/content/scene/orbit.yaml --run grade|cold-light
```

In a scene file, the entity's `grade` field holds the component's `lut` path, `strength` and
`blend` (seconds, 0 if left out; `Scene.cpp`'s reflection of `Scene.ColourGrade`):

```yaml
grade: {lut: grades/cold-light.cube, strength: 1, blend: 2}
```

A scene with more than one grade, or a grade without a table, with a strength outside 0 to 1 or a
blend below 0, is refused. The console's `grade` leaves the blend at 0.

`ReadCubeLut` refuses a 1D table, a size outside 2 to 65, a domain other than 0 to 1, the wrong
number of entries, or anything not a finite number, and names the file and the line
(`source/engine/render/tests/ColourGradeTests.cpp`).

### Switches and checks

The effects' [arguments](app-shell.md#the-command-line) and [console
lines](app-shell.md#the-console) are the app shell's. The test content has a bench for each half,
`scene/effects.yaml` (glass, plume, smoke, sparks) and `scene/post.yaml` (occlusion, both outline
styles, an unprocessed panel, a blinking beacon), which the `effects`, `post` and `graded`
[reference frames](build-and-gates.md#reference-frames) hold, `scene/particles.yaml` (sorted
smoke, soft and hard mist), which the `particles` frame holds, and `scene/canopy.yaml` (a glass
canopy in each outline style's shape), which the `canopy` frame holds.

## Limits and open work

- Temporal anti-aliasing: a blended draw or lit smoke moving over what is behind it may trail, held only
  by the resolve's bounds; an edge that lies along the pixels may blink where a refractive surface magnifies it,
  and so may two faces in one plane, the jitter choosing between them; far off, a hard cut-out's holes fill and its strands go
  ([J59d](kanban/03-done/characters/p6-ft-j59d-the-alpha-dither-with-j49.md)); a sequence's cut between two shots under a kilometre apart is not known as one, and
  is left to the depths and the bounds.
  Small lettering is softer while the view moves, and a thing that moves past a still mirror is not followed in it
  ([J49a](kanban/03-done/geometry-and-ray-tracing/p6-ft-j49a-motion-history-and-temporal-aa.md)).
- A transparent surface [tints light](rendering.md#coloured-shadows) only where shadows are by rays, and with a hard edge.
  Particles are sorted within an emitter, not across emitters, which are sorted by their bounds'
  centres among the transparent draws: [particles](#particles). Blended draws are sorted by their centres, not their surfaces, so two that
  interleave can be drawn in the wrong order where they cross: [blended surfaces](#transparency). Mist behind hair, of an
  emitter that reaches about it, veils its loose strands as if it were before them.
- A particle's picture: two frames mixed show a fast thing twice, faintly, as nothing says how it moved between them; its smoke casts no shadow; where its
  middle is off the screen it takes the lamps of the nearest place on it; and a sheet refused for its texture is looked at again once
  its material is saved, not the texture: [particles with pictures](#particles-with-pictures).
- Refraction reads the opaque surfaces alone, not the transparent draws behind; the way through a
  volume is not bent again on its way out, and its thickness is the material's in metres, which a
  transform that scales the model does not scale; a local light lets through from where the surface
  is, not from where the light leaves the volume: [refraction](#refraction).
- No pick from the object IDs; the UI is not under a mask: [J25](kanban/01-to-do/rendering/p4-ft-j25-the-post-chains-leftovers.md).
- Depth of field blurs a pixel by one circle, so what is seen through dense smoke or a bright reflection is blurred with it, and what lies behind
  a blurred thing in front is a guess from round about it: [depth of field](#depth-of-field).
- Motion blur gives a pixel one sweep, and takes one direction for all that passes over it: where two things cross before it, in one tile, the slower is blurred along
  the faster's way. It is a straight line, so a blade that turns far in one frame is not blurred along its arc. Shadows and mirror images are blurred as the surface they are on: [motion blur](#motion-blur).
- Lens flares are of what is on the screen: a sun just out of the frame gives none: [lens flares](#lens-flares).
- Rendering items not yet placed: [J27](kanban/01-to-do/rendering/p4-ft-j27-rendering-not-yet-placed.md). A draw's own glow is [rendering's](rendering.md#a-draws-own-glow).
- Screen-space reflections are out by decision, not open work.

## Decisions

The settled choices are in [decisions](decisions.md#transparency-particles-and-post-processing).
Clustered forward rendering, which the transparent draws' lighting relies on, and the stencil and
object ID buffer are under [Rendering](decisions.md#rendering).

## Source

| Where | What |
| --- | --- |
| [`source/engine/geometry/include/jettison/geometry/Material.h`](../source/engine/geometry/include/jettison/geometry/Material.h) | `ProgramBlend`, a program's descriptor |
| `source/engine/render/include/jettison/render/DrawBatches.h` | `BuildBackToFront`, the transparent order |
| `source/engine/render/include/jettison/render/Particles.h` | `ParticlePool`, and `particles.glsl` as C++ |
| `source/engine/render/include/jettison/render/Temporal.h` | Temporal anti-aliasing: the jitter, a camera's jump, what the prepass reads of the last frame, and `temporal.glsl` |
| `source/engine/render/include/jettison/render/PostProcess.h` | Stencil bits, `ObjectId`, `BloomExtents`, and `post.glsl` as C++ (`Render::Post`) |
| `source/engine/render/include/jettison/render/ColourGrade.h` | `ColourLut`, `ReadCubeLut`, `SampleLut`, the loader |
| `source/engine/render/include/jettison/render/IRenderer.h` | `SetAmbientOcclusion`, `SetBloom`, `SetDepthOfField`, `SetMotionBlur`, `RendererOptions` |
| `source/engine/scene/include/jettison/scene/Components.h` | `ParticleEmitterComponent`, `OutlineComponent`, `MaskComponent`, `ColourGradeComponent` |
| `source/engine/render/src/vulkan/Renderer.cpp` | The passes, their order and recording |
| `assets/shaders/` | `glass.frag`, `particles.comp`, `particle.vert`/`.frag`, `particle_picture.frag`, `particle_volume.vert`/`.frag`, `ssao*.frag`, `bloom_*.frag`, `outline*.frag`, `depth_of_field*.frag`, `motion_blur*.frag`, `flare_*.frag`, `lens_flares.frag`, `output.frag`, `include/post.glsl`, `include/particles.glsl`, `include/particle_landing.glsl`, `include/particle_sheet.glsl`, `include/particle_volume.glsl`, `include/particle_heat.glsl`, `include/puff_light.glsl`, `particle_ribbon.vert`/`.frag`, `include/ribbon.glsl`, `include/lens.glsl`, `include/lens_layer.glsl` |
| `source/engine/render/include/jettison/render/Debris.h` | `DebrisChips`, the pieces told apart and turned |
| `source/engine/render/tests/` | `DrawBatchTests`, `ParticleTests`, `PostProcessTests`, `LensTests`, `ColourGradeTests`, `GradeBlendTests` |
