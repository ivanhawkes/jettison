# MetaHumans: what our shaders must match

What Unreal 5.8 does to draw a MetaHuman's skin, eyes and hair, read from its shaders, renderer and
MetaHuman plugin (the 5.8.4 install, 2026-12-06), and what Jettison's shaders need to match it. Epic's
code is read for its principles only and never copied: our shaders are written from what this
document records, with its published sources ([Sources](#sources)). Paths are under the install's
`Engine/`: `Shaders/Private` is `S/`, the renderer's C++ `Source/Runtime/Renderer/Private` is `R/`,
and the MetaHuman plugin `Plugins/MetaHuman/MetaHumanCharacter` is `MHC/`.

The work it bears on is [characters](characters.md)' skin, eyes and hair (J58, J59, J80, J105).

## What a MetaHuman is made of

MetaHuman's materials are legacy G-buffer materials; with Substrate on, Unreal converts them, and the
converted ones use the same profile data and, for skin, eyes and hair, the same shading. So the legacy
models below are what to match, whichever path a project has on.

| Part | Material | Shading model and blend |
| --- | --- | --- |
| Head and body, every level | `M_skin_unified_baked` | Opaque, Subsurface Profile (`SSP_skin_unified`); at level 4 and below "simple shading", Default Lit with no subsurface |
| Teeth | `M_teeth_unified` | Opaque, Subsurface Profile (`SSP_teeth_unified`) |
| Eyeballs | `M_eye_eyeball_unified` | Opaque, Eye (`SSP_eye_unified`) |
| Tear line (`eyeEdge`) | `M_eye_lacrimal_fluid_unified` | Translucent, lit, a tear normal map, pushed towards the camera against z-fighting |
| Eye occlusion (`eyeshell`) | `M_eye_occlusion_unified` | Translucent, unlit, before depth of field: a darkening drawn from soft rings and a 16-tap blur of scene depth, not geometry |
| Lashes | `M_Eyelashes_Cards` | Translucent, two-sided, lit (not Hair), coloured by melanin |
| Hair and brow cards | `M_hair_v4` (`MI_Hair`), `M_hair_unified` with "Use Cards" | Masked, two-sided, Hair, dithered for temporal AA |

Betty's own project, with her as a MetaHuman (now at `~/projects/metahuman`, beside this repository;
read 2026-12-06), draws with virtual shadow maps,
Lumen's global illumination and reflections (off since 2026-12-07, the user's), Substrate with the blendable G-buffer (format 0), and
the default auto exposure with its extended range and local exposure's contrast at 0.8
(`Config/DefaultEngine.ini`); its hair is `MI_Hair` over `M_hair_v4`.

The groom's levels: strands at the finest, cards below, a helmet mesh at the coarsest (Betty's
`Hair_S_UpdoBuns`: cards at levels 0 to 4, 43,200 triangles at 0, and helmets at 5 to 7).

## Skin

### Unreal's model

- **Direct light** (`S/ShadingModels.ush`, `SubsurfaceProfileBxDF`). Burley's diffuse; a specular of
  two GGX lobes, each the pixel's roughness times the profile's `Roughness0` or `Roughness1`, their
  distributions mixed by `LobeMix` under one visibility term at their mean roughness; F0 is 0.08 times
  the material's Specular.
- **Screen-space scattering** (`S/PostProcessSubsurface.usf`, `S/BurleyNormalizedSSSCommon.ush`). The
  lit pass shades skin with a base colour of one, so its diffuse is the irradiance; a pass then blurs
  that diffuse by Burley's normalised profile, R(r) = (e^(−r/d) + e^(−r/3d)) / (8πdr), d the profile's
  mean free path over Burley's scaling of the albedo, and multiplies the result by the base colour.
  Specular is not blurred. By default it runs at half resolution with a separable kernel baked from
  the same profile (`r.SSS.HalfRes`, `r.SSS.HalfRes.ForceSeparable`), full resolution only at the two
  highest scalability levels.
- **Light through skin.** The profile bakes a table of 32 transmittances by optical depth from 0 to 5,
  Burley's transmittance at that depth by colour times `TransmissionTintColor`
  (`Source/Runtime/Engine/Private/Rendering/BurleyNormalizedSSS.cpp`). Each light that has
  Transmission ticked adds, from the table at the pixel's optical depth, that times a phase function
  of the light against the view refracted into the skin (an approximate Henyey–Greenstein,
  g = `ScatteringDistribution`), with no cosine, times the transmission shadow; the screen-space pass
  then blurs it with the diffuse.
