---
title: 'Scripting'
description: 'Phase 11b'
date: '2026-11-13'
author: Ivan Hawkes
params:
    completionDate: '2026-11-13'
    due: null
    dependencies: null
    references:
        - p2-ep-ph11-scripting-and-shipping
---

Phase 11b, scripting.

<!--more-->

## Work

Done 2026-11-13. Catalogue entry 29. WAMR 2.4.5 decided over wasmtime
([decided](../../../decisions.md)): its fast interpreter, with instruction metering, the thread
manager, bulk memory and reference types, software bounds checks, and no libc or WASI. Scripts as
definitions (`defs/scripts`, `script/ScriptDefinition.h`), their modules read through the VFS from
whichever mount has them; fuel a call by instruction count, and a watchdog's time limit that stops a
script past it; a trap logged and survived. The host API generated from reflection
(`script/Bindings.h`): the types `Reflect::Attribute::Script` marks laid out as wasm32's C ABI lays
them out, an event copied into a handler's memory and a command read out of it with every pointer,
bool and enumerator checked, and from the same layouts a C header and a Rust module, each asserting
its sizes and offsets, written by the console's `script_bindings`; imports (`log`, `input`,
`send:<Command>`) checked against a script's grants as it loads. Calls from events, as the shell
takes them, whose handlers send commands into the queue, and from AI considerations, an input a
script answers on a fresh instance each call (`ScriptHost::WithScripts`), which the traders weigh
their runs with. Scripts in C or Rust (`jettison_add_script`; lld's wasm-ld and rustc in the
devenv), the shell's in Rust. The smoke mod gains a Rust script and a patch of the trade decision
([scripts](../../../scripts.md)).

## Exit criterion

Met: the headless smoke test, packed, loads the smoke mod's script from the pack in its user's mods
once a scene ("Script 'smoke': scripts/smoke.wasm loaded, 1 handler(s), 1 input(s), granted log"),
and the script, called from the traders' trade events, says what it heard, twice a scene ("smoke:
heard trade 1: bought 9 crate(s) of copper at 61660 credits"), with no trap. In the app suite, the
same mod from a user's directory answers 25 inputs as the traders choose in the first step and hears
every trade they fill, and the shell's Rust bindings are checked as this build's. In the script
suite, under the sanitisers too, the limits (fuel the same on every run, a call past 50 ms stopped,
memory, stack, bounds), every refusal of a module or a definition, and events in and commands out
and inputs, against the same module in C and in Rust. A handler call takes 0.27 µs and an input call
9 to 10 µs in Release.
