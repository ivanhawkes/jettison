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

## What remains

1. **Measure first:** the minutes of each tree's build in a gate after a day's work, by `ninja`'s log, so that what is won is known.
2. **One tree.** GLFW 3.5 takes both backends in one library and chooses as it starts, so `clang-debug` may have both, and the smoke test and the views be run from it. To look at: that under Xvfb it takes X11, with `WAYLAND_DISPLAY` set in the shell, and that no window then comes up on the user's desktop; and that the views come out the same to the bit. The
   backends were parted for a leak of libwayland's under LeakSanitizer, so `clang-asan` and `clang-tsan` keep X11 alone.
3. **If that fails,** let ccache share between the two: `hash_dir` off, with the build's directory mapped out of the debug information, and a debugger still finding the sources.
4. **Less cooking.** One tree cooks once, and then, by what each saves: the cook and what it links built with `-O2` in the Debug trees, its suite still run on what is `-O0`; the hash taken of its code alone, without the debug information; and a thing cooked again only when the code that cooks its kind has changed.
   A version bumped by hand was given up, as it is forgotten: whatever takes its place must never leave a stale file. And why it kept only a third of the cores busy.
5. **The gate goes on past a stage that fails,** where the later ones do not need it, and ends with all that failed. It stops at the first today, so each fault costs a run.
6. **What is run again** after that is what failed and what the mend reaches: a stage that passed on inputs that have not changed since is kept, as a whole gate is now. Only a run in which every stage has passed on the same tree counts as a pass.

**Done when** a gate compiles each source once in Debug, and cooks what a change reaches and no more; the views are the same to the bit; two faults put in on purpose, in a suite and in a view, are both told by one run, and the run after the mends does those alone; and the minutes before and after are here.

**Feature doc:** [build and gates](../../../build-and-gates.md).
