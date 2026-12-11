# Review: DRY and YAGNI, both repositories

Audited 2026-12-10 at Jettison `09e287c9` and Manifest `3917be2`, by thirteen Claude Opus audits merged into
one.
The user took up every finding on 2026-12-10, with Q2 to Q5 kept (planned work). A finding fixed is marked
**Fixed** with its date, and the record is dropped once every finding is.

Sources: audits j1 to j9 (Jettison) and m1 to m4 (Manifest), kept outside the repository. Each entry names the
audits that found it. Paths are prefixed **J/** for jettison/ and **M/** for manifest/. Counts marked "(rg)"
were re-run on 2026-12-10 for this report. Where the audits disagreed, the rg count replaces theirs.

Rules applied: a generic function lives once, in the module that owns it (maths in Jettison math, files and
text in core). YAGNI. No wrapper or facade over a dependency without a compelling reason.

---

## 1. Bugs found on the way

**B1. Command::Result::NotForSale is not registered with Reflect, so the first snapshot after a NotForSale
**Fixed in Manifest 2026-12-10** (`NotForSale` registered; a ledger of every Result saved and loaded).

 refusal throws [high]** (m1, confirmed)
- Where: M/source/game/command/include/manifest/command/Request.h:85 (the enumerator);
  M/source/game/command/src/Request.cpp:17-59 (RegisterEnum stops at NameNotPrintable); returned by
  M/source/game/company/src/Company.cpp:629; saved through Completed::result (Request.cpp:74, kSaved).
- Evidence: J/source/engine/serialise/src/BinaryArchive.cpp:227-231 throws UnsupportedTypeError when
  Reflect::EnumName is empty. The client's string key (M/source/apps/client/ClientGame.cpp:440), bot.cpp:180
  and ManifestConsole.cpp:70 also get an empty name. CompanyTests checks NotForSale only in memory and never
  saves.
- Proposed: add `.Value<Result::NotForSale>("NotForSale")`, plus a test that saves a ledger holding every
  Result. Then prevent the class of bug: Reflect checks the enumerator count, or the lists come from one
  source (H13). EffectStat (three lists) and World::Kind (four) are kept in step the same way.
- Effort: small (the fix), medium (the Reflect check).

**B2. jettison_pack writes a secret key file under the umask, then chmods it, after an exists() check (a race)
 [medium]** (j9, confirmed)
**Fixed in Jettison 2026-12-10; Manifest's sites moved 2026-12-10.**
- Where: J/source/tools/pack/main.cpp:41-72 (NewKey).
- Evidence: `ofstream`, then `permissions()`. Core::WriteNewFileDurably(path, text, perms) exists for exactly
  this case ("a secret is never open to others") and has no caller.
- Proposed: NewKey calls `Core::WriteNewFileDurably(path, PackKeyText(seed) + "\n", owner_read | owner_write)`
  and catches FileExistsError. Add `Core::kOwnerOnlyPermissions`
(M/source/game/remote/src/Keys.cpp:21 has its own). Related plain-ofstream writes:
J/source/tools/collision/main.cpp:38-46 and M/source/apps/manifest/validate.cpp:63-67, which should use
WriteFileDurably.
- Effort: small.

**B3. Manifest's Discord JSON escaping turns UTF-8 into Latin-1 code points [medium]** (j2, confirmed)
**Fixed in Manifest 2026-12-10** (the Discord reply quoted by `Core::JsonQuote`, tested in French, German and
 Japanese).

- Where: M/source/apps/discord/src/Interactions.cpp:109-123 (`Json`).
- Evidence: `char c` is signed, so every UTF-8 byte satisfies `c < ' '` and is written as `\\u00XX` of that
  one byte. Any non-ASCII reply text (fr, de and ja are shipped) reaches Discord garbled.
- Proposed: the shared JsonQuote (H5), which escapes only below 0x20.
- Effort: small.

**B4. ui/imgui Views.cpp passes a plain char to std::tolower, which is undefined for bytes ≥ 0x80 [low]** (j2,
 j3, j8, m1, m4, confirmed)
**Fixed 2026-12-10.** The mono-font test is Core::ContainsIgnoringCase.
- Where: J/source/engine/ui/imgui/src/Views.cpp:156.
- Proposed: H5's ToLowerAscii.
- Effort: small.

**B5. LevelError checks isfinite(x + y + z), which refuses three finite components whose sum overflows [low]**
 (j2, confirmed)
- **Fixed 2026-12-10.** LevelError calls Math::IsFinite on the position.
- Where: J/source/engine/geometry/src/LevelError.cpp:62.
- Proposed: Math::IsFinite(value) (H7).
- Effort: small.

**B6. The runtime and the cook disagree about glTF extensions: the runtime ignores case, the cook does not
 [low]** (j2, confirmed)
**Fixed 2026-12-10.**
- Where: J/source/engine/geometry/src/GltfFile.cpp:116-126 (IsGltf lower-cases);
  J/source/tools/cook/CookTree.cpp:120, :291, :998 (kModelExtensions through a case-sensitive `ends_with`).
- Evidence: `Model.GLB` is parsed at run time and skipped by the cook.
- Proposed: make IsGltf public and have CookTree call it; delete kModelExtensions.
- Effort: small.

**B7. Docks::ReservationSteps rounds up with no tolerance, unlike transit and ai [low]** (j4, confirmed)
**Fixed 2026-12-10** (H12): the dock suite passed unchanged.
- Where: J/source/engine/dock/src/Docks.cpp:1105 (plain ceil); J/source/engine/transit/src/Path.cpp:20
  (−1e-6); J/source/engine/ai/src/BehaviourTree.cpp:42 (−1e-9).
- Evidence: a span landing just above a whole number of steps through floating error gets one more step than a
  passage of the same length.
- Proposed: H12.
- Effort: small. Run the dock suite: a lapse step can move.

**B8. ui and audio bump handle generations with ++, which can wrap to 0, the null generation [low]** (j1, j5,
 j8, confirmed)
**Fixed 2026-12-10.**
- Where: J/source/engine/ui/src/UiSystem.cpp:307; J/source/engine/audio/src/AudioSystem.cpp:761. Compare
  J/source/engine/resource/src/ResourceManager.cpp:37 (NextGeneration skips 0).
- Evidence: reachable only after 2^32 reuses of one slot.
- Proposed: H15.
- Effort: small.

**B9. A PNG cooked and the same PNG loaded raw get different lower mips [low]** (j7, j9, confirmed on the cook
 side)
**Fixed 2026-12-10.** One builder, Geometry::HalveImage, with the render rule: an odd side's last pixel takes
 three. A fresh cook of the test content is byte-identical to the old one and no reference view moves beyond
 the noise commit's.
- Where: J/source/tools/cook/Texture.cpp:94 (Halve repeats the edge texel);
  J/source/engine/render/src/Texture.cpp:106, :536 (Footprint folds an odd row or column in as a third tap).
- Evidence: neither the code nor the docs says the difference is intended.
- Proposed: pick one rule; one RGBA8 mip builder in geometry (D2).
- Effort: medium. Cooked bytes or reference frames move, depending on which rule wins.

**B10. Drift already present in hand-kept copies [low]** (m4, j5, confirmed)
- The client's `screen` command usage lists 7 of the 10 screens (M/source/apps/client/ClientGame.cpp:496, :501
  against kScreens at :36-39). Proposed: build the text from kScreens.
- ScreensTests builds the UI "as the shell makes it" without Roboto-Italic
  (M/source/apps/client/tests/ScreensTests.cpp:48-51 against J/source/engine/app/src/Application.cpp:194-205).
  Proposed: `App::LoadShellFonts(Ui::UiSystem&)`, used by both.
- Audio's Bus is "music" in settings and the console (J/source/engine/audio/src/AudioSystem.cpp:828) but
  "Music" in defs/sounds (EventSounds.cpp:19). Proposed: one table; formats rewritten in place.
- A sequence's archive errors do not name the file, because Sequence.cpp has no catch around
  YamlArchive::Read; BlendSpace, ClipFile and ControlFile have one (j5).
- **Fixed in Jettison 2026-12-10; Manifest's sites moved 2026-12-10.** App::LoadShellFonts loads the shell's
  faces
  and a game's fallbacks (ScreensTests follows Manifest's pin); Audio.Bus is registered with the lower-case
  names, the one table BusName reads, and the sound files say "bus: effects"; ReadSequence reads through
  YamlArchive::ReadNamed. The device-feature message is render's, lane D's.
- DeviceContext::Unsuitable's message names all eight features whichever one is missing
  (J/source/engine/render/src/vulkan/DeviceContext.cpp:539-545; j6; not re-checked).

---

## 2. Shared helpers to create

**H1. Core text: `ParseNumber<T>`, `FormatShortest<T>`, `ParseBool` [high]** (j1, j3, j5, j6, j8, m4)
**Fixed in Jettison 2026-12-10; Manifest's sites moved 2026-12-10.** Config's booleans and the shell's on/off
commands now take ParseSwitch's six spellings; Config, the console and the shell's floats now refuse a value
that
is not finite. Left: the partial parses that read a number off the front of longer text (Cores' lists, File's
partial names, Package's version).
- Where: 41 `std::from_chars` calls in 24 files (rg; the audits said 25 to 46). The named copies:
  - J/source/engine/core/src/Config.cpp:80
  - J/source/engine/platform/src/Cores.cpp:128 (Whole)
  - J/source/engine/input/src/InputCode.cpp:98 (ParseWhole)
  - J/source/engine/serialise/src/YamlArchive.cpp:69, :80
  - J/source/engine/ui/imgui/src/Console.cpp:37
  - J/source/engine/app/src/AppArguments.cpp:42, :53
  - J/source/engine/render/src/ColourGrade.cpp:44 (Number)
  - M/source/apps/manifest/main.cpp:141 and bot.cpp:91 (ReadNumber, byte-identical)

  Inline copies: Application.cpp, 9 sites; pack main.cpp:120; ManifestConsole.cpp:54, :114, :148;
  traders.cpp:92; views.cpp:64; ClientGame.cpp:129; ServerPicker.cpp:41; Travel.cpp:1131; EntityStore.cpp:42.
  Shortest-form formatting: YamlArchive.cpp:48, :56; Console.cpp:29; InputCode.cpp:107.

  **Found across the tables:** booleans are parsed four ways:
  - Config ParseBool: true/false
  - DevTools Console ParseBool: true, 1, on
  - Manifest console ParseSwitch: on/off (M/source/tools/console/ManifestConsole.cpp:122)
  - "on|off" checked by hand in Application.cpp:483, :513, :649, :662
- Proposed: `J/source/engine/core/include/jettison/core/Text.h` with:
  - `template <typename T> std::optional<T> ParseNumber(std::string_view)`: the whole text; empty refused;
    floats must be finite.
  - `template <typename T> std::string FormatShortest(T)`
  - `std::optional<bool> ParseSwitch(std::string_view)`: true, false, on, off, 1, 0.

  Callers keep their own range checks.
- Differences to settle:
  - A leading '+': YAML and the devtools console accept it. They strip it before calling.
  - Finiteness: only ColourGrade requires it today.
  - YAML's spellings (.nan, .inf) stay in YamlArchive.
- Risk: no hash. YAML output must stay byte-identical, so FormatShortest has to reproduce YamlArchive's
  to_chars form.
- Effort: medium (mechanical, about 25 files).

**H2. Core file reading: `ReadFile`, `ReadTextFile`, `TryReadFile`, beside the durable writers [high]** (j1,
 j2, j5, j7, j8, j9, m3, m4)
**Fixed in Jettison 2026-12-10; Manifest's sites moved 2026-12-10.**
- Where: 45 `istreambuf_iterator` uses in 36 files (rg).
  - Production copies:
    - J/source/engine/app/src/Mounts.cpp:96
    - J/source/tools/pack/main.cpp:78
    - J/source/tools/cook/CookTree.cpp:242, :254 (TryReadFile and ReadFile, already the right shape)
    - J/source/tools/collision/Bake.cpp:88
    - J/source/test/control_rig_benchmark.cpp:42
    - M/source/game/remote/src/Keys.cpp:25 (ReadText)
    - M/source/game/remote/src/Tokens.cpp:74
    - M/source/apps/discord/src/Interactions.cpp:186
  - Through `rdbuf`: J/source/engine/scene/src/Scene.cpp:826 and M/source/apps/client/main.cpp:58.
  - Private: J/source/engine/vfs/src/Pack.cpp:705 (Detail::ReadWhole).
  - About 30 test copies.
  - Reading a key or token file and trimming its newline is written twice (pack main.cpp:76-81, M
    Keys.cpp:35-38).
- Proposed, in J/source/engine/core/include/jettison/core/File.h:
  - `std::vector<std::byte> ReadFile(const std::filesystem::path &)` and `std::string ReadTextFile(const
    std::filesystem::path &)`, each throwing std::runtime_error naming the path;
  - `std::optional<std::vector<std::byte>> TryReadFile(const std::filesystem::path &)`, for when absence is
    not an error;
  - `kOwnerOnlyPermissions` (B2).

  Scene::Save becomes Core::WriteFileDurably (j5).
- Keep their bounded reads: Journal.cpp:156, GltfFile.cpp:642 and FileLock.cpp:45.
- Risk: none.
- Effort: medium (mechanical).

**H3. Core bytes: `AsText`, `AsBytes` and `Fnv1a64(std::span<const std::byte>)` [high]** (j1, j3, j5, j8, j9,
 m1)
**Fixed in Jettison 2026-12-10; Manifest's sites moved 2026-12-10.** Left as they are: the file reads (H2's),
casts to a dependency's pointer type (enet, libsodium, zstd, fastgltf, ostream::write), and AudioTests'
MixHash,
which hashes 32-bit words, not bytes.
- Where: 57 `reinterpret_cast<const char *>(x.data())` sites in 42 files (rg; the audits said 41 to 55). The
  named copies:
  - J/source/engine/host/src/WorldContent.cpp:17 (AsText)
  - J/source/engine/render/src/vulkan/MaterialCache.cpp:79
  - J/source/engine/sim/src/DefinitionRegistry.cpp:25 (Text)
  - J/source/tools/cook/CookTree.cpp:263 (AsText)
  - J/source/engine/serialise/src/BinaryArchive.cpp:444
  - J/source/test/fuzz/Seeds.cpp:60 (AsBytes)
  - J/source/test/consumer/main.cpp:179 (Bytes)
  - test copies in vfs, net and the cook tests

  Bytes hashed by casting them to a string_view:
  - J/source/engine/sim/src/SimWorld.cpp:456
  - J/source/engine/geometry/src/GltfFile.cpp:1812
  - J/source/tools/cook/CookTree.cpp:453 (HashBytes)
  - M/source/game/host/src/Journal.cpp:129 (Checksum)
  - M/source/game/content/src/ContentIdentity.cpp:38
  - re-implemented by hand in J/source/engine/audio/tests/AudioTests.cpp:144
- Proposed: `J/source/engine/core/include/jettison/core/Bytes.h` holding `std::string_view
  AsText(std::span<const std::byte>)` and `std::span<const std::byte> AsBytes(std::string_view)`, and in
  Hash.h `std::uint64_t Fnv1a64(std::span<const std::byte>, std::uint64_t seed = kFnvOffset)`. Optionally add
  a `YamlArchive::Read<T>(std::span<const std::byte>, ...)` overload (j5), which removes most of the call
  sites.
- Risk: the hashes are the same algorithm over the same bytes, so the world-hash pins and content identity do
  not move. Confirm with the pinned suites.
- Effort: small per site, wide.

**H4. Core byte order: little- and big-endian load, store and append [high]** (j1, j3, j5, j6, j7)
**Fixed in Jettison 2026-12-10; Manifest's sites moved 2026-12-10.** UiTests keeps its big-endian writer,
the only one.
- Where: about 12 production copies.
  - J/source/engine/serialise/src/BinaryArchive.cpp: 4 copies (:119, :424, :813, :976)
  - J/source/engine/net/src/Wire.cpp:43, :50 (Put/GetLittleEndian)
  - J/source/engine/net/src/Seal.cpp:36, :43
  - J/source/engine/vfs/src/Pack.cpp:112, :118-140
  - J/source/engine/render/src/Texture.cpp:140, :198 (the same names as net's)
  - J/source/engine/audio/src/AudioSystem.cpp:231
  - J/source/engine/render/src/FontFile.cpp:39 (big-endian)
  - M/source/game/host/src/Journal.cpp:141, :172
  - Test copies: Audio, Ui, Sim, Texture (3) and ModelTests AppendWord.
- Proposed: in core/Bytes.h, `std::uint64_t LoadLittleEndian(std::span<const std::byte>, std::size_t width)`,
  `void StoreLittleEndian(std::span<std::byte>, std::uint64_t, std::size_t width)`, `void
  AppendLittleEndian(std::vector<std::byte> &, std::uint64_t, std::size_t width)` and `LoadBigEndian`. Bounds
  checks stay in each format's checking function. Geometry's Meshlets Reader/Writer report errors differently
  and stay (j2).
- Risk: none, since the byte layouts do not change.
- Effort: small to medium.

**H5. Core strings: `Trim`, `ToLowerAscii`, `Join`, `JsonQuote`, `ContainsIgnoringCase`, `Utf8SequenceLength`
 [medium]** (j1, j2, j3, j5, j6, j8, m1, m2, m3, m4)
**Fixed in Jettison 2026-12-10; Manifest's sites moved 2026-12-10.** Utf8SequenceLength has only Manifest's
 two
callers. Left: the loops that filter as they join (Scheduler's cycle, DeviceCapabilities' Lacking). Join puts
the
separator after an empty item, where the loops it replaced left it out.
- Where:
  - Trim, five named copies (rg). J/source/engine/input/src/InputCode.cpp:115 and
    J/source/engine/ui/src/StringTable.cpp:68 are identical. M/source/apps/discord/src/Http.cpp:26 also trims
    spaces only. M/source/apps/client/src/ServerPicker.cpp:48 trims " \\t\\r\n".
    M/source/game/company/src/Company.cpp:120 also trims U+3000, a different rule that stays.
  - Lower-casing, 8 sites (rg):
    - J/source/engine/sim/src/Reason.cpp:27
    - J/source/engine/geometry/src/GltfFile.cpp:124
    - J/source/engine/ui/imgui/src/Views.cpp:156 (B4)
    - J/source/engine/render/src/vulkan/DeviceChoice.cpp:22
    - M/source/game/content/src/Definitions.cpp:588
    - M/source/game/sim/src/Simulation.cpp:90
    - M/source/apps/discord/src/Http.cpp:41
    - M/source/game/remote/src/Tokens.cpp:45
  - Join: two named copies (J/source/engine/script/src/ScriptHost.cpp:397,
    M/source/game/progression/src/ProgressionManager.cpp:22) and about 13 inline `empty() ? "" : sep` loops.
  - JSON quoting: J/source/engine/geometry/src/Cook.cpp:580 and J/source/tools/cook/MetaHuman.cpp:85 give the
    same output; M/source/apps/discord/src/Interactions.cpp:109 is the broken one (B3).
  - UTF-8 lead-byte length: M/source/game/company/src/Company.cpp:71 and
    M/source/tools/tui/ManifestTui.cpp:40-48.
- Proposed, in core/Text.h (H1):
  - `std::string_view Trim(std::string_view, std::string_view characters = " ")`
  - `std::string ToLowerAscii(std::string_view)`
  - `std::string Join(std::span<const std::string>, std::string_view separator)`, with a projection overload
  - `std::string JsonQuote(std::string_view)`
  - `bool ContainsIgnoringCase(std::string_view, std::string_view)`
  - `std::size_t Utf8SequenceLength(unsigned char lead)`
- Risk: Definitions.cpp:588 builds registry names, so its output must stay identical for ASCII.
- Effort: small to medium.

**H6. Math integers: `DivideUp`, `AlignUp`, `FloorDivide`/`FloorModulo`, `MulDiv` with a rounding mode,
 `SaturatingAdd` [high]** (j1, j2, j7, m1, m2)
- **Fixed in Jettison 2026-12-10; Manifest's sites moved 2026-12-10.** `Math/Integer.h` holds DivideUp,
  AlignUp,
  FloorDivide, FloorModulo, MulDiv, SaturatingAdd and SaturatingCast; the engine's copies and inline ceilings
  call them. The word constant keeps its names, each the unit of its own format.
- Where:
  - AlignUp is defined 6 times (rg):
    - J/source/engine/geometry/src/Cook.cpp:88 (fixed at 4)
    - J/source/engine/geometry/src/Meshlets.cpp:72 (fixed at 4)
    - J/source/engine/render/src/Texture.cpp:192
    - J/source/engine/render/src/vulkan/Model.cpp:37
    - J/source/engine/render/src/vulkan/ModelMeshlets.cpp:59
    - J/source/engine/script/src/Bindings.cpp:31 (throws past 4 GiB)
  - It is written inline at MetaHuman.cpp:282 and test_meshes.cpp:1265.
  - Ceiling division: WorkerPool.cpp:50 (DivideUp), and about 10 inline in Renderer.cpp, SceneDraws,
    MeshletCull, MaterialCache, Particles and GltfFile.
  - The word constant 4 has 5 names.
  - 128-bit multiply-divide in Manifest, about 10 copies:
    - M/source/game/world/src/State.cpp:320 (Share, ceiling) and :526 (Owed, half up)
    - M/source/game/policy/src/Policy.cpp:533 (CeilDiv)
    - M/source/game/trade/src/Trade.cpp:440 (Fee) and M/source/game/market/src/Marketplace.cpp:36
      (CheckedFeeFor), identical (rg)
    - Economy.cpp:173 (Withhold, floor with carry)
    - Procurement.cpp:478 (BondOf, up)
    - Company.cpp:1303 (Accrue) and :1313 (AtLevel, half up)
    - Trade.cpp:1028 (CurvePrice)
  - Saturating adds: Policy.cpp:177 (Added); `a + std::min(b, kMaxCredits - a)` at 6 sites; `x < 0x1p63 ? cast
    : kMaxCredits` at 4.
- Proposed: `J/source/engine/math/include/jettison/math/Integer.h`, which needs no glm:
  - `template <std::unsigned_integral T> constexpr T DivideUp(T, T)` and `AlignUp(T, T)`
  - `template <std::signed_integral T> constexpr T FloorDivide(T, T)` and `FloorModulo`
  - `enum class Round { Down, Up, HalfUp }` with `std::optional<std::int64_t> MulDiv(std::int64_t a,
    std::int64_t b, std::int64_t d, Round)`
  - `std::int64_t SaturatingAdd(std::int64_t, std::int64_t)` and `template <std::integral T> T
    SaturatingCast(double)`

  The proposed homes differed: j2 put it in core/Align.h, the others in math. Math wins. Jobs gains a
  dependency on math.
- Differences to settle:
  - Each money site's rounding (ceil, floor, half up) is a game rule. Keep it per call.
  - m1 proposed half away from zero, which differs from Owed's half up for negative values. Use HalfUp.
  - Bindings keeps its 4 GiB check around the shared AlignUp.
- Risk: money is hashed world state. With each site's mode kept, the results are bit-identical. Run Manifest's
  suites and pins.
- Effort: small (Jettison), medium (Manifest).

**H7. Math finiteness: `IsFinite(glm::vec)`, `FiniteNonNegative`, `FinitePositive` [high]** (j2, j4, j5, j9,
 m1, m3)
- **Fixed in Jettison 2026-12-10; Manifest's sites moved 2026-12-10.** `Math/Vector.h` holds IsFinite for
  vectors and quaternions, FiniteNonNegative, FinitePositive and FiniteWithin; the seven copies, the inline
  vector tests the entry names and Pathfinding's Admissible call them. Scalar checks written inline across the
  loaders stay as they are.
- Where: 7 definitions in 6 files (rg):
  - J/source/engine/physics/src/PhysicsWorld.cpp:608, :614
  - J/source/engine/ai/src/Courses.cpp:23
  - J/source/engine/animation/src/ClipFile.cpp:99
  - J/source/engine/dock/src/Definitions.cpp:37
  - J/source/engine/scene/src/Sequence.cpp:142
  - J/source/tools/cook/MetaHuman.cpp:101

  Written inline at physics Shapes.cpp:49, BlendSpace.cpp:267, Sequence.cpp:448, Scene.cpp:418 and :513, and
  M/source/game/space/src/Galaxy.cpp:114. LevelError.cpp:62 is B5.

  "Finite and ≥ 0":
  - M/source/game/space/src/StarSystem.cpp:29 (NonNegative)
  - M/source/game/content/src/Content.cpp:738 (NotNegative; also Positive at :57 and Fraction at :732)
  - J/source/engine/ai/src/Pathfinding.cpp:17 (Admissible)
  - inline in Cruise.cpp, Routes.cpp and M/source/game/world/src/State.cpp (15 isfinite calls)
- Proposed: `J/source/engine/math/include/jettison/math/Vector.h` with `template <glm::length_t L, typename T,
  glm::qualifier Q> bool IsFinite(const glm::vec<L, T, Q> &)` (and a quaternion overload), `bool
  FiniteNonNegative(double)`, `bool FinitePositive(double)` and `bool FiniteWithin(double, double, double)`.

  The alternative (j4): set GLM_ENABLE_EXPERIMENTAL on the glm target, as the standards allow, and call
  `glm::all(glm::isfinite(v))` natively.
- Risk: none.
- Effort: small.

**H8. Math colour: `SrgbToLinear`, `LinearToSrgb`, `UnitToByte` [medium]** (j7, j8, j9)
- **Fixed 2026-12-10.** `Math/Colour.h` holds SrgbToLinear, LinearToSrgb and UnitToByte, which render's
  texture levels, the cook's and the theme's tests call. The Python copies stay: a script cannot call the
  engine, and they write source images, not cooked ones.
- Where: J/source/engine/render/src/Texture.cpp:71, :77, :98 (literals); J/source/tools/cook/Texture.cpp:47-88
  (named constants); J/source/engine/ui/imgui/tests/ThemeTests.cpp:75-87. Python copies in
  J/scripts/make-sample-textures.py:243 and J/scripts/import-metahuman.sh:506, :680.
- Evidence: the same IEC 61966-2-1 formula and constants (rg confirmed).
- Proposed: `J/source/engine/math/include/jettison/math/Colour.h`. The cook, which does not link render,
  reaches it there.
- Risk: none, since the formula is the same. Ties to B9.
- Effort: small.

**H9. Math orientation and easing: `LookRotation`, `Ease(double)`, `AnyPerpendicular`, `ClampLength`,
 `RotationVector`, `EulerXyz`, `Corners`, `EmptyAabb`/`Enclose`, `ToUnorm16`/`ToSnorm16` [medium]** (j2, j4,
 j5, j6, j7, j8, m3)
- **Partly fixed 2026-12-10.** In math now: AnyPerpendicular (debug draw, the light gizmo, the test meshes),
  ClampLength (steering's two), Corners (debug draw, the dock's deck shape) and ToUnorm16/ToSnorm16 (the cook,
  render's model streams). Left, since one shared formula would move a pin or a frame: LookRotation (scene
  normalises and falls back to Z then X, transit hands quatLookAtRH an unnormalised direction and X past
  0.999999), Ease (scene's float uses std::pow, and 349,000 floats in [0, 1] change under transit's
  multiplications; the dock-sequence reference frame blends by it), Shadows' perpendicular, RotationVector
  (physics' glm::angle and axis against steering's atan2) and EulerXyz (animation's float quaternions against
  scene's double matrices). EmptyAabb/Enclose is left too: each copy is two glm::min/max lines, and their
  starting values differ on purpose (the MetaHuman morph bounds start at 0, a sparse accessor's base).
- Where:
  - LookRotation, 3 copies: J/source/engine/scene/src/CameraRigs.cpp:27 (falls back to Z, then X);
    J/source/engine/transit/src/Path.cpp:36 (Facing: X when |y| > 0.999999);
    M/source/game/space/src/StarSystem.cpp:254-258, a copy of transit.
  - Ease: J/source/engine/transit/src/Path.cpp:27 (Eased) is Math's InOutCubic in double, written with
    multiplications where Math uses std::pow (rg confirmed). Scene casts to float to call Math::Ease at 3
    sites.
  - A vector perpendicular to an axis: DebugDraw.cpp:39, Application.cpp:281 and test_meshes.cpp:987
    (threshold 0.9); Shadows.cpp:62 (0.99); prefilter.frag and particles.glsl.
  - Clamp a vector's length: Steering.cpp:50 (HeldTo) and inline at :229.
  - Quaternion to rotation vector: PhysicsWorld.cpp:440 and Steering.cpp:133.
  - XYZ Euler angles: ClipFile.cpp:90 and SceneSystems.cpp:139. The docs require the two to agree.
  - A box's 8 corners: DebugDraw.cpp:67 and dock Definitions.cpp:338.
  - Min/max box accumulation: about 10 copies (Thickness.cpp:40 Box, LevelError, MetaHuman, test_meshes,
    GeometryTests).
  - Unorm16 and Snorm16: Cook.cpp:61, :818, :832, :843 and Model.cpp:34, :131.
- Proposed: in math, `glm::dquat LookRotation(const glm::dvec3 &forward, const glm::dvec3 &up = {0, 1, 0})`,
  `template <typename T> T Ease(Easing, T)` written without pow, `AnyPerpendicular`, `ClampLength`,
  `RotationVector`, `EulerXyz`, `Corners(const BasicObb<T> &)`, `EmptyAabb<T>()`/`Enclose`, and
  `ToUnorm16`/`ToSnorm16` (with lround).
- Risk, which is the reason each needs care:
  - LookRotation: choosing one fallback moves transit's and Manifest's hashes on a vertical path.
  - Ease: must keep the multiplications, or the world pins move.
  - AnyPerpendicular: adopting it for Shadows moves the reference frames, so leave Shadows out.
  - EulerXyz: stays double in the scene path, or the reference frames move.
  - RotationVector: changes the physics and ai replays.
  - Unorm16: GLM's packUnorm differs from lround and the cooked bytes are pinned, so keep lround.
- Effort: small each.

**H10. Math shapes: converge on math's types instead of keeping the copies (paired with deleting the unused
 half, Y1) [high]** (j2, j4, j5, j6)
- **Fixed 2026-12-10.** Render's BoundingSphere and Ai::Sphere (an alias for now) are Math::DSphere; render's
  Frustum is Math::BasicFrustum<double, 5>, its test Math::Intersects; dock's turned box and its separating
  axis test are Math::DObb and Math::Intersects; the octree calls Math::Intersects for boxes, and
  Spatial::Overlaps is gone; the rail's spline is Math::CatmullRomSpan. Each keeps its caller's arithmetic;
  the knot floor applies only to rail points closer than 1e-8 m. Left: Ai::Box, whose quaternion a matrix
  would round differently on ai's pinned courses, and the dock's point-in-box, whose centre-and-size test
  rounds differently from Spatial::InBox's corners.
- Where:
  - Sphere, three identical structs:
    - Math::DSphere (J/source/engine/math/include/jettison/math/Bounds.h:21), with no caller
    - Render::BoundingSphere (J/source/engine/render/include/jettison/render/Culling.h:22), about 50 uses
    - Ai::Sphere (J/source/engine/ai/include/jettison/ai/Courses.h:18), also used by M/source/game/space
      Routes and Cruise
  - Oriented box: Ai::Box (Courses.h:26) and dock's `Oriented` (Definitions.cpp:44), with an SAT overlap test
    at :84; Math::DObb has no caller.
  - Frustum: Render::Frustum (5 double planes, Culling.h:42) against Math::Frustum (6 float planes).
  - Box overlap: Spatial::Overlaps (Queries.h:72) against Math::Intersects(DAabb, DAabb). Point in a box: dock
    Definitions.cpp:111 and Spatial::InBox.
  - Centripetal Catmull-Rom: J/source/engine/scene/src/Sequence.cpp:165-184 against
    J/source/engine/math/src/Spline.cpp:23-40, line for line, double against float.
  - ReversedInfinitePerspective is copied into math's test (IntersectTests.cpp:164).
- Proposed:
  - Templated shapes in the precision their callers use: `Math::DSphere` (`center` becomes `centre`).
  - `template <typename T, std::size_t N> struct BasicFrustum` with `Intersects(BasicFrustum, BasicSphere)`.
  - `Math::DObb`, with dock's SAT test as `Math::Intersects(const BasicObb<T> &, const BasicObb<T> &)`.
  - `template <typename T> glm::vec<3, T> CatmullRomSpan(std::span<const glm::vec<3, T>>, std::size_t span, T
    u)`.

  Render keeps ViewFrustum as the constructor. Ai::Sphere becomes an alias at first.
- Risk:
  - Render culling: keep the arithmetic as it is and the reference frames do not move.
  - Sequence rails: math's knot floor of 1e-4 applies only to rail points closer than 1e-8 m; re-run
    SequenceTests.
  - ai and dock are DETERMINISTIC: keep their arithmetic and run the pins.
- Effort: medium.

**H11. Sim entity order: `InEntityOrder<C...>(const entt::registry &)` and
 `SortByEntity(std::vector<entt::entity> &)` [high]** (j4, m2, m3)
**Fixed in Jettison 2026-12-10; Manifest's sites moved 2026-12-10.**
- Where: 17 inline `sort(..., to_integral)` sites (rg) and 2 more through BehaviourTree's `order` lambda.
  Jettison has 7: J/source/engine/dock/src/Sorted.h:18,
  J/source/engine/transit/include/jettison/transit/Slot.h:53, Portal.h:55, transit/src/Passage.cpp:188,
  ai/src/BehaviourTree.cpp:174 (plus 2), ai/src/Steering.cpp:455, and J/source/test/belt_benchmark.cpp:238.
  Manifest has 10: Policy.cpp (4), Company.cpp (3), Cruise.cpp (2) and Travel.cpp:905. Manifest also calls
  Transit::InOrder for things that are not slots (Gates.cpp:330).
- Proposed: a new public `J/source/engine/sim/include/jettison/sim/Order.h`. Delete Dock::Detail::Sorted and
  Transit::InOrder.
- Risk: none, since the order is the same.
- Effort: small to medium (about 20 sites in two repositories).

**H12. Time: steps from seconds with an explicit rounding mode, and the time-unit constants [high]** (j1, j4,
 m1, m2, m4)
**Fixed in Jettison 2026-12-10; Manifest's sites moved 2026-12-10.** Up forgives a millionth of a step
(transit's tolerance); ai's waits and intervals, which forgave a billionth, and dock's reservations (B7) take
it too, and no pin moved. Transit throws std::invalid_argument for a span StepsFor refuses, where it
had counted a NaN as one step.
- Where:
  - Jettison has three conversions, each rounding differently:
    - Transit::Steps (Path.cpp:20): ceil after taking off 1e-6, at least 1
    - Docks::ReservationSteps (Docks.cpp:1105): plain ceil (B7)
    - ai WholeSteps (BehaviourTree.cpp:42): ceil after taking off 1e-9, overflow guarded, 0 allowed
  - Manifest has several more:
    - Trade WholeSteps (Trade.cpp:219): exact, refuses a span that is not whole
    - Procurement Steps (Procurement.cpp:1212): llround, at least 1; its turnSteps at :1164 also uses llround
    - Policy (Policy.cpp:2224-2232): std::round, and a day as the rounded hour times 24
    - Company (Company.cpp:1613): round, with a check
    - ActivityLog.cpp:40 and apps/manifest/main.cpp:339
  - Manifest borrows Transit::Steps for non-transit clearances (Gates.cpp:281, Lanes.cpp:139).
  - kSecondsPerDay is defined 8 times (rg): Policy, views, Trade, ClientModel, Procurement, ActivityLog,
    ManifestConsole and Company, plus literals in Trade (3) and Content.
  - kSecondsPerHour is defined twice, and Calendar.cpp:15 keeps a private one.
  - ManifestConsole's kStepSeconds duplicates Host::kFixedStep.
- Proposed: `J/source/engine/time/include/jettison/time/FixedStep.h`:
  - `enum class StepRounding { Exact, Up, Nearest }`
  - `std::optional<std::uint64_t> StepsFor(double seconds, double fixedStep, StepRounding, std::uint64_t least
    = 0)`, with one tolerance for Up
  - `inline constexpr` kSecondsPerMinute, kSecondsPerHour and kSecondsPerDay

  Manifest computes one `World::Periods{hourSteps, daySteps, turnSteps}` that trade, procurement, policy,
  company and ActivityLog read (m2). The four audits proposed four names; this merges them.
- Risk: unifying the Up tolerance changes dock reservations (B7), which can move dock results and a world
  hash. Manifest's periods agree today only because Company refuses a step that does not divide an hour.
- Effort: medium.

**H13. Reflect: `IsRegistered`, `LeafOf`, `EnumName<Enum>`, and an enumerator-count check [medium]** (j3, j8,
 m4, m1)
**Fixed in Jettison 2026-12-10; Manifest's sites moved 2026-12-10.** Shape and Bindings read
`Reflect::LeafOf`; the console's Codecs and DataModel's KindOf keep their own tables, since each maps a type
to a function templated on it (a codec) or tells float from double and refuses vectors, which the leaf table
does not say. The count check is `EnumBuilder::ExpectCount(declared)`, for Manifest's Result (B1).
- Where:
  - `entt::resolve(type.info())` as "is it registered": 6 sites:
    - J/source/engine/serialise/src/Shape.cpp:114
    - J/source/engine/script/src/Bindings.cpp:140
    - J/source/engine/ui/imgui/src/Console.cpp:115, :256
    - J/source/engine/sim/src/DefinitionRegistry.cpp:71
    - J/source/engine/sim/src/SimWorld.cpp:77
  - The table of leaf types, four times: Shape.cpp:59-112 and Bindings.cpp:47-143 match line for line;
    Console.cpp:85 (Codecs) and DataModel.cpp:104 (KindOf).
  - Wrappers around `EnumName(entt::meta_any{value})`: ClientModel.cpp:77, ManifestConsole.cpp:68, :74,
    bot.cpp:178, :242, ClientGame.cpp:440, :537.
- Proposed: in J/source/engine/reflect/include/jettison/reflect/Reflect.h:
  - `bool IsRegistered(const entt::meta_type &)`
  - `std::optional<Leaf> LeafOf(const entt::meta_type &)`
  - `template <typename E> requires std::is_enum_v<E> std::string_view EnumName(E)`
  - an EnumBuilder check against a declared count (B1)
- Risk: none; the saved names are unchanged.
- Effort: medium.

**H14. Test support: `jettison_test_support`, linked by Manifest's suites too [high]** (all audits except m2
 and m3; m2 and m3 cover Manifest's own fixtures)
**Fixed in Jettison 2026-12-10; Manifest's sites moved 2026-12-10.**
- Where:
  - Scratch-directory classes: 18 (rg), 14 in Jettison and 4 in Manifest. Jettison: vfs (2), host, audio, app,
    core, resource, ui (2), render (2), sim, physics and fuzz. Manifest: FixtureTests.cpp:599,
    ServerPickerTests.cpp:32, RemoteTests.cpp:936, JournalTests.cpp:46. About 80 more are inline
    `temp_directory_path()/pid`.
  - Log capture: MountsTests.cpp:129, ScriptTests.cpp:44, ServerPickerTests.cpp:66, LogTests.cpp:54.
  - HeadlessImGui: FontFacesTests.cpp:22, ThemeTests.cpp:38, ViewTests.cpp:24.
  - Found across the tables:
    - "catch and return what()" helpers: LayerTests.cpp:113 (Refusal), dock DefinitionTests.cpp:32,
      CollisionFileTests.cpp:75 and ServerPickerTests.cpp:106 (RefusalOf).
    - "contains" checks: DeviceCapabilitiesTests.cpp:32 and CookTests.cpp:346 (Mentions), and
      CrashTests.cpp:100 (Has).
  - Filtering events by type: dock Fixture.h:155, SteeringTests.cpp:300, PassageTests.cpp:112,
    PortalTests.cpp:109, and Manifest's Cruise, Lanes and Gates tests.
  - glTF/GLB builders in the geometry, render, animation, cook and collision suites.
- Proposed:
  - Test support: `J/source/test/support/include/jettison/test/{Scratch,LogCapture,HeadlessImGui}.h`, plus
    `Refusal(call)` and `Contains`.
  - `template <typename T> std::vector<T> Sim::EventsOf(std::span<const Sim::SimEvent>)`, a real API (j4).
  - Shared test fixtures inside modules: `transit/tests/Fixture.h` and `physics/tests/Fixture.h` (j4).

  Manifest's TestHelpers.h includes the support library.
- Risk: none.
- Effort: medium (about 40 test files; adopt as they are touched).

**H15. Core handles: use `Core::Handle` and a public `NextGeneration` [medium]** (j1, j5, j8)
**Fixed 2026-12-10.**
- Where: J/source/engine/ui/include/jettison/ui/UiSystem.h:31 (DocumentHandle; its generations start at 0);
  J/source/engine/audio/include/jettison/audio/AudioSystem.h:41 (SourceHandle);
  J/source/engine/resource/src/ResourceManager.cpp:37.
- Proposed: `using DocumentHandle = Core::Handle<struct DocumentTag>` (and SourceHandle likewise), with
  `constexpr std::uint32_t NextGeneration(std::uint32_t)` in Handle.h. The UI numbers generations from 1. This
  fixes B8.
- Effort: small.

**H16. Core system and path helpers: descriptors, errno text, write-all, and path containment [medium]** (j1,
 j2; m1's and m4's tables)
**Fixed in Jettison 2026-12-10; Manifest's sites moved 2026-12-10** (the journal's `Within` is
 `Core::IsWithin`; the Discord endpoint's socket is `Core::UniqueDescriptor` and its errno text `ErrnoText`).
- Where:
  - RAII file descriptors:
    - J/source/engine/core/src/File.cpp:49
    - J/source/engine/vfs/src/FileSystem.cpp:69
    - Pack.cpp:199-227 and :621
    - FileLock.cpp:56
    - DirectoryWatcher.cpp:65
    - M/source/apps/discord/main.cpp:60 (Socket, found across the tables)
  - Naming errno: File.cpp:90 (Problem), DirectoryWatcher.cpp:31 (SystemError),
    M/source/apps/discord/main.cpp:83 (SystemError), and 10 inline.
  - Write all, retrying EINTR: Log.cpp:317 and Crash.cpp:122, byte for byte.
  - Path containment:
    - DirectoryWatcher.cpp:39 (IsWithin)
    - GltfFile.cpp:1735 (FileWithin, public, used by CookTree)
    - the CookTree.cpp:1536 lambda
    - M/source/game/host/src/Journal.cpp:278 (Within, found across the tables)
- Proposed: `J/source/engine/core/include/jettison/core/Descriptor.h` (`UniqueDescriptor`, `std::string
  ErrnoText()`, `WriteAll` kept signal-safe). In core/File.h, `bool IsWithin(const path &, const path
  &directory)` and `std::optional<path> FileWithin(const path &directory, const path &relative)`.
- The wrinkle: File.cpp's `SystemCalls` seam has to close through the shared type.
- Effort: medium.

**H17. Shared constants [low]** (j6, j8, j9)
**Fixed in Jettison 2026-12-10; Manifest's sites moved 2026-12-10.** One log header per module that logged
 from
several files: render's RenderLog.h, and likewise net, ui, physics (Jolt's trace joins kPhysics), geometry and
the
cook. The byte sizes spelled as 1024s use kKibibyte and kMebibyte (core/Bytes.h); kUsageExitCode is in Log.h.
- Where:
  - kMebibyte: 5 copies (rg), in Application.cpp:244, MaterialCache.cpp:85, ModelCache.cpp:24,
    Renderer.cpp:131 and M main.cpp:77, with mixed double and uint64 types.
  - The render log category `kRender{"render"}` is defined 12 times (rg); kCook 4 times.
  - The usage exit code 2 appears in 6 tools.
- Proposed: `Core::kKibibyte` and `Core::kMebibyte`; one `src/RenderLog.h` per module (the standard asks for
  one category per module); `Core::kUsageExitCode`.
- Effort: small.

**H18. Smaller generic helpers, each with two or more copies [low]**
- `Ecs::TryGet(storage, entity)`, a storage lookup: SceneSystems.cpp:74, unused at :429, :483, :501, :503 and
  :522; SceneDraws.cpp:57; and 4 inline sites in PhysicsWorld. Either one helper, or write it natively
  everywhere (j5).
- `Sim::Transform` ToLocal, ToWorld and Compose: about 15 hand-written sites in dock, ai and physics. Keep the
  expression order, or the dock, ai and physics pins move (j4).
- `Sim::FrameOf`, `Physics::LocalFrameOf` and `Sim::Describe(entt::entity)`: Docks.cpp:87/94,
  Steering.cpp:164, PhysicsWorld.cpp:406/413 and M Gates.cpp:34; "entity {:#x}" is written 7 times (j4, m3).
- `Sim::LastStepOf(step, period)` and `EndsPeriod`: about 12 Manifest sites (m2).
- `Random::Range(double, double)` and `Shuffle(std::span<T>, Random &)`:
  M/source/game/sim/src/Simulation.cpp:59 and 4 `a + NextDouble() * b` sites. Keeping the loop as it is keeps
  the draws (j2, m1).
- `Core::FindSorted(range, key, proj)` and `FindOr`: about 13 lower_bound finds in Manifest, plus LookUp and
  ReadEffectStat (m1).
- `Ai::Join(Graph &, ...)`: Courses.cpp:152, M Routes.cpp:28 and PathfindingTests (m3).
- `Transit::StepBefore(arrivalStep)`: Portal.h:65, Passage.cpp:127, Travel.cpp:856, :861 and Cruise.cpp:937
  (j4, m3).
- Checked narrowing, found across the tables: Bindings.cpp:175 (Count32), BinaryArchive.cpp:142
  (Writer::Count) and Calendar.cpp:38 (Narrow, which goes with Y2). Leave until a third copy appears.
- **Fixed in Jettison 2026-12-10; Manifest's sites moved 2026-12-10, but `ControlledBy`, which moved world
  hashes in five suites.** Storage lookups are written natively
  (SceneSystems' Find is gone; render's SceneDraws copy is lane D's); Sim::ToWorld and ToLocal, in the
  expressions' own order, at the dock's and OnBody's sites (no Compose: one site); Sim::FrameOf,
  Physics::LocalFrameOf and Sim::Describe; Ai::Join; Transit::StepBefore. LastStepOf, Random::Range and
  Shuffle
  have Manifest sites only, so they are Manifest's. `Core::FindSorted` followed on 2026-12-11 (Codex's
  review of Manifest's types, finding 4): it is in `core/Sorted.h` and the engine's seven exact-match
  sorted lookups use it, so Manifest's pins it from the SDK.

---

## 3. Module-level DRY

**D1. Render: GPU constants are kept in step by hand between C++, GLSL and the program YAML, with no
 compile-time check [high]** (j7)
**Fixed 2026-12-10.** The workgroups, the meshlet limits, the stencil bits the post passes test and the debug
 views are each one GLSL constant the C++ static_asserts (clusters.glsl, particles.glsl, deform.glsl,
 meshlet_cull.glsl, post.glsl, debug_view.glsl); a ProgramFilesTests case holds mesh, planet, unlit and
 glass's slot and parameter constants to their descriptors.
- Where: particle, cluster, deform and meshlet group sizes (particles.glsl:59 against Renderer.cpp:140 and a
  literal in particles.comp:14); the stencil bits; the DebugView enum (IRenderer.h:59 against
  lighting.glsl:18); the material texture slots; every slot and variant index of mesh.frag, planet.frag,
  unlit.frag and glass.frag against their *.program.yaml.
- Proposed: put each mirrored constant in a GLSL include that compiles as C++, and static_assert it where that
  include is already compiled (the pattern MeshletCull.cpp:21 uses). Add a ProgramFilesTests case, or generate
  the layout include from the YAML.
- Effort: medium.

**D2. The material file has two readers and two writers: render's, and the cook's yaml-cpp node code [high]**
 (j7, j9)
**Fixed 2026-12-10.** The material and program files are geometry's (geometry/Material.h, the wave
 Math::Wave),
read by render and the cook with Geometry::ReadMaterial, so the cook refuses what the material cache would.
The
cook still edits the material it writes in place through yaml-cpp: WriteMaterial writes the fields in its own
order, which would move cooked bytes. Geometry::kGltfExtensions, kTakenMaterialExtensions, MeshExtras and
GltfBuilder serve Cook.cpp, MetaHuman and test_meshes; cooked bytes and the generated meshes are unchanged.
- Where: J/source/engine/render/src/Material.cpp:65-84, :247, :275; J/source/tools/cook/CookTree.cpp:90-113,
  :600 (FillMaterial), :1409 (Bind). The cook keeps glTF lists in step with geometry: kGltfExtensions at :145
  against GltfFile.cpp:47, and kTakenMaterialExtensions. MetaHuman.cpp:614 writes the GLB extras JSON a second
  time.
- Proposed:
  - Move the CPU half of Material.h (the definitions, ReadMaterial and WriteMaterial, and the resolvers) into
    geometry, which both render and the cook link.
  - Export `Geometry::kGltfExtensions`, `TakenMaterialExtensions` and `MeshExtras(...)`.
  - Add `Geometry::GltfBuilder` (views, accessors, bounds) for Cook.cpp, MetaHuman and test_meshes.
- Effort: medium.

**D3. Manifest money and unit constants are defined in every module [high]** (m1, m2, m3)
**Fixed in Manifest 2026-12-10** (`types/Units.h`).

- Where:
  - kMaxCredits: 5 definitions (rg), in Trade.cpp:45, Procurement.cpp:390, Policy.cpp:51, Company.cpp:46 and
    Travel.cpp:518.
  - kWholeBps: 4 definitions (rg); State.h:535 is the one to keep; Policy's is a double. About 30 literal
    10'000s, 22 of them in Content.cpp.
  - kKilogramsPerTonne: 5 definitions (rg), two of them in Content.cpp.
  - kMicrocreditsPerCredit (Policy.cpp:54) is Decimal::kScale.
- Proposed: one `M/source/game/types/include/manifest/types/Units.h` (content sits below world, so that is the
  shared home), holding kWholeBps, kMaxCredits and the SI factors. Policy uses Decimal::kScale.
- Effort: small.

**D4. Manifest's remote session logic is written twice: the reconnect-and-resend ledger, dialling, admitting,
**Fixed in Manifest 2026-12-10** (`Requests::Submit`, `Host::ForwardTo`, `Remote::ParseEndpoint`,
 `Remote::Outbox`; no shared `Dial`, as the picker and console refuse differently).

 fast-forwarding [high]** (m4)
- Where:
  - The ledger: ClientModel.cpp:561-673 against ManifestConsole.cpp:1059-1807. Same Unsettled vector, same
    nextSequence rule and same redial rule.
  - Endpoint split, pinned key and world content held: ServerPicker.cpp:27-91, ManifestConsole.cpp:1613-1651,
    bot.cpp:123-127 and :259-278.
  - Encode, admit, step: about 16 sites (`Requests::Submit`).
  - Fast-forward and drain: about 20 loops (`Host::ForwardTo`).
- Proposed: `Remote::Session`, `Remote::ParseEndpoint` and `Remote::Dial`, `Host::DescribeContent`,
  `Requests::Submit<T>` and `Host::ForwardTo` (signatures as in m4).
- Effort: medium.

**D5. Manifest content lookups are re-done in each module [medium]** (m1, m2, m3)
**Fixed in Manifest 2026-12-10.**

- Where:
  - Item by id: 8 sites. Hull by id: 4. Venue: 4 (Travel.cpp:77 FindVenue and others).
  - "The selected scenario, or throw": 7 sites, about 21 reads in all.
  - UnitsPerTote: 7 sites.
  - `Find<T>(RegistryName(id))` plus an id check: 22 times in Content.cpp.
  - Travel's `packed` lambda: TonnesAboard can call KilogramsPerUnit for its opened cargo (see Dropped).
- Proposed: in Content.h, `FindItem`, `FindHull`, `FindVenue`, `SelectedScenario`, `UnitsPerTote`,
  `PackedKilogramsPerCubicMetre`, and `FindAuthored<T>` in Definitions.h.
- Effort: small to medium.

**D6. Manifest world and identity reads [medium]** (m2, m3, m4)
**Fixed in Manifest 2026-12-10.**

- Where:
  - Identity lookups that cannot fail: Required or Require at 4 sites, plus 25 inline `JETTISON_VERIFY(x !=
    entt::null)`.
  - Create-or-verify and issue-or-throw: Company.cpp:306, :315 and Trade.cpp:852.
  - Aboard: Company.cpp:864 and Policy.cpp:327 are identical; the view-side copies are in ClientModel.cpp:95,
    FixtureTests.cpp:387 and CompanyTests.cpp:199.
  - Carried and HoldRoom; holding Find, 3 times.
  - Authorisation (director, owned ship): about 10 sites, including two functions both called `Directs`
    (Trade.cpp:1987, Procurement.cpp:766).
  - Travel parses the company ID format (Travel.cpp:1126).
- Proposed:
  - In Identities.h: `Require`, `MustCreate`, `MustIssue` and `IssuedNumber`.
  - In State.h: `Aboard`, `Carried`, `Find(Stock&, venue, item)` and `Operational`.
  - In world: `DirectorOf` and `OwnedShip`.
  - In Query.h: `Held` and `Aboard`.
- Effort: small.

**D7. Manifest enums are listed by hand beside their reflection [medium]** (m1, m4)
**Fixed in Manifest 2026-12-10** (every registered enum checks its count; `EffectDomain`, unregistered, keeps
 its switch).

- Where: EffectStat 3 times (EffectTypes.h:69, EffectTypes.cpp:25, Definitions.cpp:78); World::Kind 4 times
  (State.h:16, State.cpp:15, :568, Identities.cpp:18); switches written by hand in EffectTypes.cpp:97 and ecs
  Components.cpp:6; the TenderState names in traders.cpp:346.
- Proposed: one source per enum (H13), and EnumName elsewhere.
- Effort: small.

**D8. Manifest space: each StarSystem is held four times, and command preambles and body walks repeat
**Fixed in Manifest 2026-12-10** (`Ancestors`, `ShareOf`, `StarSystems`, `TravellerRefusal`, `Crosses`; gates
 keep their own refusal order).

 [medium]** (m3)
- Where:
  - The `m_systems`, Define and HasStarSystem code is copied in Lanes.cpp:68, Cruise.cpp:949 and
    Gates.cpp:100.
  - The traveller refusal checks: Lanes.cpp:94, Cruise.cpp:975 and Gates.cpp:234.
  - Walks up a body's parents: 6 copies (Cruise.cpp:43, :66; StarSystem.cpp:199, :221; Content.cpp:633;
    Travel.cpp:1058). `Solid`: twice.
  - Cruise drive arithmetic: Travel.cpp:109 and Cruise.cpp:782. An even split with the remainder to the first:
    4 copies.
  - Space test fixtures: two Halcyon()s, copied ReadFile and Replace helpers, repeated world set-up.
- Proposed: `Space::StarSystems`, `TravellerRefusal`, `Ancestors`, `Solid` and `Crosses`, and
  `World::ShareOf`, as m3 sets them out.
- Effort: medium.

**D9. Manifest test fixtures [medium]** (m2, m4)
**Partly fixed in Manifest 2026-12-10** (`Hosted.h`, `Scenario.h`, `RemoteFixture.h`; no shared `Hosted` base,
 each suite registering only what it may link).

- Where: 11 `struct Hosted`, each with its own scenario loader, Run/Admit/Outcome and registration order;
  CompressedContent (ManifestConsoleTests.cpp:655, ClientModelTests.cpp:36); the loopback-served world
  (RemoteTests.cpp:72, written inline 8 more times).
- Proposed: `M/source/test/Hosted.h` and `RemoteFixture.h`.
- Effort: medium.

**D10. Manifest copies of Jettison rules [medium]** (j8, m3, m4, j4, j6)
- Where:
  - The mod identifier rule, ".pack" and "engine": J/source/engine/app/src/Mounts.cpp:28-42 against
    M/source/game/host/src/Start.cpp:45-47, :207. These agree today (rg), but they must agree for a server and
    its client to compare content.
  - FixtureTests.cpp:962 (Metres), RoutesTests.cpp:59 and ai CoursesTests.cpp:34 all compute Transit::Length.
  - StringsTests.cpp:43 re-implements StringTable's flattening.
  - Frames.cpp ToRenderSpace is Render::ToRenderSpace (Y-list).
- Proposed: `Vfs::kPackExtension`, `Host::kEngineMount` and `Host::PackageIdentifier`; Transit::Length;
  `StringTable::Entries`.
- Effort: small.
- **Fixed in Jettison 2026-12-10; Manifest's sites moved 2026-12-10.** The three, with Manifest's
  trailing-slash
  case, and StringTable::Entries (a language's own texts, as Load reads them) are in; Transit::Length was
  public already. Manifest's Start.cpp, FixtureTests, RoutesTests, StringsTests and Frames.cpp change at its
  pin.

**D11. Scripts are copied between the repositories [medium]** (j9, m4)
- Where:
  - kanban.py and test_kanban.py are byte-identical in both repositories (cmp confirmed).
  - tidy.py, heavy.sh and fuzz.sh are near-copies, as is ci.sh's bookkeeping (gate_key, the doc checks, the
    gate-passed record).
  - The four smoke scripts repeat their server helpers.
  - capture.sh and smoke-test.sh repeat the validation regex.
  - The review context statement is in 3 prompt files.
  - The Unreal scripts copy `prop`, `export` and asset-path resolution.
- Proposed: Manifest calls Jettison's kanban.py, tidy.py and heavy.sh with `--root` and `--sources`;
  `scripts/lib/gate.sh`; `M/scripts/lib/serve.sh`; `headless_validation_issues`; `scripts/review-context.md`;
  `source/tools/unreal/jettison_unreal.py`.
- Effort: medium.
- **Fixed in Jettison 2026-12-10; Manifest's sites moved 2026-12-10.** kanban.py and tidy.py take `--root`
  (tidy.py `--sources` too, a pattern of paths from that root), fuzz.sh `--root` and `--sources` (its
  targets read from `*_add_fuzz_target`, dictionaries under `dictionaries/`, as Jettison lays them out);
  heavy.sh needed nothing. scripts/lib/gate.sh holds gate_key, the doc checks and the gate-passed record;
  headless.sh holds headless_validation_issues; scripts/review-context.md the context statement the three
  prompts open with; source/tools/unreal/jettison_unreal.py the Unreal helpers (with W7). Manifest's
  switch, its serve.sh and its fuzz layout are the pin batch's.

**D12. Render internals [medium]** (j6, j7)
**Fixed 2026-12-10.** The device's required features are DeviceChoice.cpp's kRequiredFeatures; extensions are
 enumerated by DeviceExtensions, and deviceFault is a capability. The DRM query stays per candidate, since
 capabilities are read only from a 1.4 device. TanHalfFov serves the double-precision sites; the projection
 and the environment's pixel angle keep their float tangent, so no frame moves. The stencil formats are
 StencilChoices' one list since W5.
- Where:
  - The required device features are checked in one list and enabled in another (DeviceContext.cpp:539 and
    :663); device extensions are enumerated 4 times.
  - Stencil formats are kept in 4 places, VersionText twice, EncodesSrgb twice (by comment), PathSettings
    twice.
  - One image barrier is built by hand 3 times; MipLevels twice.
  - The active camera is found 4 times (SceneView.cpp:14; Application.cpp:2234, :2352, :2893).
  - The camera defaults, and the tangent of half the field of view (7 sites).
  - Material.cpp re-implements `ranges::find` with a projection.
  - A matrix row is taken by hand where `glm::row` exists.
- Proposed: one feature table read by both Unsuitable and CreateLogicalDevice; deviceFault and DRM in
  DeviceCapabilities; `RecordImageBarrier` in PassBarriers.h; `Scene::ActiveCamera(registry)`; the rest as j6
  and j7 set them out.
- Effort: medium.

**D13. Shaders [medium, low]** (j7)
**Fixed 2026-12-10**, noise and hashing kept apart as below. π, luminance and the post push block are
constants.glsl, colour.glsl and post_pass.glsl; the bitangent is normal_map.glsl's Bitangent and a
tangent-space
vector its FromTangentSpace; the rings along a ray are RingAlong; a light's arrival ArrivalOf; view
reconstruction
view.glsl's ViewPointAtDepth and ViewDepthOfReversed, and the view ray frame.glsl's ViewDirection; d'Eon's
table
SkinGaussians; the masked coverage MaterialMaskedCoverage. The anisotropy's tangent-plane direction keeps its
two
terms, a third of zero being a different sum to the driver. Every reference frame is byte-identical.
- Where:
  - π under 4 names, and 6 literals.
  - Hash functions 4 times, value noise and fbm 3 times.
  - Ring compositing twice; the tangent frame 5 times; local light arrival twice.
  - View reconstruction and view rays.
  - d'Eon's skin table twice; the masked-coverage call 3 times; the `Post` push block 5 times.
- Proposed: `include/constants.glsl` and `include/noise.glsl`, and the helpers j7 names.
- Risk: noise and hashing are pinned by the reference frames, which then need `capture.sh --references
  --update`.
- Effort: medium.
- **Noise and hashing kept apart, 2026-12-10**, as no two copies are the same function. The hashes are four
  algorithms: the particles' PCG, the sky's PCG3D, the rings' sine's fraction and the planet's fractions and
  products. The value noise is the sky's in space over PCG3D, the planet's in space over its own hash and the
  rings' along a line over theirs. The octaves differ in their noise as well as their tuning (the sky's offset
  each octave and never faded, the planet's and the rings' faded by the footprint), and GLSL cannot pass a
  noise to a shared loop. planet.frag's Hash, Noise and Fbm are PlanetHash, PlanetNoise and PlanetFbm, as the
  sky's and the rings' are named for their owner, and PlanetHash and RingHash say the reference frames pin
  them; the SPIR-V is the same but for names. Merging them (0308252c, not taken) moved 33 of 58 views.

**D14. Dock, transit and ai [medium]** (j4)
- Where:
  - "Stand a vehicle's steering down" is written 4 times (Passage.cpp:23, Docks.cpp:110, Steering.cpp:357,
    :509, BehaviourTree.cpp:131).
  - `Capability(float)` is byte-identical in physics Flight.cpp:25 and ai Steering.cpp:85.
  - Passages::Attach writes NextArrival out by hand.
  - kArrivalClearance is defined twice.
  - Docks.cpp repeats itself in 4 places; `Steer` is `get_or_emplace`.
  - SnapshotPicker repeats PhysicsWorld's layer and shape set-up.
- Proposed: `Ai::StopSteering` and `LetGo`, a public `Physics::Capability`, and the local fixes j4 lists.
- Effort: small.
- **Fixed 2026-12-10.** Ai::StopSteering and Ai::LetGo stand steering down (Transit::GiveUpDestination keeps
  its
  "only if it had a destination"); Physics::Capability is public; Passages' quiet is NextArrival<Passage>;
  Transit::kArrivalClearance is one constant; Docks' Steer is get_or_emplace, and its frame checks are
  Sim::FrameOf, Physics::LocalFrameOf and, where two were the same test, Beside; SnapshotPicker checks a
  shape's
  name and reads layers from definitions through the world's own (Detail::CheckNewShape, LayersIn).

**D15. Serialise and sim internals [medium, low]** (j3, j5, j6, j7)
**Fixed 2026-12-10.** The binary header is one WriteHeader; Construct and CheckChain serve both
archives; Serialise::LayersOf and YamlArchive::ReadNamed are written; ResourceManager::RegisterTextLoader
serves five loaders. The Refuse helpers for malformed files (scene, colour grade, font, texture) now throw
FormatError, a runtime_error still; Physics' shape refusal, of a call and not a file, keeps
invalid_argument. Left: the binary writer's interning and BinaryRecord's InternInto, one a hashed table
being built and the other a small table edited in place.
- Where:
  - BinaryArchive writes its header twice and interns names twice.
  - The YAML load-and-wrap, default-construct and migration-format checks are repeated.
  - A PatchedFile becomes YamlLayers in the same loop twice (DefinitionRegistry.cpp:105, Scene.cpp:879).
  - The YAML loader boilerplate is in 4 files.
  - About 18 `[[noreturn]] Refuse` helpers: half throw FormatError and half runtime_error (j7). j4 and j6
    judge them not duplication, so this is disputed.
- Proposed: `WriteHeader`, `Detail::Construct` and `CheckChain`, `Serialise::LayersOf(PatchedFile)`,
  `YamlArchive::ReadNamed<T>` and `RegisterTextLoader`. The Refuse helpers: settle on FormatError for
  malformed files; whether to share one helper is the developer's call.
- Effort: small.

**D16. App, ui, script and input [low, medium]** (j5, j8)
- Where:
  - ScriptHost computes a module's memory span 3 times.
  - Console tab completion and history are written in DevTools and again in ManifestTui.
  - AppArguments reads /proc/self/exe itself, although Platform::ExecutablePath exists.
  - GLFW key numbers are literals in 3 places (ToRmlKey, Input::Keys, kKeys), and only part of the mirror is
    static_asserted.
  - Script import names, prefixes and severities are kept by hand.
  - Language-tag logic is split between app and ui.
  - Application's console commands repeat their argument checks.
  - Input names re-implement Config's key-segment rule.
  - Enum name tables are kept beside Reflect (Shape, layers, palettes).
  - The XYZ Euler and PoseOf conversions (H9).
  - Piecewise-linear sampling 3 times.
  - Local pi constants.
- Proposed: as j5 and j8 set them out.
- Effort: small each.
- **Partly fixed 2026-12-10; Manifest's TUI follows its pin.** Done: MemoryOf; Console::Tab and Recall;
  Platform::ExecutablePath in AppArguments (its J84 entry gone); Input::Keys complete, kKeys built from it
  and every key held to GLFW; kSendPrefix, kReadPrefix, the fixed imports by their constants and one
  severity table for both bindings and the log (the generated bindings unchanged); LanguageOfLocale in
  StringTable with one PrimaryLanguage; SceneEntity and ReloadDue in Application (on and off already read
  through Core::ParseSwitch); Config::IsKeySegment for input names; ShapeName, palette and layer names
  each from one table; Scene::PoseOf; std::numbers for the pi constants. Left: the XYZ Euler pair (H9:
  float quaternions against double matrices would move frames); piecewise sampling (Sequence's fade
  interpolates in double where Animation::Sample mixes floats, so the fade's bits would move, and
  MetaHuman's sampler is the cook's, lane C's); render/Camera.h's pi, render's, lane D's.

**D17. Engine composition and tools [medium]** (j9)
- Where:
  - The engine world's composition is a list kept in step by hand (Application.cpp:107, GroundGame.cpp:60,
    belt_benchmark.cpp:134, fuzz World.h:19; 26 files register InFrame). It is a save-order hazard.
  - The cook hand-rolls a thread pool (CookTree.cpp:1094) where WorkerPool::ParallelFor fits.
  - The libktx deleter is written twice.
  - FixedFrame and kStandardGravity (9.81 in the engine tests, 9.80665 in Manifest).
  - test_meshes has its own icosphere and smooth normals.
  - Found across the tables: the `Text(dna::StringView)` adapter is identical in
    J/source/engine/animation/src/ControlRig.cpp:63 and J/source/tools/cook/MetaHuman.cpp:249.
- Proposed: `Physics::ComposePhysicalWorld`, `ParallelFor`, `Physics::FixedFrame`, `Geometry::IcoSphere`, and
  one private DNA header.
- Effort: small to medium.
- **Partly fixed 2026-12-10.** Physics::ComposePhysicalWorld is the shell's, the ground sample's and the fuzz
  world's composition (Manifest's follows its pin; the belt benchmark registers no ControlledBy, so it keeps
  its
  own), and the cook processes its sources on a Jobs::WorkerPool. Open: FixedFrame, a shared
  kStandardGravity (the engine's 9.81 is in pinned physics tests), test_meshes' icosphere, the DNA adapter
  (std::string in animation, std::string_view in the cook) and the libktx deleter (render links ktx_read, the
  cook ktx, which no shared header can name both of).

**D18. Net and host restate values [low]** (j3)
**Fixed 2026-12-10.** The step check is `Time::IsFixedStep` at all four sites; Session keeps its
own refusal, which reports in the Options phase before a world exists. The disconnection's reason is
`Wire::ReceivedReason`, a switch with no default, so a new Reason is a warning there.
- Where: the snapshot header size is written out twice; kChannelCount is aliased 3 times; the Reason list is
  kept by hand in Client.cpp:343; the step check is in 4 places, two of them with the same message;
  Package.cpp spells out the world directories.
- Proposed: as j3 sets them out.
- Effort: small.

---

## 4. YAGNI: delete

Jettison:
- **Y1. Math's unused half [high]** (j2; j6 concurs). The ray tests, float aliases, Transformed,
  FrustumFromMatrix, CubicBezier, and Noise with its FastNoiseLite fetch and probe
  (J/source/engine/math/include/jettison/math/{Intersect,Bounds,Spline,Noise}.h). rg finds no caller outside
  math. Keep the sphere, frustum, box and spline that H10 converges on.
  **Fixed 2026-12-10.** The ray tests, the float shapes and aliases, the plane, Transformed,
  FrustumFromMatrix, CubicBezier, the float CatmullRom and Noise are gone; what H10 converged on stays.
- **Y2. Time::Calendar [medium]** (j1). No caller (rg). FloorDivide moves to H6, the constants to H12. m4's
  **Removed 2026-12-10** (`Calendar` deleted).
  idea of using it in the client is dropped.
- **Y3. Test-only or dead public API in the base modules [low, medium]** (j1). Config's two unused layers and
  SetBool; SimClock pause and compression; Reflect::Attribute::Editable; UninstallCrashHandler; Paths::cache;
  Profile::IsConnected; RealClock Elapsed and MaxTick; ecs Systems() and afterIfRegistered; vfs ReadRange and
  ReadInMount.
  **Fixed in Jettison 2026-12-10; Manifest's sites moved 2026-12-10.** Config is one map (Load, Set,
   SetNumber,
  Unset, Save); the rest is gone. SimClock::ScaledDelta, the seconds it was
  given, went with Manifest's pin (2026-12-10). afterIfRegistered came back with that pin: Manifest's lanes
  and gates order themselves by it against the docks and the cruise.
- **Y4. Unused dependency edges [low]** (j1, j2, j3, j4, confirmed):
  - math in input, dock and physics; in ai, only the tests use it;
  - vfs and core in serialise;
  - spatial in dock;
  - core and reflect in ecs;
  - yaml-cpp in dock: the include and the link, with no use (J/source/engine/dock/src/Definitions.cpp:16,
    CMakeLists.txt:31).

  Re-check after H7 and H9, which add real math uses.
  Math's edges, 2026-12-10: input's is gone; dock, physics and ai now call math (H7, H9, H10), so theirs stay.
  **Fixed 2026-12-10.** Dock's spatial and yaml-cpp and ecs's core and reflect are gone. Serialise's core and
   vfs
  stay: YamlArchive now reads through Vfs and core's Bytes and Text.
- **Y5. Spatial [medium, low]** (j2). Octree `looseness` and its unreachable wanderer path; QueryBox, Overlaps
  and FrameIndices::Frames; geometry's public constants used only inside it; the SpatialIndex alias.
  **Fixed 2026-12-10.** Looseness, the wanderers, QueryBox, Frames and the alias are gone; Overlaps had gone
  with Y1. Geometry's constants stay public: the ones only geometry reads (kMaxReadVertices, kMaxGroupLevels,
  kMaxThickness, the settings' defaults) are limits and defaults its public contracts name.
- **Y6. Sim, serialise and net [low]** (j3). **Fixed 2026-12-10.** Stepper's maxStepsPerFrame parameter
  becomes a named constant.
  DefinitionRegistry::Count goes. Migrations::Reaches becomes private.
- **Y7. Ai and dock [low]** (j4). Four Waypoints accessors (Legs, Obstacles, Boxes, Clearance: rg finds no
  caller); Steering's `m_radii` cache; Docks' unused `time` parameter, threaded through 3 functions.
  **Fixed 2026-12-10.** The cache read a map to save a map read: Steering asks ShapeRadius.
- **Y8. Animation, audio, input and scene [medium]** (j5). Delete HasSceneGraph, AnimationDuration,
  LevelCount, ContextDepth, HasDevice, SampleRate, AudioOptions::sampleRate and SoundSources::Size. Make the
  Sync* types, RailPoint, JoystickNameKey and SceneFile private. ModelFile.h is a second name for
  Geometry::GltfFile (7 production and 40 test uses).
  **Fixed 2026-12-10.** The mixer's rate is a constant of the audio system (48 kHz, as the option's default
  was). Sync* is animation's src/Sync.h, RailPoint scene's src/Rail.h, and SceneFile Scene's private File.
- **Y9. Render [medium]** (j6, j7, confirmed where marked):
  - DeviceContext: FindSupportedSurfaceFormat and FindSupportedPresentMode (Swapchain chooses with its own
    code), HasStencilComponent, GetPresentQueueIndex, CopyBufferToImage, Capabilities(), the default
    constructor, three SetDebugName overloads, an unused format parameter, and a repeated branch (confirmed).
  - DebugDraw::Polyline (confirmed) and Box.
  - GpuProfiler::Measures and ImGuiRenderer's default constructor.
  - The hand-made ImGui descriptor pool of 11,000 descriptors; the backend can make its own.
  - PassList's KindOf (2) and ResourceName (confirmed); IsWrite and SphereTessellationError become private.
  - 27 test-only Post:: forwarders and the Particles and Shadows wrappers. Tests include the GLSL, as
    BrdfTests already does.
  **Fixed 2026-12-10.** Post::LensSupported and Post::FloodStride stay: the renderer calls them.
- **Y10. Render's `diffuseTransmission` [medium]** (j7, confirmed). One parameter and two texture slots in
  every mesh material block, cooked and uploaded, read by no shader. GltfFile keeps accepting the extension
  and ignores it.
  **Fixed 2026-12-10.** The cook takes the extension and gives nothing from it.
- **Y11. Shaders [low]** (j7, confirmed). `ShadeSurface` and `Luminance()` have no caller; Luminance moves to
  the constants include.
  **Fixed 2026-12-10.** Luminance stays in colour.glsl, which post.glsl now includes for the Karis weight: a
   function in an include the render suite compiles as C++ has external linkage, so constants.glsl, which
   several of those include, holds constants only.
- **Y12. App, ui and script [medium]** (j8, confirmed):
  - Game hooks with no override in either repository: SyncProxies, ShuttingDown, DrawPanels, TakeEvent,
    PickOrigin, NameEntity, NameIdentifier.
  - Shell methods no game calls, and with them the Reasons.h path.
  - DataModel::ChangedAll and ScriptHost::UnloadAll.

  Keep PlaySequence, SetFade and SceneReady if Manifest's L70 is to use them (section 5).
  - **Fixed 2026-12-10.** The seven hooks, fourteen Shell methods, Reasons.h and Reasons.cpp, ChangedAll and
    UnloadAll are gone, and the shell no longer shows OnRails in snapshots for the reasons. Kept:
    PlaySequence, SetFade, SceneReady, and
    the engine's reasons.yaml tables (shipped for every game, the user's 2026-11-27), with their check.
- **Y13. Tools [low]** (j9). Fuzz Scratch::Remove and Directory (confirmed). Rename
  JETTISON_PLANNED_DEPENDENCIES to JETTISON_DEPENDENCY_PROBE.
  - **Fixed in Jettison 2026-12-10; Manifest's sites moved 2026-12-10.** Fuzz's Scratch lost both when it
    became Test::Scratch. Manifest's external/CMakeLists.txt sets the old name, now inert.

Manifest:
- **Y14. Space leftovers from the retired sample [medium]** (m3, confirmed):
  **Removed in Manifest 2026-12-10.**
  - the galaxy and star-system file readers and writers, RegisterGalaxyTypes, FindBySystemFile,
    GalaxySystem::system and scene, and CheckPath; Content stops making up paths;
  - the course-based crossing costs (CrossingByCourse, CourseTime, SystemObstacles);
  - Frames.h's test-only ToRenderSpace, ToSystem, ToLocal and LocalPosition, and PresentationTime;
  - the unused HasStarSystem of Gates and Cruise.
- **Y15. Small dead parts [low]** (m1, m2, m3, m4):
  - GameModeNode::hullIds and driveIds: written, and read only by DataTests (confirmed).
  - Decimal::Whole.
  - EffectStat's operator<.
  - EffectTypes exports used only inside its file.
  - Trade TenderPrice and Reliefs become internal.
  - Progression NodeIds, AddResources and HasNode.
  - BanDigest becomes private (confirmed).
  - GoodRow bidTotes and askTotes (confirmed), Screen::live, and SetRefuel's shipId.
  - Trade's internal CancelAt duplicates the public one.

---

## 5. YAGNI: needs the developer's decision

- **Q1. Manifest's sandbox store: `market`, `ecs::EntityStore` and most of `effects` [high]** (m1, m2, m3)
  - The sandbox was kept on 2026-11-25 (M/docs/sandbox.md:12-14), but sandbox.md:45-46 itself records these
    parts as "Tests only; the console does not use them" (confirmed).
  - market is about 5,300 lines with its suite; Marketplace's fee and cost code is copied in trade.
  - Live callers keep only `EffectCatalogue::Default`, `Has` and `Find`, and `ShipEffectEngine::Stats` (m3:
    one free `ShipStats` function would do).
  - Decide whether "the sandbox stays" covers these three.
- **Q2. Script tree tasks [medium]** (j8). TaskCall, AnswersTask, Tasks, Task, HaltTask, the Task* definitions
  and Impl::Tick. No consumer, and J04 says none yet. docs/scope.md:168 lists them as In.
  - **Removed 2026-12-10.**
- **Q3. Shell hooks for L70 [low]** (j8). PlaySequence, SetFade and SceneReady are plausible for Manifest's
  jump cutscene (p9).
- **Q4. Engine capabilities with no consumer [low]**:
  - MapCamera (j5): scope In; no Manifest map card.
  - AudioSystem::PlayPlaylist (j5): keep, and tell Manifest it exists.
    - **Kept 2026-12-10**, the developer's: for end-game music.
  - Utility AI (j4): keep; policy-scripts-plan plans it, and CheckDecision has no production caller.
  - Transit Passages and Portals (j4): no independent engine consumer, which AGENTS.md asks for.
  - Spatial QueryNearest (j2).
    - **Removed 2026-12-10.**
  - Rig::SocketTransform and EvaluatePose (j5), against J60.
  - Reflect `Moddable` (j1): set everywhere, read nowhere.
    - **Removed 2026-12-10**, the developer's; Manifest's sets go with its pin.
- **Q5. Tools in scope with no use [low]** (j9). Flotsam (scope.md:316, against "ship with no editing tools");
  the jettison_bake_collision executable; the cook's rdo, zstdLevel and mipmaps settings (documented;
  untested).
  - Flotsam: **Kept 2026-12-10**, the developer's, until it is known not to be needed.
  - jettison_bake_collision: **Removed 2026-12-10.** The collision library the cook calls stays.
  - The cook's texture settings: **Kept, tests added 2026-12-10.** The cook's suite shows each changes
    the output as it says.
- **Kept as planned, no action:** physics CastRayAll and the other all-hit queries (J07); FindClampGrips
  (J20); the migration machinery (formats change in place until player testing); shaders compiled as C++ as
  test seams; the console's sandbox commands (m4).

---

## 6. Wrappers over dependencies

Proposed to remove (no compelling reason):
- **W1. `JETTISON_PROFILE_ZONE`, `_FUNCTION` and `_FRAME` rename Tracy's macros [medium]** (j1). 49 sites.
  Profile.h includes Tracy publicly, and Tracy compiles to nothing without TRACY_ENABLE. Call ZoneScopedN,
  ZoneScoped and FrameMark natively. `_PLOT` is weak: it widens integers and keeps arguments "used"; casts at
  its sites would do the same.
  **Fixed in Jettison 2026-12-10; Manifest's sites moved 2026-12-10.** Jettison calls Tracy's macros;
  `JETTISON_PROFILE_ZONE` went with Manifest's pin (2026-12-10), its zones ZoneScopedN. `_PLOT` stays:
  compiled out, a value
  only a plot reads (the shell's `steps`) would otherwise be an unused variable.
- **W2. `Math::Noise` over FastNoiseLite [high]** (j2). No caller; goes with Y1.
  **Fixed 2026-12-10.** Noise and FastNoiseLite are gone, with its fetch and probe.
- **W3. libsodium helpers in net and vfs [medium]** (j1, j3):
  - StartSodium twice (sodium_init is already idempotent and thread-safe);
  - Seal::Hex, PackKeyText, and Token.cpp's Hex over Seal::Hex;
  - Wipe (sodium_memzero plus clear).

  Call libsodium natively. The one rule that is ours is the exact-length key parse (Seal ParseKey,
  ParsePackKey): weak; keep one copy. M/source/apps/discord/src/Interactions.cpp:287, :292, :341 already calls
  libsodium natively. j3 withdrew its own proposal of a shared sodium module, and j1's core hex codec would be
  our own code rather than a wrapper, but it duplicates libsodium.
  **Fixed 2026-12-10.** net and vfs call sodium_init, sodium_bin2hex and sodium_memzero themselves; the one
   key
  text pair is Vfs::PackKeyText and ParsePackKey, which net's keys and tokens (32 bytes each) use too.
- **W4. Manifest's EntityStore component pass-throughs [medium]** (m1, m2, m3). Add, Put, Get, Remove,
  **Removed in Manifest 2026-12-10** (with `market` and the effect engines, D-152).
  HasComponent, View and ComponentCount are emplace, try_get and view renamed. World::Identities meets the
  same stable-ID rule with a native registry. Decide with Q1.
- **W5. DeviceType and StencilFormat restate Vulkan enums [low]** (j6). The stated reason, testing without a
  device, does not need them: vulkan_core.h is header-only. The same goes for the hand-coded version masks.
  This also settles D12's VersionText and stencil lists.
  **Fixed 2026-12-10.** The reason keeps its major.minor form, the log its full version.
- **W6. Thin one-line renames [low]**:
  - DeviceContext's 17 SetDebugName overloads become one template (j6).
    **Fixed 2026-12-10.**
  - ImGuiRenderer's Begin, End and Render forwarders (j6).
    **Fixed 2026-12-10.**
  - Dock `Steer` becomes `get_or_emplace` (j4).
  - `Wire::Open` (j3, marginal).
  - FrameWorld::Bodies() (j4, cosmetic).
  - Script ObjectOf, Sequence and FieldIn over EnTT meta (j8).
  - DevTools Rgba and ToImVec4: devtools links imgui PUBLIC anyway (j8).
  - The EnumName wrappers (m4; H13).
  - ClientModel `Whole` is llround, and Http's two-argument `Matches` (m4).
  **Fixed in Jettison 2026-12-10 (lane C's part): dock Steer, Wire::Open, FrameWorld::Bodies, script Sequence
   and
  FieldIn, DevTools Rgba and ToImVec4.** FieldIn's const form needed a cast, which is now Reflect::AddressOf's
  const overload, used by the binary archive too. Script ObjectOf stays: EnTT's meta_any gives its object
  only as const (base().data()), so the mutable form is a const_cast, kept in one place with its reason.
- **W7. The Unreal `prop()` swallows every exception from Unreal [low]** (j9). A renamed property silently
  reads as its default. Call get_editor_property natively, and catch only the missing-property error where a
  property is optional on purpose.
  - **Fixed 2026-12-10.** It had: betty's GroomManifest.json has materialSlot "" in all 13 groups, as 5.8's
    card and helmet descriptions hold MaterialSlotName as a property not exported to Python, and
    procedural_mesh is ProceduralMesh_DEPRECATED. Both reads are gone, as nothing reads them. A material's
    parent and override_subsurface_profile, which a base material lacks, go through
    jettison_unreal.optional_property, which catches only Unreal's "Failed to find property".
- **W8. Manifest's SystemPosition and LocalPosition wrap glm::dvec3, and every user unwraps them at once
  **Removed in Manifest 2026-12-10** (positions are `glm::dvec3`).
  [low]** (m3). Goes with Y14.

Weak (developer's call):
- **W9. UiSystem and DataModel over RmlUi [medium]** (j8). The adapters, the reflection binding and the
  generational handle are compelling. Modifiers, EventArgument and the input forwarders exist only to hide
  RmlUi. Either expose RmlUi to the shell and ClientGame, or record in decisions.md why RmlUi stays private
  (decisions.md:906 already makes it private to ui).
  - **Fixed in Jettison 2026-12-10; Manifest's sites moved 2026-12-10.** The user's call: exposed. RmlUi::Core
    is
    public through ui, UiSystem::Context gives its context, and Modifiers and the six input forwarders are
    gone; the shell feeds RmlUi itself (App::FeedRml, its key table on GLFW's names). decisions.md:906 is
    corrected and the decision recorded. EventArgument, AsInteger and AsText went with Manifest's pin
    (2026-12-10): an event's handler takes RmlUi's own Rml::VariantList.
- **W10. Small ones**:
  - MANIFEST_CHECK_CONTAINS (m4): keep, and print the haystack on failure.
  - Wire::StartEnet (j3): keep, since it is where Windows start-up goes.
  - The libktx deleter (j9): keep one copy.
  - GpuProfiler's `void*` (j6): use a forward-declared `tracy::VkCtx*`.
    **Fixed 2026-12-10.**

Kept, each with a compelling reason:
- Core::Log over spdlog: keeps spdlog out of public headers, checks formats at compile time, and the crash
  handler reads its tail (j1).
- Config, a layered store that loads YAML; Ecs::Scheduler, since entt::organizer has no phases and nothing
  uses it (j1).
- Reflect over entt::meta: collision and duplicate checks, attributes and the registration lock (j1).
- GenerateTangents over MikkTSpace (it validates and welds; move it to geometry) and GltfFile over fastgltf
  (untrusted input, buffer containment, meshopt) (j2).
- The net module over ENet and libsodium (handshake, replay, limits); Wire::Packer over zstd (bounded frames);
  the archives; the sim snapshot adaptors and EventQueue; the client's DNS thread (j3).
- PhysicsWorld over Jolt, with Convert, JoltRuntime, JoltProfile, Layers, Walker and the debug LineRenderer;
  the entity-order helper, one copy (H11) (j4).
- AudioSystem over miniaudio (the VFS, header checks, handles); ControlRig over RigLogic (it checks the DNA);
  InputCode over GLFW's numbering (static_assert the whole table) (j5).
- IRenderer (a test double exists); DeviceContext's allocation layer and its loader-resolved entry points
  (j6).
- The screenshot, KTX and stb decoders (bounds checks); Overlay; PassList (j7).
- GlfwInput; ScriptHost over WAMR (j8).
- The cook's DNA reader; the fuzz deleters (j9).
- MANIFEST_CHECK_NEAR (absolute tolerance); Interactions' bounded `Matches` (m4).
- Remote over Jettison::Net (m3).

---

## 7. Dropped and not covered

Dropped:
- **TonnesAboard weighing kilogram-traded opened cargo wrongly** (m3, "check"). For a Kilogram item,
  unitsPerCubicMetre is the packed kilograms per cubic metre (M/source/game/content/src/Content.cpp:66-92).
  Travel's formula therefore gives 1 kg a unit, as KilogramsPerUnit does. Not a bug; the DRY stays (D5).
- **Spatial EntitySlots should become entt::storage** (j2). It rested on review finding 2 not having landed,
  but the table is now shared by FrameIndices' octrees and is deliberate
  (J/source/engine/spatial/include/jettison/spatial/Queries.h:101-106).
- **Delete WriteNewFileDurably** (j1). Superseded: B2 gives it its caller.
- **Use Time::Calendar for the client's day** (m4). Calendar has no caller (Y2); H12's constants do the job.
- **j3's first libsodium proposal**, a shared crypto module. j3 itself amended it under the no-wrapper rule
  (W3).
- **"Mounts identifier drift is a real bug"** (j8). There is no drift today (D10): it is a risk, not a bug.
- **Counts replaced with rg's**:
  - from_chars: 41 calls in 24 files (the audits said 25, 30, 40, 42 and 46).
  - Bytes cast to text: 57 in 42 files (they said 41 files, 45, 52, 55/37).
  - Scratch classes: 18 (they said 14 to 17).
  - Lower-casing: 8 sites (j3's count; others said 6).
  - Entity sorts: 17 inline plus 2 (j4's 17 holds; m2's 12 and m3's 15 were short).

Not covered:
- **Most of J/source/engine/render/src/vulkan/.** j6 read DeviceCapabilities, DeviceChoice, DeviceContext,
  Environment, GpuProfiler and imgui/. j7 excluded vulkan/. Renderer.cpp, SceneDraws, MaterialCache,
  ModelCache, Model*, Swapchain, PassBarriers, MeshletStreamer and PipelineCache were seen only where an rg
  reached them.
- **Test bodies.** Every audit skimmed them past their fixtures and helpers.
- **Data.** Content YAML, .cube grades, .gltf fixtures, the RCSS and RML in Manifest's mods, and
  brdf-reference.py's formulas (deliberately independent).
- **Documents.** jettison/docs and manifest/docs were not audited for repetition.
- **GLSL.** Only j7 audited it; the test content's shaders were read only by j7.
- **Things this report did not re-check.** Items marked "(rg)" or "confirmed" were re-checked; the others rest
  on the named audit, including j6's clangd results and m2's caller counts.
