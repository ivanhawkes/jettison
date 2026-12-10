# Review: devtools

Reviewed at `b2f768b5`, 2026-12-09, by Fable at high effort.

The module is sound: the console's parsing, variables and locking do what the header says, the theme is
measured rather than assumed, and the suite passes. What holds it back is where its seam is cut. The console
is 600 lines of text handling that name nothing of ImGui, yet it ships inside the ImGui module, which exists
only in a build with presentation; the one thing most worth doing is to give it a module of its own, so that
a server and Manifest's terminal console can have it on the CPU engine.

## Findings

### 1. [structure] [high] The text console is shut inside the ImGui module, so the CPU engine has no console

**Fixed 2026-12-10.** The module `console`, namespace `Jettison::Console`; the palette's second step
not taken.

- **Where:** `source/engine/ui/imgui/CMakeLists.txt:4-22` (one target for `Console`, `Theme` and `Views`,
  linking `imgui` publicly) and `source/engine/CMakeLists.txt:44-50` (added only under
  `JETTISON_PRESENTATION`). In Manifest: `source/CMakeLists.txt:12-15`,
  `source/external/CMakeLists.txt:52-55`, `source/tools/console/CMakeLists.txt:5-7` and
  `source/tools/tui/ManifestTui.cpp:74-112`.
- **Now:** `Console.h` and `Console.cpp` need `core`, `reflect` and EnTT, all of them in the CPU engine, and
  nothing else. But their target links ImGui, and FreeType through it, and is not configured without the
  renderer. The console's other consumer never draws with ImGui: Manifest's `manifest_console`, its commands
  as text with a suite of 21 cases, and the TUI on it. So Manifest's `clang-notui` preset, the proof that the
  game builds on the CPU engine, builds neither and runs none of that suite ("A presentation-free SDK has no
  developer console, so no development console either"); a game's server, which "builds the CPU engine
  alone" (`docs/architecture.md:152`), cannot register a command; and a build that wants the console
  configures the renderer, the audio, RmlUi, GLFW and Vulkan to get it. R07 took ImGui's backends out of
  `Devtools` for the TUI's sake; this is the rest of that step. The same seam shows in the TUI, which types
  Mocha's hexes and the line-colour rule over again rather than take them from `Theme.h`, whose plain half
  was written "so no header of the dev tools has to name ImGui". The copies have parted: its `Surface0`
  (`ManifestTui.cpp:86`, 54, 58, 79) is Macchiato's `#363a4f`, not Mocha's `#313244`, and an Info log line is
  `Text` there and `Muted` here, a Debug one `Subtext0` there and `Faint` here (`Theme.cpp:282-291`).
- **Better:** Two modules. A console module of `Console.h`, `Console.cpp` and `ConsoleTests.cpp`, depending
  on `core` and `reflect`, added with the CPU modules; `devtools` keeps `Theme` and `Views` and depends on
  it. Manifest's `manifest_console` links the new target, its `if(TARGET Jettison::Devtools)` goes, and
  `clang-notui` runs the console suite. As a second step the palette's plain half (`Token`, `Palette`, `Rgb`,
  the four tables, `PaletteName`, `LineToken`; none names ImGui) moves with the console, and the TUI's
  `Mocha` namespace and `LineColour` become lookups in it. The developer's to decide: the module's name, and
  whether `DevTools::Console` keeps its namespace and header path. Keeping them touches no call site (42
  uses of `DevTools::` in the shell and the sample, 11 in Manifest); a namespace of the module's own follows
  the module rule and touches each.
- **Checked:** `rg -i imgui` over `Console.h`, `Console.cpp` and `ConsoleTests.cpp` finds one comment;
  `Console.cpp`'s includes are the standard library, EnTT and `reflect`. Read Manifest's three CMake files,
  its `docs/console.md:401-404` and `docs/build-and-gates.md:50`. Not built: a `clang-cpu` configure with the
  new module would settle it.
- **Effort:** medium: a CMake file and three moved files here, `docs/architecture.md`'s tree and graph,
  `docs/ui.md`; in Manifest two CMake files, the TUI's colours, and its console and build documents.

### 2. [bug] [medium] A full console stops following its newest line once a line of several rows arrives