- **The optical depth, from classic shadow maps** (`S/TransmissionThickness.ush`). The pixel is
  moved inward along its normal by half `NormalScale`; 16 taps of the shadow map give the depth
  between it and the nearest occluder, times `ExtinctionScale`, clamped to 0.15 to 5 and raised by 0.25.
- **The optical depth, under virtual shadow maps** (the default for new projects;
  `S/VirtualShadowMaps/VirtualShadowMapProjection.usf`, `VirtualShadowMapTransmissionCommon.ush`,
  `S/DeferredLightPixelShaders.usf`). There is no thickness: the projection writes one shadow factor
  s per pixel, and lighting reads it as the surface shadow, the transmission shadow and the encoded
  depth alike, so a profile's skin gets the table at 5(1 − s), times s. Its own subsurface path skips
  the skin-profile model (a `TODO` in 5.8). Two rules make thin parts glow: skin is traced with no
  normal bias and with back faces not culled, and its shadow ray starts `r.Shadow.Virtual.ScreenRayLength`
  (0.015 of the view depth, scaled by the projection) along the light, so an ear thinner than that
  reads as lit and gets the table at depth zero. A face the head shadows gets nothing.
- **MegaLights** (off unless a project turns it on, local lights only) traces the real distance through
  the flesh instead.

### Betty's profile

`SSP_skin_unified`, as Unreal 5.8.4 loads it (2026-12-07):

| Property | Value | What it does |
| --- | --- | --- |
| `MeanFreePathColor`, `MeanFreePathDistance` | (0.35, 0.136, 0.0875), 0.3 cm | Scattering distance by colour |
| `SurfaceAlbedo` | (1, 1, 1) | Albedo for Burley's scaling; colour comes from the base colour |
| `WorldUnitScale` | 0.1 (default) | Profile units to world centimetres |
| `Roughness0`, `Roughness1`, `LobeMix` | 0.8, 1.1, 0.5 | The two specular lobes |
| `ExtinctionScale`, `NormalScale` | 18.6, 0.3 | Thickness to optical depth; the inward shift |
| `DistanceScale` | 10 | The transmittance table's distances, on top of `WorldUnitScale` |
| `ScatteringDistribution`, `IOR` | 0.5, 1.55 (default) | The phase function's g; the refraction |
| `TransmissionTintColor` | (0.1, 0.033, 0) | The light through, by colour |

The asset stores an extinction of 6 and a distance scale of 1, and loading a profile of its age
multiplies them by 3.1 and 10 (`Source/Runtime/Engine/Private/Rendering/SubsurfaceProfile.cpp`).
`betty.unreal.yaml` carries them all, with the teeth's and the eyes' profiles.

<a id="how-far-unreal-scatters"></a>**How far Unreal scatters.** The profile's mean free path is not the
distance light travels. Unreal makes Burley's d of it, the mean free path over 0.6 times Burley's scaling
of the albedo (0.906 at white; `Source/Runtime/Engine/Classes/Engine/SubsurfaceScatteringMath.h`), and
his profile's root-mean-square distance is √14 d, so 6.88 times the mean free path; a `WorldUnitScale` of
0.1 is neutral. The skin's Opacity then scales it pixel by pixel, from a scatter map the export leaves out
(`Unreal/Maps/Head_Scatter.png` and `Body_Scatter.png`, sRGB): Unreal's buffers give her skin 0.30 to 0.35.
So her red scatters about 2.2 mm, and so does ours
([J110](kanban/03-done/characters/p2-ft-j110-skin-scattering-radius-as-unreals.md)). The same buffers give
a specular of 0.49 to 0.67 (F0 0.039 to 0.054) and a roughness of 0.49 to 0.78.

### Ours beside it

