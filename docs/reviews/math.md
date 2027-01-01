# Review: math

Reviewed at `c5ac8795`, 2026-12-31, by Astra 6.3 at medium effort.

All three fixes from the last review are in place. The priority is to apply the shared flashing
limit to the light a lamp emits. Easing its inputs separately can make a dark lamp flash.

## Findings

### 7. [bug] [high] Reduced flashing can create six light pulses a second

**Fixed 2026-12-31.** What is still multiplied apart is in `docs/rendering.md` and left to the artist
(J216).

- **Where:** `source/engine/math/include/jettison/math/Flicker.h:58-72` (`Calmed`),
  `source/engine/scene/src/SceneSystems.cpp:1172-1184` (`ShownLevel`) and
  `source/engine/scene/src/Light.cpp:63-72` (`LightOutputAt`).
- **Now:** The shared clock limits sums of eased signals. Scene eases brightness and colour
  separately, then rendering multiplies them. Alternate step keys between zero brightness with
  white and full brightness with black every sixth of a second. Both states are dark. Halfway
  through each interval both factors reach 0.5, giving a quarter of full output six times a second.
  This breaks the promise in `docs/rendering.md:3663-3669`. The test in
  `source/engine/math/tests/FlickerTests.cpp:128-150` only combines signals by addition.
- **Better:** Keep the shared clock decided in `docs/decisions.md:1652-1654`. At each endpoint
  combine the sequence level, colour and lamp animation into emitted RGB, then ease that vector
  once. Explain the product case beside `Calmed`. Test the opposing step keys through scene and
  require zero output throughout with reduced flashing both on and off.
- **Checked:** A scratch probe linked to math sampled the two factors at the endpoints and
  midpoints of one second. Their product alternated between 0 and 0.25 with six peaks. Traced
  timed keys in `source/engine/scene/src/Sequence.cpp:669-681,1072-1084` and the product in
  `source/engine/render/src/vulkan/RendererProbes.cpp:149-153`. No frames rendered.
- **Effort:** medium, across scene and its light consumers, including glowing meshes and probes.

### 8. [tests] [medium] Straight lines pass every spline test

- **Where:** `source/engine/math/tests/CurveTests.cpp:22-76` and
  `source/engine/math/src/Spline.cpp:24-42` (`CatmullRomSpan`).
- **Now:** The uneven span checks only the range of X. All exact interior examples lie on a
  straight line. Losing the influence of both neighbouring points would leave the suite green
  while the camera changes direction abruptly at each corner.
- **Better:** Use points (-4, 0), (0, 0), (0, 1), (-4, 1) with Z zero. Check that span 1 at
  u = 0.5 gives (1/6, 1/2, 0). The knot intervals are 2, 1, 2. Straight lines give X = 0 and
  uniform Catmull-Rom gives X = 1/2.
- **Checked:** Linked the math test objects with a scratch replacement using only
  `glm::mix(p[s], p[s+1], u)`. All 110,795 assertions passed. The built spline gave the proposed
  midpoint. Scene also checks travel speed in `source/engine/scene/tests/SequenceTests.cpp:433-470`.
- **Effort:** small, one case in the maths suite.

### 9. [dry] [medium] Tree pictures duplicate both sRGB conversions and byte packing

- **Where:** `source/tools/cook/Pictures.cpp:86-103` (`Linear`, `SrgbByte`, `Byte`) and
  `source/engine/math/src/Colour.cpp:23-41` (`SrgbToLinear`, `LinearToSrgb`, `UnitToByte`).
- **Now:** Tree pictures maintain their own transfer thresholds, powers and rounding. The
  neighbouring ground cook uses maths directly. The byte round trip in
  `source/engine/math/tests/ColourTests.cpp:10-20` covers only the shared implementation.
- **Better:** Delete the three local functions. At `Pictures.cpp:183-185,392-399` decode with
  `Math::SrgbToLinear`, encode RGB with `Math::UnitToByte(Math::LinearToSrgb(value))` and use
  `Math::UnitToByte` alone for coverage and surface channels.
- **Checked:** Searched both C++ trees for the transfer constants and byte rounding. The formulae
  agree today. `source/tools/cook/FarGround.cpp:158-160,277` already uses the shared functions and
  `source/tools/cook/CMakeLists.txt:16-20` links maths. Compare cooked tree pixels after the change.
- **Effort:** small, confined to the picture cook.

## Looked at and sound

- The clang-debug build at `-j 5` and math suite at `-j 4` passed through `scripts/heavy.sh`.
  All 32 cases and 110,795 assertions passed with the production library.
- The range test now pins the draw after a rejection. The turned boxes separate on an edge axis.
  Bounds use doubles and the unused floor helpers and axis-aligned overlap test are gone.
- Checked signed half-up rounding against Manifest's fee calculations, keyed random draws and
  saved state restoration. Physics and animation agree on ground cell centres and row order.
