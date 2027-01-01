---
title: 'One Debug build for the gate'
description: 'Two trees compile the same code twice'
date: '2027-01-01'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: null
    references: null
---

The gate builds the engine twice in Debug, once for the suites and once for the smoke test and the reference views. One build for both, and a gate that tells all that is wrong in one run. The user's (2027-01-01).

<!--more-->

## Why

One gate a day is to hold a day's work ([batches](../../../build-and-gates.md#batches)), so it has to be quick and to say everything at once. Of two gates of that day, 76 minutes together, 25 went on `clang-debug`'s build and 18 on the smoke test, in which `clang-headless` is built: where much had to be compiled that stage took 13 to 14 minutes, and 1.5 to 5 where
little had.

The two trees are both `-O0` Debug with tests, and differ in two options alone: `JETTISON_GLFW_X11` (GLFW has X11 in one, Wayland in the other) and `JETTISON_DEPENDENCY_PROBE`. Each is 8 GB. ccache does not share between them, since a tree with debug information hashes its own directory
([compiler cache](../../../build-and-gates.md#compiler-cache)).

**And the content is cooked anew in each** (found 2027-01-01, in `ninja`'s logs). The cook's record names the cook by [the hash of its whole program](../../../dense-geometry-and-ray-tracing.md#the-cook), so a change to anything it links, physics or the scene included, cooks every model, picture and sound again, by a cook built with `-O0`. It took **11.8 minutes** in `clang-debug`
and **9.5** in `clang-headless`, where the longest source compiled took 2. On the evening of the same day nothing else ran for the last five minutes and more of it, on a third of the cores.

## Built

- **Measured** (the gate of the evening of 1 January, by `ninja`'s logs, with 24 cores and 46 GB free): `clang-debug`'s build took 680 s, 60 minutes of it
  compiling over all the cores and 594 s the cook, which the last suites waited for. `clang-headless`' took 615 s, 22 minutes compiling the same sources
  again and 563 s its cook. So of the smoke test's 694 s nine tenths were the second tree.
- **Less cooking** ([the cook and its code](../../../dense-geometry-and-ray-tracing.md#the-cook-and-its-code)): what the three cooks of a tree did in 9.9 minutes on
  24 cores takes 4 on six, to the same bytes, since the encoder is built with `-O2`; a change to the cook, the scene or physics cooks no loose image
  again, and takes about 72 s on six cores, in place of all of it; a comment that moves no logged line cooks nothing. `test_content_cooked` fails where a tree's content is another cook's.
- **One tree** ([one Debug tree](../../../build-and-gates.md#one-debug-tree)): `clang-debug` has both of GLFW's backends, and the suites, the smoke test and the views run from it;
  the preset `clang-headless` is gone. X11 is named to GLFW under Xvfb, and the `window_system` test holds that the desktop's compositor is not connected to, with `WAYLAND_DISPLAY` set and not.
  The 35 views of that evening's gate came out of it the same to the bit as out of `clang-headless`, and the other 141 with no pixel past the references' fuzz.
- **The gate goes on past a stage that fails** ([a stage that fails](../../../build-and-gates.md#a-stage-that-fails)), leaving out what needs it, builds past what does not compile, and ends with every fault.
- **The run after it** does what failed, what was not come to and what the mend reaches. Each part keeps the tree it last passed on, and passes by the reach a passed gate is measured by, so a pass still
  says that every part has passed on the tree it names. In the scripts' tests `ci.sh` itself runs over a small project: a suite and a view broken on purpose are told by one run and alone done by the
  next; a mend that reaches what draws has the views chosen drawn again; what did not build is not run and not forgotten. Six ways of spoiling the script each fail one of them.

## What remains

1. **A gate, by the lead:** its minutes here, beside those above. Its options are not those of the gates before it, so its first run goes through everything, `--full` or not. Roughly, from what was tried apart: the
   smoke test on the 5070 Ti, with its tree built, took 157 s with other lanes at work.
2. **The two faults on purpose in that gate,** a suite's and a view's, which so far only the scripts' small project has had.
3. The old trees `build/clang-headless`, 8 GB in each worktree, are dead and can go.

**Done when** a gate compiles each source once in Debug, and cooks what a change reaches and no more; the views are the same to the bit; two faults put in on purpose, in a suite and in a view, are both told by one run, and the run after the mends does those alone; and the minutes before and after are here.

**Feature doc:** [build and gates](../../../build-and-gates.md).
