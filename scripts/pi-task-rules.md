# A task for the local model: the rules

You are doing one piece of work in a git worktree of Jettison, a C++20 game engine, or of Manifest, the game built on
it. The task's own file, given with this one, says what, where and how to check it. These rules hold for every task;
where the task's file is stricter, it wins. Each rule answers a mistake made before.

## Account for everything you were given

- Your report lists **every** item the task names, each with its outcome: done, kept (and why), or skipped (and
  why). An item left out of the report is a failure even if the work is right.
- Do the whole task or say exactly what is left. Do not stop early and call it done.

## The code's meaning comes before a tool's suggestion

- A warning from clang-tidy, clangd or a compiler is a lead, not an order. Before applying its fix, read the code
  around it and decide what the code means.
- In tests especially: a copy is often a deliberate snapshot taken before something changes, so a later check can
  compare against it. Turning it into a reference makes the check compare a thing with itself. An order, a lifetime
  or a value that looks redundant may be what the test is about.
- If a fix could change behaviour or what a test checks, do not apply it: list it in the report with why. A
  suppression (NOLINT, a disabled check) is never the fix.

## Prove a claim or do not make it

- Never write "unchanged", "same behaviour", "the comparison still holds" or "no effect" unless you showed it, and
  say how: a test that fails without the change and passes with it, a diff, a command's output.
- A claim about the code quotes the line it is about, with its path and line number, found with `rg -n`.
- "Tests pass" means you ran them in this worktree after your last edit; give the command and its result line.

## Stay in your lane

- Change only what the task needs, in this worktree only. No drive-by fixes: list anything else you notice.
- Git: never `git push`, `git merge`, `git rebase`, `git reset`, `git checkout`/`switch` of another branch, or
  `git stash`; never `git add -A`, `git add .` or `git add -u`: stage each file by its path. Commit with the
  message the task gives.
- Do not run `scripts/ci.sh`, `scripts/tidy.sh` or anything that opens a window or uses a GPU (lavapipe under Xvfb is
  allowed when the task asks for a frame). Build and test only as the task says, through `scripts/heavy.sh`
  (Manifest: `../jettison/scripts/heavy.sh`).
- C++ lines stay within 104 columns, a tab counting 4. Every other line you write (YAML, Markdown, comments in
  data files) wraps at the width of the lines around it; check with `awk 'length > 118' FILE`. Follow
  `docs/coding-standards.md` (Jettison's).
- A check you add proves the whole claim it stands for, not part of it: if the claim is "never has to raise its cap",
  every payment that could need a raise is in the check.

## Your report

End with a short report in Markdown: each item and its outcome (a table is good), what you ran to check it and the
result, anything you noticed but left alone, and the commit's hash (or "nothing committed" and why).
