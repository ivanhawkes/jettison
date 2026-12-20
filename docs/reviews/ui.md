# Review: ui

Reviewed at `f6642c96`, 2026-12-20, by Sol 6.2 at high effort.

The overlay and the independent screen contexts hold up in the headless suite. The first fix is to
keep each mouse press with the UI or the scene that received it, so dismissing a panel cannot also
pick an object behind it.

## Findings

### 6. [bug] [medium] A click that closes a panel can also pick the scene

**Fixed 2026-12-20.**

- **Where:** `source/engine/ui/src/UiSystem.cpp:502` (`WantsMouse`),
  `source/engine/app/src/Application.cpp:1570` and `:1955` (`FeedGameUi`, `PollInput`), and
  `source/engine/app/src/GlfwInput.cpp:442` (`Feed`).
- **Now:** RmlUi gets each press at its recorded position. The shell later uses the pointer's final
  hover to decide whether the same press can pick the scene. The saves screen's Load handler hides
  its panel on success (`Application.cpp:1452`), so the press can reach the scene even if the mouse
  stays still. A wheel event over a panel followed by a move off it can also zoom the camera.
  This breaks the input priority in `docs/ui.md:68`.
- **Better:** Decide who owns each press or wheel event at its recorded position. Keep a button
  with that owner through release, feed only scene-owned presses and wheel deltas to the game's
  actions, and use the scene press's position for the pick. Use final hover for highlighting.
- **Checked:** The `mouse` case in `build/reviews/modules/ui/sol-probe.cpp` dispatched a stationary
  click through RmlUi. The handler ran once, hid the panel and left `WantsMouse()` false in the same
  poll. Traced the separate press latch and the scene's pick at `Application.cpp:764` and `:1992`.
- **Effort:** Medium. The shell's input feed and a windowless test of both directions across a panel.

### 7. [resilience] [medium] Hot reload replaces good documents when a linked stylesheet fails

**Fixed 2026-12-20.**

- **Where:** `source/engine/ui/src/UiSystem.cpp:62`, `:84` and `:425` (`LoadHidden`, `ReadAgain`,
  `ReloadChanged`). The shared stylesheet is used by the saves screen at `assets/ui/saves.rml:4`
  and by Manifest's market at `../manifest/mods/manifest/ui/manifest/market.rml:4`.
- **Now:** RmlUi logs a missing linked stylesheet and still returns a document. The reload treats
  the pointer as success, closes the working document and publishes the unstyled replacement.
  The same acceptance check is used for a language change. The previous screen is meant to stay
  when a replacement fails to load (`docs/ui.md:421`).
- **Better:** Track linked stylesheet and template load failures while staging a replacement.
  Discard that staged document and keep the live one when a required dependency fails. Share
  the check with language switching and retry once the dependency changes again. Keep ordinary
  rendering warnings separate from load failures.
- **Checked:** The `reload` probe renamed a linked stylesheet out of the way. `ReloadChanged()`
  returned 1 and the panel's draw count fell from one to zero. Restoring the file brought the
  draw back. RmlUi logs the failed stylesheet in its pinned `Source/Core/ElementDocument.cpp:211`.
- **Effort:** Medium. Staged loading, failure reporting and a test that removes a shared stylesheet.

### 8. [bug] [medium] Image layout and pixels can come from different revisions

**Fixed 2026-12-20.**

- **Where:** `source/engine/ui/src/RmlInterfaces.cpp:507` and `:549` (`LoadTexture`, `TakeArrived`)
  and `source/engine/resource/src/ResourceManager.cpp:204` (`ReadFile`).
- **Now:** The main thread reads the whole file to find the size, then the worker opens the path
  again to decode it. An art edit between the reads can give a sprite the old atlas dimensions
  and the new texels. RmlUi keeps those UVs for the life of the cached texture. The first read
  also puts the full file's I/O on the frame thread, although layout only needs the dimensions.
- **Better:** Tie the size and decode to one asset revision. Where a prefix suffices, use the
  VFS range read tied to that file's identity and have the worker honour the same identity.
  Where a whole read is needed, share its bytes with the decoder. Cover a replacement during
  decode and update the constructor's image-layout description in `UiSystem.h:68`.
- **Checked:** The `image` probe held the worker while the main thread read about 3 MiB for a
  1024-pixel-wide atlas, then replaced it with a 2048-pixel-wide one. The overlay drew the new
  texture and sampled the tile up to U = 0.5, where the new width calls for U = 0.25.
- **Effort:** Medium. Image loading, resource ownership and the atlas test.

### 9. [bug] [medium] A bound vector of booleans reads a temporary proxy as a bool

**Fixed 2026-12-20.**

- **Where:** `source/engine/ui/src/DataModel.cpp:114`, `:135` and `:208` (`Resolve`, `Get`,
  `Child`), and the supported types in `source/engine/ui/include/jettison/ui/DataModel.h:21`.
- **Now:** Binding `std::vector<bool>` succeeds. Its indexing operation gives EnTT a proxy,
  which the local `meta_any` owns. `Child` hands RmlUi that temporary's address under the bool
  definition. The subsequent read has neither a live object nor a bool at that address.
- **Better:** Refuse packed bool sequences when binding, with the field path in the error.
  If a screen needs them, read via the owning vector and index, which can produce a bool value
  on demand. The archive already accounts for this proxy in
  `source/engine/serialise/src/BinaryArchive.cpp:551`.
- **Checked:** The `binding` probe rendered `false, true, false, true` as `1 1 1 1`. EnTT
  reported a non-bool type for the indexed element. A search for `vector<bool>` in both source
  trees found no vector of this type bound to a data model.
- **Effort:** Small. Binding validation, the supported-type contract and a regression test.

## Looked at and sound

- The `clang-debug` build and `ui` suite passed through `scripts/heavy.sh` with CTest at `-j 24`
  (0.33 seconds). The probes used the debug libraries without a window.
- Clipboard callbacks, shared-atlas UVs, language rollback, per-language plural fallback and
  top-level-only image decode are in place. The suite covers the clipboard and shared atlas,
  and retries a language change after restoring a document with no head.
- The screen tests cover slot reuse, independent models, idle and animated screens, and the same
  decorator and shadow on two screens and the frame. Manifest's cabin binds a screen model to
  presentation-owned readings. The ground sample and Manifest bind their UI actions as model events.
