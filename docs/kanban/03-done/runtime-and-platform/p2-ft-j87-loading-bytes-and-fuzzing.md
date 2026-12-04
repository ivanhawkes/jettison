---
title: 'Loading bytes and fuzzing'
description: 'Every loader checks the bytes it reads'
date: '2026-11-28'
author: Ivan Hawkes
params:
    completionDate: '2026-11-28'
    due: null
    dependencies: null
    references: null
---

Loading bytes and fuzzing, placed by the user after J37's review: every loader of file and network
bytes checks each count, length, offset, index and type it reads against the bytes it holds before
following it, and allocates nothing a file merely claims (the rule in [the coding
standards](../../../coding-standards.md), each loader's checks in [files and
mods](../../../files-and-mods.md)); `GltfFile` validates a model whole (types against use, every
reference, hierarchy, compressed views bounded by their bytes, the vertices and indices a file hands
its readers); Wasm modules, sounds, fonts and UI documents held to a size and their structure
checked before WAMR, miniaudio, FreeType or RmlUi reads them. Fourteen libFuzzer targets
(`source/test/fuzz`, the `clang-fuzz` preset), their corpora replayed by the gate, `scripts/fuzz.sh`
to fuzz one; the sanitised tree instruments C too, and `llvm-symbolizer` comes with the devenv.
Third-party fixes as fetch patches, re-applied when edited: KTX-Software (a nondeterministic UASTC
encoding, BinomialLLC/basis_universal#494; a stream leaked on a short header,
KhronosGroup/KTX-Software#1330; its methods' types; ETC1S tables), Jolt (a save's state trusted,
jrouwe/JoltPhysics#2264), RmlUi, ENet, MikkTSpace and WAMR. Saves refuse bodies, velocities and
components Jolt or EnTT would assert on. ([fuzzing](../../../build-and-gates.md#fuzzing))

<!--more-->
