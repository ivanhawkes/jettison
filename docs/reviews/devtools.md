# Review: devtools

Reviewed at `c5ac8795`, 2026-12-31, by Astra 6.3 at medium effort.

All four earlier fixes are in place. The priority is to preserve the complete command when recalling
history, since Enter can run a shorter command than the one originally sent.

## Findings

### 9. [bug] [medium] Recalling a long command silently cuts it to 511 bytes

- **Where:** `source/engine/ui/imgui/include/jettison/devtools/Views.h:16` (`ConsoleViewState::input`)
  and `source/engine/ui/imgui/src/Views.cpp:98-102,117-125,208-213` (`Replace`, `OnInput`, `DrawConsole`).
- **Now:** The shell accepts socket lines up to 4096 bytes and shares their history with the window.
  Up deletes the draft and inserts only the prefix that fits. Enter runs that prefix, potentially
  changing the last argument or dropping later ones. Pasting into the same field has the same limit.
- **Better:** Store a `std::string` and use ImGui's string overload. Add `misc/cpp/imgui_stdlib.cpp`
  to the existing imgui target in `source/external/CMakeLists.txt:312-319`. It handles resizing and
  forwards completion and history callbacks. Test a long line through `Ask`, Up and Enter and check
  the handler receives the original arguments twice.
- **Checked:** In `build/reviews/modules/devtools/probe.cpp`, a headless `say` handler received 600
  bytes from `Ask` and 507 on replay. Traced `source/engine/app/src/ConsoleSocket.cpp:35,149-154`,
  `source/engine/app/src/Application.cpp:2574-2580` and `source/engine/console/src/Console.cpp:376-390`.
  The pinned `build/clang-debug/_deps/imgui-src/imgui_widgets.cpp:4459-4466` truncates at a UTF-8
  boundary. Its `misc/cpp/imgui_stdlib.cpp:39-69` supplies the resizable overload.
- **Effort:** small, in the ImGui target, view state, input field and view tests.

### 10. [bug] [medium] Holding a movement key while opening the console discards unrelated typing

- **Where:** `source/engine/ui/imgui/src/Views.cpp:89-95,189-200` (`KeyboardKeyDown`, `DrawConsole`)
  and `source/engine/app/src/Application.cpp:3060-3064` (console toggle).
- **Now:** Focusing the field starts a wait for every keyboard key to be up together. Until then the
  view clears the entire character queue each frame. Release the shortcut while still holding W
  and the console keeps discarding text. Overlapping keystrokes can prolong the wait.
- **Better:** Track the actual opening key in the shell, where the binding and key events are known.
  Suppress its text and repeats until its release. Leave other text alone and skip suppression when
  opening by checkbox. Remove the keyboard scan and queue clear from the view.
- **Checked:** In the same headless probe I held W, opened with grave accent, released grave accent
  and waited two frames. Typing `help` left the field empty. After releasing W, `vars` appeared.
  `source/engine/ui/imgui/tests/ViewTests.cpp:50-69` releases the only key before typing.
  `source/engine/app/src/GlfwInput.cpp:367-377,402-412` currently forwards text to ImGui immediately.
- **Effort:** medium, across shell event handling, the view and their tests.

### 11. [dry] [medium] Palette selection and console registration maintain separate lists

- **Where:** `source/engine/ui/imgui/src/Theme.cpp:121-150,235-244` (`kPalettes`, `kVariants`, `Tokens`
  and `RegisterThemeTypes`) and `source/engine/app/src/Application.cpp:294-300,4674-4679`
  (`PaletteNamed` and `SetPalette`).
- **Now:** The name table, menu order, colour table switch, reflected values and shell refusal each
  enumerate the same four choices. Omitting a registration leaves a palette selectable by mouse
  and settings but unavailable by console. The palette tests iterate the menu and never set each
  name through reflection.
- **Better:** Keep one constexpr table in menu order with the enum, name and colour table per entry.
  Derive the variants and shell choices from it. Expand the entries by compile-time index for
  Reflect's `Value` calls. Round-trip each name through `dev.palette` and check the selected enum.
- **Checked:** Searched both source trees for `macchiato` and `Palette::Macchiato`. The lists agree
  today. The ground sample's buttons in `source/samples/ground/assets/ui/settings.rml:26` are authored
  content. Keep the independent expected colours in `source/engine/ui/tests/UiTests.cpp:627-640`.
- **Effort:** small, in theme registration and lookup, the shell message and theme tests.

## Looked at and sound

- The clang-debug build at `-j 5` and devtools suite at `-j 4` passed through `scripts/heavy.sh`.
  All 12 cases and 1,594 assertions passed.
- Grave accents survive after the opening key is released. The palette helpers are private and
  the font fixture uses `Core::ReadFile`. The UI suite checks computed warning and danger colours
  separately for each theme at `source/engine/ui/tests/UiTests.cpp:644-670`.
- The shell applies the style before the frame. A fresh context gets the style even with unchanged
  settings. The console follows multiline output at capacity and borrows the renderer's mono face.
