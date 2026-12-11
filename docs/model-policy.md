# Model policy

How work is shared between models, and which OpenAI model and effort a task gets, so the weekly
Codex allowance buys as many confirmed defects and correct changes as it can. Correctness,
maintainability and runtime performance come first; saving the allowance never skips a check. Taken
from the user's policy of 2026-11-30. [The cross-review](build-and-gates.md#cross-review) is how it
is run; this document says what to choose.

## Who does what

OpenAI agents (Codex) plan and review read-only, and may edit documentation they are asked to
([AGENTS.md](../AGENTS.md)); Claude implements and runs the gate. The rows below that implement apply
only where the user hands that work to Codex.

## Which model

Start with the least expensive model that can do the task correctly. The identifiers are
`codex-cli` 0.170.0's (`~/.codex/models_cache.json`, read 2026-11-30); check them again before
relying on them after an upgrade.

| Task | Model | Effort |
|---|---|---|
| Documentation and summaries | `gpt-6-luna` | low |
| Mechanical changes, routine refactoring, unit tests, plain bug fixes | `gpt-6.1-terra` | low to medium |
| Every Codex review: the weekly module review, the cross-review's default (the user's, 2026-12-12) | `gpt-6.3-astra` | medium |
| Features | `gpt-6.2-sol` | medium |
| Lifetimes, concurrency, atomics, undefined behaviour, invariants across modules | `gpt-6.2-sol` | high |
| Architectural decisions; a defect still open after a competent look | `gpt-6.2-astra` | medium to high |

Prefer `gpt-6.2-sol` to `gpt-6.1-sol` unless the older model is wanted for a reason: a
regression, or an independent opinion. Planning reviews (plans, the kanban's tracks, design documents)
run `gpt-6.2-sol` at high, at the user's call: their mistakes cost the most to undo. Since 2026-12-12 code
reviews run Astra 6.3 at medium, which costs less (the user's); its identifier, `gpt-6.3-astra`, is to be
checked against the client once it offers the model.

- **Escalate on evidence.** Medium is the default, high a targeted round on a question medium could
  not settle (a finding marked "Deeper review: yes"), Astra what stays unresolved after that. Each
  escalation gets the evidence, the earlier findings and the approaches that failed, so it does not
  repeat them. One stronger round is cheaper than several weak ones on the same question.
- **Speed and billing.** Standard processing (`service_tier = "default"`). No fast tier, paid API
  billing or bought credits without the user's say.

## A review in stages

1. **What tools settle.** The compiler, clang-tidy, the sanitisers, the suites and the fuzzers
   run locally first ([the gate](build-and-gates.md#the-gate)); a review is not spent on what they
   answer.
2. **Breadth.** A large change is reviewed by subsystem (`--scope` and `--paths`), at medium.
3. **Depth.** A suspected defect that needs it gets a focused round at high, given the evidence so
   far, not the whole change again.
4. **The fix.** Implemented and proven by a test that failed before it; a model saying it is fixed
   proves nothing.

A later round reviews the fixes and what they reach, not code the earlier rounds covered and nothing
has changed since (`--full` asks for the whole change). The reviewer reads the change before the
author's brief, so the brief's claims do not set its view.

## What a finding carries

Severity, confirmed or suspected, the place and symbol, what triggers it, expected and actual, the
evidence, a suggested fix and the test that would catch it, and whether it needs a deeper round:
the shape is `scripts/cross-review-prompt.md`'s.

## Measuring it

Each round, discarded ones included, adds a line to `~/.local/share/jettison/review-usage.tsv`, one
ledger for every worktree: the date, the worktree and review,
the round, the reviewer, model and effort, Codex's tokens and the verdict and number of findings. The
replies say which findings held and which were withdrawn or disputed. The table above is a starting
point: compare models on real reviews by confirmed findings for the tokens spent, and change it on
what is measured. No figure is written where none was reported.