**Fixed 2026-12-10.**

- **Where:** `source/engine/ui/imgui/src/Views.cpp:199-216`, `DrawConsole`;
  `include/jettison/devtools/Views.h:24`, `ConsoleViewState::linesSeen`.
- **Now:** The view scrolls to the bottom only when the reader is there and the count of lines has changed.
  A console at its capacity drops a line for each it adds, so its count never changes again, and the view
  stays at the bottom only for as long as the content's height does not change. The first line of several
  rows that replaces a line of one, as the benchmark's report is (`app/src/Application.cpp:1903-1915`) and
  as most of Manifest's command reports are (`ManifestConsole.cpp:194-293`), leaves the view a few rows above
  the bottom, and from then on the reader "has scrolled up" and nothing follows. A session that has logged
  2000 lines is an ordinary one.
- **Better:** ImGui's own rule for its console and its log (`imgui_demo.cpp:9354` and `:9687`), which keeps
  no count:

  ```cpp
  if (ImGui::GetScrollY() >= ImGui::GetScrollMaxY())
  	ImGui::SetScrollHereY(1.0f);
  ```

  A scrollbar or the wheel still takes the reader away, since both move the scroll before this is read
  (`imgui_widgets.cpp:1013-1015`). `linesSeen` goes. One case in `ViewTests.cpp`: a console of a few lines'
  capacity, filled, drawn, given a line of three rows, drawn again, and the child's scroll at its maximum.
- **Checked:** `build/reviews/modules/devtools/view_probe.cpp` (`follow`), against the built library: a
  console of 50 lines, full, sits at scroll 560 of 560, and still does after one more line of one row; after
  a line of three rows it is at 560 of 586, and ten more lines later still at 560 of 586.
- **Effort:** small: `Views.cpp`, `Views.h` and the test.

### 3. [simplify] [medium] Tab and the history keys are written twice, and the engine's copy loses typed text

**Fixed 2026-12-10.** `Console::Tab` and `Recall` had come with the DRY audit (dry-yagni.md D16); `Recall` now
takes a `HistoryWalk` and gives nothing where it cannot move, so typed text is kept. Manifest's TUI follows its pin.

- **Where:** `source/engine/ui/imgui/src/Views.cpp:110-138`, `OnInput`; Manifest's
  `source/tools/tui/ManifestTui.cpp:198-241`; `include/jettison/devtools/Views.h:19-20`.
- **Now:** `Console` gives `Complete`, `CompleteLine` and `History`, and leaves what Tab and the arrows do
  with them to each front end. The ImGui view and the TUI each wrote the same thirty lines: complete the
  line, or print the candidates joined by two spaces; walk an index counted back from the newest. They
  differ where it shows. The engine's replaces the input whether or not the index moved
  (`Views.cpp:131-136`), so Up with no history, and Down at the line being typed, wipe what was typed; the
  TUI's returns early (`ManifestTui.cpp:234`). In both, Up and then Down comes back to an empty line, though
  `Views.h` calls index -1 "the line being typed". None of it is tested as text: `ViewTests.cpp` presses Up
  once, and nothing presses Tab.
- **Better:** The behaviour in `Console`, where `ConsoleTests.cpp` drives it and both front ends call it:

  ```cpp
  // What Tab does to a line: completed as far as its candidates agree, or, when it can go no further
  // and several are left, returned as it is with the candidates printed.
  std::string Tab(std::string_view line);

  // Where Up and Down have got to. The line being typed is kept, and Down past the newest gives it back.
  struct HistoryWalk
  {
  	int index{-1};
  	std::string typed;
  };

  // The line a step shows: +1 is Up, an older line, and -1 is Down. Nothing when the walk cannot move.
  std::optional<std::string> Recall(HistoryWalk &walk, int step, std::string_view current) const;
  ```

  `OnInput`'s two cases and the TUI's two branches become a call each, and
  `ConsoleViewState::historyIndex` becomes the walk.
- **Checked:** `view_probe.cpp` (`history`): with `render.max_fr` typed and no history, Up leaves the input
  empty; with `help` in the history and `vars and more` typed, Down leaves it empty, and so does Up and then
  Down. Read the TUI's branches beside `OnInput`.
