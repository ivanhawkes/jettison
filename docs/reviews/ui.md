# Review: ui

Reviewed at `250788ef`, 2026-12-09, by Sol at high effort.

The overlay and reflected models hold up in the headless suite. The first fix is to connect the
game UI to the platform clipboard so players can paste the key and token needed to add a server.
Image loading and language changes also have cases where the screen keeps the wrong result.

## Findings

### 1. [bug] [high] The server picker cannot paste keys or tokens from the desktop

**Fixed 2026-12-10.**

- **Where:** `source/engine/ui/src/RmlInterfaces.h:82` (`SystemInterface`) and
  `source/engine/app/src/Application.cpp:1417` (`InitUi`). Manifest's fields are in
  `../manifest/mods/manifest/ui/manifest/servers.rml:26`.
- **Now:** The game UI inherits RmlUi's process-local clipboard. Ctrl+V in a focused field never
  reads the desktop clipboard, and Ctrl+C never writes to it. The Manifest picker asks for a
  server's public key and the player's token as text, including a 64-character generated token
  in a masked field (`source/engine/net/src/Token.cpp:14`, `:27`). A player pasting the values
  supplied by the server operator gets an empty field or text copied earlier inside the game.
- **Better:** Give the RmlUi system interface clipboard read and write callbacks. Bind them to
  GLFW in the windowed shell, where the ImGui backend already uses the same clipboard. Use an
  in-memory clipboard for headless consumers. Exercise Ctrl+V through real UI input in a test
  with a fake clipboard, and use that path to fill and save a server in Manifest's screen suite.
