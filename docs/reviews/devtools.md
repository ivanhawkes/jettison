# Review: devtools

Reviewed at `f6642c96`, 2026-12-20, by Astra 6.3 at medium effort.

The console view now leaves text handling to the CPU console and takes its font directly from the renderer.
The most useful change is to separate the shortcut that opens the console from the text it accepts.

## Findings

### 5. [bug] [medium] The console strips grave accents from pasted commands even after rebinding

**Fixed 2026-12-20.**

- **Where:** `source/engine/ui/imgui/src/Views.cpp:99-101,178-180,213` (`OnInput` and `DrawDevTools`),
  `source/engine/app/src/Application.cpp:1998-2002` (console toggle).
- **Now:** The view rejects every grave accent for the lifetime of the input. Paste a quoted argument
  containing one and the command runs with different text. The checkbox still advertises that key
  even when the player has moved the shortcut. Manifest explicitly tests moving it to T in both contexts.
- **Better:** Let the shell consume the opening key's text event when it handles the shortcut. Remove
  the permanent character filter and use a plain Console label. Test opening with the default binding,
  then pasting a quoted argument containing a grave accent and checking what the command receives.
- **Checked:** In `build/clang-debug/_deps/imgui-src/imgui_widgets.cpp:4612-4628,5340-5349`, paste
  calls the same filter and skips rejected characters. See `../manifest/source/apps/client/tests/`
  `BindingsTests.cpp:259-287`. The test in `source/engine/ui/imgui/tests/ViewTests.cpp:50-62` injects
  text after focus has settled, without a toggle event. Traced by inspection.
- **Effort:** medium, across the shell's input handling, the view and their tests.

### 6. [yagni] [medium] The public theme API exposes internal tables and a misleading global setting

**Fixed 2026-12-20.**

- **Where:** `source/engine/ui/imgui/include/jettison/devtools/Theme.h:90-130` and
  `source/engine/ui/imgui/src/Theme.cpp:204-208,253-256,302-305,439-461` (`GetApplied`, `AppliedTheme`).
- **Now:** `AppliedTheme` promises the last settings for the current context. It returns the last
  settings applied anywhere, even on a fresh stock context. Only tests read it. The controls read
  their settings argument. The header also exposes the raw table, line classification and colour
  conversion, although only the views and tests need them.
- **Better:** Drop `AppliedTheme` and assert the actual window colour and font size after a change.
  Move the colour roles, tables and helpers to a private header shared with the tests. Expose the
  settings, registration, palette names and variants, and `ApplyThemeIfChanged`. Use that entry point
  in the tests too, keeping unconditional application private.
- **Checked:** `rg 'AppliedTheme|PaletteTokens|PaletteColour|LineToken|ColourOf|ApplyTheme\('` over
  `source` and `../manifest/source` found no calls outside this module. No open card names those
  helpers. At `source/engine/ui/imgui/tests/ThemeTests.cpp:247-260` the fresh context would report
  Macchiato at 1.25 before its first application.
- **Effort:** small, in the module's headers, sources and tests. This narrows the SDK surface.

### 7. [tests] [medium] A stylesheet can swap warning and danger colours and still pass

**Fixed 2026-12-20.**

- **Where:** `source/engine/ui/imgui/tests/ThemeTests.cpp:444-512` (stylesheet test) and
  `assets/ui/base.rcss:47-48,99-100,119-120,139-140` (the four pairs of rules).
- **Now:** The test checks palette membership and the number of hex values. Swapping Latte's
  warning and danger colours preserves both. A duplicated selector replacing another also passes,
  leaving the missing rule to inherit Mocha's colour.
- **Better:** Check the computed colours on a small RmlUi document in the UI suite. Activate each
  theme and compare the same elements and properties against expected hex values for the panel
  and table borders (including alpha), warnings and errors. Keep the palette membership scan.
- **Checked:** Traced the swap at lines 99-100. Both values still match the same two entries at
  `source/engine/ui/imgui/src/Theme.cpp:34-35`. The ground sample checks two button colours at
  `source/samples/ground/tests/GroundTests.cpp:430-445`. No stylesheet was changed.
- **Effort:** medium, in the UI tests using a small document and the shipped base stylesheet.

### 8. [dry] [medium] The font fixture repeats the core file reader and misses read failures

**Fixed 2026-12-20.**

- **Where:** `source/engine/ui/imgui/tests/ThemeTests.cpp:50-57,347,404-405` (`ReadFace`) and
  `source/engine/core/src/File.cpp:162-175,195-201` (`ReadWhole` and `ReadFile`).
- **Now:** The fixture sizes the file separately and ignores both open and read failures. A short
  read leaves a full-sized vector with a zero-filled tail. The size assertion passes and the failure
  surfaces in font loading, losing the path and the reason.
- **Better:** Replace the body with a call to `Core::ReadFile` on the asset font path. Keep the
  vectors declared before the ImGui context so the atlas can borrow their bytes.
- **Checked:** Core checks the open and the byte count and names the path on failure. The same
  suite already uses its text reader at line 455. No read fault was injected.
- **Effort:** small, tests only.

## Looked at and sound

- The clang-debug build and `ctest -j 24 -R '^devtools$'` passed through `scripts/heavy.sh`.
  All 12 cases and 1,585 assertions passed.
- Confirmed the CPU console builds outside the presentation block. The view uses `Tab` and `Recall`,
  follows multiline output at capacity and takes the renderer's mono face by pointer.
- The shell applies the theme before ImGui starts the frame. The style probe catches a fresh context
  even with unchanged settings. The suite checks all 264 palette channels through ImGui packing.
