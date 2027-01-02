# Coding standards

The house rules, taken from the code and from what the work on it has taught. Where today's code
disagrees with a rule, the rule is the target, and the code is fixed when next touched. How the
rules are checked is in [build and gates](build-and-gates.md).

## Language and toolchain

- C++20, Clang 21, Linux on x86-64. Why the standard stays at C++20 is in
  [decisions](decisions.md#build-and-platform).
- Text is UTF-8 in `std::string`, with no wide-string types; a hashed `Core::StringId` names
  assets, definitions and tags.
- Formatting is `std::format`. spdlog is configured to use it rather than its bundled fmt.
- The project's warnings stay clean, so the gate's `--werror` can make them errors. A new warning
  is fixed, not suppressed. A warning that cannot be fixed leaves the set with the measurement that
  justified it ([build and gates](build-and-gates.md#warnings)).
- clang-tidy runs the curated `.clang-tidy`, as the first step of the weekly module review, not in the gate. A check is added when it is clean over the sources or
  finds something that gets fixed, and an exclusion says why, with its measurement where there is
  one ([build and gates](build-and-gates.md#clang-tidy)).
- clang-format runs the project's `.clang-format`: Microsoft base, Allman braces, tabs for
  indentation counted as 4 columns, 104 columns a line. `scripts/format-check.sh` checks it, run by
  the worktrunk pre-commit hook and by the gate ([build and gates](build-and-gates.md#formatting)).

### Declaration spacing

The blank lines above a declaration, and above a comment that follows code, are the user's to
apply, with `scripts/space-declarations.py` when they review the code themselves
([build and gates](build-and-gates.md#declaration-spacing)). An agent neither applies nor checks
them, and a review does not report them (the user's, 2026-12-10).

No formatting change, by hand or by a script, reaches inside a string or other literal: a raw string
holding generated code, a shader or a test's expected text is data, and spacing it changes what the
program says. The spacing script skips raw string literals for that reason.

## Naming

| Thing | Style | Example |
| --- | --- | --- |
| Types, enums, enum values | PascalCase | `SceneUpdateSystem`, `State::Running` |
| Functions and methods | PascalCase | `LoadModel`, `Destroy`, `WaitOnWindowResized` |
| Locals and parameters | camelCase | `deltaTime`, `sceneRegistry` |
| Members | `m_` + camelCase | `m_generation` |
| Pointer members (raw and smart) | `m_p` + PascalCase | `m_pDeviceContext` |
| Component fields | camelCase, no prefix | `rotationSpeed`, `active` |
| Constants | `k` + PascalCase | `kPickDistance`, `kSimStep`, `kAudio` |
| Macros | `JETTISON_` + upper snake case | `JETTISON_ASSERT` |
| Namespaces | `Jettison::<Module>` | `Jettison::Render` |
| Files | PascalCase, one main type per file | `SmokeSequence.h` / `.cpp` |
| Content files | kebab-case | `habitable-earthlike-a-normal.ktx2` |

A constant is a `constexpr` (or `inline constexpr`) variable at namespace scope, or a
`static constexpr` member. A log category is one too: `constexpr Core::Category kAudio{"audio"};`.

### Content files

Content files (textures, materials, models and sounds, under `source/test/content/` or a game's
content root) are laid out and named as Manifest's [art standards](../../manifest/docs/art-standards.md#files)
have them, which the engine's test content follows too: kebab-case names, a texture as
`textures/<class>/<asset>/<asset>-<map>`, its map word setting its colour space
(`Geometry::MapWord`), and a material as `materials/<class>/<name>.material.yaml`, naming its
textures as the source tree has them (the cook gives a source image's path its `.ktx2`). The test
content's own textures may be checked in already encoded, as `.ktx2`. A PNG under `ui/` is a picture of
the game UI's: it has no map word, and is copied as it is.

Source packs keep their own names outside the repository, and an import script maps them
(`scripts/import-planet-textures.sh`). Shader programs in `assets/shaders/` predate the rule and are
snake_case (`mesh_triplanar`); fonts keep their upstream names (`Roboto-Medium.ttf`).

## Constants

**Every magic number in production code is a named constant, even when it is used once.** A magic
number is a chosen value: a size, a count, a limit, a tolerance, a duration, a factor. Its name says
what it is, and its comment says why it is that value, when that is not plain. One literal then
cannot quietly serve two meanings, and every use of a value can be found by its name.

Before:

```cpp
if (framesWaited > 60)
	Advance();
```

After (`source/engine/app/src/SmokeSequence.cpp`):

```cpp
// The frames a pick is given to be answered: the next simulation step answers it, which is a frame
// or two at most, unless the world is not stepping, and then the sequence moves on without it.
constexpr int kPickFrames = 60;
```

Not magic: the arithmetic identities of a formula, such as 0, 1 and the 2 of a midpoint, and a
conversion whose unit is named (10'000 basis points). Tests are exempt: their expected values and
fixture numbers stay literal, where names would only bulk them up.

## Headers and includes

- `#pragma once`.
- Public headers: `#include <jettison/<module>/Name.h>`. Private headers in the same module use
  quotes.
- Order: the file's own header, third-party, standard library, then engine headers, as separate
  blocks (`source/engine/dock/src/Docks.cpp` is the model).
- Forward-declare in headers where a pointer or reference is enough; `Application.h` is the model.
- Never configure a library with a macro in a header; configure it on the library's CMake target.
  A macro in a header reaches only the files that include that header first, so reordering an
  include changes the library's behaviour. GLM's `GLM_FORCE_DEPTH_ZERO_TO_ONE` once
  sat in `Model.h` and changed the projection's depth range in this way.

## Comments

**The test: a comment stays only if deleting it would lose something a competent reader cannot
get back from the code, its names and its types.** The code says what and how; a comment says
what the code cannot. Before writing one, try to say it in the code instead: a clearer name, a
type (`std::span`, a strong typedef, a concept), `[[nodiscard]]`, an assertion.

What a comment is for:

- **Why it has this shape**, when the obvious alternative was rejected: a flat vector over a map
  on a hot path, a float where a double looks right.
- **The evidence**: what was measured, with the number, when a decision rests on it. A measurement
  is the reason, not narration.
- **The hazard**: what breaks if someone tidies it. An ordering, a lifetime, a lock, a layout that
  is written to disk or the GPU, a refactor that would break determinism or the ABI.
- **The contract a public header promises** that the signature cannot: preconditions, what it
  throws or returns on failure, who owns what afterwards, units, thread safety.
- **In data files** (YAML, CMake): a pinned version or magic value and why, a key or value another
  tool parses, a constraint from the environment, and what a field means when nothing else
  documents it (`# rgb: tint, a: unused` for a packed shader parameter is the schema, so it stays).

What a comment is not for, deleted on sight:

- Restating the name, type or key below it (`// The shape, by name` over `std::string shape;`).
- Narrating the steps of a function, or explaining standard C++ (`std::move`, RAII, `<algorithm>`).
- The header's comment copied onto the definition in the `.cpp`.
- Section banners (`// ---- Reading ----`, `# ======`): split the file, or let the order and blank
  lines speak.
- Commented-out code or `#if 0`: history is in git.

Before, a comment that restates the name:

```cpp
// The pick distance.
constexpr double kPickDistance = 50000.0;
```

After, a comment that says why the value is this one (`source/engine/app/src/Application.cpp`):

```cpp
// How far a pick reaches: past any platform a vehicle is flown by.
constexpr double kPickDistance = 50000.0;
```

A `TODO` names the question it asks, and is resolved where it was asked. When code changes, a
comment whose reason changed with it is updated or deleted in the same edit. A reviewer strips any
new comment that fails the test. Two more good comments: `ModelCache`
(`source/engine/render/src/vulkan/ModelCache.h`) names a hazard, keying models on paths because a
reload can make a new model where an old one was; the GLM block in `source/external/CMakeLists.txt`
gives evidence, the projection's values with and without the depth-range macro.

## Ownership and lifetime

- `std::unique_ptr` by default, `std::shared_ptr` only when ownership is genuinely shared, and
  raw pointers and references for non-owning access.
- GPU objects use RAII too. Each Vulkan handle is held by `Owned<Handle>` (`render/src/vulkan/Owned.h`),
  and each VMA buffer or image by `Buffer` or `Image`: move-only, freed in the destructor, and
  read as Vulkan's own handle wherever one is taken, not a facade over the API. A member is declared
  after what it is made from, so declaration order is the order of teardown, and no GPU type has a
  `Destroy()`. Nothing calls `vkDestroy*`, `vkFree*` or `vmaDestroy*` outside an owning type.
- Never free a GPU resource a submitted command buffer can still reference. The owning type names
  the fence it waits on: a renderer waits for the device in its destructor before its members go,
  and what a frame replaces waits in an explicit queue, freed once its frame's fence is waited on.
- Caches are keyed on something stable, such as a virtual path or a handle with a generation
  (`Core::Handle`), never on an address. An address is reused by the next allocation, so a key on
  it can name a different object.
- Delete copy operations on any type that owns a resource.

## Components and state

- Components are plain structs with default member initialisers and no behaviour. Systems hold the
  behaviour.
- **Authored state and runtime state are separate fields.** The frame loop never writes to a field
  the scene file stores; runtime state lives in its own field, documented as not written to the
  file. A saved scene must equal the loaded one.
- **One rule, one owner.** A constraint that a loader enforces lives in one function that the
  writer also uses. Every format has a round-trip test.

Before, the frame loop turns the authored transform, so saving the scene records wherever the
animation had got to:

```cpp
transform.rotation += animation.rotationAxis * animation.rotationSpeed * dt;
```

After, the phase is runtime state of its own, and the authored rotation is never written
(`source/engine/animation/include/jettison/animation/Components.h`):

```cpp
struct RotationAnimationComponent
{
	glm::vec3 rotationAxis{0.0f, 1.0f, 0.0f};
	float rotationSpeed{std::numbers::pi_v<float> / 4};

	// The phase of the rotation, owned by the frame loop and not written to the scene file. ...
	float angle{0.0f};
};
```

## Errors

- Exceptions for failures at boundaries (start-up, loading, file and format errors), carrying
  enough context to act on: the stage, the path, the version.
- **Loading bytes.** A file the engine did not write, or a peer's message, is checked before
  anything follows it: every offset, length, count and index it declares lies within what it holds,
  in arithmetic that cannot overflow, and every type is one its use allows, since a library's reader
  (fastgltf's accessor tools) reads wherever it is pointed and may assert rather than refuse. Nothing
  is allocated for what the bytes merely claim: an allocation is bounded by what they can hold, or by
  a named limit whose comment justifies it. The checks live in one function per format, which names
  the file in its refusal (`Geometry::GltfFile::Parse`, a pack's index in `Vfs`); a format a
  library parses is checked before the library reads it. What each format's loader checks is in
  [files and mods](files-and-mods.md#what-a-loader-checks).
- **Content is read through the virtual file system alone** (`Vfs::FileSystem`): the engine's, a game's and a mod's, by our code and by a library's. A library that opens files by itself has that taken out or is given the bytes, as a path in a file it parses could otherwise name any file on the disk.
  What is no content is opened directly: devices, the system's own files, and what the engine writes for itself beside the user's data, as settings, caches, recordings and crash reports are.
- No exceptions inside per-frame or per-step hot paths. Programming errors there are assertions.
- No returned error is dropped. Every `VkResult`, errno, `std::error_code` or failed call's result
  is checked, or a comment beside the call says why its failure cannot matter there.
- Outcomes that are expected and recoverable, such as a lookup that can miss or a command the
  simulation refuses, return `std::optional` or a small result type naming the
  [reason](glossary.md#reason). C++20 has no `std::expected`, and no stand-in library is added
  until a hot path needs an error payload that a result enum cannot carry.
- `JETTISON_ASSERT` checks invariants in debug builds; `JETTISON_VERIFY` checks in every build.
  Neither has side effects in its condition: in a release build an assertion's condition is not
  evaluated.
- A stub that cannot do its job fails loudly with `JETTISON_NOT_IMPLEMENTED()`, which throws. It
  never silently succeeds.
- Reports go through `Log.h`, with one `constexpr Core::Category` per module or subsystem:
  `Log(Severity::Info, kRender, "swapchain {}x{}", width, height)`. Not `std::cerr` or spdlog
  directly, except where there is nowhere else to go: the shell's top-level failure report and usage
  line, which the exit status pairs with (`RenderApplication.cpp`, `AppArguments.cpp`), and the
  teardown, which runs in a destructor with an exception in flight (`Application.cpp`).

## Simulation code

The [simulation](glossary.md#simulation) must give the same result on every run and in every build
type: saves, replays and networked play depend on the same seed and commands producing the same
state hash.

These modules are deterministic: `sim`, `spatial`, `physics`, `ai`, `transit`, `dock`, `time`,
`math` and `script`. `time` holds `SimClock`, which the simulation reads its time from. `math` is
in because the simulation calls it, and its `Random` output is part of the save format.
`script` is in because a script answers a decision inside the step
([scripts](scripts.md)).

Each such module says so in its CMake (`source/engine/dock/CMakeLists.txt`):

```cmake
jettison_add_module(dock
	DETERMINISTIC
	DEPENDS
		...
```

`DETERMINISTIC` compiles the module and its tests with `-ffp-contract=off`
(`cmake/JettisonModule.cmake`), as Jolt does for itself under `CROSS_PLATFORM_DETERMINISTIC`.
Otherwise the compiler may fuse a multiply and an add into one FMA instruction, and the rounding
then depends on the optimisation level rather than on the source. WAMR's interpreter is compiled
the same way (`source/external/wamr/CMakeLists.txt`).

The rules for code in those modules:

- Fixed step only. Never read the wall clock; read `Time::SimClock`. A script's watchdog uses the
  wall clock only to stop a script, never to decide what a call returns.
- Random numbers come from the engine's `Math::Random`, seeded from simulation state. Never use
  `std::uniform_*_distribution` or `std::rand`: their output differs between standard libraries.
- Never let the iteration order of an unordered container, or of an EnTT storage, decide an
  outcome. Sort, or use an ordered container. A save keeps a storage's packed order, but that order
  is a history nobody chose: a removal moves the last element into the gap, and a view of several
  components walks whichever storage is smallest, so an unrelated change reorders it.
- Each API states the numeric representation its determinism rests on. Convert between
  representations explicitly, with checks. The engine imposes no numeric model on a game.
- Positions are `double`, in metres, in their [frame](glossary.md#frame-coordinates)
  ([coordinate frames and units](coordinates.md)).
- No includes from `render`, `ui`, `audio` or `input`.

Before, the storage's order, a history of additions and removals, decides which berth is served
first:

```cpp
for (const entt::entity berth : registry.view<const Berth>())
	Serve(berth);
```

After, the entities are in identifier order, which no storage's history changes
(`source/engine/sim/include/jettison/sim/Order.h`):

```cpp
const auto view = registry.view<const Components...>();
std::vector<entt::entity> entities{view.begin(), view.end()};
std::ranges::sort(entities, {}, [](entt::entity entity) { return entt::to_integral(entity); });
```

## Responsibility boundaries

Engine code provides reusable capabilities; a game's rules, policy and content stay in the game.
Generic modules never depend on sample code or on a game's content. A new shared capability is
proved by an independent consumer of the engine's own as well as by its Manifest integration.
[Game integration](game-integration.md) says how a gap is found and provisioned, and
[scope](scope.md) gives the verdict for each area.

## Reachable without a screen

Every key feature, of the engine and of each game on it, can be used through the console and by scripts, safely, and
then by whatever MCP servers and agents need that make use of those (the user's, 2026-12-30). So a feature that only
a key or a panel reaches is not finished.

- **A command does what the key does,** through the same function, and refuses what makes no sense with the reason.
- **What a player can see can be asked for:** a command prints the state it changes, so that a program knows what
  came of it without a picture.
- **Safely:** a way in from outside the program is closed unless the run asks for it
  ([a way in to a running game](app-shell.md#a-way-in-to-a-running-game)), and what writes, deletes or sends says so in
  its help.
- **An MCP server is a layer over the commands,** and holds no rules of the game's
  ([a model at a game](app-shell.md#a-model-at-a-game)).

## Dependencies

Every third-party library goes through `source/external/CMakeLists.txt`. It is pinned to a tag or
commit, fetched with `FetchContent`, declared `SYSTEM` so its warnings are not ours, and given a
comment saying why it was chosen over the alternative. A new dependency is judged on the project's
criteria: elegance, efficiency, modern C++ usage, interoperability and maintenance. It is added to
`dependency_probe` with at least one real call into it, and it follows the
[integration rules](build-and-gates.md#integration-rules-the-set-follows).

A dependency is used through its own interface, not a wrapper or facade of ours over it: it is taken to be
a lasting part of the code, not something to shield from change upstream (the user's, 2026-12-10). A
wrapper needs a compelling reason of its own, such as a rule of ours the library cannot keep, and says so.

Its licence must let the engine and a game on it be distributed as open source: MIT, BSD, zlib,
Apache-2.0 and the like. A licence that forbids that, or binaries with no source, rules a library
out however good it is (NVIDIA's RTX SDKs, FidelityFX 2; [decisions](decisions.md#build-and-platform)).
So does the GPL, which would make the engine and its games take its own licence.
The licence is read in the repository's own file, not taken from a summary. Content committed to
the repository (test content, samples) is the project's own or generated at build time; a model or
sound under another's licence, even one as open as CC-BY, is not committed, since its attribution
would travel with every copy.

A fact a design rests on about an API, a driver, a device or a library (an extension's name and
operations, a limit, what a version requires, a licence) is checked against its primary source
before code relies on it: the headers, the registry, the library's source, or the device itself
(`vulkaninfo`). The document that uses it gives the date and the source. A claim from a search
summary or another assistant is a lead, not a fact; the plan for [dense geometry and ray
tracing](dense-geometry-and-ray-tracing.md#facts-checked) found several in one transcript that did not
hold.

## GPU code

- **Vulkan stays inside render.** No `Vk` type or Vulkan header appears in a public header outside
  the render module, so the rest of the engine and the game never reach the device.
- **Optional device features go through one capability table.** A path that needs a feature not
  every device has (mesh shaders, ray queries) asks the table, a setting or flag can turn it off,
  and the log says why it is off, as device choice logs a device's reasons. Its fallback is kept
  drawing: a reference view runs with the path forced off.
- **A struct the GPU reads has its layout checked.** Its size and each field's offset are
  `static_assert`ed against the GLSL declaration it must match, so a field added on one side fails
  the build rather than a frame.
- **What decides an image comes in a fixed order.** GPU work whose order depends on which thread
  finishes first (atomic appends) does not decide what is drawn where depths tie: compact in index
  order, or make the result order-independent. The reference frames depend on it.
- **One source, variants for features.** A program that differs by a device feature is a variant of
  the same source (`jettison_compile_shader_variant`), not a copy, so the paths cannot drift apart.

## Testing

- Every module has a doctest suite; work is not done until its suite covers its exit criterion.
- What suites share comes from `Jettison::TestSupport` (`source/test/support`), which Manifest's suites
  link too: a scratch directory of the run's own, the log's records captured, a call's refusal, a
  text check and an ImGui context with no renderer. What a module's own suites share is a
  `tests/Fixture.h` of its own (dock, physics, transit).
- Serialisation has round-trip tests. Simulation has replay tests of the state hash
  ([simulation code](#simulation-code)).
- A suite holds however busy the machine is. A time is given to what is tested, or judged by the stamps that a clock
  other than the test's own thread gave (the kernel's, a frame's as told); nothing is judged by when a thread woke, and
  what is waited for has a limit that only a hang reaches. How fast or how late something is, is a
  [benchmark's](build-and-gates.md#benchmark), a case that is skipped and run by hand, with its figure in the docs.
- What keeps something from one frame to the next says what it does at a cut, in
  [the table of them](rendering-effects.md#what-goes-over-a-cut), and is in the scene of `CutTests.cpp`, whose first
  frames after a cut are held to a bound.
- GPU paths are covered by the headless [smoke test](glossary.md#smoke-test), judged on
  validation-layer output as well as exit status ([build and gates](build-and-gates.md)). An
  optional path is covered both on and forced off ([GPU code](#gpu-code)).

## Commits

The subject is `Area: what changed, and what it was for`, in the style of the commit history
(`Scene round trip: the loader refused the file the writer produced`). The body records what was
measured and why the change takes the shape it does, in plain prose.

Each commit builds and passes the suites of the modules it touches, or a local run that shows it
working. Work is done in batches of a few pieces, each in its own lane
([batches](build-and-gates.md#batches)): once the batch's pieces are merged into `feature-base`,
the format and whitespace checks run there, their findings
are fixed together, and that is all a push needs (clang-tidy is the weekly
[module review](build-and-gates.md#the-module-review)'s first step). The full [gate](build-and-gates.md#the-gate) runs
only when a large section of work is finished, such as a card or a stage, not for each batch or push
(the user's, 2026-12-09). A gate failure is fixed in a further commit, not by rewriting history.

Commits, code, comments and documents use British spelling (serialise, colour).
