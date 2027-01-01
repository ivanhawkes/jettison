# Review: ui

Reviewed at `68f6fee3`, 2027-01-01, by Astra 6.3 at medium effort.

The headless suite passes and all four earlier fixes are in place. The first change I would make is
to pair mouse presses and releases per button. A missed release can turn a later drag from the scene
into a click on a mod's button.

## Findings

### 10. [bug] [medium] Releasing a second mouse button can leave a mod button armed

**Fixed 2027-01-01**, in J230: each release goes where its own press did.

- **Where:** `source/engine/ui/src/UiInput.cpp:151-165` and `:179-201` (`MouseMove`, `MouseButton`).
- **Now:** All buttons share one pressed surface. Hold left on a mod button, tap right there and
  release left over the scene. The right release clears capture, so the frame gets the left release.
  RmlUi still has the mod button active. Press left in the scene and release over that button and
  its action fires, even though the player started this press outside the window.
- **Better:** Record the receiving surface for each down, including the frame for a press over the
  scene. Send each up to its own receiver. Keep primary drag capture until the primary release.
  Test the sequence above and a normal click afterwards.
- **Checked:** The headless probe counted zero clicks after the first release and one after the
  scene drag. It sent a move before each edge as in `source/engine/app/src/GlfwInput.cpp:237-282`.
  RmlUi's `Source/Core/Context.cpp:636-650` and `:725-751` pair activation with the primary button.
- **Effort:** Small, in UI input state and the mod input tests.

### 11. [bug] [medium] A language change can send typing to a window still waiting for the player

**Fixed 2027-01-01**, in J230: the window the player gave the keyboard to keeps it, and a closing one gives it back to the game.

- **Where:** `source/engine/ui/src/UiSystem.cpp:110-122` (`Replace`), `:526-532` (`SetLanguage`),
  `:741` (`OpenOn`) and `:816-821` (`ReloadChanged`), and `source/engine/ui/src/UiInput.cpp:116-146`
  (`GiveKeyboard`, `CheckKeyboard`).
- **Now:** Opening a waiting window suppresses focus as J224 requires (`docs/decisions.md:624-627`).
  Replacement shows every visible document with automatic focus. Two windows of one mod share a
  context, so the last replacement can take typing from the player's window. Closing the player's
  window also leaves the mod holding the keyboard if a waiting sibling remains visible.
- **Better:** Remember which document the player gave the keyboard to. Preserve stacking order across
  replacement, show waiting documents without focus and restore focus to the chosen document.
  Return the keyboard to the game when only waiting windows remain. Cover both reload paths and close.
- **Checked:** Opened A with the keyboard and B without it, each with an autofocus field. A took
  two characters. After `SetLanguage("en")`, B was frontmost and took the next character. In a
  separate run closing A left `ModHasKeyboard()` true and `WantsKeyboard()` false.
- **Effort:** Medium, across document lifetime, focus routing and mod window tests.

### 12. [bug] [medium] Arranging a panel can erase its layout or freeze its automatic height

**Fixed 2027-01-01**, in J230: the author's own properties are put back, and an automatic size is capped, not fixed.

- **Where:** `source/engine/ui/src/Panels.cpp:35-55` (`SetSides`, `SetFree`), `:120-161` (`HoldPanels`)
  and `:195-196` (`PlacePanel`), and `source/engine/app/src/HudPanels.cpp:186-194` (`Add`).
- **Now:** The first measurement removes inline layout properties, including ones the author set.
  The shell calls `PlacePanel` even for a default placement. Later, if either axis overflows,
  the clamp writes both dimensions as fixed sizes. When rows disappear the panel can still cover
  the whole height of the room because the room and scale have stayed the same.
- **Better:** Keep the document's original inline properties and restore just the ones placement
  overrode when measuring again. For automatic axes cap the size with a maximum, respecting any
  tighter authored limit. Keep explicit player sizing separate.
- **Checked:** A headless panel at (120, 50) measuring 90 by 60 became zero-sized at the origin
  after `PlacePanel(h, {})`. With automatic height, two, nine and then two 100 px rows gave heights
  of 200, 480 and 480 px. `source/engine/ui/tests/PanelTests.cpp:143` covers growth only.
