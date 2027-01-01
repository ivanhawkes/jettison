# Review: render-materials

Reviewed at `c5ac8795`, 2026-12-31, by Astra 6.3 at medium effort.

The five earlier materials fixes are in place. The most visible error I found is that a bank of
fog can show through an opaque one in front of it, even when the two are metres apart.

## Findings

### 50. [bug] [medium] A third fog bank can hide an opaque bank in front of it

- **Where:** `assets/shaders/include/hazed.glsl:88-116`, `AmongFogs`, and
  `source/engine/render/src/vulkan/RendererHaze.cpp:93-108`, `PlanFogs`.
- **Now:** With shafts off, the shader combines the first two spans into one, including the empty
  gap. If a third bank lies in that gap, the shader estimates how much fog precedes it by spreading
  both banks' thickness across the combined span. It can then give the third bank almost all the
  colour. This goes beyond the accepted approximation for overlapping fogs in
  `docs/rendering.md:1284-1287`. None of these banks overlap.
- **Better:** Keep the individual spans. For each bank, weight its contribution by the transmission
  of the other spans up to its midpoint, then normalise to the total light stopped. Disjoint spans
  then compose exactly. Keep the stable order agreed in `docs/decisions.md:684-687`. Measure the
  extra work at sixteen volumes and retain the fast path for one or two hits.
- **Checked:** In `build/reviews/modules/render-materials/fog.cpp` I ran the shader arithmetic as C++
  with fixed colours and no haze. Red, green and blue boxes two metres deep centred 2, 20 and 5 m
  ahead had density 5, sharp edges and no noise. In that order blue contributed 99.75%. Swapping
  the last two entries without moving anything gave red 99.995%. The cases in
  `source/engine/render/tests/HazeTests.cpp:981,1029` cover two separate banks and three overlapping
  ones. Add the three separate banks in all six orders.
- **Effort:** Medium, in the shared shader and fog tests.

### 51. [bug] [medium] Looking through more of a noisy fog can make the view clearer

- **Where:** `assets/shaders/include/fog.glsl:63-66,84-100,217-218`, `FogBillows` and `FogAlong`.
- **Now:** The waves can sum to a negative density even at the default noise of 0.5. The shader
  clamps the mean after integrating, so a negative stretch cancels fog already crossed. Two
  surfaces on the same line of sight can receive more transmission at the farther surface.
- **Better:** Keep the closed form. Scale the wave weights so their absolute sum is at most one
  at full noise, then check the contrast in the authored scenes. Test that extending a path
  through a sharp box never reduces its thickness at default and full noise.
- **Checked:** The same probe ran `FogAlong` from (−0.2, 0.4, 1) towards −Z in a box from −1 to 1
  on each axis, with sharp edges, unit density, metre waves and no drift. At default noise the
  share transmitted rose from 47.84% at 0.88 m to 52.30% at 1.15 m. At full noise it rose from
  53.73% at 0.83 m to 89.43% at 1.21 m. The step comparison in
  `source/engine/render/tests/HazeTests.cpp:835-862` uses 0.25, too low for the sum to go negative.
- **Effort:** Small, in the wave weights and tests, with a visual check of existing fog.

## Looked at and sound

The clang-debug build and 15 individual render cases passed through `scripts/heavy.sh`. These included
texture replacement and range decoding, interrupted grade blends, the output lookup, cascade coverage,
light shapes, atmosphere integration, environment capture, procedural geometry and all three fog
cases cited above. The two probes measured shader maths on the CPU.

I checked the overflow marker and all-lights fallback, narrow cone packing, the UV derivative inverse,
file identity on both texture reads and the shared budget fixture. Findings 32–36 can stay closed.
The secondary view's grade lifetime is covered by finding 41 in `render-frame.md`.
