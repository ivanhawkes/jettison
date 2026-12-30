# The faults of others

What the engine has met that was wrong in a library, a driver or a tool, what is done about each, and the
test that fails without it. A fault is added here with the version it was met in. The patches are
`source/external/patches`, and `source/external/CMakeLists.txt` says at length why each is there. How a
driver that changed is noticed is in [the gate](build-and-gates.md#a-gate-runs-what-the-change-reaches).

## Libraries, patched

Each was seen to fail its test with the patch taken off, on 2026-12-30.

| Library and patch | The fault | What fails without it |
| --- | --- | --- |
| RmlUi 6.3, `rmlui-null-glyphs` | A face that names no family was read through a null pointer | `ui`: "a font whose header or tables do not fit it…", a crash |
| | So was a glyph FreeType gives a size and no picture | `ui`: "a glyph too large for FreeType to draw…", a crash |
| RmlUi 6.3, `rmlui-render-managers` | A box shadow and a decorator made for one screen were given to another | `ui`: "one document on two screens…", for each of the two |
| RmlUi 6.3, `rmlui-closed-views` | A closed document's data views ran once more | `ui`: "a closed document's views are not run again" |
| KTX-Software 4.4.2, `ktx-uastc-rdo-hash` | Four bytes nothing wrote were hashed, so an image was encoded to other bytes from one run to the next ([reported](https://github.com/BinomialLLC/basis_universal/issues/494)) | `cook`: "encoded to the same bytes whatever was on the stack" |
| KTX-Software 4.4.2, `ktx-writer-leak` | A file that names its writer leaked the entry. **Mended upstream** after 4.4.2: with a newer pin the patch must go, as it would free twice | `cook` in `clang-asan`: "each texture setting…", a leak |
| KTX-Software 4.4.2, `ktx-short-header-leak` | A file shorter than a header leaked its stream | `cook` in `clang-asan`: "a model's KTX 2 image cut short of its header…", a leak |
| KTX-Software 4.4.2, `ktx-etc1s-data` | Tables that do not decode were used all the same | `render`: "a file claiming more than it holds…", an assertion |
| | A run longer than 32 bits asserted | the same test, an assertion |

Two patches mend no fault, and go when upstream has the like:

| Library and patch | What it adds | What fails without it |
| --- | --- | --- |
| WAMR 2.4.5, `fuel-left` | The fuel a call left can be read | `script` does not build |
| miniaudio 0.11.26, `miniaudio-gains` | A gain for each of two channels as fast as one for both: 0.14 µs for 10 ms, not 0.54 | `audio` in Release: "Gains benchmark", skipped unless asked for |

### When a pin moves

Each patch of that library is tried without, and goes if its test then passes:

```bash
source=build/clang-debug/_deps/rmlui-src patch=$PWD/source/external/patches/rmlui-null-glyphs.patch
git -C $source apply -R $patch        # --include='<path>' for one of a patch's files
cmake --build --preset clang-debug --target jettison_ui_tests
ctest --test-dir build/clang-debug -R '^ui$' --output-on-failure   # it is to fail
git -C $source apply $patch
```

A leak is only seen in the sanitised tree: `ci.sh --asan`, or the suite of `clang-asan` alone.

## Drivers and tools, gone round

None of these can be patched here, so the code goes round them. NVIDIA's driver was 620.85.02 on 2026-12-30. Those marked
**open** have no test that fails without the way round, so nothing would say that one was lost, or that its fault has gone.

| Where, and the version | The fault | The way round | What would show it again |
| --- | --- | --- | --- |
| NVIDIA 620.85.02, both cards | `probe_fill` never ended and the device was lost, with a posed mesh and shaped lamps that cast shadows (2026-12-29, J201). Why is not known | One loop with one call for a hit's lamps (`AddHitLights`) | The smoke test: [every kind of hit](build-and-gates.md#every-kind-of-hit) |
| NVIDIA, an RTX 5070 Ti | A fragment shader that indexed a constant array of 4,096 hung (2026-12-29, J133c) | The table is data in the program (`LightLobes.h`) | `scripts/driver-probe.sh`, [by hand](#a-probe-that-may-hang-a-card). It fails still by 620.85.02 (2026-12-30): one triangle reads outside its memory (Xid 13, MMU fault) and the driver stops it as hung (Xid 109), in half a minute. The card was sound straight after |
| NVIDIA 615.78.08, the card with the monitor | Frames drawn back to back through a long load kept the compositor out until the context was killed, Xid 109 (2026-12-06, J106) | An offscreen frame pauses while it loads (`kOffscreenLoadingPause`) | **Open**: it was 20 runs of 20 by hand, and a test of it would stop the user's screen |
| NVIDIA 620.85.02, `libnvidia-gpucomp` | The shader compiler gives SIGABRT a handler that does nothing, at the first program it compiles in a process, and keeps none of whose it was: an abort went unreported (2026-12-30, J210) | `Platform::ReportAndAbort` waits for no signal, and `Platform::KeepAbortSignal` takes it back | `platform`: "an end of the program's own is reported whoever has SIGABRT…" and "an abort is reported once SIGABRT is taken back…", which take it as the driver does |
| NVIDIA 615.71 | `vkCreateInstance` fails under AddressSanitizer | Sanitised runs are lavapipe's | **Open**: no sanitised run is given NVIDIA's driver |
| Lavapipe, Mesa 26.2.5 | Past a loop over a ray's candidates it fetches for lanes that are out of it, and crashed (J59c) | A hit's triangle is held to its geometry's (`HitVertices`) | The reference view `cutouts`, which crashes without it (2026-12-30) |
| Lavapipe, Mesa 26.2.5 | An instance with no structure, or a mask of 0, among others: a ray reads what was not written, and crashes (J192) | A mask no ray has (`kUnmet`) | **Open**: `render`'s still things and the views `ground` and `ground-wood` pass without it (2026-12-30). It stays, since what it guards against was seen |
| Lavapipe, Mesa 26.2 | A pipeline that keeps one target by its write mask or blend loses its writes to the other (J25) | The outlined parts' IDs are a rendering of their own | The reference view `canopy`: with the normals kept by a write mask of none, and `independentBlend` on as that needs, neither outline goes round its glass (2026-12-30) |
| Lavapipe, Mesa 26.2.5 | It crashes in `every-hit.yaml` ([J201](kanban/03-done/rendering/p3-ft-j201-a-ball-light-for-every-day.md)) | That scene is not drawn by it | By hand, [below](#a-scene-lavapipe-does-not-draw): it crashed still on 2026-12-30 |
| `glslc` 2026.1 | A constant made of specialisation constants is put after what is made of it, which is no valid module, and `glslc` says nothing | `DrawsFringe` is a function | The build: every module is held to `spirv-val`, which refuses `mesh.frag` with a constant in its place (2026-12-30) |

### A probe that may hang a card

```bash
cmake --build --preset clang-debug --target jettison_render_tests
scripts/driver-probe.sh
```

It draws one triangle on the RTX 5070 Ti with a table of 4,096 in its fragment shader, and is stopped after a minute. A card that
hangs takes what else runs on it along, so it is run by hand alone, when its user says so. It refuses a card with a monitor, and
a driver it has tried (`build/driver-probe` keeps the last, and what came of it). The render suite draws the same on lavapipe.

### A scene lavapipe does not draw

By another Mesa, to learn whether the scene can be drawn again; it is a crash of `render_test` until then:

```bash
build/clang-headless/source/test/render_test --offscreen --gpu llvmpipe --no-sound --user-dir "$(mktemp -d)" \
	--ray-shadows --ray-reflections --ambient-occlusion --ray-occlusion --frame-step 1/60 --after-frames 20 \
	--screenshot build/every-hit.png --scene build/clang-headless/source/test/content/scene/every-hit.yaml
```

What the sanitisers say of libraries that is no fault of ours is in `cmake/tsan-suppressions.txt`, and the loader's two
messages that are not are in `scripts/lib/headless.sh`.