- **Checked:** `build/reviews/modules/ui/probe.cpp` (`input)) set GLFW's clipboard on the null
  platform and drove two actual RmlUi text fields without a window. The first paste was empty.
  A UI copy and paste worked between fields and left GLFW's clipboard unchanged. That matches
  the inherited implementation in `build/clang-debug/_deps/rmlui-src/Source/Core/SystemInterface.cpp:35`.
- **Effort:** Medium. UI system callbacks, shell wiring and tests in both consumers.

### 2. [bug] [medium] Sharing a pending image atlas leaves sprites and decorators sampling the wrong texels

**Fixed 2026-12-10.**

- **Where:** `source/engine/ui/src/RmlInterfaces.cpp:415` (`LoadTexture`) and
  `source/engine/ui/src/UiSystem.cpp:127` and `:453` (`AskForImagesAgain`, `Update`).
- **Now:** If an `img` requests an atlas during layout, RmlUi caches a placeholder with zero
  dimensions for that path. A decorator sharing the atlas sees the same placeholder and caches
  its tile coordinates from those dimensions. The drawing-time synchronous load described in
  `docs/ui.md:215` is bypassed by the cache. When the image arrives, the refresh touches `img`
  elements with `src` only, so sprite-only images and decorators can keep their old coordinates.
  RmlUi then draws them using the new texels with the old coordinates and reports zero problems.
- **Better:** Give RmlUi the real dimensions at the first size query. Keep a stable texture
  handle while the worker supplies pixels, and skip draws for it until the pixels arrive.
  Read dimensions from asset metadata when available and decode synchronously when they cannot
  be supplied separately. Then one path can serve images, sprites and decorators without resetting
  every image's source or treating a render-time request differently.
- **Checked:** The `images` probe used one 8 × 8 atlas in a plain image, a sprite and a
  decorator. For a tile covering atlas columns 2 through 4, synchronous draws had a maximum
  U coordinate of 0.5 for both. After the worker finished, the sprite used 4 and the decorator 0.
  The existing gallery test gives its decorator a separate file (`source/engine/ui/tests/UiTests.cpp:198`).
- **Effort:** Medium. Texture dimensions, pending handle ownership and a shared-atlas overlay test.

### 3. [resilience] [medium] A failed language switch leaves documents in different languages

**Fixed 2026-12-10.**

- **Where:** `source/engine/ui/src/UiSystem.cpp:110` and `:242` (`ReadAgain`, `SetLanguage`), and
  `source/engine/app/src/Application.cpp:2303` (`SetLanguage`).
- **Now:** The new table is installed before any screen is reloaded, and screens are replaced one
  at a time. If an open document was removed during an edit, the command fails after changing the
  live table and replacing earlier screens. The shell leaves the previous language in settings.
  A document with no `head` can fail the same way even while its file is present. RmlUi fills its
  source URL in the head handler and reload uses that URL as the document's path
  (`build/clang-debug/_deps/rmlui-src/Source/Core/XMLNodeHandlerHead.cpp:48`).
- **Better:** Keep the original virtual path in the document slot. Prepare replacements hidden,
  with the new table in use for translation. Once all load, replace the slots and restore their
  visibility. On failure, discard the staged documents and restore the old table, keeping its
  address stable for the transforms. Test failure on the second of two documents, then retry after
  restoring the file. Include a document without a head.
- **Checked:** The `language` probe removed only the second document before switching to German.
  The call threw, the table and first screen switched to German, and the second stayed in English.
  The `headerless` probe reproduced a reload of an empty path with the file still present.
- **Effort:** Medium. Document slots, reload staging and the language switch tests.

### 4. [bug] [medium] Localisation loses the information needed to fall back to usable text

**Fixed 2026-12-10.**

- **Where:** `source/engine/ui/src/StringTable.cpp:80`, `:299`, `:387` and `:396`
  (`FindReferences`, `Load`, `PluralText`, `FormatText`).
- **Now:** Loading checks argument positions and data expressions, then overwrites each lower
  translation. An ordinary format edit such as changing `{0}` to `{0:d}` on a string argument
  passes the load check. At display time, formatting fails and the player sees the raw pattern.
  This breaks the decision in `docs/decisions.md:911` and the promise in `docs/ui.md:373`.
  Fallback also loses the language of plural text. A Japanese table that omits a whole plural
  entry reads the English `other` form at a count of one, since selection uses Japanese rules.
- **Better:** Keep the regional, primary and base entries for formatted and plural text. Keep
  checking references while loading and validate known argument types there, such as dates and
  times. For calls whose types are known only at use, report an incompatible format once and
  retry the lower entry with the same arguments. When falling back between languages for plurals,
  select the form again using the language being tried.
- **Checked:** The `strings` probe loaded the German pattern with zero problems, then displayed
  `Verbunden mit {0:d}` when given a station name. The Japanese table with no crate entry gave
  `1 crates` from the English table.
- **Effort:** Medium. Table storage and selection, plus a format and a plural fallback case.

### 5. [speed] [medium] UI image decode builds a mip chain and throws it away

**Fixed 2026-12-10.**

- **Where:** `source/engine/ui/src/RmlInterfaces.cpp:87` (`DecodeForOverlay`),
  `source/engine/render/src/Texture.cpp:489` (`DecodeImage`) and
  `source/engine/render/src/vulkan/OverlayRenderer.cpp:321` (`Upload`).
- **Now:** Every UI image calls the scene's sRGB decoder, which filters a full chain. The UI
  copies the top level and uploads one level. The extra work delays the worker's other loads
  and runs directly in the frame for a decorator decoded on its first draw.
- **Better:** Extract the checked RGBA decode of level zero from `DecodeImage`. Keep the existing
  full-chain call for scene textures. Let the UI move the level-zero bytes into the overlay
  texture and premultiply them there, with a test comparing its resulting texels.
- **Checked:** The `mips` probe timed the existing `BuildMipChain` on a 1024 × 1024 RGBA image in
  `clang-debug`. Nine runs gave a median of 20 ms for the ten discarded levels, which held
  1,398,100 bytes. This times mip generation alone.
- **Effort:** Small. Share the decode in render, adjust its UI caller and check the texels.

## Looked at and sound

- The `clang-debug` build and the `ui` suite both passed through `scripts/heavy.sh` (0.27 s for the suite).
- Reflected rows survive vector growth and a document reload, and click events still reach their bound
  handler. Closing and reusing a document slot invalidates the old handle.
- The suite checks masked draws, scissor state and themed vertex colours without a renderer. Its font
  fixture distinguishes a real fallback glyph from the replacement glyph.
- An ordinary image arrives through the worker and relays out to its intrinsic size. A failed decode
  leaves a blank image and is reported once, including across a document reload.
