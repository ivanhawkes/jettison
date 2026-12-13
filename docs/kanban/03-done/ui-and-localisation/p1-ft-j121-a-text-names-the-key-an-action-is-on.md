---
title: 'A text names the key an action is on'
description: 'The bound input''s name, live, in any document'
date: '2026-12-13'
author: Ivan Hawkes
params:
    completionDate: '2026-12-13'
    due: null
    dependencies: null
    references:
        - p1-ft-j120-a-game-sets-the-shells-keys
---

A text that told the player which key to press held the key's default as static words, wrong once it was remapped. The
user's requests, 2026-12-13: the UI references keys and switches and shows their remapped names, and tests use the
default mappings, so a remap does not fail a reference frame.

<!--more-->

**Built.** [The `<key>` element](../../../ui.md#naming-an-input) and `UiSystem::KeyName`; the names of every key, button and
axis in the engine's four languages, the mouse's among them, in Manifest's place; [the device in
hand](../../../ui.md#the-device-in-hand); and `InputSystem::InputsOf`, which a controls screen lists its cells by. The saves
screen's two texts use it, and the reference view `saves-de` shows two keys.

**Decided.**

- The element reads its name again as it is updated, when one number has changed, rather than being told: one hidden or
  made later is right with no list of them to keep.
- The device changes only by inputs some context binds, since those are all the shell reads.
- A console command's help names the action (`cycle_debug_view`), not its key: it is the developer's, in English, and
  written once as the command is made.

**[Tests use the defaults](../../../build-and-gates.md#tests-use-the-defaults).** Every run of the shell in the scripts and suites
had a directory of its own already. Runs on X11 still read the machine's gamepad, and no longer do.

**Met.** The `input` and `ui` suites cover a remap, a reset, each language, a change of device, an axis's way, a vector's
component, no input, a wrong name and an element left alone while nothing changes; the `app` suite holds every key the
engine's texts name to the shell's own actions. Each of twelve faults put in fails a case. With `XDG_CONFIG_HOME` at a directory
that remaps both keys, the suites, the smoke test and `saves-de` are as before, and nothing opens it.

**What remains.** Nothing tests that a connected gamepad is ignored: it needs one plugged in under X11.
