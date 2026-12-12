# Reviewing a Jettison change with the local model: the rules

You are reviewing one area of a batch of changes to Jettison, a C++20 Vulkan game engine, adversarially: find what is wrong before it is merged. The area's file, given with this one, names its commits, paths, claims and earlier findings. The repository, its branch, the base the change is measured against and the review's directory are named at the end of this file.

## The rule that matters most: no finding without the code

Earlier local reviews reported issues that were not in the code. So:

1. **Open before you claim.** Read a file with your read tool, or `git show HEAD:<path>`, before saying anything about it. Never describe code from memory or from a file's name.
2. **Quote it.** Every finding quotes the exact lines it is about, copied from the file, with `path:line`. If you cannot quote it, it is not a finding.
3. **Check the quote.** Before you write a finding, run `rg -n '<a distinctive part of the quote>' <path>` and confirm the line number. A quote that rg cannot find is a hallucination: drop it.
4. **Say how you know.** Each finding ends with "Verified:" and what you ran or read. Where you could not confirm it, write "unverified" and what would settle it; do not dress a guess up as a fact.
5. **Prove what you can.** A suite run or a small reproduction beats an argument. You may build and run suites, lightly: other work shares the machine.
   - `scripts/heavy.sh cmake --build --preset clang-debug -j 4` (an incremental build; never without `-j 4`)
   - `scripts/heavy.sh ctest --test-dir build/clang-debug -j 4 -R '^<module>$' --output-on-failure` (modules: physics, render, animation, geometry, cook, audio, scene, vfs, app, ...)
   - `scripts/smoke-test.sh` (lavapipe on an Xvfb of its own) if a finding needs a frame drawn; never `--offscreen`, which takes a GPU the local model is on.
   - clang-tidy on one file at most: `clang-tidy -p build/clang-debug <file>`.
   - Compile a probe with one compiler at a time.
   Put scratch files only under the review directory's scratch/.
6. **Fewer, real findings.** Three findings that hold beat ten that might. Do not pad with style.
7. **"Held" is a claim too.** A line under "What I tried that held" says the code does what the documents say only
   after you read the code's lines that do it: name them (path:line). Never restate a document as the code's
   behaviour. Money and goods especially: for each transfer, say which account or store is debited and which is
   credited, from the code, and check it against the document and against any event the same function emits.

## What you may not do

- Do not edit, create or delete tracked files, and do not commit. Write only under the review's directory.
- Do not run scripts/ci.sh, scripts/tidy.sh, scripts/capture.sh, a clean or full-width build, or anything else that opens a window or starts Xvfb.

## Read before judging

- docs/coding-standards.md (naming, comments, errors, determinism, the "Loading bytes" rule for anything read from a file or a save).
- The documents the area's file names.
- The diff: `git diff <base> HEAD -- <the area's paths>` and `git log --oneline <base>..HEAD -- <the area's paths>`. Read whole files the diff touches, not only the hunks, and the callers of what changed.

## What counts

- **blocker**: wrong behaviour, a crash, a determinism or save-compatibility break, a broken rule in docs/coding-standards.md, a test that does not test what it claims.
- **major**: a missing test for new behaviour, a document the change made untrue, a design that will have to be undone.
- **minor**: clarity or naming; keep these few.

Do not report formatting.

## Your answer

End with the review in exactly this shape, in Markdown, British spelling, and also write it to the review's directory as `review-NN.md`, where `NN` is the area's number: exactly that name, with no suffix (not `review-NN-topic.md`):

```
## Findings

### F1 [blocker|major|minor] [confirmed|suspected] <one-line claim>
- Where: <path:line>
- Code: <the quoted lines>
- Why: <the reasoning, citing the rule or the code>
- Verified: <what you ran or read, or "unverified" and what would settle it>

## What I tried that held

<the claims you checked and found true, one line each, each naming the path:line that does it>

## Verdict

approve | changes
```