Ours is pre-integrated skin (J58a) with the profile's two specular lobes, Burley's diffuse and its
transmission (2026-12-07, [skin](rendering.md#skin)). **Lit, it is Unreal's within about 5%** in every
channel on her forehead, cheeks, nose, chin and neck (`key-strands`, linear light). What closed it, from fitting the
difference by colour: 5 to 10% of red was missing whatever the light's angle, the profile's
transmission, which has no cosine and so is on a lit surface too (phase 0.5 (1 − g²) / (1 − g cos)²);
the rest was Burley's diffuse taking no Fresnel share. What is left:

1. **The shadow's edge and the pores.** Unreal's screen-space blur softens both, and its temporal
   upscaling the highlights; ours are crisper.
2. **Skin's fill under a backlight is not the light through it.** Under virtual shadow maps, Unreal
   gives a face shadowed by the head no transmission, and the faint fill in `face-lit-rear.png` is
   Lumen's indirect light: her face is black without Lumen, Transmission on or off (2026-12-07,
   [comparing with Unreal](#comparing-with-unreal)). J105 is right not to chase it with transmission; it
   belongs with ambient light.
3. **The backlit rim of her neck and shoulders**: built (2026-12-07), beside `back-strands`. It was a
   white line, four to ten times Unreal's, where Unreal's is a dim highlight over an orange band a few
   pixels deep. The band is the light through the skin, which `back-no-transmission` lacks, blurred; ours
   faded out at the terminator. The white was the highlight edge-on, unmasked by the pores. Her shoulder
   is now Unreal's within 15% by colour, summed across the rim; her neck is still 3.5 times as red,
   and her straps, painted on and so not skin, 1.3 to 1.8 times as white.
4. **Screen-space scattering** (J80) only if close-ups ask: Unreal's default is half resolution and
   separable, which pre-integration already resembles at a distance.

### Why our skin looks darker than Unreal's frames

Settled 2026-12-07: **our tonemap does it, not the albedo or the skin model.** Khronos PBR Neutral
subtracts an offset from every channel, 0.04 where the lowest is 0.08 or more and most of the lowest
below that ([tonemap.glsl](../assets/shaders/include/tonemap.glsl)), to cancel the 4% reflection of a
surface under even white light. Skin's blue is about that low, so the subtraction takes much of its
green and blue and leaves it darker and more orange. Linear light, ratios of green and blue to red:

| Where | Green / red | Blue / red |
| --- | --- | --- |
| Unreal's Base Color buffer, forehead and cheeks | 0.35 to 0.37 | 0.20 to 0.24 |
| The same through PBR Neutral's offset | 0.27 to 0.29 | 0.08 to 0.13 |
| The exported `Head_Basecolor`, drawn unlit by us (2026-12-06) | 0.24 to 0.31 | 0.06 to 0.14 |
| Unreal's `key-strands`, forehead, no tone curve | 0.39 | 0.23 |
| The same through PBR Neutral's offset | 0.35 | 0.19 |
| Ours under the key, forehead and cheek (2026-12-06) | 0.34 to 0.37 | 0.18 to 0.19 |

- **The albedo is Unreal's.** `Head_Basecolor` and `Body_Basecolor` are the maps her materials draw
  with, to within a hundredth a channel on average, and no parameter changes them after the bake. Two
  cubes of known colour beside her came out of the Base Color view exact to a level of 255.
- **The old reference frames' colour cannot be trusted** (`face-lit-quarter-profile.png`, 0.59 and
  0.39): screenshots of Unreal's window pasted through Krita, under auto exposure and Unreal's tone
  curve. `capture-comparison.py`'s frames replace them.
- **To compare like with like**, our `compare-key` and `compare-back` leave the tonemap out
  (`view linear`), as Unreal's frames have no tone curve. Whether the game keeps it is a decision about every scene, not
  skin's alone.

## Eyes

### Unreal's model

- **The Eye model** (`S/ShadingModels.ush`, `EyeBxDF`). Specular is one GGX lobe on the cornea's
  normal, F0 0.02 to 0.028. The diffuse is lit by the iris's normal inside the iris mask and the
  cornea's outside it, with a caustic term from a concave normal mixed between the iris plane and the
  inward cornea normal by mask times iris depth; it is accumulated as transmission, under the
  transmission shadow, and blurred by the eye's own profile, `SSP_eye_unified`. The caustic shows
  under direct light only.
- **Contact shadows** on an eye reach a fixed half a unit, to catch the lids and lashes; eyes cast
  none.
- **The MetaHuman eye's refraction is in the material**, not the model: the iris's UVs shifted by the
  refracted view over the iris's depth below the cornea's mid-plane.

### Ours beside it

J58b's eye already refracts the iris by parallax, rings the limbus and shades a wet cornea. The DCC
export replaces the eye's material with a plain one and bakes `Eyes_Color` with the sclera on; J58b
derives the iris mask and depth from the eyeball's geometry. Unreal's own iris and sclera maps, the
eye's mid-plane and normal, and its material's values are now beside the export
([Unreal's values](characters.md#a-metahuman-from-its-dna)). The export brightens the iris by
the 2.5 Unreal's material makes up for its caustic with, which the import takes out, and our iris is lit as a
dish, brightest opposite the light. What Unreal adds and ours lacks: the occlusion's blur of the lid's
edge (its shadow is baked into our shell's map).

## Hair cards

### Unreal's model

- **The hair BxDF** (`S/HairBsdf.ush`; Karis, 2016, after Marschner et al., 2003). Three lobes along
  the fibre's tangent, not about a normal: R, the white reflection off the surface, shifted towards
  the root; TT, light through the fibre, strong when the light is behind; TRT, the tinted second
  highlight, shifted towards the tip. Each is a Gaussian in the longitudinal angle (widths from the
  roughness, shifts of about −0.07, 0.035 and 0.14 radians in sine) times an azimuthal term; only TT
  and TRT carry the hair's colour, as an absorption through the fibre. There is no n·l anywhere.
- **The hair's colour** is an absorption: melanin m and redness r give
  A = −ln(1 − m) × ((1 − r)·(0.506, 0.841, 1.653) + r·(0.343, 0.733, 1.924)), and the colour shown is
  exp(−√A × 5.888), Chiang et al.'s fit at a fixed roughness of 0.3. Betty's hair, melanin 0.967,
  is near black; what you see of it in Unreal is its highlights.
- **Multiple scattering on cards** is the local part of dual scattering only (Zinke et al., 2008): a
  table of average forward and backward scattering by angle, roughness and colour, and a wrapped,
  Kajiya–Kay-like diffuse; strands add global scattering from their voxels, cards do not.
- **No specular from the environment** on hair; its indirect light is the irradiance times the BxDF
  evaluated at a light along the view folded about the tangent.
- **Cards** draw in the base pass, masked, their coverage dithered for temporal AA, shadowed by the
  ordinary shadow maps. Their atlases (`Plugins/Runtime/HairStrands`, `GroomAssetCards.cpp`): Betty's
  are the compact layout, `Attribute` with coverage, depth and a per-strand seed, `Tangent` with the
  strand's direction in the card's frame and its distance from root to tip. The tangent the BxDF
  uses is the atlas's, turned into the world by the card's frame; the depth is a pixel depth offset.
- **`MI_Hair`'s parameters** (in `GroomManifest.json`): specular `Spec0`, `Spec1`, `RIntensity`,
  `TRTIntensity`, lobe widths `Rwidth`, `TRTwidth`, roughnesses, melanin and redness with fine and
  coarse variation by the seed, ombré and highlights along the strand, a fill light and opacity curves.
- **`M_hair_v4`'s graph** (Betty's project, read from the asset by a script of ours, 2026-12-06). On
  desktop the Hair shading model takes Specular = lerp(`Spec1`, `Spec0`, the strand's seed) ×
  lerp(`SpecEdge`, `SpecFront`, a sphere mask across the card), so R is 0.45 to 0.75 of a fibre's for
  Betty, strand by strand, as the import bakes it; leaves Scatter (Metallic) unconnected, so its cards have no Kajiya–Kay light among the strands
  at all and a backlit glow is TT's alone; and its opacity mask is the temporal dither of (coverage ×
  `OpacityNear`)^`OpacityPowNear`, clipped at 0.33, which keeps coverage down to about 0.05.
  `RIntensity`, `TRTIntensity`, `Rwidth` and the fill light feed only the mobile path's faked
  anisotropic highlight (`MF_HairAnisotropic`). The Tangent input is the atlas's direction plus
  `Scraggle` noise; Unreal decodes the atlas as we do, times two less one, not normalised.
- **`M_hair_v4`'s colour** (read 2026-12-07). A value varied by the seed runs from the value to the power
  1 + v at 0, through it at a half, to its root at 1; the melanin, varied so by a v between
  `MelaninVariationFine` and `Rough` at twice the roughness, is then raised to 2.2 before the absorption
  above; and the colour goes redness^2.2 of the way to itself with its YCbCr's Cb times 0.935 and Cr times
  1.065, which lifts near-black hair's red most: Betty's from 0.0009 to 0.0125, her hair's dark red.

### Why ours looks worse, and the way up

Ours shades a card as a surface: the principled BSDF about the card's normal, one flat colour from
the melanin at Chiang's roughness 0.8, cut out of the coverage. So it is brown where Unreal's is
black with bright highlights, its highlight sits on the card instead of running across the strands,
it does not glow when backlit, and every strand is the same colour. In order:

1. **The hair BxDF on the cards**, its tangent from the `Tangent` atlas, its colour from melanin and
   redness at Unreal's fixed 0.3. Built (2026-12-06, [hair](rendering.md#hair)): Betty's hair is near
   black with highlights along the strands, as in Unreal's thumbnail of her. Under the backlight its
   rim is R's white, where Unreal's frame glows red: with R off, TT's glow is orange-red. Unreal
   weighs R down by its Backlit input when the light is behind, whose MetaHuman value is in the
   material's graph, unread; the red more likely comes from 3, the light scattered through the hair.
   Betty's `M_hair_v4` (her project, read 2026-12-06) leaves Backlit unconnected, whose default is 1
   (`MaterialAttributeDefinitionMap.cpp`), so Unreal does not dim her R behind either: its narrower
   rim is the hair shadowing itself under virtual shadow maps (5, which narrowed ours so). Its red
   glow is not the light scattered through the hair, which her material's Scatter of 0 turns off
   ([its graph](#hair-cards)), so it is TT through the strands at the rim; her R is 0.6 of a fibre's,
   which the import now gives.
2. **Variation from the atlases**: melanin and roughness per strand from the seed, darker towards the
   root by the root-to-tip distance, `MI_Hair`'s variation amounts; the depth atlas as a little
   occlusion between layers. Built (2026-12-06) but for the root: the import bakes each strand's colour
   and roughness, by `MelaninVariationFine` and `RoughnessVariation`, and its occlusion by depth into
   the cards' colour and orm maps ([grooms](characters.md#a-metahuman-from-its-dna)); Betty's ombré is
   off, and the coarse variation, by clump, needs an atlas that holds clumps.
3. **Local scattering and the hair's indirect light** (the scattered light's colour by side and its
   leak past the shadow built 2026-12-06, [hair](rendering.md#hair); a glow inside Betty's backlit
   hair, fainter than Unreal's red now that 5 leaves R its silhouette alone; the light through the
   casters counted by fibre from the close map's depths, 2026-12-06, which took out a glow that came
   through her head, black in Unreal's frame too): a table of average scattering (made once, as
   the skin's is), the wrapped diffuse, and the environment through the BxDF instead of a GGX
   reflection.
4. **Coverage**: strands thinner than a pixel blended (built 2026-12-25, J59c,
   [alpha-tested materials](rendering.md#alpha-tested-materials)), where Unreal dithers them under temporal AA, and
   `MI_Hair`'s opacity curves (built 2026-12-06: the import bakes the curve into the colour map's
   alpha and cuts at `M_hair_v4`'s 0.33); soft edges are much of what makes cards read as hair.
5. **Self-shadow**: built (2026-12-06) as the sun's close map
   ([the close map](rendering.md#close-map)), not anything of the hair's own: the first cascade's
   14 mm texels shadowed no strand by another, and a fifth layer over the view's first 1.5 m, at
   0.8 mm, does as Unreal's virtual shadow maps do. Betty's backlit hair is lit only at its silhouette
   and her hair darkens between strands under the key. A card shadows as its coverage cut at a half,
   so the shadow is a strand's whole or none; a deep opacity map, transmittance by depth into the
   hair, would soften it, if that proves needed. With soft coverage the cut is a fifth since 2026-12-07
   (6): at a half the map dropped hair the view draws.
6. **The backlit hair**: built (2026-12-07), beside `back-strands`. It was four times as bright as
   Unreal's and white, for four reasons. The shadow maps' cut at half coverage let the light through
   hair that is drawn; a fifth also darkens her ear under the key from nearly twice Unreal's to within
   13%, and her front hair's red by a quarter. R's peak had no limit as it narrows, where Unreal's
   Gaussian stops rising at 0.01. Unreal takes no hair colour darker than 0.0001, which makes the light
   through it pink, not orange. And R is still two to four times too bright where one card stands for
   strands that shadow each other, so it keeps 0.3 of itself straight behind, set by eye. Over the frame
   her backlit hair's green and blue are now within 15% of the strands' and its red 27% over. A fibre's
   true absorption in place of the colour's square root was tried: far too red, and not Unreal's default.

## Comparing with Unreal

The reference frames are screenshots through Krita under Unreal's own lighting, which the scenes here
only approximate, so a difference in the hair can be the light's. `source/tools/unreal/capture-comparison.py`,
run in Unreal's editor, and `scripts/metahuman-check.sh`'s `compare-key` and `compare-back` render the
same views in each engine:

- **Placed from her eyes:** the midpoint of `FACIAL_L_Eye` and `FACIAL_R_Eye`, her right from her
  left eye to her right, level, and forward on the side of the head her eyes are on, so neither assumes
  the other's axes. The camera 0.72 m in front, 5 cm to her right and 2 cm down, looking straight back,
  21.62 degrees high, 1920 × 1080.
- **One light:** 8.6 lux in Unreal, whose white is a nit here, and 8,600 in ours, whose white is 1,000 ([exposure](rendering.md#exposure)); white, from her right and front at 45 degrees, level (key), or from straight
  behind her (back); no sky, Unreal's in a level of its own (`/Game/JettisonCompare`).
- **One exposure:** Unreal's manual exposure with the physical camera off divides by its white point,
  1 at the default lens attenuation of 0.78 (`PostProcessEyeAdaptation.cpp`); the bias that cancels it
  leaves a pixel its value, as our frame holds it in whites. Its tone curve, blue correction, gamut expansion,
  bloom, local exposure, global illumination and reflections are off, so what differs is the shading;
  ours are drawn with `view linear`, with no tonemap and no bloom.
- **Her hair as cards, then strands:** `r.HairStrands.UseCardsInsteadOfStrands`, so the cards are
  compared with ours and the strands show what cards are standing in for. Unreal's cards are level 3's,
  the finest her grooms draw, where our import takes level 0's, so compare their shading, not their
  shape.
- **The light's Transmission on,** as ours lets light through: Unreal's is off on a new light, and does
  nothing unless the light is movable, so the script sets both.
- **Her base colour,** `base-color`: the key view through Unreal's Base Color buffer, unlit and with no
  tone curve.
- **Where the backlit face's fill comes from**
  ([J105](kanban/03-done/characters/p2-ft-j105-transmission-through-thin-skin.md)), three more
  frames to set beside `back-strands`. If `back-strands` has the fill, `back-no-transmission` says
  whether it is light through the skin (gone) or the screen-space blur (still there); if only
  `back-lumen` has it, it is indirect light, which `back-lighting-only`, her skin a plain grey surface
  under Lumen, shows alone.

The frames go to `<root>/<name>/Reference/compare/unreal-<shot>.png` (`key-cards`, `back-cards`,
`key-strands`, `back-strands`, `base-color` and J105's three) and metahuman-check's output directory. Under that key light our brows show R's neutral sheen across cards
whose strands run across the light, on lavapipe and the GPU alike; whether Unreal's do is what the pair
will tell.

## Strands: how hard, and what they cost

### Unreal's pipeline

- **Data:** rendered curves of up to 255 points, packed to 8 bytes a point, each root bound to a
  triangle of the skinned head by barycentrics (`S/HairStrandsInterpolation.usf`); guides only for
  simulation.
- **Each frame:** a compute pass moves every point from its root triangle's rest frame to its
  deformed one; a cluster pass picks a continuous level by screen size, drops points and widens what
  is left; segments are drawn as camera-facing ribbons, at least a minimum width in pixels, into an
  8-sample visibility buffer, deduplicated to at most 8 sorted samples a pixel; each sample is shaded,
  and composited over the scene by its coverage, with its own depth and velocity.
- **Shadows:** hair voxelised into 0.3 cm density pages each frame and traced by light rays; deep
  opacity maps for lights that ask.
- **Temporal AA:** hair pixels moving over a pixel a frame are marked for a quicker resolve.

### Cost

- **Epic:** a human groom at about 30 Hz on an RTX 2080 Ti at 1080p (the 4.27 page); MetaHuman's docs
  advise forcing cards when strands cost too much or use too much memory.
- **Lipp, Jarabo, Wimmer and Bode** (2026, *Proc. ACM CGIT* 9(4), arXiv 2607.04230), an RTX 5080 at
  1920 × 1080, 127k strands: about 3.1 ms close up with a compute software rasteriser at one sample,
  8.3 ms at eight, against 13.6 and 23.1 ms for a mesh-shader rasteriser; 0.25 ms far off with levels.
  The headline claim, four times faster than mesh shaders at quality comparable to 4× MSAA, was read
  from the paper; the table was read through a fetch tool's summary, to be checked in the PDF before
  it is relied on.
- **For us**, by inference: the 5060 Ti is perhaps 1.5 to 2.5 times slower than a 5080, so a close-up
  head would cost 3 to 8 ms, against 0.86 ms for her cards. Memory: the strands themselves are small,
  about 13 MB for 100k strands of 16 points; per-pixel sample storage at 1080p is hundreds of
  megabytes.

### What it would take

Written while the engine had MSAA, which [temporal AA](rendering-effects.md#temporal-anti-aliasing) has since replaced.

1. **An exporter**, from Unreal's `UGroomAsset::GetHairDescription`: curves, points, radii and each
   root's triangle and barycentrics. Betty's export has no strands, and her lashes exist only as
   strands. Days.
2. **Static strands** as ribbons with the minimum-width rule and an analytic coverage edge, alpha to
   coverage in our MSAA forward pass, decimated with widened radii.
3. **Skinning** in a compute pass beside the deform pass, one thread a point, from the root triangle's
   frame.
4. **Shading** by the hair BxDF above, which cards need first anyway.
5. **Self-shadow**: one deep opacity map for the key light, or a small density grid.
6. **Levels**: decimation with radius compensation and the hand-over to cards and helmets.
7. **Unreal's quality**: the visibility buffer with sorted samples, velocity and the quick resolve.

Estimate: two to three weeks for 1 to 4 and 6 at a close-up quality that shimmers under 4× MSAA; two
to three months for 5 and 7. The risks: aliasing (sub-pixel strands need temporal AA, J49), ordering
(alpha to coverage gives a handful of levels), self-shadowing (without it strands look flat and lit
through) and memory.

**Recommendation:** cards first, with the hair BxDF (1 to 4 above); strands, if ever, after J49's
temporal AA, as close-up hair only, cards below.

## What the export lacks

Read from Unreal on 2026-12-07 and kept beside Betty's export, recorded and not yet imported
([Unreal's values](characters.md#a-metahuman-from-its-dna)):

- **Skin:** the profile's lobes, extinction, distance scale, normal scale and phase; the scatter maps;
  the head's bent normal and occlusion; the body's micro-detail (off on her head).
- **Eyes:** the profile, the refraction's IOR and depth scale, the limbus, pupil and caustic values, the
  occlusion's rings, the tear line, and the iris, sclera, mid-plane and normal maps.
- **Teeth:** the profile, the mouth's occlusion, and the specular and roughness map.
- **Lashes:** their cards' melanin, redness, roughness and specular.

Still missing:

- **Eyes:** the iris mask and the caustic normal, which Unreal's material computes and no map holds.
- **Hair:** strands, and cards for her lashes.

## Sources

- Unreal Engine 5.8.4, the installed shaders, renderer and MetaHuman plugin, read 2026-12-06 (the
  paths above).
- Karis, "Physically Based Hair Shading in Unreal", SIGGRAPH 2016, Physically Based Shading course.
- Marschner et al., "Light Scattering from Human Hair Fibers", SIGGRAPH 2003.
- Zinke et al., "Dual Scattering Approximation for Fast Multiple Scattering in Hair", SIGGRAPH 2008.
- Chiang et al., "A Practical and Controllable Hair and Fur Model for Production Path Tracing", 2016.
- Christensen and Burley, "Approximate Reflectance Profiles for Efficient Subsurface Scattering",
  Pixar, 2015.
- Lipp, Jarabo, Wimmer and Bode, "High-Performance Real-Time Implicit Strand-Based Hair Rendering via
  Software Rasterization", *Proc. ACM CGIT* 9(4), 2026: https://arxiv.org/abs/2607.04230
- Epic, hair rendering (4.27): https://dev.epicgames.com/documentation/unreal-engine/hair-rendering?application_version=4.27
- Epic, MetaHuman requirements and settings: https://dev.epicgames.com/documentation/metahuman/requirements-and-configuration-settings-for-metahumans-in-unreal-engine
- Epic, MetaHuman levels of detail: https://dev.epicgames.com/documentation/metahuman/controlling-metahuman-levels-of-detail-lods-in-unreal-engine
