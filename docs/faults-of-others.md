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
| RmlUi 6.3, `rmlui-round-corners` (seen 2027-01-02, not reported) | A corner's radius was held to the box inside the border, not to the border's own, so a round button with a border had four flat sides, and its inside another shape than the ring's; too few points round a large curve | `ui`: "a round button's border is a ring…" |
| RmlUi 6.3, `rmlui-shadows-apart` (seen 2027-01-02, not reported) | A shadow, its box and its border were one picture, blended with what is behind at the box's edge, so what the box held met its border with a line between | `ui`: "a button that glows is drawn over its shadow…" |
| KTX-Software 4.4.2, `ktx-uastc-rdo-hash` | Four bytes nothing wrote were hashed, so an image was encoded to other bytes from one run to the next ([reported](https://github.com/BinomialLLC/basis_universal/issues/494)). **Mended upstream** in Basis Universal 1.50 and KTX-Software 5.0's candidates: with a newer pin the patch goes | `cook`: "encoded to the same bytes whatever was on the stack" |
| KTX-Software 4.4.2, `ktx-writer-leak` | A file that names its writer leaked the entry. **Mended upstream** after 4.4.2: with a newer pin the patch must go, as it would free twice | `cook` in `clang-asan`: "each texture setting…", a leak |
| KTX-Software 4.4.2, `ktx-short-header-leak` | A file shorter than a header leaked its stream | `cook` in `clang-asan`: "a model's KTX 2 image cut short of its header…", a leak |
| stb_vorbis 1.22, in miniaudio 0.11.26 (seen 2026-12-31) | A 5.1 file was noise ten times as loud as its sound. A file made to do harm freed what was never allocated, read through null lists, leaked its tables, and was sought past the end of a buffer. **Mended upstream** in 1.23 to 1.25, but for what is below: so no patch, but [a newer file](#stb_vorbis) in its place | `audio`: "a 5.1 file is its sound…"; `fuzz_vorbis` in `clang-fuzz`, by `regressions/vorbis` |
| stb_vorbis 1.25 and its `dev` branch of 2026-12-08, `stb-vorbis-bad-files` (seen 2026-12-31, not reported) | A good file with a comment longer than a page, as a cover's picture is, was refused: the page it fills has no position, and that was taken for one too large. New in 1.25 | `audio`: "a file with a page on which no packet ends…" |
| | A last page with a position past 2^63 made the count of samples read wrong, less than none or more than was asked for. New in 1.23 | `fuzz_vorbis`: `position-past-2-63` |
| | Sought in a file that begins with a long block among short ones, it asserted, or in a release build went past the end of a frame. An ordinary file cut there does it. Three assertions beside it, of the file's pages, are checks too, by reading | `fuzz_vorbis`: `seek-first-long-block`, an assertion |
| miniaudio 0.11.26, `miniaudio-vorbis` | It gave stb_vorbis a streamed file a piece at a time, so that its length read as 0, and asked it only after the MP3 decoder, which looks through any file for a frame. The patch also compiles it in, with no comments read (stb_vorbis's own switch): a file of 97 bytes that says its comment is 2 GB long took that much, and six seconds | `audio`: "Ogg: …"; `fuzz_vorbis`: `comment-length`, 2 GB |
| KTX-Software 4.4.2, `ktx-etc1s-data` | Tables that do not decode were used all the same | `render`: "a file claiming more than it holds…", an assertion |
| | A run longer than 32 bits asserted | the same test, an assertion |

Three patches mend no fault, and go when upstream has the like:

| Library and patch | What it adds | What fails without it |
| --- | --- | --- |
| RmlUi 6.3, `rmlui-glides` | What `data-style` sets and a `progress`'s value go by the element's `transition`, and its end by parts of a pixel | `ui`: "a fill ends partway…", "a value glides…", "what data-style sets glides…" |
| WAMR 2.4.5, `fuel-left` | The fuel a call left can be read, and an import can take some | `script` does not build |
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

#### stb_vorbis

Its file is fetched by a commit of its `dev` branch and put over the one miniaudio carries, the patches then applied
(`source/external/CMakeLists.txt`). When 1.26 is out, or miniaudio moves:

- take the release for the commit, or drop the download if what miniaudio carries is as new;
- try `stb-vorbis-bad-files` a hunk at a time, by the `audio` suite and `fuzz_vorbis`. The hunk with
  `FUZZING_BUILD_MODE_UNSAFE_FOR_PRODUCTION` stays: it mends nothing, and without it the target reaches no seeking;
- fuzz it for some minutes (`scripts/fuzz.sh vorbis 300 -fork=6`), since a new version has brought new faults before.

Known and left: a file that begins with a long block among short ones gives none of its first samples at the first
reading, so miniaudio takes it for ended. libvorbis writes no such file; one cut out of another may be.

Their rules (`CONTRIBUTING.md`) take no code and no report that an AI has written, reviewed or analysed, and want faults that
matter to security in public issues, not by email.

## Drivers and tools, gone round

None of these can be patched here, so the code goes round them. NVIDIA's driver was 620.85.02 on 2026-12-30. Those marked
**open** have no test that fails without the way round, so nothing would say that one was lost, or that its fault has gone.

| Where, and the version | The fault | The way round | What would show it again |
| --- | --- | --- | --- |
| NVIDIA 620.85.02, both cards | `probe_fill` never ended and the device was lost, with a posed mesh and shaped lamps that cast shadows (2026-12-29, J201). Why is not known | One loop with one call for a hit's lamps (`AddHitLights`) | The smoke test: [every kind of hit](build-and-gates.md#every-kind-of-hit) |
| NVIDIA 620.85.02, an RTX 5070 Ti and an RTX 5060 Ti. **Suspected** of the driver: the cause is not known | `probe_fill` loses the device, Xid 109, oftener beside another program that draws: half of a group comes back from its rays and never reaches the `barrier()` the other half waits at. How often varies widely between builds and sizes of window, and why is not known (2026-12-30, [J211](kanban/01-to-do/rendering/p2-is-j211-why-the-probes-lost-the-device.md)) | The rays in one program, with no `barrier()` and no shared memory, and what they come to in another. It **went away in two steps**, and is not mended: [the runs](#the-probes-in-two-steps) | `scripts/driver-probe.sh one-step` for a new driver, [by hand](#a-probe-that-may-hang-a-card); after a change to what a ray's hit runs, the [older way](#the-probes-in-two-steps) |
| NVIDIA, an RTX 5070 Ti | A fragment shader that indexed a constant array of 4,096 hung (2026-12-29, J133c) | The table is data in the program (`LightLobes.h`) | `scripts/driver-probe.sh`, [by hand](#a-probe-that-may-hang-a-card). It fails still by 620.85.02 (2026-12-30): one triangle reads outside its memory (Xid 13, MMU fault) and the driver stops it as hung (Xid 109), in half a minute. The card was sound straight after |
| NVIDIA 615.78.08, the card with the monitor | Frames drawn back to back through a long load kept the compositor out until the context was killed, Xid 109 (2026-12-06, J106) | An offscreen frame pauses while it loads (`kOffscreenLoadingPause`) | **Open**: it was 20 runs of 20 by hand, and a test of it would stop the user's screen |
| NVIDIA 620.85.02, `libnvidia-gpucomp` | The shader compiler gives SIGABRT a handler that does nothing, at the first program it compiles in a process, and keeps none of whose it was: an abort went unreported (2026-12-30, J210) | `Platform::ReportAndAbort` waits for no signal, and `Platform::KeepAbortSignal` takes it back | `platform`: "an end of the program's own is reported whoever has SIGABRT…" and "an abort is reported once SIGABRT is taken back…", which take it as the driver does |
| NVIDIA 615.71 | `vkCreateInstance` fails under AddressSanitizer | Sanitised runs are lavapipe's | **Open**: no sanitised run is given NVIDIA's driver |
| Lavapipe, Mesa 26.2.5 | Past a loop over a ray's candidates it fetches for lanes that are out of it, and crashed (J59c) | A hit's triangle is held to its geometry's (`HitVertices`) | The reference view `cutouts`, which crashes without it (2026-12-30) |
| Lavapipe, Mesa 26.2.5 | An instance with no structure, or a mask of 0, among others: a ray reads what was not written, and crashes (J192) | A mask no ray has (`kUnmet`) | **Open**: `render`'s still things and the views `ground` and `ground-wood` pass without it (2026-12-30). It stays, since what it guards against was seen |
| Lavapipe, Mesa 26.2 | A pipeline that keeps one target by its write mask or blend loses its writes to the other (J25) | The outlined parts' IDs are a rendering of their own | The reference view `canopy`: with the normals kept by a write mask of none, and `independentBlend` on as that needs, neither outline goes round its glass (2026-12-30) |
| Lavapipe, Mesa 26.2.5 | It crashes in `every-hit.yaml` ([J201](kanban/03-done/rendering/p3-ft-j201-a-ball-light-for-every-day.md)) | That scene is not drawn by it | By hand, [below](#a-scene-lavapipe-does-not-draw): it crashed still on 2026-12-30 |
| Two lavapipes in one process, Mesa 26.2.5 on LLVM 21.1.8 and 26.3.3 on LLVM 23.1.7 | One LLVM calls into the other's library: a program takes for ever to compile, crashes, or comes out wrong, and a wrong one stays in `~/.cache/mesa_shader_cache` for every later run (2027-01-02, once the system's Mesa had another LLVM than the shell's). By it all but one of the `render` suites crashed or hung, `Views of cost` drew nothing, and the UI's edges at several samples looked like a fault of lavapipe's | The shell names its lavapipe (`JETTISON_LAVAPIPE_ICD`) and has it in no search path, and the tests load that one alone (`DeviceFixture.cpp`, `check_hall.py`) | `render`: a test's device fails where two LLVMs are loaded (`CheckOneCompiler`). Where lavapipe alone draws something wrong, try it by an empty `MESA_SHADER_CACHE_DIR` first |
| Lavapipe, Mesa 26.2.5. **Seen once,** the cause not known | A headless Oddkind client at 480 x 270 hung near its fifth frame: two hours on, its main thread waited and 9 of 24 of the driver's threads still ran, by their look in a shader (2027-01-01, load near 75, once in some fifty runs). The watchdog did not end it, and no core was kept | None | **Open**: should it come again, keep a core before it is stopped, and see why the watchdog did not end it |
| Validation layers 1.4.363, on NVIDIA 620.85.02 and lavapipe, Mesa 26.2.5 | With GPU-assisted validation the sound lab and the two rooms lose the device, by a graphics program's bad read (Xid 13), and on lavapipe the lab crashes (2026-12-30, J211). Only programs the layer has rewritten make it, by two drivers; that does not prove our own reads sound | None. It runs on `every-hit`, and found nothing in the probes' two programs as they filled; their keeping and the one program of `--one-step-probes` it has not checked. The two rooms and the lab are lost in their first frames of drawing, by a read of 0 or of 2^40, and on lavapipe the lab by one through a null base | **Open** |
| `glslc` 2026.1 | A constant made of specialisation constants is put after what is made of it, which is no valid module, and `glslc` says nothing | `DrawsFringe` is a function | The build: every module is held to `spirv-val`, which refuses `mesh.frag` with a constant in its place (2026-12-30) |

### A probe that may hang a card

```bash
cmake --build --preset clang-debug --target jettison_render_tests
scripts/driver-probe.sh
cmake --build --preset clang-release --target sound-lab
scripts/driver-probe.sh one-step
scripts/driver-probe.sh two-steps
```

The first draws one triangle on the RTX 5070 Ti with a table of 4,096 in its fragment shader, and is stopped after a minute. A card that
hangs takes what else runs on it along, so it is run by hand alone, when its user says so. It refuses a card with a monitor, and
a driver it has tried (`build/driver-probe` keeps the last, and what came of it), but for `two-steps`, which is not meant to hang.
`one-step` fills the sound lab's probes by one program, up to six times, and `two-steps` by two. Both are of dfc9d928 with each loop held to 4,096 turns, kept as compiled (`source/test/driver-probe`), as the one step then hung in every run it was given, with
no other program beside it. On 620.85.02 the one hung in its first run, 21 s after its start (2026-12-30), and the other ended six times of six. When a new driver ends `one-step`, try the hand's way below before the two steps are taken out. They tell
of the driver alone, and nothing of a later change to what a ray's hit runs. If the lab's scene or the frame's block has changed so that they no longer hang on 620.85.02, or it is no longer at hand to tell, they are tried at 535ce4f4.

### The probes in two steps

On driver 620.85.02 (2026-12-30). The two ways of each plan were run by one binary, and in turn but where a note says otherwise. Every run that ended had traced the probes:

| | One step hung | Two steps hung |
| --- | --- | --- |
| The engine's own code on dfc9d928, at 2500 x 1338 beside another program that draws | 7 of 10 | 0 of 10 |
| The same as it ships, at 535ce4f4, the far hills in it (1) | 4 of 10 | 0 of 10 |
| With none but the desktop's programs on the card, the one step with each loop held to 4,096 turns, a limit none met (2) | 10 of 10 | 0 of 6 |
| The same, while another's program held the card open, and may have drawn | 10 of 10 | 0 of 10 |
| The engine's own build of 535ce4f4, alone, by dfc9d928's programs with each loop held as above and no other change (5) | 5 of 5 | 0 of 6 |
| Beside another program that draws, twice, at 320 x 180 | 7 of 8, 7 of 8 | 0 of 8, 0 of 8 |
| The engine's own code on dfc9d928 again, at 320 x 180 (3) | 4 of 20 | 0 of 20 |
| The engine's own code on dfc9d928, on an RTX 5060 Ti with the monitor, at 2500 x 1338 (4) | it did | 0 of 10 |

All but the last are of an RTX 5070 Ti. The first settles it by itself (Fisher's exact test, two-sided p = 0.003). The third, the fourth and the sixth ran the hunt's own build, with its scratch code.

1. This does not settle it by itself (p = 0.087). Its four hangs all fell in the last five of its ten rounds.
2. Five of its hangs came in a plan that had no two steps in it.
3. Nor does this (p = 0.11), as the one step hung too seldom.
4. The one step hung twice in three runs and was then left out, as was set beforehand, so no rate is given for it. What the two steps cost there is in the [decisions](decisions.md#rendering).
5. Its two ways were not run in turn: the one step in a plan of its own and once by the script, the two by the script alone, on a machine whose load had risen to 40, which [may hide a hang](kanban/01-to-do/rendering/p2-is-j211-why-the-probes-lost-the-device.md#what-remains).

The program as it was hangs seldom alone: it has not in some 39,000 frames of keeping the probes up, and no more were tried. A cut-down program,
every loop held to 2 turns, hung in two steps as well, for a reason not known. So any change to what a ray's hit runs may bring this back.

**By hand**, as the first row was run, and on a machine that does nothing else. It is meant to hang the card, so its user says when, and it is never the card with the monitor. The two start together, for 25 s, with `render_test` begun anew each time it ends. Ten rounds, one with
`--one-step-probes` and one without in each, after a round that is not counted:

```bash
gamescope --backend headless --expose-wayland --prefer-vk-device 10de:2c05 -W 2560 -H 1440 -w 2560 -h 1440 -r 0 -- \
	build/clang-release/source/samples/sound-lab/sound-lab --no-sound --gpu 5070 --window 2500x1338 --one-step-probes --run "@25s quit"
build/clang-release/source/test/render_test --offscreen --no-sound --gpu 5070 --window 2560x1440 --benchmark 1200 \
	--scene build/clang-release/source/test/content/scene/two-rooms.yaml --frame-step 1/600 --run "sequence two-rooms 14"
```

The lab must present, by `gamescope` here: a try with `--offscreen` in its place, by the module that hung on dfc9d928, ended 20 runs of 20. And a clean control says nothing: **if the one step does not hang, the two steps have not been tried**.

### A scene lavapipe does not draw

By another Mesa, to learn whether the scene can be drawn again; it is a crash of `render_test` until then:

```bash
build/clang-debug/source/test/render_test --offscreen --gpu llvmpipe --no-sound --user-dir "$(mktemp -d)" \
	--ray-shadows --ray-reflections --ambient-occlusion --ray-occlusion --frame-step 1/60 --after-frames 20 \
	--screenshot build/every-hit.png --scene build/clang-debug/source/test/content/scene/every-hit.yaml
```

What the sanitisers say of libraries that is no fault of ours is in `cmake/tsan-suppressions.txt`, and the loader's two
messages that are not are in `scripts/lib/headless.sh`.
