# Jettison

A C++20 game engine with a Vulkan renderer, intended for multiple game types. Manifest is
its first production consumer and owns its gameplay and content, space included. The ground
sample (`source/samples/ground`) and the test content (`source/test/content`) are the engine's
own consumers; the space sample was retired in the space extraction. Linux, Clang 21; `docs/`
records the contracts.

## Agent Directions

Answer concisely.

## Environment & Tooling Instructions (NixOS + Niri + devenv.nix)

You are operating inside a restricted `devenv.nix` shell environment on **NixOS** running the **Niri** Wayland compositor.

### 1. NixOS / devenv.nix Constraints

- **Do not** attempt to install global packages via `apt`, `brew`, `pip`, `npm -g`, `nix-env`, or `sudo`. All compilers, build tools, and language servers are declaratively managed by `devenv.nix`.
- **Do not** hardcode FHS paths like `/usr/bin/...` or `/bin/bash`; rely strictly on `$PATH` provided by the active `devenv` shell.
- If a required CLI tool, LSP binary, or C++ library is missing from `$PATH`, stop and report the exact package name needed so I can add it to `devenv.nix`.

### 2. Finding code

Search with `rg` by default: it is fast and reliable over this codebase. Use `clangd` (the LSP
tool, backed by `build/clang-debug`'s compile database) where text search is ambiguous or blind:
the references to an overloaded or common name, a type's hierarchy, a file's diagnostics without a
build.

## Coding standards

Read [coding standards](docs/coding-standards.md) before any work that changes code, scripts,
build files or data files, and review against it. It is the single source of truth for naming,
comments, ownership, errors, logging, determinism, dependencies, testing and commits; this file
does not restate it.

## Engine and game responsibilities

- Before engine integration work, read `docs/game-integration.md` and the sibling
  `../manifest` documents it lists, starting with the task queue, `docs/kanban/README.md`.
  Read the local checkout, not GitHub, which lags and may hold work on other branches.
- Map required gameplay mechanics to public SDK capabilities. Provision demonstrated
  reusable gaps in Jettison; leave game rules, ownership policy, prices and content in
  Manifest. Record acceptance tests in both an independent engine consumer and Manifest.
- Keep sample gameplay code/assets in explicit sample/test targets outside engine code.
  Generic host/physics/AI/scene APIs must not require a space game or sample asset pack.
- Reuse engine YAML, VFS, registry and persistence mechanisms. Do not copy Manifest's
  economy into the engine or make Manifest a build dependency.
- Follow the user's [model policy](docs/model-policy.md): OpenAI agents plan/review read-only
  and may edit explicitly requested documentation; implementation and gate execution belong to
  the selected implementer; each task gets the least expensive model and effort that does it
  correctly. Local runs use the machine's own cores, clang-tidy included:
  nothing is bounded to 2, and `MemAvailable` is read before a full-parallel gate
  (docs/build-and-gates.md, "The gate").

## Where to look

- **The index:** [docs/README.md](docs/README.md) lists every document with its purpose; terms
  are defined once, in the [glossary](docs/glossary.md).
- **The work:** the [kanban](docs/kanban/README.md): a card per item, numbered from J01, in stage
  folders (`01-to-do`, `02-in-progress`, `03-done`, and `00-epics` for items built in steps) and a
  folder per group of work; `scripts/kanban.py move` moves one. The records that are not tasks are
  indexed in [history](docs/history.md), and settled decisions are in [decisions](docs/decisions.md),
  by feature.
- **The design:** [architecture](docs/architecture.md) for the overview (layout, module graph,
  simulation and presentation split, frame and tick order), then one document per feature
  (simulation, physics, rendering, ...; see the index), and [scope](docs/scope.md) (what is in and
  out).
- **The rules:** [coding standards](docs/coding-standards.md), read before changing code.
- **Building and the gate:** [build and gates](docs/build-and-gates.md).

## Building and testing

Everything runs inside the devenv shell (`.envrc` loads it). Leaving `devenv shell` kills what it
started, `setsid` included, so a long-lived process (Xvfb, the app) goes in one script run as a
background task.

```bash
cmake --build --preset clang-debug                                   # configured already
ctest --test-dir build/clang-debug -R '^physics$' --output-on-failure  # one suite, named per module
./scripts/ci.sh --werror --log build/gate.log                        # the gate, before a push
./scripts/ci.sh --werror --full --log build/gate.log                # everything, with the weekly review
./scripts/ci.sh --werror --weekly --tidy --log build/gate.log        # the weekly review's run: sanitisers, full suites
./scripts/tidy.sh --summary                                        # clang-tidy, the weekly review's first step
```

Work happens in kept worktrees, the lanes (`jettison.lane-b`, `-c`, `-d`, and Manifest's
likewise), cut from `feature-base` and merged back by fast-forward; the primary checkout stays on
`feature-base` for merges. The gate runs as a background task, only when a large section of work is
finished, and builds and runs only what the change since the last gate that passed reaches (`--full`:
everything, the Release and CPU trees and every reference view); before a full-parallel one, read `MemAvailable`. clang-tidy and the sanitisers are not in the gate:
the weekly module review runs them first (`--weekly`), then the local model, then Codex, which reviews
no change but every module once a week, when its allowance resets. All of it — lanes, batches, the gate's stages
and timings, memory, clang-tidy for one unit, the presets and the reviews — is in
[build and gates](docs/build-and-gates.md).

## Finding things

- **Dependency sources** are in `build/clang-debug/_deps/<name>-src` (entt, joltphysics, imgui,
  rmlui, fastgltf, ...), at the pinned versions. Their headers are the authority on their APIs.
- **Context7** (`.mcp.json`) gives library documentation for anything not on disk, or for prose
  docs.
- C++ files are formatted automatically after every edit (`.claude/hooks/format-edited.sh`).

## Seeing the app

`scripts/capture.sh <out.png> [render_test arguments...]` writes a frame headless, the same to the byte every
run. Placing the camera, timed console lines, offscreen GPU runs, keys and the UI under Xvfb, and comparing
frames are in [build and gates](docs/build-and-gates.md#seeing-the-app); the `frame-capture` agent runs them.

## Writing

- A piece of work moves its card to `03-done` with `scripts/kanban.py move`, records in it what was
  built, what was decided and the exit criterion as met, and updates the documents it changed, in the
  same commit.
- Commit messages, comments and spelling follow the [coding standards](docs/coding-standards.md).
