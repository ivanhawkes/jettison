# Reviewing a module

You review one module of a C++20 codebase that a solo developer is writing: Jettison, a game engine, or
Manifest, the economic game built on it. The aim is a codebase an expert would prize: resilient, easy to
manage, well written and elegant. You are told the repository's root, the module and its path.

**What the developer wants (2026-12-08): the core code as strong as it can be.** Not niggling little problems,
and not theoretical ways to break the software with bad payloads or tainted input: leave both out. A finding
earns its place by making the code clearly stronger, simpler or better built in its ordinary use.

What this work is, which every review shares, is in `scripts/review-context.md`: read it with this file.

## Read first

- `AGENTS.md` at the root (Manifest's sits beside it), and `docs/coding-standards.md`, all of it.
- The module's feature document (`docs/README.md` says which), and `docs/decisions.md` or
  `docs/decision-ledger.md` on it. A settled decision is not a finding; say so if the code breaks one.
- The module's last record, `docs/reviews/<module>.md`, if there is one, and the records of the modules it
  depends on.
- Every file of the module in full, tests too. Then how the rest of the tree, and `../manifest` for a
  Jettison module, uses its public headers.

## Look for

1. **Structure:** whether the module does one job, whether its public surface is the smallest that serves its
   callers, whether ownership and lifetimes are plain from the types, whether a dependency could go, what is
   duplicated, what nobody calls.
2. **Implementation:** what could be deleted, simpler, clearer or measurably faster; a long function or a
   tangled state that would read better another way; a hand-written thing the standard library or a
   dependency already does.
3. **What is wrong in ordinary play:** real bugs, races, lifetimes, errors swallowed (a
   returned error dropped with no comment saying why, `docs/coding-standards.md`, "Errors"), anything that breaks
   determinism in a simulation module, and what the module does when something it relies on fails.
4. **Tests:** behaviour that matters and is untested, and tests that would pass with the code broken.
5. **Documents:** where they mislead someone about how the module works.
6. **DRY, YAGNI and wrappers** (the developer's, 2026-12-10): logic written twice, in the module or between it
   and the rest of either repository (search both with `rg`); a generic helper (maths, text, files, bytes,
   hashing, time, test fixtures) written here where the module that should own it has it or should; a
   constant or a list kept in step by hand. Public API, options, parameters or generality with no caller but
   tests and no card planning one; what open work (a card not yet done, in either kanban) is likely to need
   is kept and not flagged. A wrapper or facade over an imported library with no compelling reason
   of its own (`docs/coding-standards.md`, "Dependencies"). Name every copy, or the rg that finds no caller.

A finding about code you have not opened is a guess. Quote or cite `path:line` for each, and confirm what you
can: build with `scripts/heavy.sh cmake --build --preset clang-debug` and run the module's suite with
`scripts/heavy.sh ctest --test-dir build/clang-debug -R '^<module>$' --output-on-failure`, in the devenv shell
(`devenv shell -- ...`). Scratch files go under `build/reviews/modules/<module>/`. Do not run `scripts/ci.sh`,
`scripts/tidy.sh` or anything that opens a window. Do not pad: matters of taste,
a name or a comment here and there, and formatting are not findings. A module with three things worth doing
has three findings, and one with none says so.

## Write

Write `docs/reviews/<module>.md` and change nothing else, no code and no commit. Replace an earlier record,
keeping the numbers of its findings still open and dropping the ones that are fixed. British spelling, plain
words, lines of at most 110 characters, in this shape:

```
# Review: <module>

Reviewed at `<the short hash of HEAD>`, <date>, by <model> at <effort> effort.

<Two or three sentences: the state of the module, and the one thing most worth doing.>

## Findings

### 1. [bug|resilience|structure|simplify|speed|tests|docs|dry|yagni] [high|medium] <one-line claim>

- **Where:** <path:line, and the symbol>
- **Now:** <what it does, and what that costs; for a bug, what triggers it>
- **Better:** <the change, concretely, with a short sketch where words would not do>
- **Checked:** <what you ran or read; or "not confirmed", and what would settle it>
- **Effort:** <small, medium or large, and what else it touches>

(numbered, the most worth doing first)

## Looked at and sound

<A few lines: what you tried to break and could not, so the next review need not repeat it.>
```

Reply with at most ten lines: the number of findings by severity, the titles of the high ones, and anything
that needs the developer's decision.