- **Effort:** Medium, in panel state, layout and panel tests.

### 13. [bug] [medium] Clearing a script's model leaves old list names charged to the next instance

**Fixed 2027-01-01**, in J230: after `Clear` every name is free for anything.

- **Where:** `source/engine/ui/src/ValueModel.cpp:269-280`, `:391-409` and `:420-437` (value lookup,
  `SetRows` and `Clear`), and `source/engine/app/src/ModScreens.cpp:387-399` (`Forget`).
- **Now:** The shell closes the old instance's documents and clears its model. Clearing empties the
  rows but keeps the list map. Its size still counts against the limit and its keys still exclude
  scalar values. Which names the new instance can use depends on the previous instance, contrary
  to `source/engine/ui/include/jettison/ui/ValueModel.h:95-96`.
- **Better:** Separate active names and their types from the storage RmlUi references. Count only
  active lists. Use a stable binding per name that can represent an unset value, a scalar or a list
  so clearing a live model also leaves existing RmlUi references valid.
- **Checked:** With a one-name limit, set one row in `rows` and cleared. Setting a row in `other`
  then failed at the limit and setting text in `rows` failed because it was still a list.
- **Effort:** Medium, in value definitions, accounting and tests for reuse with and without live views.

### 14. [resilience] [medium] Rejected RmlUi bindings appear to succeed

- **Where:** `source/engine/ui/src/ValueModel.cpp:192-209` (`CheckWord`), `:229-235`, `:278` and
  `:406` (initial and later bindings), `source/engine/ui/src/Published.cpp:26` and `:75` (published
  values), and `source/engine/ui/src/DataModel.cpp:341-345` (`BindEvent`).
- **Now:** The reserved word check is case-sensitive. RmlUi folds case, so a label called `Size`
  passes validation but cannot bind. The model accepts updates to a missing variable. Event binding
  also ignores refusal and records the name as taken, leaving a handler that can never run.
- **Better:** Fold ASCII case for the reserved word check. Check each binding result as `BindValue`
  does at `DataModel.cpp:328`. Report the model and key before recording success and unwind partial
  attachments. Test refusals for script values, published values and event handlers.
- **Checked:** `SetText("Size", 0, "large")` and `BindEvent("size", ...)` both returned normally
  while RmlUi logged refusals. Read the pinned RmlUi `Source/Core/DataModel.cpp:51-72` and `:158-180`.
- **Effort:** Medium, across the three binding paths and their tests.

### 15. [dry] [medium] Mod stylesheets repeat the VFS rules for finding patch layers

- **Where:** `source/engine/ui/src/Reach.cpp:84-101` (`ReadStylesheet`) and
  `source/engine/vfs/src/FileSystem.cpp:565-600` (`ReadPatched`). Game stylesheets already use
  the latter in `source/engine/ui/src/RmlInterfaces.cpp:86-95`.
- **Now:** Both walk mounts in priority order, take a patch before the whole file, stop at the
  first whole file and reverse the layers. They already differ when only patches exist. VFS names
  the orphan patch in an error and the mod reader reports an absent file.
- **Better:** Give VFS one layer collector taking an ordered range of mount indices. Pass the mod's
  permitted mounts from `Reach` and the full order from `ReadPatched`. Keep joining CSS in UI and
  preserve the mod loader's failure handling. Test a base file outside the permitted mounts.
- **Checked:** Traced both loops and searched both trees for `PatchPath` and `ReadPatched`.
  `Reach.cpp:30-40` puts the mod first, so an unrestricted VFS lookup would change what it can see.
- **Effort:** Medium, in VFS, the mod reader and both suites.

## Looked at and sound

The Clang debug build and the UI suite passed through `scripts/heavy.sh` (98 cases, 3,533 assertions).
The shell keeps a dismissing click out of scene picking. Failed stylesheet reloads retain the old
document, image dimensions and pixels share a revision, and binding a boolean vector is refused.
Traced independent screen reuse through Manifest's cabin screens and read-only publication through
the ground sample. The extra probes ran headlessly under `build/reviews/modules/ui/`.