- **Effort:** small: `Console.h`, `Console.cpp`, a case in `ConsoleTests.cpp`, `Views.cpp`, `Views.h`, and
  `ManifestTui.cpp`.

### 4. [structure] [medium] The renderer holds the mono face by pointer, and the console looks it up by name

**Fixed 2026-12-10.**

- **Where:** `source/engine/ui/imgui/src/Views.cpp:145-167`, `MonoFont`;
  `source/engine/render/src/vulkan/imgui/FontFaces.h:36-37` (`DevToolFaces::m_pMono`) and
  `FontFaces.cpp:27-30`, `:58-68`; `tests/ThemeTests.cpp:447-501`.
- **Now:** The loader knows which face is the console's and keeps it in `m_pMono`, which nothing reads but
  its own test. The console, in a module that cannot see the renderer, looks for it every frame by
  lower-casing each loaded face's name and searching it for `hack`, `mono` or `cousine`. To make that work
  the loader writes each file's name onto its face by hand, since a face read from memory has none. So two
  lists in two modules must agree (`kMonoFaces` in `render`, `kMonoWords` here), a mono face added to the
  first under a name the second does not know draws the console in the UI face without a word, and the rule
  that "no UI face's name" holds one of the words is kept by nothing.
- **Better:** Hand the pointer over. The shell sits on both modules: `IRenderer` answers the console's face
  (`virtual ImFont *ConsoleFace() const`, null by default, so the test's renderer need not answer), the
  shell puts it in `ConsoleViewState` once the renderer is made, and `DrawConsole` pushes it. `MonoFont`,
  `kMonoWords`, the names written in `FontFaces.cpp`, the second of `FontFaces.h`'s two facts, the mono case
  in `ThemeTests.cpp` and the paragraph on it in `docs/ui.md` all go.
- **Checked:** `rg m_pMono source` finds `FontFaces.h`, `FontFaces.cpp` and `FontFacesTests.cpp` only;
  `rg MonoFont` outside the module finds nothing. Read both ends and their tests. Not built.
- **Effort:** small to medium: `IRenderer.h` and the Vulkan renderer, `Views.h`, `Views.cpp`, a line in
  `Application.cpp`, the two suites and `docs/ui.md`.

## Looked at and sound

- **The suite** builds and passes (`ctest -R '^devtools'`: `devtools` and `devtools_alone`, 0.04 s).
- **The console's lines and lock:** one lock around the lines, taken inside the log's and never the other way
  round, since nothing logs under it; the destructor removes the callback under the log's lock, so none runs
  on a console that has gone. `Execute` always has a first word once a line is not blank, and a command that
  registers another, or clears, while it runs is safe.
- **Variables:** a number is parsed at its field's own width and a refusal leaves the value; a type the
  console cannot set refuses the whole object before any field is bound; `m_theme` is declared before
  `m_console` (`app/src/Application.h:589-592`), so the console's references go first.
- **The theme:** `ApplyThemeIfChanged` with its probe of the style for a new context, the scale's band and
  what a scale that is not a number does (it styles at 1, and is applied again each frame, which costs
  nothing that shows), and the 264 channels. Its record is `docs/history/devtools-theme.md`, and I found no
  reason to reopen it. Mocha's table agrees with the TUI's own copy of it in ten colours of eleven, the odd
  one being the TUI's (finding 1); the stylesheet case in `ThemeTests.cpp` holds the roles the game UI uses
  to the tables from a second source. The tables were not read against Catppuccin's own publication.
- **What a full console costs:** with 2000 log lines the window takes 0.61 to 0.66 ms a frame, in the debug
  build and the release one alike, of which `Console::Lines`' copy is about 0.15 ms; with none, 0.004 ms
  (`view_probe.cpp`, `cost`). An `ImGuiListClipper` brings it to 0.09 to 0.18 ms, but wants rows of one
  height, and a console line may be several rows, as Manifest's reports are. It is paid only while the
  console is open, so I would leave it until it shows in a frame.
- **The documents:** `docs/ui.md`'s sections on the console and the theme, and the glossary's two entries,
  say what the code does.
