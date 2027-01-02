# Build and gates

How to build Jettison, how a game consumes it, and what the gate checks. The rules the
code follows are in [coding standards](coding-standards.md); why a tool was chosen is in
[decisions](decisions.md#build-and-platform).

Everything here runs inside the devenv shell (`devenv.nix`, loaded by `.envrc`). It supplies the
compilers, CMake, Ninja, the Vulkan SDK, the profilers and every script's tools; nothing is
installed system-wide.

## Quick start

```bash
cmake --preset clang-debug                       # configure (once; fetches the dependencies)
cmake --build --preset clang-debug               # build
ctest --preset clang-debug -R '^physics$'        # one suite (the suites are named per module)
build/clang-debug/source/test/render_test        # the shell over the test content, from the root
./scripts/ci.sh --werror --log build/gate.log          # the gate, a large section finished
```

Large media (`.glb`, images, fonts, audio) is in Git LFS. The devenv shell runs `git lfs install`
for you; a checkout without LFS gives the render test 132-byte pointer files.

## Dependencies

There are no submodules. Every third-party library is pinned in `source/external/CMakeLists.txt` and
downloaded by `FetchContent` on the first configure. Each pin's comment says why it is configured as
it is, and why it is held back where it is older than upstream's newest release. What was found wrong in one,
its patch and the test that fails without it are in [the faults of others](faults-of-others.md), which also says
how a patch is tried when its pin moves. Versions were last
reviewed on 2026-11-10; ENet and libsodium were added on 2026-11-20, meshoptimizer on 2026-11-28,
OpenRigLogic's DNA library on 2026-12-02 and RigLogic on 2026-12-03.

| Library | Pin | Linked by | Note |
|---|---|---|---|
| EnTT | v4.0.0 | `reflect`, `ecs` and the modules above | Requires C++20 and CMake 3.28 |
| GLM | 1.0.3 | `math` and most modules | Geometry ABI asserted by the dependency probe |
| GLFW | 3.5.1 | `render`, `app` | Upstream skipped 3.5.0 (bad tag); Wayland's backend, and X11's beside it in `clang-debug` ([one Debug tree](#one-debug-tree)) |
| Dear ImGui | v1.93.0 (commit) | `devtools`, `render` | GLFW and Vulkan backends from the same release; fonts through `imgui_freetype` |
| stb | master, 2026-11-10 (commit) | `render`, `jettison_cook` | No releases; fetched in every tree |
| yaml-cpp | 0.9.0 | `core`, `serialise` and others | |
| fastgltf | v1.0.1 | `geometry`, `render`, `animation` | Downloads its own simdjson 5.1.0 and simdutf; `geometry` reads its extras through that simdjson |
| spdlog | v1.17.0 | `core` | `SPDLOG_USE_STD_FORMAT` |
| doctest | v2.5.3 | the suites | Fetched in every tree |
| Tracy | v0.13.1 | `profile` | **Held back** from 0.15.0 to match devenv's profiler ([profiling](#profiling)) |
| Vulkan Memory Allocator | v3.5.0 | `render`, privately | Header-only; `render` compiles the implementation |
| MikkTSpace | 2020 (only commit) | `geometry` | |
| meshoptimizer | v1.3 | `geometry`, privately | Its vertex and index codecs are `EXT_meshopt_compression`'s ([the cooked model](rendering.md#the-cooked-model)) |
| Jolt Physics | v5.6.0 | `physics`, privately | Double precision, deterministic across build types |
| FreeType | 2.15.0 | `ui`, RmlUi, ImGui | Answers RmlUi's `find_package(Freetype)` |
| RmlUi | 6.3 | `ui`, publicly | Three patches, two null pointers from FreeType it followed, what it shared between contexts of several render interfaces, and a closed document's data views run once more (`source/external/CMakeLists.txt`) |
| miniaudio | 0.11.26 | `audio`, privately | libvorbis and libopus off, Ogg Vorbis by stb_vorbis; backends loaded at run time; two patches, a loop made quicker, and Vorbis (`source/external/CMakeLists.txt`) |
| stb_vorbis | `dev` branch, 2026-12-08 (commit) | miniaudio | 1.25 and five commits: one file, put over the 1.22 that miniaudio carries, and [patched](faults-of-others.md#stb_vorbis) |
| KTX-Software | v4.4.2 | `render` (`ktx_read`), `jettison_cook` (`ktx`, the encoder), never both in one program | **Held back** from v5.0.0-rc2, a release candidate on 2026-11-11; fetched in every tree; both built against the engine's zstd; four patches, a deterministic encoding, two leaks and an ETC1S file's bad data (`source/external/CMakeLists.txt`) |
| WAMR | 2.4.5 | `script`, privately | Fast interpreter with instruction metering; no libc or WASI ([scripts](scripts.md)); one patch, the fuel a call left (`source/external/wamr/CMakeLists.txt`) |
| zstd | v1.5.7 | `vfs` and `net`, privately; `ktx_read` and `ktx` | The library alone, static |
| ENet | v1.3.18 | `net`, privately | Reliable and unreliable channels over UDP ([networking](networking.md)) |
| libsodium | robinlinden/libsodium-cmake 9b2848d | `net`, privately | libsodium 1.0.20 (stable branch) through a CMake wrapper, static |
| OpenRigLogic | 5.8 branch, d3d329b (commit) | `jettison_cook` and `animation`, privately | Epic's; its DNA library and the four it stands on, and RigLogic, scalar, built from its sources, its own CMake left unused ([a MetaHuman from its DNA](characters.md#a-metahuman-from-its-dna), [RigLogic in the engine](characters.md#riglogic-in-the-engine)) |

Three tool sets come from the devenv shell, not from `FetchContent`:

- **Vulkan**: the headers, the loader, the validation layers, `glslc` and `spirv-val`.
- **The scripts' compilers**: lld's `wasm-ld`, which links every script; clang for scripts in C;
  rustc for scripts in Rust, with the `wasm32-unknown-unknown` library nixpkgs ships with it; and
  WAMR's ahead-of-time compiler, `wamrc`, built by `nix/wamrc.nix` from WAMR's release above
  against LLVM 18, since nixpkgs' `wamr` builds only the runtime. The two releases move together.
- **The profilers** ([profiling](#profiling)).

A tree configured without the scripts' compilers builds everything but the scripts, whose targets
then fail saying what is missing.

### Scripts in the build

`jettison_add_script` (`source/CMakeLists.txt`) builds a WebAssembly [script](glossary.md#script)
from C or Rust. Under Nix's compiler wrapper it compiles C with the clang the wrapper wraps, because
the wrapper adds the host's flags and target to anything it compiles.

The script suite's test modules (`source/engine/script/tests/scripts`) are:

| Module | Languages |
|---|---|
| `midi` | C and Rust |
| `limits` | Rust |
| `rogue` | Rust |
| `events` | C and Rust |
| `keys` | C and Rust |

They are built with the tree, not as the suite's dependency, so a change to a reflected type still
builds the suite that reports the bindings out of date. The suite compares the bindings its modules
are built against (`jettison_script.h`, `jettison_script.rs`) byte for byte with what its types
generate. On a difference it writes the generated files into the build tree, to copy over. The
generated C header is left out of the format check. How bindings are generated is in
[scripts](scripts.md#what-a-script-sees-is-generated-from-reflection).

### The dependency probe

`dependency_probe` (`source/test/dependency_probe.cpp`), built while `JETTISON_DEPENDENCY_PROBE` is on
(the default), is one executable that links
`Jettison::App`, `Jettison::Physics` and every third-party library, ENet and libsodium included. It
makes a real call into each (it runs a WebAssembly function, creates a Jolt shape and a KTX texture,
generates tangents) and asserts the GLM geometry ABI, with two exceptions that are stated in its
tests. Vulkan Memory Allocator is link-only: it needs a device, so the probe takes the address of one
of its functions. Tracy's calls compile to nothing unless `JETTISON_PROFILE` is on, as it is not by
default, so they are exercised only in a tree configured with it. The gate runs the probe with the
Debug suites. A new dependency is added to it ([coding standards](coding-standards.md#dependencies)).

The probe links `Jettison::App`, so it is built only where `JETTISON_PRESENTATION` is on, whatever
`JETTISON_DEPENDENCY_PROBE` says: the `clang-cpu` tree has none, and its configure says so. The
`clang-asan`, `clang-tsan`, `clang-cpu` and `clang-fuzz` presets turn the option
off, needing no probe. Every library the engine links is built in every tree regardless.

### Integration rules the set follows

Each rule keeps every library linkable into one executable, and was learned from a library in the
set:

| Rule | Why |
|---|---|
| **Static only.** `BUILD_SHARED_LIBS` is OFF for the dependency directory. | RmlUi declares it as an option defaulting to ON, which would make every later dependency shared. |
| **One copy of each library.** Before adding a dependency, check whether it compiles its own copy of another (`grep` its build for vendored `.c` files). | libktx compiles zstd 1.5.5 with public symbols, so `ktx_read` and `ktx` are built against the engine's own zstd instead (the KTX block in `source/external/CMakeLists.txt`). |
| **Options in a `block()`.** Options are plain variables inside a `block()` around the dependency they are for. `CMAKE_POLICY_DEFAULT_CMP0077` is NEW, so a dependency declaring an old CMake honours them. | Jolt's options are called `DOUBLE_PRECISION`, `ENABLE_INSTALL` and `INTERPROCEDURAL_OPTIMIZATION`; a cache entry would configure every other dependency reading the same name. Tracy 0.13.1 silently discarded options before CMP0077. |
| **The project's language features.** No dependency builds without RTTI or exceptions when the engine derives from its classes. | Jolt defaults to both off. |
| **No system libraries found by accident.** Optional codecs (FreeType's zlib, PNG and HarfBuzz; miniaudio's libvorbis and libopus) are off. `OVERRIDE_FIND_PACKAGE` answers a dependency's `find_package` for a library the set provides. | Each is found on a developer's machine and missing on a runner. |
| **No executable stack.** WAMR's trampoline is assembled with `--noexecstack`. Check: `readelf -lW dependency_probe \| grep GNU_STACK` says `RW`. | An assembly file without `.note.GNU-stack` marks the whole process as needing an executable stack. |
| **A dependency's warnings are not the gate.** Third-party includes are `SYSTEM`, and a dependency's own `-Werror` is turned off. | astc-encoder's breaks on glibc 2.44's `_FORTIFY_SOURCE` warning in Debug. |
| **Instruction sets stay contained.** `physics` links Jolt privately. | Jolt adds `-mavx2 -mbmi -mpopcnt -mlzcnt -mf16c` as public options, so they reach only `physics`'s own units. The engine's minimum CPU is x86-64 with AVX2 ([decided](decisions.md#build-and-platform)); a dependency that would raise it further (AVX-512, say) is a new decision, not a default. |
| **No OpenGL headers.** `imgui_backends` defines `GLFW_INCLUDE_NONE`. | The engine draws with Vulkan, and a runner has no `GL/gl.h`. |

## Building

You need Clang, CMake 3.28 or newer, Ninja, Git, the Vulkan development libraries, `glslc`, `spirv-val` and the
Wayland development libraries. `devenv.nix` supplies all of them.

### Presets

| Preset | Build type | What it is for | Options it sets |
|---|---|---|---|
| `clang-debug` | Debug | Development, the suites, and the smoke test and reference frames under Xvfb | the base: tests, presentation and the planned set ON; `JETTISON_GLFW_X11=ON` beside Wayland ([one Debug tree](#one-debug-tree)) |
| `clang-release` | Release | Holding Release to Debug's results; benchmarks | as `clang-debug`, on Wayland alone, with `-gline-tables-only`: file and line for a crash report, the machine code unchanged |
| `clang-asan` | Debug | `clang-debug` with X11 alone, AddressSanitizer and UndefinedBehaviorSanitizer | `JETTISON_SANITIZE=address;undefined`: the project's own code instrumented ([sanitisers](#sanitisers)) |
| `clang-tsan` | Debug, at `-O1` | `clang-debug` with X11 alone and ThreadSanitizer, run weekly (`--tsan`) and by hand | `JETTISON_SANITIZE=thread` ([sanitisers](#sanitisers)) |
| `clang-fuzz` | Debug, at `-O1` | The fuzz targets ([fuzzing](#fuzzing)) | X11 alone, `JETTISON_FUZZ=ON`, tests off, and `JETTISON_SANITIZE=fuzzer-no-link;address;undefined` |
| `clang-cpu` | Debug | The CPU engine a game's server builds | `JETTISON_PRESENTATION=OFF`, `CMAKE_DISABLE_FIND_PACKAGE_Vulkan=ON`, planned set OFF |

Each tree is `build/<preset>`, and every preset has a build preset of its name. Only `clang-debug`
and `clang-tsan` have a test preset; for another tree, use `ctest --test-dir build/<preset>`.

### One Debug tree

The suites, the smoke test and the reference views all run from `clang-debug` (J235, 2027-01-01). Until then
the last two had a tree of their own, `clang-headless`, for GLFW's X11 backend alone: the engine compiled and its content
cooked a second time in every gate. GLFW builds both backends into one library and chooses as it starts:

- **On a desktop** it takes Wayland, by `XDG_SESSION_TYPE`.
- **Under Xvfb** `headless_start_xvfb` (`scripts/lib/headless.sh`) names X11: `XDG_SESSION_TYPE=x11` with `DISPLAY`, by which GLFW
  tries X11 and nothing else. `DISPLAY` alone is not enough, nor is `WAYLAND_DISPLAY` unset: libwayland looks for a
  compositor by its usual name, and the window would open on the desktop of whoever ran the script.
- **`--offscreen`** asks for no display at all.

The run logs which (`The window is on X11`). The `window_system` test runs `render_test` through that helper with a stand-in for the desktop's
compositor, `WAYLAND_DISPLAY` set and not, and fails if it is connected to. A program started by hand on a
virtual display is given both variables ([seeing the app](#seeing-the-app)).

### CMake options

| Option | Default | Effect |
|---|---|---|
| `JETTISON_BUILD_TESTS` | ON when Jettison is the top-level project, OFF as a dependency | Builds each module's doctest suite and registers it with CTest. A game's build does not compile the engine's tests. |
| `JETTISON_PRESENTATION` | ON | Builds the renderer, UI, audio and the shell (`render`, `acoustics`, `audio`, `ui`, `devtools`, `app`), the assets and shaders, the ground sample and the render harness, and fetches what only they use (Vulkan and `glslc`, GLFW, FreeType, RmlUi, miniaudio, ImGui, VMA). OFF leaves the CPU modules, the host, their suites, the packer, the collision baker and the cook. |
| `JETTISON_DEPENDENCY_PROBE` | ON | Builds `dependency_probe` ([above](#the-dependency-probe)). |
| `JETTISON_FUZZ` | OFF | Builds the fuzz targets (`source/test/fuzz`) and registers their corpus replays with CTest ([fuzzing](#fuzzing)); the `clang-fuzz` preset sets it |
| `JETTISON_SANITIZE` | empty | The sanitisers for the project's own code, a list (`address;undefined`), and their runtime linked into every executable; the dependencies build without them ([sanitisers](#sanitisers)). `clang-asan`, `clang-tsan` and `clang-fuzz` set it |
| `JETTISON_WERROR` | OFF | Adds `-Werror` to the project's warnings ([warnings](#warnings)). `ci.sh --werror` sets it. |
| `JETTISON_CCACHE` | ON | Compiles through ccache when it is on the `PATH` ([compiler cache](#compiler-cache)). A `CMAKE_CXX_COMPILER_LAUNCHER` you set wins. |
| `JETTISON_GLFW_WAYLAND` | ON | Builds GLFW with its Wayland backend. |
| `JETTISON_GLFW_X11` | OFF | Builds GLFW with its X11 backend, for Xvfb, beside Wayland's where that is on ([one Debug tree](#one-debug-tree)). |
| `JETTISON_PROFILE` | OFF | Compiles the Tracy client in (`TRACY_ENABLE`) ([profiling](#profiling)). |
| `JETTISON_INSTALL` | OFF | Adds install rules and the `Jettison` package; not yet a supported path ([consuming the engine](#consuming-the-engine)). |

### What the build produces

- **Shaders** compile to SPIR-V as part of the build (`jettison_compile_shaders`); `glslc`'s
  depfiles rebuild only the programs whose includes changed. `spirv-val` then checks each, some 20 ms a module, since
  `glslc` may [write one that is not valid](faults-of-others.md#drivers-and-tools-gone-round).
- **The engine's assets** are staged beside the executable, and `jettison_assets_pack` packs them
  into `build/<preset>/assets.pack`. The shell mounts the pack when there is no directory, as in a
  shipped build ([files, packs and mods](files-and-mods.md)).
- **The test content** (`source/test/content`) is staged with the dense test meshes generated
  beside it, cooked (`jettison_test_content`) and packed (`jettison_test_content_pack`), under
  `build/<preset>/source/test`, in every tree that builds `render_test`
  ([the engine's content](dense-geometry-and-ray-tracing.md#the-cook)).
- **Executables**: `render_test` (the shell with no game, `source/test`), `ground` (the ground
  sample, `source/samples/ground`), `jettison_pack` and
  `jettison_cook` (`source/tools`), and `jettison_test_meshes`, the build's generator of the dense
  test meshes (`source/test`). Their command-line arguments are in [the app shell](app-shell.md).

The render harness is `render_test`, not `test`: CMake reserves `test` once testing is enabled, and
Ninja's phony `source/test/test` would collide with it.

### Editors

`.vscode/` holds `tasks.json.example` and `launch.json.example`: copy them without `.example`. The
default build task builds `clang-debug`, and the `Debug test` launch configuration builds and runs
`render_test` under LLDB (CodeLLDB). Run VS Code inside the devenv shell so it finds the tools. For
clangd, `compile_commands.json` at the root links to a tree's database.

## Consuming the engine

A game builds the engine from source with `FetchContent`, pinned to a commit, and links
`Jettison::Engine` (every module the build has), the `Jettison::<Module>` targets it needs, or, for
a rendered game, `Jettison::App`. The worked example is the consumer project's build, in [the
guide](guide.md#bring-in-the-engine). A game server also sets `JETTISON_PRESENTATION OFF`, and may
set `CMAKE_DISABLE_FIND_PACKAGE_Vulkan ON` to prove nothing looks for Vulkan. How Manifest uses the
engine is in [game integration](game-integration.md).

### The consumer check

`source/test/consumer` is that build at its smallest: the engine's independent
[consumer](glossary.md#consumer) of the CPU engine, a race game with nothing of space in it, run
through `Host::Session` and served over loopback by `Net::Server`, where a bad token, a wrong
version, another server's key and a flood are refused, and a watcher among a thousand lanterns is sent them by
priority over a line with loss ([samples](sample-game.md#the-consumer-project)). It is not in the
gate, because it fetches and compiles the dependency set a second time. Run it when the module
layout, the host or the public interface changes:

```bash
cmake -S source/test/consumer -B build/consumer -G Ninja \
  -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ \
  -DJETTISON_SOURCE_DIR="$PWD"
cmake --build build/consumer && ctest --test-dir build/consumer --output-on-failure
```

It takes `-DJETTISON_SOURCE_DIR=<checkout>` for a working tree or `-DJETTISON_GIT_TAG=<commit>`, and
refuses to configure with neither, so a check always names its revision, never a branch that moves.

`-DCONSUMER_ASSETS=ON` configures the engine with presentation (more to fetch, nothing of it compiled)
and adds `consumer_assets`, an executable that calls `jettison_use_shared_assets` from the
consumer's own scope and, as the `consumer_assets` test, finds the engine's staged `fonts`, `strings`
and `ui` where the definition says. Run it when that function or the assets' staging changes.

### Installing (not yet supported)

`JETTISON_INSTALL=ON` adds install rules and the `Jettison` package (`JettisonConfig.cmake`,
`JettisonTargets.cmake`) for `find_package(Jettison)`. It does not work yet: CMake refuses to export
a target whose link interface names one outside the export set, and the modules link FetchContent
dependencies (GLM, EnTT, GLFW, ImGui, yaml-cpp, fastgltf) that are not installed. The fix is to
install each public dependency's export, or to vendor import targets in
`cmake/JettisonConfig.cmake.in`; it is [J18](kanban/01-to-do/runtime-and-platform/p3-ft-j18-a-prebuilt-sdk.md), for when a game needs a prebuilt
engine.

### Separation checks

These keep the engine neutral and its layers apart. Why each exists is in [game
integration](game-integration.md#enforcement); this table says where each runs.

| Check | What fails it | Where it runs |
|---|---|---|
| `jettison_check_dependencies` (`cmake/JettisonModule.cmake`) | An engine module with a sample's target anywhere in its link closure, or a link expression the check cannot read | Every configure |
| `neutral_words` (CTest; `cmake/CheckNeutralWords.cmake`) | A space-setting word (station, ship, cargo, galaxy, ...) in an engine module's code outside string literals, unless `cmake/neutral-words.txt` allows it for that file; or an allowance no longer needed | Every tree with tests |
| `devtools_alone` (CTest; `source/test/CheckDevtoolsAlone.cmake`) | `Jettison::Devtools` alone needing a Vulkan loader or GLFW (its `NEEDED` entries), or failing to run | Trees with presentation |
| The `clang-cpu` tree | A CPU module, the host or a suite needing presentation, or anything calling `find_package(Vulkan)` | The gate |
| The consumer check | The public interface failing a game with no space in it | By hand ([above](#the-consumer-check)) |

`neutral-words.txt` is empty, and the check keeps it so. To see what the tree would need:

```bash
cmake -DENGINE=source/engine -DALLOWED=cmake/neutral-words.txt -DWRITE=ON \
  -P cmake/CheckNeutralWords.cmake
```

The development environment's three files (`devenv.nix`, `devenv.yaml`, `devenv.lock`) are kept
identical to Manifest's. Desktop tools stay out of that shared shell, and nothing in it becomes a
runtime dependency of a release.

## The gate

The [gate](glossary.md#gate-ci) is `scripts/ci.sh`: every check a commit must pass, in one local
command. It runs with `--werror` on `feature-base` before a push ([batches](#batches), [coding
standards](coding-standards.md#commits)): the format and link checks, the Debug tree with `-Werror` and the suites the
change reaches, and where something drawn is reached the smoke test on one card and [some of the reference
views](#a-gate-runs-what-the-change-reaches). `--full`, with the weekly review, goes through everything: every reference view,
the views on the cards, and the Release and CPU trees, which hold Release, the build a server runs, to Debug's state
hashes by its [fingerprint and smoke suites](#release-and-cpu-trees) alone. A full one took 61 minutes on 2026-12-30. The sanitisers, the full
Release and CPU suites and clang-tidy are the weekly review's (`--weekly`, `--tidy`; the user's, 2026-12-13): they
were the slowest parts of a gate, and a week finds what they find. It holds the [lanes](#lanes)' lock while it
runs, so a gate or build started in another worktree waits for it. Hooks run parts of it:

| Where | What runs |
|---|---|
| Worktrunk `pre-commit` (`.config/wt.toml`) | `./scripts/format-check.sh` |
| Worktrunk `pre-merge` | `./scripts/ci.sh --skip-release --werror --llvmpipe` |
| GitHub Actions | Not the gate: a build and a smoke test ([CI](#ci)) |

```bash
./scripts/ci.sh --werror --log build/gate.log          # the gate, quiet
./scripts/ci.sh --werror --full --log build/gate.log   # everything
./scripts/ci.sh --werror --weekly --tidy --log build/gate.log   # the weekly review's run
./scripts/ci.sh --skip-smoke                           # no display or driver: no smoke test or
                                                       # reference frames
./scripts/ci.sh --llvmpipe                             # the smoke test on lavapipe under Xvfb
```

### Stages

The stages run in this order. One that fails does not end the run ([below](#a-stage-that-fails)):

```mermaid
flowchart TD
    links["Markdown links (lychee, offline)"] --> cards["Kanban cards (scripts/kanban.py check)"]
    cards --> cached{"Inputs those of a passed gate?"}
    cached -- "yes (no --force)" --> done0["exit 0 at once"]
    cached -- no --> scope{"What the change reaches"}
    scope -- "documents alone" --> done1["gate passed: key recorded"]
    scope -- "some or everything" --> format["Format check"]
    format --> debug["clang-debug: configure and build"]
    debug --> tidy["clang-tidy over the Debug database (--tidy, off by default)"]
    tidy -.-> dtests["clang-debug: CTest (suites, probe, separation checks)"]
    dtests --> release["clang-release: build; fingerprint and smoke suites (--skip-release)"]
    release --> cpu["clang-cpu: configure, build; smoke suites"]
    cpu --> smoke["Smoke test, clang-debug, packed; the reference views tried on a card beside them (--skip-smoke)"]
    smoke --> frames["Reference frames, lavapipe (--skip-smoke)"]
    frames --> asan["clang-asan: smoke test and sanitised suites (--asan, --weekly)"]
    asan --> tsan["clang-tsan: every suite (--tsan, --weekly)"]
    tsan --> passed["gate passed: key recorded"]
```

- **Markdown links**: `lychee --offline --include-fragments` over every tracked `*.md`, checking
  links between the repository's files and to their headings. With the cards' check it runs on
  every run, in under a second. The cache that follows is
  [below](#a-gate-that-passed-is-not-run-again).
- **Kanban cards**: `scripts/kanban.py check` holds every card to the front matter's definition, its
  file name and its folder, and the cards its `dependencies` and `references` name, and
  the scripts' own tests (`scripts/test_*.py`) run beside it: the check and `move` ([kanban](kanban/README.md)),
  the gate's key and a failure before the first stage, tidy's selection of units, fuzz's discovery of
  targets, the reading of a run's validation log and the sanitised suites' list.
- **Scope**: what the change since the last gate that passed reaches, or everything
  ([below](#a-gate-runs-what-the-change-reaches)). Every stage after it builds and runs only that,
  and one that covers none of it is skipped, saying so.
- **clang-tidy** is not a gate stage (the user's, 2026-12-13): over about 99 findings it found one minor
  bug and some five weak risks, and it cost about 15 minutes of a full gate. It is the first step of the
  [module review](#the-module-review), and `--tidy` adds it to a gate, straight after the Debug build that
  makes its database. It checks the Debug tree alone ([clang-tidy](#clang-tidy)): Release differs by
  inlining, and the same source's diagnostics are not wanted twice.
- **Release** and **CPU**: the builds, and the suites [labelled](#release-and-cpu-trees) `fingerprint` or
  `smoke`. The simulation's state hashes are [pinned](glossary.md#pin) in the fingerprint suites, so running them
  in Release, the build a server runs, holds it to the Debug build's results.
- **Smoke test**: from the packed assets, offscreen on the GPU or on lavapipe ([headless render
  test](#headless-render-test)). The reference frames always use lavapipe, and after a change of a shader or a driver
  their views are [tried on the cards](#tried-on-the-cards) too.
- **Sanitised runs** (`--asan`, `--tsan`, both in `--weekly`; [sanitisers](#sanitisers)): with `--asan`, the smoke test under ASan and UBSan on lavapipe, then these suites
  (those the change reaches), built in `clang-asan`. `scripts/lib/asan.sh` lists them once, and the stage's title, its build
  targets and the CTest pattern are made from that list, a suite's [parts](#unit-tests) with it:

| Sanitised suite | Why it runs under the sanitisers |
|---|---|
| `sim`, `spatial`, `physics`, `ai`, `navigation`, `dock`, `transit` | Their state hashes are pinned, and must be the same under the sanitisers; `transit`'s passages are saved and loaded mid-way |
| `vfs` | Packs are bytes from a [mod](glossary.md#mod) |
| `script` | Script modules are bytes from a mod (its test modules are built explicitly) |
| `serialise` | The binary reader parses every save and its truncations |
| `resource` | A loader's callback can load more and move the resource manager's slots |
| `host` | A failed start-up and a teardown release what each phase built |
| `net` | It reads a peer's packets |
| `geometry` | Its reader decodes a model file a mod can ship, and its cook copies vertices by index |
| `animation`, `ui`, `bake_collision`, `render` | They refuse a mod's malformed clips, translations, fonts, documents, models and textures |
| `audio` | Its decoders read a mod's sounds |
| `cook` | It reads a source tree's models and images, on threads of its own |
| `platform` | The crash handler installs nothing under the sanitiser, which its suite expects |

`--tsan` builds `clang-tsan` and runs every suite in it, on lavapipe.

### A stage that fails

One run tells all that is wrong (J235, 2027-01-01): a stage that fails is marked, and those that need nothing of it go on.

| What failed | What is left out |
|---|---|
| The document checks, the format check, clang-tidy, a suite | Nothing |
| A tree's configure or its build, which goes on past what does not compile to say all that does not | Its suites, which would be an earlier build's; for `clang-debug` the smoke test and the views too, and with no configure of it every later stage, whose reach is read from its target graph |
| The smoke test | The other card's, and the views on the cards: what hangs a card takes the desktop with it |
| A reference view, or a view on a card | Nothing |

The run ends with each failed stage's errors, the summary and `gate FAILED`.

**The run after it** does what failed, what was not come to and what the mend reaches, and no more. For each of the gate's parts (each tree's
suites, the smoke test, the reference views, the views on the cards, the sanitised runs) the failed run keeps the tree it last passed on and
the names of the suites or views that failed there, in `build/gate-passed/attempt-*`, one for each set of options and toolchain. The
next run measures what each part has to do from that tree, by [the same reach](#a-gate-runs-what-the-change-reaches) as
from a passed gate, and adds the names. Where a mend reaches what draws the views, all those chosen for the change are
drawn again. It passes only when no part has anything left on the tree it is run on, and only then is a pass recorded.

What is kept is not taken up with `--force`, by other drivers, by a `--full` run after one that was not, or when the tree was
edited while the failed gate ran, which then keeps nothing; the run is then measured from the last pass, as the first was. A run
without `--full` after a `--full` one that failed goes on with that one, its Release and CPU trees with it.

### Release and CPU trees

A gate builds both trees with `--full`, but runs only the suites that carry a CTest label (`LABELS` of
`jettison_add_module`, `cmake/JettisonModule.cmake`), and that the change reaches:

| Label | Suites | Run in |
|---|---|---|
| `fingerprint` | `sim`, `spatial`, `physics`, `ai`, `navigation`, `dock`, `transit`: the suites whose state hashes are pinned | `clang-release` |
| `smoke` | `host` (a session's start-up, a server's session) and `sample-ground` (the ground sample's game, played against a server) | `clang-release` (both); `clang-cpu` (`host`: the sample is not built there) |

`--weekly` runs every suite of both trees. A suite that pins hashes, or starts a session, takes its label
in its `CMakeLists.txt`, so the gate runs it in Release. The graphical smoke test and the reference frames are
`clang-debug`'s, and are not run in Release.

### Reading the result

The run ends with a summary, a line per stage (`ok` with its seconds, `skip` or `FAIL`), then
`gate passed` or `gate FAILED`. With `--log <file>` the build's own output goes to the file alone,
opened before the first check, so a failed check at the start leaves its own text there and not a
earlier run's,
and the terminal gets the stages, the summary and, for each failed stage, its error lines (a compiler's
`error:`, Ninja's `FAILED:`, an assertion, a `[vulkan:error]`) and its last lines. That is the form
for when only the verdict matters, as for an agent: a passing gate is about 20
lines.

Run the gate as a background task and wait for it to end, rather than polling with `sleep`. Warm,
with `--werror --asan`, a run of everything took about eight minutes (497 s on 2026-12-10, before the
sanitised run left the gate), over half of it the smoke tests and reference frames; with cold caches, several minutes more. A change in one
module takes about a minute ([what a run reaches](#a-gate-runs-what-the-change-reaches)).

### A gate that passed is not run again

A run whose inputs are those of a gate that passed says so
(`gate passed: the inputs are those of the gate passed <time>`) and exits 0 at once, so committing
documentation, or a second run before a commit, costs nothing. `--force` runs it anyway.

The key is a SHA-256 over:

- the working tree's files, tracked or untracked but not ignored, less `*.md` (whose check always
  runs), read through a scratch copy of the Git index so the real one is never touched;
- the versions of clang, clang-format, clang-tidy and CMake;
- the drivers it draws by, NVIDIA's and lavapipe's;
- the gate's options. The presets set every build option a stage reads, so no cached setting escapes
  the key.

The key is recorded under `build/gate-passed` only if it is the same at the end of the run as at the
start, so a tree edited while the gate ran is not recorded. CI's checkout has none. The key, the
Markdown and kanban checks and the record are `scripts/lib/gate.sh`'s, which Manifest's gate sources
too.

### A gate runs what the change reaches

Beside the key, a pass records the working tree as a Git tree, one for each set of options and
toolchain (`build/gate-passed/base-*`). The next run's change is the files that differ between that
tree and its own, uncommitted ones included, and `scripts/affected.py` says what they reach, from
CMake's own target graph (the [file API](https://cmake.org/cmake/help/latest/manual/cmake-file-api.7.html)'s
codemodel, asked for before each configure), so no list kept by hand falls behind the build:

- A file is the target's that lists it as a source, a module's headers included. Any other file is
  the targets' of the deepest directory holding it that has a `CMakeLists.txt`: a test's data, a
  script module's source, the test content or the reference views (`source/test`), a shader
  (`assets`). A directory the tree did not add (`render` in `clang-cpu`, the consumer check) holds
  nothing of that tree's.
- The reference views' lines and pictures (`source/test/frames`) are no target's: they reach the views alone.
- A directory's `CMakeLists.txt` is that directory's targets' and those of the directories beneath it. Until 2026-12-30 one
  of them anywhere reached everything, so nearly every batch, which adds a file somewhere, did.
- A target compiled with a definition naming a path (`JETTISON_TEST_CONTENT_DIR`, say) reads there: a
  file under a source path is its as well, and a path in the build tree makes it depend on the custom
  targets of the directory holding it, which write it (the render suite on the cooked test content,
  and so on the cook).
- What is reached is those targets and every target that depends on one, in each tree; that is what
  the tree builds.
- A suite runs when its executable's target or a target of the directory that registered it is
  reached, and a suite that is a script of its own (`neutral_words`) whenever anything is.
- The smoke tests and the reference frames run when `render_test` or `ground` is reached in the Debug
  tree: the engine's assets and the test content are their dependencies. The frames are the views whose line or picture
  changed or whose line names a changed file, and a fifth of the rest (`VIEWS_SHARE`), another fifth for another tree. The sanitised suites are
  those of `scripts/lib/asan.sh`'s list that the Debug tree's change reaches.
- The format check runs as before; clang-tidy, when `--tidy` asks for it, checks only the units that
  changed, through its cache.

Everything runs with `--full`, with no recorded pass for these options and
toolchain (or one `git gc` has pruned, after two weeks), and when that pass drew by other drivers. Every Debug target and
suite, but no more, when a file changes that reaches every target without one of its own: the top `CMakeLists.txt`,
`cmake/`, a preset, `source/external`, `devenv.lock` and the like, `.clang-format`, or the smoke and capture scripts and what they share (`scripts/lib/headless.sh`). A
change of documents alone (`*.md`, `docs/`, the other scripts, whose tests the first stage runs, `devenv.nix`, and the
dot-directories' settings) runs the document checks and records the pass, and one of a `CMakeLists.txt`'s comments alone
is no change.

The summary's first line after the documents says which (`scope: what changed since the gate passed on
tree 1a2b3c4d5e6f reaches (3 files)`, or `scope: everything: CMakeLists.txt changed`), and each stage
skipped says why. A driver that changed is named with the one the last pass drew by: what its compiler
makes of a program is only known by trying it. A pinned library, or the shell's Mesa, loader or
validation layer, is `source/external` or `devenv.lock`, and named so. A run on a subset records its
pass, and the next run is measured from it.

Measured warm in lane B on 2026-12-10, with `--werror --skip-release`: `--full` took 195 s; a
change to one dock source 51 s (the dock and app targets built, the `dock`, `app` and `neutral_words`
suites run, and in `clang-cpu` `dock` and `neutral_words`; no smoke test or frames, 22 s of it
clang-tidy re-checking dock's units); a change to a script alone 2 s.

Manifest's gate can use the same script: `--root` and `--build-dir` name its repository and tree,
`--everything` and `--documents` add its own patterns to the defaults, and its `ci.sh` asks for the
file API before each configure, reads `gate_base` and passes `--base` and `--head` as Jettison's does.

### `ci.sh` options

| Flag | Effect |
|---|---|
| `--skip-smoke` | Skip the smoke test and the reference frames (no display or driver) |
| `--skip-release` | Skip the Release build and its tests |
| `--tidy` | Add clang-tidy after the Debug build (off by default; the [module review](#the-module-review) runs it) |
| `--werror` | Configure every tree with `JETTISON_WERROR=ON` |
| `--asan` | Add the sanitised smoke test and suites (weekly: [the gate](#the-gate)) |
| `--tsan` | Add `clang-tsan` and every suite under the thread sanitiser (weekly, or after a change to what threads share) |
| `--weekly` | The weekly review's run: `--full --asan --tsan`, and every suite of the Release and CPU trees ([above](#release-and-cpu-trees)); `--tidy` is added beside it |
| `--llvmpipe` | Run the smoke test on lavapipe under Xvfb, through the swapchain; implied with no `/dev/dri` |
| `--preset NAME` | The Debug preset (default `clang-debug`), whose tree the suites, the smoke test and the reference views run from |
| `--log FILE` | Full output to the file; stages, summary and a failure's errors to the terminal |
| `--force` | Run even when the inputs are those of a passed gate, and take up nothing of [one that failed](#a-stage-that-fails) |
| `--full` | Build and run everything the gate runs, not what the change since the last pass reaches ([above](#a-gate-runs-what-the-change-reaches)), and not the sanitisers or the full Release and CPU suites, which are `--weekly`'s; on inputs that passed too |

Environment: `CTEST_PARALLEL_LEVEL` overrides the suites' parallelism (default `nproc`).

### Machine-specific concurrency

Nothing bounds parallelism, here or on CI: the builds run Ninja's default (the machine's threads
plus two), the suites `nproc`, and clang-tidy a copy per thread. The memory this costs, measured on
2026-11-17 (`VmHWM` summed over the process tree):

| Process | Peak on the widest unit (`Application.cpp`) | Typical across the widest units |
|---|---|---|
| clang | 1,051 MiB | 522 MiB (five widest) |
| clang-tidy | 1,151 MiB | 691 MiB (six widest) |

So 26 copies of clang want 27 GiB at the worst. Read `MemAvailable`
(`grep MemAvailable /proc/meminfo`) before a full-parallel gate. Well above about 27 GiB, run at the
defaults; otherwise lower the machine's load or this run's job counts (`CMAKE_BUILD_PARALLEL_LEVEL`,
`CTEST_PARALLEL_LEVEL`, `JETTISON_TIDY_JOBS`). Do not commit a bound.

On the development machine the user's local AI was the question until 2026-12-12 (`strata-host`, about 57 GiB:
with it up, 3.4 GiB was free on 2026-11-17, and a full run thrashed). Its successor, Qwen 4 35B-A3B on llama.cpp, needs
little memory, so builds and gates run beside it.

A one-off compiler crash on a file that then builds alone is the machine's fault, not the load's:
retry it rather than build around it. Run nothing else beside a build or clang-tidy.

### Unit tests

Each engine module has a doctest executable, `jettison_<module>_tests`, built from the files its
`jettison_add_module(... TESTS ...)` names and registered with CTest under the module's name. A long
suite is split into parts that run side by side (`TEST_PARTS`): `render.glossy` is the render suite's
cases of one name, and `render` those no part has. CTest also has:

| Test | What it is |
|---|---|
| `sample-ground` | The ground sample's suite (`source/samples/ground`) |
| `sample-sound-lab` | The [sound lab's](sample-game.md#the-sound-lab) suite (`source/samples/sound-lab`) |
| `blender_clothes` | The [clothes add-on](characters.md#clothes) in Blender with no window; it skips where there is no Blender |
| `blender_ground` | The [ground add-on](terrain.md#ground-made-in-blender) in Blender with no window; it skips where there is no Blender |
| `neutral_words`, `devtools_alone` | [Separation checks](#separation-checks) |
| `window_system` | A run on a virtual display opens no window on the desktop ([one Debug tree](#one-debug-tree)) |
| `dependency_probe` | [The probe](#the-dependency-probe) |
| `test_content_cooked` | The tree's test content was written by the cook the tree has built ([the cook and its code](dense-geometry-and-ray-tracing.md#the-cook-and-its-code)) |

The gate runs `ctest --test-dir build/<preset> --output-on-failure --no-tests=error -j <nproc>`, so
a tree that registered nothing fails. Each suite writes only under a temporary directory named for
its process, so suites run side by side. CTest prints how long each took.

```bash
ctest --test-dir build/clang-debug -R '^physics$' --output-on-failure      # one suite
ctest --test-dir build/clang-debug -R '^render(\.|$)' --output-on-failure   # one suite in parts, all of them
build/clang-debug/source/engine/physics/jettison_physics_tests -tc='*contact*'  # one case
```

A render case that draws does it on lavapipe, where a frame costs its pixels and a renderer some two seconds, most
of it compiling. So a case on `Stage` (`render/tests/Stage.h`) has these from it:

- **A frame of 640 by 360**, the middle of one of 1920 by 1080 pixel for pixel, so a bound in pixels means the
  same. Less where only the middle row is looked at (`MirrorStage::kMiddle`).
- **One renderer for all its settings**: `Restart` begins the history and the frames' turns again.
- **`Stage::kLoaded` frames before its own scene is set**, and `kSettled` once it is.

**What Vulkan refuses** is put in by the render suite itself: its own `vkQueueSubmit`, `vkAcquireNextImageKHR`,
`vkAllocateMemory` and the like stand in front of the loader's, and refuse the call a case asks them to
(`InjectedResultTests.cpp`, `SwapchainTests.cpp`). A case that wants a swapchain has one on a surface with no display
(`OffscreenRenderer`'s `presented`), and no suite of render's opens a window. What ends the run, a lost device, is a case
that is skipped and that another runs as a process of its own.

### Tests use the defaults

**No test draws on a card**, which others may be using and a test may hang. The render suite and `hall` have the Vulkan loader open lavapipe's
driver alone (`VK_LOADER_DRIVERS_SELECT`, if it is not set already), by hand as by ctest, for a driver that is only listed holds its cards open. A renderer
that lavapipe refuses fails its test with why. The one way to a card is `JETTISON_PROBE_GPU`, for
[a probe that may hang it](faults-of-others.md#a-probe-that-may-hang-a-card) and for the UI's edges, which lavapipe does not draw as it should: the gate
runs those as it [tries the views](#tried-on-the-cards).

A suite, a script and a reference frame run on the engine's and the game's own defaults, never on the
settings, the saves or the controllers of whoever runs them:

- Whatever starts the shell gives it a user directory of its own, new or emptied: `--user-dir`, or the
  three XDG directories where the default places are what is tested. `--smoke-test` makes itself one when
  given none. A server a test starts has its own XDG directories too.
- A run with `--smoke-test` or `--frame-step` reads no gamepad and no joystick
  (`GlfwInput::SetControllers`), and an `--offscreen` one has none, as GLFW's null platform has no
  devices. A suite feeds the input system itself.
- A run by hand that is compared with anything takes `--user-dir "$(mktemp -d)"`.

To check it, run the suites and a view that shows a key's name (`saves-de`) with `XDG_CONFIG_HOME` at a
directory whose `settings.yaml` remaps those keys: nothing changes.

Formats change in place until player testing ([decided](decisions.md#persistence)), so the gate
loads every file of a format the two repositories hold, and no old save is kept as a fixture.

### Warnings

Each project target links the `jettison_warnings` interface library privately (top-level
`CMakeLists.txt`):

```text
-Wall -Wextra -Wpedantic -Wshadow -Wconversion -Wsign-conversion -Wshorten-64-to-32
-Wimplicit-int-float-conversion -Wnon-virtual-dtor -Wextra-semi
-Winconsistent-missing-destructor-override -Wcast-qual -Wcast-align -Wunreachable-code
-Wdocumentation
```

The flags sit on an interface target because `CMAKE_CXX_FLAGS` would reach every FetchContent
dependency, whose diagnostics are not ours to fix. The tree is clean under them, so
`JETTISON_WERROR=ON` (`--werror`) can add `-Werror`; a developer's build leaves it off, so an edit
in progress still builds. `-Wold-style-cast` is left out: in a GLM codebase it costs more than it
finds.

### clang-tidy

`.clang-tidy` holds a curated set of checks, with the measurements behind its exclusions. A check
earns its place by being clean over the sources, or by finding something that gets fixed ([coding
standards](coding-standards.md#language-and-toolchain)). `scripts/tidy.sh` runs it, through
`scripts/tidy.py`, over the project's own sources from a built tree's compile database.

**What is checked.** A *unit* is one translation unit: a source file and its compile command.
`tidy.py` checks only the units whose path from the root matches `source/(engine|tools|samples|test)/.*\.(cpp|h)$`
(its `OWN`, the one place that says: checking and `--fix` both select through it),
about a quarter of a tree's units, never those under `build/<preset>/_deps`; `--root` and `--sources`
name another repository and its pattern, as Manifest's tidy gives them. A selection of no unit (an empty
database, a pattern that matches nothing) fails, naming the pattern and the database, and is never read as a clean tree. `HeaderFilterRegex` in
`.clang-tidy` keeps findings in dependency headers out of the output, though each unit is still
parsed through the headers it includes.

**The cache.** A full check is about 1,500 CPU-seconds, so `tidy.py` skips a unit that came out
clean before and has not changed since. A unit's key digests clang-tidy's version, `.clang-tidy`,
the unit's compile command and the contents of every file it includes, as the built tree's
dependency record (`ninja -t deps`) lists them. Paths under the repository are made relative, so one
worktree reuses another's results.

Only clean units are cached, so a finding is reported every run until it is fixed. A unit with no
dependency record, or with a file changed since its object was built, is always checked and never
cached, since the edit may include something the record does not name. The cache is
`~/.cache/jettison/tidy` (or `JETTISON_TIDY_CACHE`). With nothing changed a run takes under a
second; with one source changed, it checks that unit.

**Output.** A plain run prints the actionable lines (`file:line:col: severity: message [check]`), at
most 20 distinct ones, since every unit that includes a header reports its finding. The whole text
(notes, source excerpts, every unit's copy) goes to `<build-dir>/tidy-diagnostics.log`, which the
run names. `--summary` prints one line when clean; `ci.sh --tidy` uses it.

The weekly [module review](#the-module-review) runs it over the whole repository first; its findings
are review findings, fixed when they matter, not a failure.

| `tidy.sh` flag | Effect |
|---|---|
| `--build-dir DIR` | The built tree with `compile_commands.json` (default `build/clang-debug`) |
| `--summary` | Print the summary lines only |
| `--all` | Check every unit, cached as clean or not |
| `--show N` | Print at most N distinct diagnostic lines (default 20; 0 for none) |
| `--full` | Print clang-tidy's whole output |
| `--fix` | Apply safe fixes over every unit checking selects, through `run-clang-tidy`, so two units' fixes to one header apply once; start from a clean tree to review them |

Environment: `JETTISON_TIDY_JOBS` (default: one copy per thread), `JETTISON_TIDY_CACHE`.

```bash
./scripts/tidy.sh --summary                              # one line when clean
./scripts/tidy.sh                                        # the first 20 findings
clang-tidy -p build/clang-debug source/engine/core/src/Log.cpp 2>&1 \
  | grep -E ': (warning|error): .*\['                    # one unit, the project's findings only
```

Raw clang-tidy on one unit prints hundreds of thousands of generated, suppressed and macro-expanded
warnings; the `grep` keeps the project's own.

### Compiler cache

Every compile goes through ccache when it is on the `PATH`, as the devenv shell puts it, so the
fetched dependencies, most of the build, are cached too. A new worktree starts with no build trees
(worktrunk copies none), and a gate builds one (debug), `--full` three, with release and cpu, and `--weekly` five, with asan and tsan. Through the cache, a clean Release tree built before rebuilds in 17 s against 75 s compiling
(2026-11-12).

`devenv.nix` sets the cache up:

- `CCACHE_BASEDIR` is the checkout's parent, where the worktrees are, so paths are hashed relative
  to it and one worktree finds what another compiled.
- A tree with debug information also hashes its build directory (ccache's `hash_dir`), so each
  object's recorded source paths stay true to its tree: Debug trees share within a worktree, Release
  across them.
- `CCACHE_MAXSIZE` is 50 GB, here and in each game that shares the cache, as the smallest limit any shell sets is
  what it is trimmed to. At 10 GB five lanes had 28% of their compiles from it (2026-12-30).

`compile_commands.json` leaves the launcher out, so clang-tidy and clangd see the compiler's own
command.

### Formatting

`scripts/format-check.sh` fails if clang-format would rewrite any tracked C++ file but the generated
`jettison_script.h`. It needs clang-format 20 or newer (`.clang-format` sets `BinPackParameters` to
a string); the shell has LLVM 21. The style is in [coding
standards](coding-standards.md#language-and-toolchain). The tree has been clean since the format
commit in `.git-blame-ignore-revs`; register that file once so `git blame` skips it:

```bash
git config blame.ignoreRevsFile .git-blame-ignore-revs
```

Claude Code formats a C++ file as soon as it writes or edits one, through a hook in
`.claude/settings.json` (`.claude/hooks/format-edited.sh`). It formats only the project's sources,
and does nothing outside the devenv shell, which may lack a new enough clang-format.

### Sanitisers

`clang-asan` builds ASan and UBSan into a Debug tree of its own with `-fno-sanitize-recover=all`, so the
first finding stops the run. They instrument the project's own code alone: `JETTISON_SANITIZE`
(`CMakeLists.txt`) puts them on `jettison_warnings`, which every target of the project links, and
every executable links their runtime, so LeakSanitizer still sees every allocation. The imported
libraries build uninstrumented (the user's decision, 2026-11-29): the gate's sanitised run is for
the project's code, and instrumenting the libraries' C on 2026-11-28 cost a patch per finding of
theirs to carry through every update. A library that crashes a real run is instrumented then, to
find the cause.

```bash
./scripts/smoke-test.sh --preset clang-asan --llvmpipe    # the sanitised smoke test alone
```

- **It always runs on lavapipe.** NVIDIA's driver (615.71) fails `vkCreateInstance` under ASan, and
  LeakSanitizer then reports the driver's allocations as leaks.
- **Its GLFW is X11 only.** With both backends compiled in, an X11 run still loads libwayland, and
  LeakSanitizer reports 192 bytes in libwayland-client 1.26.0 at disconnect; a suppression would
  hide the findings the preset exists for.
- **X11 is loaded at run time.** GLFW `dlopen`s the X11 libraries, so they must be on
  `LD_LIBRARY_PATH`, which `devenv.nix` builds in `enterShell`. An older shell fails with
  `X11: Failed to load Xlib`, and `smoke-test.sh` says which library and variable.

`clang-tsan` builds ThreadSanitizer into a tree of its own, at `-O1` (ThreadSanitizer cannot
share a build with ASan). It is not in a routine gate: `--tsan` runs it, as part of `--weekly`, and by hand
after a change to the worker pool or anything else that shares memory between threads. The runtime comes with devenv's LLVM; the first configure,
like any new tree's, fetches the dependencies, so it needs the network once.

```bash
cmake --preset clang-tsan && cmake --build --preset clang-tsan
ctest --preset clang-tsan -j 12                     # every suite; the preset sets TSAN_OPTIONS
```

- **The libraries stay uninstrumented, but for miniaudio.** Its mixing thread synchronises through
  its own atomics, invisible to ThreadSanitizer in uninstrumented code, so the tree instruments it
  alone; uninstrumented, every sound it started read as a race. Reports of theirs that are no
  fault of the project's are suppressed by name, each with its reason, in `cmake/tsan-suppressions.txt`.
- **No crash handler is installed,** as under ASan ([crash reports](runtime.md#crash-reports)):
  ThreadSanitizer reports fatal signals itself, runs the handler's `vfork` as an allocating `fork`,
  and hung one run in three on a thread's stack overflow under the handler.
- **A death test resets SIGABRT in its child.** doctest's handler allocates inside the signal, which
  ThreadSanitizer reports before the abort ends the child.

## Declaration spacing

The blank lines above declarations and above a comment that follows code
([coding standards](coding-standards.md#declaration-spacing)) are not in the gate: the check took about 50 s a run, for whitespace. The user runs it by hand when they review the code
themselves, after a Debug build, whose compile database and module maps it reads; agents do not:

```bash
./scripts/space-declarations.py --check            # names the files missing them; exit 1 if any
./scripts/space-declarations.py                    # adds them
./scripts/space-declarations.py --build build/clang-release   # read another build
./scripts/space-declarations.py --root ../manifest  # another repository, its own build/clang-debug
```

Commit what it changes as its own formatting commit.

## Headless render test

The [smoke test](glossary.md#smoke-test), `scripts/smoke-test.sh`, runs the shell through the stages
that have broken this engine, with the Vulkan validation layers on and no desktop session. It fails
on a non-zero exit, any validation error or warning, or a stage that did not happen. The layer's synchronisation validation is on in every Debug build,
but it leaves out what shaders read and write through descriptors unless `VK_LAYER_SYNCVAL_SHADER_ACCESSES_HEURISTIC=true` is set. With it set, a barrier too weak for a compute shader
showed in the render suite's material sample test, and not in a flight of the ground sample, whose shaders read by [the texture table](rendering.md#the-texture-table) (2026-12-28).

It makes these runs:

1. `render_test --smoke-test` over the test content's `scene/main.yaml` (glTF models, a skinned
   clip, a point light, debug lines; no sun, so the shadow pass clears and draws nothing).
2. The same over `scene/orbit.yaml` (a station over a planet at real scale under the sun: four
   shadow cascades, a hundred clustered lights, hundreds of instanced draws).
3. The same over `scene/field.yaml` (150 rocks drawn by meshlets round a large asteroid, under the
   sun and a lamp), whose meshlets the [meshlet check](rendering.md#drawing-meshlets) compares in
   the view and each cascade; where the meshlet path is on, a run whose check compared no instance
   fails.
4. `ground --smoke-test`, the [ground sample](sample-game.md#the-ground-sample), and `sound-lab --smoke-test`,
   the [sound lab](sample-game.md#the-sound-lab), each from its own content.
5. `render_test --smoke-test` over `scene/traced.yaml` twice, the second time in a budget of 3 MiB and with
   [the sun's](rendering.md#sun-shadows-by-rays) and [its lamp's](rendering.md#local-shadows-by-rays) shadows, its ambient occlusion and its
   [reflections](rendering.md#reflections-by-rays) traced, which lavapipe does only when asked: posed
   figures whose camera goes out to 18 m and back, so they cross their levels of detail. In every run
   with the ray-tracing path on, the [ray check](rendering.md#ray-tracing) holds what rays hit to what
   the prepass drew; these fail too where no deformed draw's structure was built and refitted, or no
   frame traced the sun's shadows, the lamp's, the ambient occlusion or the reflections.
6. `render_test` over `scene/transmission.yaml`, without the sequence, its refractive balls on the
   effects layer hidden until frame 30 and the run ended by a screenshot once they have loaded. The
   renderer logs the frame it makes the [opaque copy](rendering-effects.md#refraction) at, and the
   test fails unless this run alone made it, once, at its balls' frame or after (the renderer's frame
   29, counted from 0): made at the start, or in a scene with no refractive draw, it fails.
7. <a id="every-kind-of-hit"></a>`render_test` over `scene/every-hit.yaml`, offscreen on a real card alone and last: every kind of surface a
   [ray's hit](rendering.md#reflections-by-rays) is lit as, by every shape of [lamp](rendering.md#light-shapes), in every program that lights one. Each kind is there posed
   and still, and each lamp casting shadows and not. Four runs cover the settings: ball lights at their two levels, by reflections sharp and glossy. A program that never
   ends, as a driver made of one of these (J201), loses the device or meets the limit of 180 s; the test fails and names the run and the card. It is no test of
   lavapipe, which crashes in this scene by a fault of its own. It adds some 15 to 20 s a card, and a minute to a
   minute and a half where the driver has none of its programs kept.

Each run but the sound lab's and the last four is in a [geometry budget](rendering.md#the-geometry-budget) of 6 MiB with a page pool of 8
slots (`--geometry-budget 6 --meshlet-pool 8`): the field's view wants 10, so pages are evicted,
and the orbit scene gives up finer levels. Where the meshlet path is on, a run that evicted no page
fails, and so does one where a model fell back to the indexed path or [occlusion
culling](rendering.md#occlusion-culling) hid no meshlet.

In a Debug tree it first checks that a missing validation layer and a missing shader each exit 1
cleanly, with no validation error.

```bash
./scripts/smoke-test.sh --llvmpipe                       # build, then lavapipe under Xvfb
./scripts/smoke-test.sh --offscreen --packed             # no display at all, on the GPU, from packs
./scripts/smoke-test.sh --no-build --xvfb                # the existing tree, on a virtual display
./scripts/smoke-test.sh --icd /path/to/lvp_icd.x86_64.json   # pin a driver explicitly
```

| Flag | Effect |
|---|---|
| `--preset NAME` | Preset to build and run (default `clang-debug`) |
| `--build-dir DIR` | Build tree (default `build/<preset>`) |
| `--build` / `--no-build` | Configure and build `render_test` and `ground` first (the default), or run the tree as it is |
| `--werror` | Configure with `JETTISON_WERROR=ON` |
| `--llvmpipe` | Pin [lavapipe](glossary.md#lavapipe), Mesa's software Vulkan driver |
| `--icd PATH` | Pin an ICD manifest instead of finding lavapipe |
| `--xvfb` | Run under a virtual X server (the default) |
| `--no-xvfb` | Run in the current session: opens windows on your desktop |
| `--screen WxHxD` | Xvfb's screen (default `1280x720x24`; software rendering is fill-rate bound) |
| `--offscreen` | `render_test --offscreen`: no display, Xvfb or window ([offscreen](#offscreen)) |
| `--gpu NAME` | Part of the name of the device to draw with |
| `--no-every-hit` | Leave out the runs over `scene/every-hit.yaml` |
| `--packed` | Run from `assets.pack` and `content.pack`, as a shipped build has them |

Environment: `VK_SMOKE_VERBOSE` says so when validation reported nothing; `JETTISON_LAVAPIPE_ICD`
(set by the shell) is where `scripts/lib/headless.sh` looks for lavapipe first.

### Offscreen

`--offscreen` unsets `DISPLAY` and `WAYLAND_DISPLAY` and runs `render_test --offscreen`, which draws
on the GPU with no window anywhere ([why and how](rendering.md#the-vulkan-backend)). The gate's
plain smoke test runs so. On the user's workstation (`uname -n` is `lythir`) the script adds
`--gpu 5060`, the card with the monitor, unless `--gpu` names another; elsewhere the renderer
chooses. The gate runs it there on each card `scripts/lib/gpus.sh` finds free: the 5060 Ti, which
drives a display, always, and the 5070 Ti when at least 40% of its memory is free. The 5070 Ti runs
the user's local AI, and is left alone while it does. The card with the display comes last, and only if the other passed, since what hangs a card takes the
desktop with it for some seconds; where it is the only one free, the gate leaves out [every kind of hit](#every-kind-of-hit) and says so.
A run of the smoke test there of more than five minutes is stopped as hung (`run_limit`), since a frame that never ends is waited for without end.

Where there is no `/dev/dri` the gate falls back to lavapipe under Xvfb. Claude Code's sandbox is
such a place: its bubblewrap call mounts a fresh `/dev`, so no setting gives it a GPU's device
nodes. Run `ci.sh` and `smoke-test.sh` outside the sandbox to test on the GPU.

### Packed

With `--packed` the script builds `jettison_assets_pack` and `jettison_test_content_pack`, and runs
each test-content scene with `--assets build/<preset>/assets.pack` and
`--content build/<preset>/source/test/content.pack`. The run fails unless the shell says, once a
scene, that it mounted both as [packs](glossary.md#pack) and read the content's description. The
gate's smoke test is packed, while the sanitised run and the reference frames read the
directories, so every gate draws from both kinds of mount. The ground sample reads its staged
content either way. A smoke run without `--user-dir` has a scratch user directory ([the app
shell](app-shell.md#the-render-test)).

### What it walks

The smoke sequence walks eleven stages (window resizes, minimise and restore, a scene reload,
piloting, a pick, a save and load, the game's screen, and a clean close), each one a path that has
broken this engine before. The stages, what each is there to catch and what fails a run are in [the
app shell](app-shell.md#the-render-test). A rover that never moves in the ground sample's piloting
stages is stopped by the 120-second watchdog.

## Seeing the app

`scripts/capture.sh <out.png> [render_test arguments...]` writes a frame from inside the frame loop
on lavapipe under Xvfb, the same to the byte every run, the camera placed with console lines:
`--run "orbit <yaw> <pitch> <distance> [target]"` (distance from the target's centre; a target by
the scene entity's id, as `ostra`). render_test is the shell with no game over the test content's
static scenes (`source/test/content/scene`). `--no-build`
skips the build; `--references [--update]` runs the reference views in
`source/test/frames/views.txt` ([reference frames](#reference-frames)). Run
captures one at a time: each stops the Xvfb it started, under any other still drawing.

`--run "@<frame> <line>"` or `--run "@<seconds>s <line>"` runs a line later in the run (a
`sequence`, then a `screenshot`). `render_test --offscreen` draws with no display or window at all, so outside the sandbox it
draws on the GPU (`--gpu 5060` on lythir; the 5070 Ti only while the local AI leaves it 40% of its
memory, `scripts/lib/gpus.sh`), and `--screenshot` writes its frame;
`./scripts/smoke-test.sh --offscreen` is the smoke test so.

**What was shown before.** Pictures, films and sounds worth keeping go in the primary checkout's `build/show/<date>-<subject>/`, and are moved
from there to the archive, `~/data/devlogs/<project>/<work day>/<date>-<time>-<subject>/`. A tool or a comparison that
needs an old one no longer in `build/show` copies it from the archive, and changes nothing there. Its films may be HEVC made from the
first ones: for a comparison to the bit, the original is in `~/projects/devlog/.cache/originals`.

For a frame that needs keys or the UI, run `env -u WAYLAND_DISPLAY XDG_SESSION_TYPE=x11 DISPLAY=:97
build/clang-debug/source/test/render_test [--scene ...]` on `Xvfb :97 -screen 0 1920x1080x24` (both variables, or [the window
opens on the desktop](#one-debug-tree)) with lavapipe's ICD in `VK_ICD_FILENAMES`
(`scripts/lib/headless.sh` finds it), and the console's `screenshot <file.png>` writes the next
frame; or grab the screen with `xwd -root -silent | magick xwd:- out.png`, from `nix shell
nixpkgs#xorg.xwd nixpkgs#imagemagick nixpkgs#xdotool`.

- Input samples key state once a frame and a lavapipe frame can take a second, so hold a key that
  moves something: `xdotool keydown E`, sleep about 2.5 s, `keyup`. A tap is a press for one
  frame. Focus first with
  `xdotool windowfocus --sync <win>`.
- The console takes `xdotool type --delay 150 '...'`, then `key Return` as a tap.
- Compare frames with `magick compare -metric AE -fuzz 2% a.png b.png diff.png`.
- A killed script may carry on: check `pgrep` before reusing a display.
- `--user-dir <dir>` keeps a run's settings and saves apart, and across two runs.

## Reference frames

A [reference frame](glossary.md#reference-frame-image) is a committed PNG of a view that the gate
compares a fresh capture with, so a change that alters a picture fails until it is meant to.
`scripts/capture.sh` captures `render_test` frames, or the ground sample's, from inside the frame
loop, on lavapipe under Xvfb: on one machine the same to the byte every run, whatever the load. A
capture runs `fade_in 0` before its first frame, so nothing [fades in](rendering.md#fading-in-what-loads-late)
unless a view's own `--run` sets a fade after it.

```bash
./scripts/capture.sh out.png --scene $PWD/build/clang-debug/source/test/content/scene/orbit.yaml \
    --run "orbit 0.8 -0.1 2.0e7 ostra"                  # one frame, camera placed by a console line
./scripts/capture.sh --references                       # compare every view with its reference
./scripts/capture.sh --references corva                 # one view
./scripts/capture.sh --references --update graded       # record a change meant to change a frame
```

| Flag | Effect |
|---|---|
| `<out.png> [render_test arguments...]` | Capture one frame |
| `--ground` | Capture the ground sample (`source/samples/ground`) in `render_test`'s place, with its own content |
| `--references [name...]` | Capture and compare the views (all, or those named) |
| `--update` | With `--references`: write the captures as the new references |
| `--preset NAME` | Preset to build and run (default `clang-debug`) |
| `--no-build` | Run the tree as it is |
| `--window WxH` | The frame's size (default `960x540`) |
| `--frames N` | Frames with nothing loading before the one captured (default 30) |
| `--icd PATH` | Pin an ICD manifest instead of finding lavapipe |

### How a capture is made the same every time

| Rule | Why |
|---|---|
| `--frame-step 1/60`: the clocks move a fixed sixtieth of a second a frame, and hold while anything loads | Simulation time does not follow the machine's speed |
| The frame captured is the one after 30 in a row with nothing loading, unless the view says otherwise (`--after-frames`) | Loads finish before the shot |
| A fixed step settles every load where it is drained (`ResourceOptions::settleLoads`, hot reload off) | A slow I/O worker cannot move a load to the next tick |
| An out-of-date acquire recreates the swapchain until the frame draws (`RendererOptions::drawEveryFrame`; eight tries, then the run fails) | A resize the X server sends cannot skip a frame's draw |
| The window is opened at the frame's size (`RendererOptions::windowWidth`), not opened at the default and resized | A resize shows when the X server sends it, a frame later under load, and a [level of detail](rendering.md#collecting-and-culling) the taller first frames picked is kept by the settled one |
| `LP_NATIVE_VECTOR_WIDTH=256` | A runner with wider vectors compiles the same shaders |
| An empty user directory of its own, `--no-sound`, and no controllers ([tests use the defaults](#tests-use-the-defaults)) | No one's settings, saves or gamepad are in the frame |
| The frame is the swapchain's, written by `--screenshot` | Exact to the frame, unlike grabbing the screen after a wait |

The run logs where it shot (`Screenshot at frame ..., fixed time ...`), so a frame that moves shows
its tick.

### The views

`source/test/frames/views.txt` lists the views, one a line: a name, then `render_test`'s arguments.
`$CONTENT` stands for the test content the tree cooked (`build/<preset>/source/test/content`), `$PWD`
for the repository, and `|` for a space within one argument (a console line given to
`--run`). The reference is `source/test/frames/<name>.png`. The scenes are the test content's static
scenes (`source/test/content/scene`), but for a view whose arguments start with `--ground`, which runs
the ground sample over its own content with the rest, so a game's look is held as the test
content's is. For example:

```text
ostra --scene $CONTENT/scene/orbit.yaml --run orbit|0.8|-0.1|2.0e7|ostra
effects --scene $CONTENT/scene/effects.yaml --after-frames 180
dock-sequence --scene $CONTENT/scene/orbit.yaml --run orbit|3.14|0.15|30|ship --run sequence|dock|1
ground --ground
```

A console line given to `--run` as `@<frame> <line>` runs at the start of that frame, and as
`@<seconds>s <line>` at the first frame the run's own seconds reach it, so a view can show what
happens after a while (`--run @2s|sequence|dock`). The console's commands are in [the app
shell](app-shell.md#the-console). `orbit-offscreen` is `orbit` drawn with `--offscreen`, against a
copy of `orbit.png`.

### What fails the stage

The gate's stage (`capture.sh --references`) captures every view on one display, as many at once as
the machine has cores (`CTEST_PARALLEL_LEVEL` overrides) and no more than the free memory holds, at five gigabytes a view. One such
run draws at a time on the machine: another lane's waits for it, on `references.lock` in
`~/.cache/jettison`. The stage fails if, for any view:

- its program exits non-zero;
- the validation layer reported anything;
- there is no reference;
- any pixel differs from the reference by more than ImageMagick's fuzz of 2%, which is 8 of a channel's 255
  (`magick compare -metric AE -fuzz 2%`; the number it says is a sum of the differences, and not a count). The
  fuzz absorbs another machine's lavapipe rounding a little differently; since a capture does not
  vary with load, a pixel past it is a change.

The captures, their logs and their difference images are kept in `build/<preset>/frames`.

Run one capture at a time on a display: the script stops the Xvfb it started when it ends, under any
other capture still drawing.

### Tried on the cards

What a driver's compiler makes of a program cannot be read, only tried, and lavapipe says nothing of it: on
2026-12-29 a gate passed on a tree that hung both cards in `two-rooms`. So the views, which have every scene of the
test content and the settings they are drawn with, are also drawn on the cards themselves:

```bash
./scripts/capture.sh --no-build --references --gpu 5070              # every view
./scripts/capture.sh --no-build --references --gpu 5070 cutouts      # one
```

After them the UI's edges are held there (`OverlayRenderer: …` in `render`), which [lavapipe does not draw as it should](faults-of-others.md#drivers-and-tools-gone-round).

A view fails by its exit, by what the validation layer says, or by taking more than five minutes (`VIEW_SECONDS`), and its
name and settings are printed. No picture is compared, since a card rounds otherwise than lavapipe. Three are drawn at once
(`CARD_VIEWS`) and none after one that fails, so the view that lost the card is among the few named: drawn alone, it is known. The
logs are in `build/<preset>/frames-gpu`.

The gate draws them beside the reference frames, which are lavapipe's and so the cores' work: a card's views take three cores
and 1.5 GB each, which `--beside-card` leaves them. The stage's line in the summary says how each of the two went, and in what
time; one that fails does not stop the other. All 155 took 19 minutes on an RTX 5070 Ti with the machine busy (2026-12-30), where the
reference frames take some 20 in a gate, and a seventh of the processor's time those do: two or three minutes more of a gate, by
that. A view alone is mostly the driver making its pipelines, so each takes those the views before it made, and every program is
still given to the driver once a run. It does so where there is cause, on lythir:

| Cause | Cards |
|---|---|
| The last pass was by other drivers, or there is none; `--weekly` | Every one free, the monitor's last |
| A shader changed, or the shell's `glslc` (`devenv.lock`) | The first: the driver is one for both |

Where only the monitor's card is free they are not tried, and the gate ends by saying so (`NOT TRIED on a card`). It is kept beside
the pass (`build/gate-passed/base-*-views`), and the next `--full` gate with another card free draws them, with the smoke test, even on the
same inputs or a change of documents alone. A gate without `--full` tries none, and leaves them owed in the same way.

## Fuzzing

Fuzzing covers the engine's own loaders only: the code this project wrote that reads a file a mod can
ship, or a peer's bytes. The libraries it imports (miniaudio, FreeType, RmlUi, WAMR, stb_image,
libktx, ENet and the rest) are not fuzzed, and an adversarial review does not hunt for defects in
them: their authors own that. The one exception is stb_vorbis, inside miniaudio, since a player's own music may be anyone's
file, and it has had many faults with hostile ones, some of them new with each version ([decisions](decisions.md#audio)). It is on demand, not a gate stage, normal or heavy: run it when asked,
typically at the end of a major rework or new work, with `scripts/fuzz.sh` and the `clang-fuzz`
preset.

Each target is a libFuzzer program in `source/test/fuzz` which hands its input to the engine's own
loading path as a file of that format and fails on anything but a clean load or the refusal its
loader's contract names: a sanitiser's report, an assertion, another exception, a leak, an input that
runs past ten seconds or takes past 2 GiB. What each loader checks is in
[files and mods](files-and-mods.md#what-a-loader-checks); the engine's checks before a library reads
a file (size limits, structure) are its own code and are fuzzed through the target of their format.

The `clang-fuzz` preset builds them (`JETTISON_FUZZ=ON`): a Debug tree, tests off, every unit
of the project's own code compiled with libFuzzer's coverage (`-fsanitize=fuzzer-no-link`), ASan and
UBSan, the libraries uninstrumented as in [the sanitised tree](#sanitisers) but for miniaudio, whose Vorbis lets a page's wrong checksum pass there, at `-O1` for speed with
assertions kept; each target links libFuzzer's `main` (`-fsanitize=fuzzer`). `jettison_fuzz` builds them all.

| Target | Loading path |
| --- | --- |
| `gltf` | `GltfFile::Parse`, then the rig's reader and render's geometry and base colours on what it accepts |
| `pack` | A pack mounted, and every file it lists read |
| `save` | `SaveGame::ReadInfo` and `Read`, and the world loaded into the shell's composition, physics included |
| `net` | An offer packet, and an opened message's kind, hello and snapshot step (`Net::Wire`): the plaintext after the AEAD layer |
| `collision` | `ReadCollisionFile`, and the shape defined in a physics world |
| `clip`, `strings` | `ReadClipFile`; `StringTable::Load` and the calls that index its numbers' formats |
| `vorbis` | An Ogg file opened, read and sought by miniaudio's decoder, with no check before it, then played as music |

Each target's seed corpus is written into the tree as it builds (`build/clang-fuzz/source/test/fuzz/seeds/<target>`):
the repository's files of the format, the small ones, and what `jettison_fuzz_seeds` makes of those
whose writer is the engine's (cooked models, packs, saves, collision files, messages). A dictionary
of the format's words is in `dictionaries/<target>.dict` where mutating text or tags blindly is slow.

**Replaying the corpora.** `ctest --test-dir build/clang-fuzz` after building `jettison_fuzz`:
`fuzz_<target>` runs the target once over each seed, and over each input in
`source/test/fuzz/regressions/<target>`, with no fuzzing (`-runs=0`), so the same every run, in about
a second. A target with no seeds fails. Nothing runs it by itself.

**Fuzzing.** `scripts/fuzz.sh <target> [seconds] [libFuzzer options...]` (default 60) takes the heavy lock, configures
and builds the tree as needed, and fuzzes the target over its working corpus,
`build/clang-fuzz/fuzz/<target>/corpus`, which keeps each input that reached new code for the next run,
and its seeds. An input that fails is written beside it as `crash-<sha1>`, `leak-`, `oom-` or
`timeout-`; the target given that file alone runs it again. The sanitisers and libFuzzer name its stack's frames
through the devenv's `llvm-symbolizer`. `--list` lists the targets, and fails where the directory has no `CMakeLists.txt` or it declares none; the build's target name takes the prefix of the declaring function (`jettison_`, `manifest_`), not the checkout's name. `--root` and `--sources` name another
repository and its targets' directory, so Manifest fuzzes its own with the same script.

**A crash becomes a test.** The defect is fixed at its cause, in the loader's one check function,
and the input becomes a case of the module's suite: built in the test when it
is small or made of a few fields, as most are, or, when it is a file mutated from one of the
project's own, committed under `regressions/<target>`, which the replay runs.
## Benchmark

`render_test --benchmark <frames>` measures the frame. Once nothing is loading, a material's pipelines included, it draws 60 frames to
warm up (the textures' uploads), then the frames asked for, and prints
the GPU's mean time in each declared pass and the frame's, the mean wall time per frame, the CPU's by phase with its waits for the GPU and the recording of commands apart, how old the input was as each frame was sent, the three slowest frames with [what each waited for](runtime.md#slow-frames), and the last
frame's counts, then closes. The counts are the meshes and what culling left out, by reason; the
draws and their triangles; each cascade's casters; the lights and those listed; the transparent
draws; the emitters and their particle slots; and the outlines. The options that change what is
drawn (`--window`, `--ambient-occlusion`, `--bloom`) are in [the app
shell](app-shell.md#the-command-line). A tiling compositor may overrule `--window`; the report says
what it got.

```bash
# Hardware: a Release tree, on the desktop session. NVIDIA's driver cannot present to Xvfb.
build/clang-release/source/test/render_test \
    --scene build/clang-release/source/test/content/scene/orbit.yaml --benchmark 600 --no-sound
# Lavapipe: the Debug tree on Xvfb, at the smoke test's size.
VK_DRIVER_FILES=<lvp_icd.x86_64.json> XDG_SESSION_TYPE=x11 DISPLAY=:<n> build/clang-debug/source/test/render_test \
    --scene build/clang-debug/source/test/content/scene/orbit.yaml --benchmark 60 --window 640x480 \
    --no-sound
# A station with 265 more lights, written beside the orbit scene in a build tree.
python3 scripts/make-light-budget-scene.py build/clang-release/source/test/content/scene/orbit.yaml
# The meshlet benchmark: the station kit in a belt of 10,000 rocks, beside kit.yaml, timed offscreen
# with meshlets on and forced off (--no-meshlets).
python3 scripts/make-benchmark-scene.py build/clang-release/source/test/content/scene/kit.yaml
build/clang-release/source/test/render_test --offscreen --gpu 5060 \
    --scene build/clang-release/source/test/content/scene/benchmark.yaml --benchmark 300
# The two rooms (docs/rendering.md, "Two rooms") at a moment of the walk through them: 0 the corridor, 6.4 the door, 14 the
# lounge, 20 its window. The small step keeps the view where it is; --best for the costly settings.
build/clang-release/source/test/render_test --offscreen --gpu 5060 --no-sound --window 2560x1440 \
    --scene build/clang-release/source/test/content/scene/two-rooms.yaml --frame-step 1/600 \
    --run 'sequence two-rooms 14' --benchmark 300
# The belt benchmark (J72): the kit with 10,000 rocks that are bodies in the simulation, each drawn by
# a proxy, a step a frame; at a small size with no ambient occlusion, its wall time is the CPU's.
build/clang-release/source/test/belt_benchmark --offscreen --gpu 5060 --window 480x270 \
    --no-ambient-occlusion --frame-step 0.016666666666666666 --benchmark 300
# The joint benchmark (J143): a step of a hundred bodies free, each on a joint, and in one chain.
build/clang-release/source/test/joint_benchmark
```

A frame of the benchmark scene takes the CPU about 10 ms, so the GPU idles most of it, and the
driver lowers its clocks a few seconds into a run (a performance state of P3, read with
`nvidia-smi --query-gpu=pstate,clocks.gr --format=csv`): a 600-frame run's mean changes by a
third with it. Time it in runs of 300 frames, alternating what is compared and taking each one's
median over several, and check that the state stayed P0. On the 5060 Ti, which draws the desktop
too, 1920 x 1080 still wanders by a fifth from run to run; 640 x 360 holds to 1%, and so does the
5070 Ti at full size. What J40 measured is in [history](kanban/03-done/geometry-and-ray-tracing/p2-ft-j40-gpu-culling-and-mesh-shader-drawing.md).

The frame budgets are in [rendering](rendering.md).

The spatial index has a benchmark of its own, a doctest case the gate skips: 1,000 to 100,000 points
stepped 60 times, each moved in the index every step, timing each kind of query for several octree
leaf sizes and a walk over every position. What it showed is in
[decisions](decisions.md#scenes).

```bash
build/clang-release/source/engine/spatial/jettison_spatial_tests --no-skip -tc='Spatial benchmark*'
```

So has the network's records: a server's turn for 64 sessions that each know 1,000 things
([networking](networking.md#records)).

```bash
build/clang-release/source/engine/net/jettison_net_tests --no-skip -tc='Records benchmark*'
```

And the ranks of sounds: an update of 1,000 that could all be heard, and 10 ms of their mix, with ranks and without, each the least of 1,000
([audio](audio.md#the-sounds-that-matter-first)). And [the ways](audio.md#the-way-it-takes) of 64 sounds through a level of 30 rooms, the [first reflections](audio.md#first-reflections) of 40, and 40 of which some are fixed to a [structure](audio.md#structures), with a helmet on and off. And [music by a clock](audio.md#music-by-a-clock), beside 40 sounds.

```bash
build/clang-release/source/engine/audio/jettison_audio_tests --no-skip -tc='Ranks benchmark*'
build/clang-release/source/engine/audio/jettison_audio_tests --no-skip -tc='Ways benchmark*'
build/clang-release/source/engine/audio/jettison_audio_tests --no-skip -tc='Walls benchmark*'
build/clang-release/source/engine/audio/jettison_audio_tests --no-skip -tc='Structures benchmark*'
build/clang-release/source/engine/audio/jettison_audio_tests --no-skip -tc='Music benchmark*'
```

And how late the kernel sends [a MIDI clock's ticks](ui.md#midi-output), alone and through a [dump of 256 KiB](ui.md#system-exclusive-messages) at a cable's pace, to a port of the suite's own: thirteen minutes, on a machine that is as busy as is asked about.

```bash
build/clang-debug/source/engine/input/jettison_input_tests --no-skip -tc='MIDI benchmark*'
```

## Profiling

A hitch, a frame now and then that takes far longer than the rest, is found without a profiler and in any build: `log frames debug` in the
console, or `--run 'log frames debug'`, has every slow frame say what it waited for ([slow frames](runtime.md#slow-frames)). A frame
that is slow all the time is for the tools below.

`JETTISON_PROFILE=ON` compiles the Tracy client in (`TRACY_ENABLE`); what it costs, on and off, and
the macros are in [runtime](runtime.md#profiling). Tracy is fetched in every tree, because `profile`
links it. The profiler must be the client's version: nixpkgs' `tracy` at the current devenv lock is
0.13.1, which is why the client is pinned there.

```bash
cmake --preset clang-release -B build/profile -DJETTISON_PROFILE=ON && cmake --build build/profile
tracy-capture -o run.tracy -s 3 &      # start before the run, without the profiler's window
build/profile/source/test/render_test --scene build/profile/source/test/content/scene/orbit.yaml
tracy-csvexport -g run.tracy           # the GPU zones, one per declared pass a frame
```

The shell's other profilers:

| Tool | Use |
|---|---|
| `perf` | Sampling. At `perf_event_paranoid` 2, `perf record -e task-clock --call-graph fp --user-callchains` samples user space with stacks, where plain `-g` fails. Claude Code's sandbox blocks perf events, so it runs outside it. |
| `hotspot` | Browsing `perf` data |
| `heaptrack` | Allocations |
| `valgrind` (callgrind) and `kcachegrind` | Instruction counts, so two commits compare without wall-clock noise |

## Lanes

Five worktrees of each repository, kept from task to task. The primary checkout is where work is
merged and where the agent orchestrates from; the four lanes beside it hold the work, so one can wait
on the gate or a cross-review while the next tasks start in the others.

| Lane | Jettison | Manifest | Role |
| --- | --- | --- | --- |
| Primary | `~/projects/jettison` | `~/projects/manifest` | On `feature-base`, clean: merges, and the orchestration |
| B | `~/projects/jettison.lane-b` | `~/projects/manifest.lane-b` | A task, written and checked there, gated with its batch |
| C | `~/projects/jettison.lane-c` | `~/projects/manifest.lane-c` | A task, written and checked there, gated with its batch |
| D | `~/projects/jettison.lane-d` | `~/projects/manifest.lane-d` | A task, written and checked there, gated with its batch (added 2026-12-03) |
| E | `~/projects/jettison.lane-e` | `~/projects/manifest.lane-e` | A task, written and checked there, gated with its batch (added 2026-12-24) |

- **Starting a task.** `scripts/lanes.sh` lists every lane of both repositories: its branch, how
  far it is from `feature-base`, the files its work changes and its note. A task goes to a free lane
  (detached at `feature-base`, nothing changed), with `git switch -c <task> feature-base`.
- **Refreshed before every build** (the user's, 2026-12-11). A lane's files and build trees go
  stale while others merge, so before any build in a lane its tree is brought up to
  `feature-base`: a parked lane with `git switch --detach feature-base`, a task's branch with
  `git rebase --autostash feature-base`, and a Manifest lane's engine lane likewise when it builds
  against one. The build tree is then configured from its preset (`cmake --preset <preset>`), so
  no cache from an older configure is built against, as lane C's `clang-asan` was on 2026-12-11,
  its C flags still sanitising ktx.
- **Clashes, before the work starts.** The task's plan names the files and modules it will change
  and compares them with what `lanes.sh` lists for the other lane, the same repository's and the
  other repository's: the same file, the same module or a public header the other's work includes.
  Any overlap is told to the user before the work begins, with how it would be resolved (wait, take
  the other lane's branch first, or merge by hand). The kanban, the history and the decisions are
  edited by most tasks, so a clash there is expected and resolved at the merge.
- **Merging.** In the primary checkout, `git merge --ff-only <task>`, then the branch is deleted and
  its lane parked with `git switch --detach feature-base`. `lanes.sh` ends with any branch already merged that is left in either repository, and `scripts/lanes.sh --prune`, run after every batch's merges, deletes them (`git branch -d`: only what `feature-base` holds, never a branch a lane has checked out). A task cut before another merged is
  rebased onto `feature-base` in its lane, its suites run again, and then it merges. Only work merged
  and gated on `feature-base` is pushed, and only that is a candidate for `main`, which the user
  decides.
- <a id="batches"></a>**Batches** (the user's, 2026-11-27). Asked to continue with the kanban, the
  orchestrator reads `lanes.sh`: which lanes are free, and whether each one's work is committed and
  merged so its lane can be parked and used again. It picks two to four pieces that can be done at
  once with little risk of a clash (other modules and files, no public header in common), and they
  are done together; a lane gone idle may take a smaller piece, finished and committed to merge with
  the rest. In a lane, a piece is ready to merge when it builds and a local check shows it complete
  and working: its suites, or the program run. No clang-tidy, format check or gate runs in a lane.
  Once every piece is merged, the format check runs on
  `feature-base`, and what they find is fixed there as one batch, then pushed. There is one gate a day, over all
  or most of the day's work, and what it finds is mended after it (the user's, 2027-01-01). Fewer gates make the cycle
  faster; small, low-clash batches keep the merges orderly.
- **Kept, not made per branch.** A lane is never removed, so its build trees stay warm, Debug ones
  included, which ccache shares within a tree only ([compiler cache](#compiler-cache)). A switch
  rebuilds what the branches change.
- **Under `~/projects`.** `CCACHE_BASEDIR` is the checkout's parent, so a lane beside the
  checkout shares the cache, as worktrunk's `worktree-path` (`~/projects/<repo>.<branch>`) keeps any
  worktree it makes.
- **Heavy work takes turns.** `scripts/heavy.sh <command>` runs a command holding one lock for
  every lane of the engine and of every game (`~/.cache/jettison/heavy.lock`, or `JETTISON_HEAVY_LOCK`), and
  `scripts/ci.sh` takes it itself, so a second gate or build waits behind the first rather than
  sharing the cores and the memory ([the gate](#the-gate)). Editing, reading and a cross-review's
  own reasoning need no lock; the reviewer builds through `heavy.sh`.
- **What a lane holds.** `build/lane.md` in each lane, ignored as `build/` is, says what it is on
  and what it waits for; `lanes.sh` prints it.
- **Manifest's lanes** build against the engine's pin, or against the engine lane of the same
  letter with `-DJETTISON_SOURCE_DIR=~/projects/jettison.lane-<letter>`.

A lane's first gate builds its trees cold, its Release ones through the shared cache: 18 minutes
for each of lanes B and C (2026-11-26), against about 2 warm.

## Cross-review

A [cross-review](glossary.md#cross-review) is another model reviewing a change adversarially after
the gate: Claude writes, Codex (the `codex` CLI) reviews, or with `--reviewer pi` the local model
through the `pi` harness. The gate shows that the change builds and
its tests pass; the review looks for what the tests miss, against `AGENTS.md`, the coding standards,
the design documents and the change's card. Git is the medium, not a chat: the reviewer reads
the tree, builds, runs suites and writes reproductions.

**When.** Only when the user asks for one by name (the user's, 2026-12-11). Codex's review of the code is
[the module review](#the-module-review), once a week; no change is cross-reviewed after its gate, at a stage's
close or at a major stage's close. Which model and effort, and how a large change is split, is the
[model policy](model-policy.md)'s.

**How a review runs:**

1. Write a brief: what the change is for, its card, what was measured, and what you believe
   holds. The reviewer attacks those claims.
2. Run round 1 with `--brief`. Do not edit the tree while it runs (about ten minutes): the script
   compares the tree, uncommitted work included, before and after, and discards a review that
   changed it.
3. Answer each finding by number in a reply: fixed, and what proves it; or disputed, with the
   evidence. Write the reply outside `build/reviews/<branch>/`, since the script copies it there.
4. Run the next round with `--reply`. The reviewer sees what changed since the last round and marks
   each earlier finding resolved, open or withdrawn, then reviews the fixes and what they reach, or
   with `--full` the whole change again.
5. A review is at most three rounds (the user's, 2026-12-03, after a month of one for the token
   cost), run back to back: each round's findings fixed or answered, the gate run and the reply sent,
   with no approval between rounds. The last round's findings are fixed too, and nothing is pushed
   until then and a green gate; what is still open goes to the user. Record what the review changed in the
   commit body.

```bash
./scripts/cross-review.sh --brief ../brief.md --gate-log build/gate.log   # round 1
./scripts/cross-review.sh --reply ../reply.md --gate-log build/gate.log   # round 2, after fixing
./scripts/cross-review.sh --brief ../physics.md --scope physics \
    --paths source/engine/physics docs/physics.md                             # one subsystem
```

| Flag | Effect |
|---|---|
| `--brief FILE` | Round 1's brief |
| `--reply FILE` | A later round: the answer to the last round's findings |
| `--base REF` | What the change is measured against (default `feature-base`, where work is merged before `main`); kept for later rounds |
| `--scope NAME` | A review of one subsystem, in `build/reviews/<branch>-<scope>/`, apart from the branch's other reviews |
| `--paths PATH...` | Round 1 of a scoped review: the paths it covers, up to the next flag; kept for later rounds |
| `--full` | A later round reviews the whole change again |
| `--gate-log FILE` | A gate log for the reviewer to read |
| `--reviewer NAME` | `codex` (default) or `pi`; rounds of one review may switch between them; a review by the local model is better run by area ([below](#reviews-by-the-local-model)) |
| `--model NAME` | The reviewer's model (default `gpt-6.3-astra` for Codex, set by the script so a change to `~/.codex/config.toml` cannot swap it; pi's own configuration for pi) |
| `--effort LEVEL` | Reasoning effort, pi's thinking level (default `medium` for Codex; for pi `medium`, `high` or `xhigh`, pi's configured `high` when not given) |
| `--max-rounds N` | Refuse a round past N (default 3) |
| `--no-post` | Do not post the round's summary to Discord |
| `--new` | Discard this branch's earlier rounds and start again |

| Exit status | Meaning |
|---|---|
| 0 | Approved |
| 1 | Changes asked for |
| 2 | Usage error, or a round past the limit |
| 3 | The review failed, or changed the tree and was discarded |

Codex runs with `workspace-write`, so it can build and run suites in `build/` but not change the
source tree; pi has no sandbox, and the tree check after the round is its only guard. Rounds are kept in `build/reviews/<branch>/`: `brief.md`, `round-N.md` (the review),
`round-N.log` (the transcript; pi's is its session in `pi-sessions/`), `reply-N.md` and `scratch/` (the reviewer's reproductions). The
prompt is `scripts/review-context.md`, the statement of what the work is that every review's prompt
opens with, then `scripts/cross-review-prompt.md`. A Discord webhook in `JETTISON_REVIEW_WEBHOOK` or
`~/.config/jettison/review-webhook` gets each round's verdict and finding titles. Each round, a
discarded one too, adds its model, effort, tokens, verdict and number of findings to one ledger for
every worktree, `~/.local/share/jettison/review-usage.tsv` (`JETTISON_REVIEW_USAGE` names another) ([measuring it](model-policy.md#measuring-it)).

### The module review

Codex's only review of the code (the user's, 2026-12-11): at the start of each week of Codex's allowance,
Thursday morning when it resets, Codex reviews every module of both repositories, Jettison's and then
Manifest's, each once. It reviews the code itself, not a change, and thoroughly, for what would make the core
code stronger, simpler and better built, but not for niggles or ways to break it with malformed input or bad
payloads (the user's, 2026-12-08). It suggests; the fixes are chosen with the user afterwards, and no module is
reviewed again that week.

**The order of a week's round** (the user's, 2026-12-12 and 2026-12-13): clang-tidy, the sanitisers, the local
model, the fixes, then Codex.

1. clang-tidy over each repository, from its Debug tree: `scripts/tidy.sh --summary` here, Manifest's tidy
   from its own worktree (its `docs/build-and-gates.md`). Its findings are review findings:
   fixed when they matter, not a gate failure.
2. The sanitisers and the full suites, in each repository: `./scripts/ci.sh --werror --weekly --log
   build/gate.log` (ASan, UBSan and LSan, then TSan, and every Release and CPU suite; add `--tidy` to fold
   step 1 into it), Manifest's likewise from its own worktree. A finding is a bug to fix, as a gate's.
3. The local model's review of every module ([below](#reviews-by-the-local-model): one area a module, one pi
   at a time, always at xhigh, Manifest's from its own worktree with `PI_REPO`), with the tidy and sanitiser
   findings in hand.
4. The findings of 1 to 3 checked against the code and fixed.
5. Only then Codex's round on the fixed code. While Codex is on hold, steps 1 to 4 stand alone.

Codex's round, step 5, runs as follows.

1. `scripts/module-review.py --all` lists every module, the leaves of the dependency tree first, and
   `--repo ../manifest --all` Manifest's. Those come before any of the week's other Codex work.
2. In a lane at `feature-base`, one module at a time, never two (a usage limit would leave both partway), a
   runner gives `codex exec` (`gpt-6.3-astra` at medium effort since 2026-12-21; `gpt-6.2-sol` at high for a
   deep cleanse, about once a month and at a major milestone, [model policy](model-policy.md#which-model);
   outside the sandbox, `workspace-write`)
   `scripts/review-context.md`, `scripts/module-review-prompt.md` and the repository's root, the module and
   its path. A module past some 8,000 lines is given in parts, by directory, to one record. A five-hour limit
   is waited out and the same session resumed; at the week's limit the runner stops, and the rest wait for the
   next week.
3. Codex writes `docs/reviews/<module>.md`. The session checks that nothing else in the tree changed, and
   commits it.

```bash
./scripts/module-review.py --all                        # every module, in order
./scripts/module-review.py --repo ../manifest --all     # Manifest's
```

### Reviews by the local model

A review by the local model is run area by area with `scripts/pi-review.sh`, by the author, not
`cross-review.sh --reviewer pi`: one prompt holding the whole change is more than the model keeps
in view. The change is split into areas, each a file in the review's directory giving its commits,
paths, claims, earlier findings and what to look at; the rules every area shares are
`scripts/pi-review-rules.md`. They make every finding quote the lines it is about, checked with
`rg` before it is written, and say how it was verified: before them the model reported code that
was not there.

```bash
./scripts/pi-review.sh build/reviews/pi 8cb44cc 01-physics 02-deform   # areas in turn
```

The model is llama.cpp's, on port 9931 (`PI_SERVER` names another); the model is pi's own setting, and the
thinking level `PI_THINKING`, `xhigh` for every review (the user's, 2026-12-13: it costs only the machine's
power, so reviews run when no one is waiting on the machine, overnight or between sessions, at the level most
likely to find bugs). One pi runs at a time, never two, in any lane or repository. The model needs little
memory but holds most of both GPUs', so pi's builds and suites use every core, as the other implementers'
do (the user's, 2026-12-13), and its smoke test runs on lavapipe, never `--offscreen`. A whole
module is reviewed as one area whose file says there is no diff and points at
`scripts/module-review-prompt.md` (`build/reviews/pi-physics/01-physics.md`, 2026-12-12, was the
first). The model's server can crash: the script checks it answers before
each area and every minute, stops pi after three minutes of silence (exit 4), and checks the tree is
unchanged after each area (exit 3), pi having no sandbox. Each finding is checked against the code
before it is fixed, and answered in a reply beside the review.

### Tasks for the local model

Work a cheaper model would do (what goes to Haiku, and medium-effort Sonnet work) may go to the local model through
pi instead, one or two tasks at once (the user's, 2026-12-12): `scripts/pi-task.sh WORKTREE TASK.md`, in a worktree on
the task's own branch. The script checks the model's server answers first (the user starts it by hand), watches it
while pi works, and fails if a remote-tracking ref moved, pi having no sandbox. Every task is given
`scripts/pi-task-rules.md` with its own file; the rules answer the model's mistakes as they are found (accounting for
every item, the code's meaning before a tool's suggestion, no claim without proof, its lane and its git verbs). A
task's file names exact paths, the commands that build and check it, and the commit message. Its result is reviewed
before it is merged: every change to what a test checks is read, and every listed item accounted for.

The thinking level is chosen per task with `PI_THINKING` (the user's, 2026-12-13): `medium` for Haiku-tier chores (a
link, a rename, a fully specified edit), `high`, the default and the level its record so far was made at, for
medium-effort Sonnet work, and `xhigh` for a task that needs judgement over several modules or is retried after a
mistake at `high`. Each task's level and result go into the record of the model's work.

## CI

The workflow (`.github/workflows/ci.yml`) is not the gate: every commit has passed that locally. It
shows that a clean checkout builds and runs on another distribution, on a push to `main` and by
hand, with a 45-minute timeout. Why it was cut down from the full gate is in [history](history.md).

1. Check out with LFS, on Ubuntu 24.04.
2. Install Nix, enable the public `devenv` Cachix cache (no token is needed to read it), and install
   devenv 2.4.0, following the [devenv GitHub Actions
   guide](https://devenv.sh/integrations/github-actions/).
3. In the devenv shell, build `clang-debug` with `JETTISON_WERROR=ON`.
4. Run `smoke-test.sh --xvfb --llvmpipe --packed --werror`.
5. Upload `ci.log`.

It installs no toolchain with apt: the shell from `devenv.nix` and `devenv.lock` is the toolchain,
as locally. Nothing bounds its parallelism; a log showing an out-of-memory kill
(`c++: fatal error: Killed signal terminated program`, or a suite dying with no assertion) is when
to bound it.

```bash
gh workflow run ci --ref <branch>                        # start a run
gh run list --branch <branch> --limit 1                  # find it
gh run view <id> --json jobs -q '.jobs[].steps[] | select(.conclusion=="failure") | .name'
gh run view <id> --log-failed | tail -40
gh run watch <id> --interval 30 --exit-status
```

## Other scripts

| Script | What it does |
|---|---|
| `scripts/format-check.sh` | The format check ([formatting](#formatting)) |
| `scripts/kanban.py [--root R] check`, `move <card> <stage> [--priority N]` | Checks the cards, in the gate; moves one, with its `completionDate` and every link to it ([kanban](kanban/README.md#stages)); `--root` names Manifest's |
| `scripts/comment-only.sh [revision] [pathspec...]` | Fails, naming each line, if the diff against a revision (default `HEAD`) changes anything but comments and blank lines. A comment-only change runs this and the format check instead of the gate. Markdown is left out unless named. |
| `scripts/occlusion-check.sh [name...]` | Draws every reference view, and a flight through the interior bench frame by frame, with occlusion culling on and off, and fails where a pair is not the same to the byte ([occlusion culling](rendering.md#occlusion-culling)). Not in the gate: run it when a change touches the prepass, the meshlets' culling or the pyramid |
| `scripts/space-declarations.py` | [Declaration spacing](#declaration-spacing) |
| `scripts/driver-probe.sh [table \| one-step \| two-steps]` | Tries on the RTX 5070 Ti, by hand, what hung it: it may again ([the faults of others](faults-of-others.md#a-probe-that-may-hang-a-card)) |
| `scripts/fuzz.sh <target> [seconds]` | Fuzzes one target for a while ([fuzzing](#fuzzing)) |
| `scripts/symbolise-crash.sh <report> [build dir]` | Names the frames of a crash report written with no symboliser (a player's machine), with `addr2line` against the build that wrote it ([runtime](runtime.md)) |
| `scripts/lib/headless.sh` | Sourced by `smoke-test.sh` and `capture.sh`: finds and pins lavapipe (`VK_DRIVER_FILES`, `VK_ICD_FILENAMES`), starts Xvfb on a free display from `:99`, stopping it on exit, and reads a run's validation reports from its log (`headless_validation_issues`, which fails on a log it cannot read) |
| `scripts/import-planet-textures.sh <source-dir> <name>` | Encodes a planet's TGA maps as KTX 2 (UASTC, zstd, mipmapped) under `source/test/content/textures/planets/<name>/` |
| `scripts/make-grid.py`, `make-sample-textures.py` | Rebuild the debug floor grid and the panel textures as PNG; the header of each gives the `ktx create` line that encodes them |
| `scripts/make-ground-materials.py` | Makes the ground materials' textures, encoded, and the slabs they are seen on, in Blender, headless: some ten minutes for all, or those named ([terrain](terrain.md#materials)) |
| `scripts/make-lab-tiles.py` | Rebuilds the sound lab's tiles, a PNG |
| `scripts/sound-lab.sh` | Builds the [sound lab](sample-game.md#the-sound-lab) in Release and opens it in a window, with sound |
| `scripts/make-ground-heights.py` | Rebuilds the ground sample's heights, a 16-bit PNG a cluster ([the hills](sample-game.md#the-hills)) |
| `scripts/make-ground-paint.py` | Rebuilds the ground sample's paint, a grey PNG a cluster for each material ([the hills](sample-game.md#the-hills)) |
| `scripts/make-ground-maps.py` | Rebuilds the colour and the normal map laid over the ground sample's hills, 4096 texels a side: about a minute ([the hills](sample-game.md#the-hills)) |
| `scripts/measure-ground.py` | Times the ground's blend at 1440p, with one, three and four materials, flat and steep ([terrain](terrain.md#measured)) |
| `scripts/make-wide-ground.py` | Makes a ground 8 km square in the build tree, with roads and places, to fly and drive over by clusters: some 4 minutes and 2 GB ([terrain](terrain.md#clusters)) |
| `source/samples/ground/make_biome_ground.py` | Makes a ground of four [biomes](terrain.md#biomes) that meet, in the build tree, to look at their borders and to time them, with its biomes on or off: a minute or two |
| `scripts/make-wings-pictures.py` | Draws the pictures of the test mod with wings and of the round buttons' bench, so none is anyone else's work |
| `scripts/make-sample-sounds.py` | Synthesises the test content's sounds, so none is anyone else's work |
| `scripts/make-test-models.py` | Rebuilds the test models in Blender, headless (`blender -b --factory-startup --python ...`) |
| `scripts/red-wall-reference.py` | Draws the red-wall scene by Cycles in Blender, headless: some eight minutes on eight threads; given a frame of the engine's, compares the two by parts ([rooms lit by probes](rendering.md#rooms-lit-by-probes)) |
| `scripts/make-room-models.py` | Rebuilds the test content's [two rooms](rendering.md#two-rooms), their models and textures, in Blender, headless: some twenty seconds |
| `scripts/make-pot-plants.py` | Rebuilds the lounge's [pot plants](rendering.md#pot-plants), their rigs, clips and textures, in Blender, headless: some forty seconds |
| `scripts/make-plant-models.py` | Rebuilds the ground sample's [plants](terrain.md#plants) in Blender, headless |
| `scripts/make-tree-models.py` | Makes the ground sample's [tree](trees.md#the-first-tree), its model and textures, in Blender, headless: some twenty seconds, or `-- tree` or `-- textures` alone |
| `scripts/make-particle-sheets.py` | Makes the test content's sheets of [smoke and flames](rendering-effects.md#a-particle-with-a-picture) in Blender, headless; `-- smoke` or `-- camp-fire` for one |
| `scripts/make-landforms.py` | Rebuilds the ground sample's cave, cliff and boulders and marks the holes in its hills, in Blender, headless |
| `scripts/make-road-models.py` | Rebuilds the ground sample's roadside post, barrier and kerb in Blender, headless ([bridges, and what stands beside a road](terrain.md#bridges-tunnels-and-what-stands-beside-a-road)) |
| `scripts/make-principled-balls.py` | Rebuilds the principled BSDF's material balls in Blender, headless, with their library materials and Cycles' render of them; `scripts/compare-principled.py` compares the `principled` reference view with that render, ball by ball ([the comparison with Blender](rendering.md#the-comparison-with-blender)) |
| `scripts/make-export-fixtures.py` | Rebuilds the cook suite's fixtures of Blender's own export (subsurface, anisotropy, absorption, [rooms and doors](rooms-and-doors.md)) in Blender, headless ([authoring in Blender](characters.md#authoring-in-blender)) |
| `scripts/make-light-budget-scene.py` | Writes the light-budget scene ([benchmark](#benchmark)) |
| `scripts/make-benchmark-scene.py` | Writes the meshlet benchmark's scene, the station kit in 10,000 rocks ([benchmark](#benchmark)) |
| `scripts/brdf-reference.py` | Computes the reference values the render suite checks the BRDF against (about a minute) |
| `scripts/record-claude.sh`, `scripts/cast2mp4-4k` | Record a Claude Code session in the repository, and render a recording as video |
