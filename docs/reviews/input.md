# Review: input

Reviewed at `f6642c96`, 2026-12-20, by Astra 6.3 at medium effort.

All seven earlier fixes are in place. The most useful change is to test each button binding separately.
At present two light trigger pulls can fire an action that neither pull would fire alone.

## Findings

### 8. [bug] [medium] Button actions add their bindings before testing for a press

**Fixed 2026-12-20.**

- **Where:** `source/engine/input/src/Actions.cpp:433-450,481-484` (`ReadActions`, `Axis`), against
  `source/engine/input/include/jettison/input/InputCode.h:153-158` and `Actions.h:167-168`.
- **Now:** The absolute value of the sum decides the press. Two triggers at 0.3 fire together, a
  stick at −1 fires a positive binding, and a negative reading can cancel a held key. Even two
  ordinary buttons held together give 2 through `Axis`, which promises 1.
- **Better:** For a button, test each scaled reading against 0.5 and set x to 1 if any passes.
  Keep addition for axes and vectors. Derive the button state from that 0 or 1. Test two partial
  pulls, the wrong direction, a key held against it and both bindings fully pressed.
- **Checked:** Linked `build/reviews/modules/input/poll.cpp` against the debug libraries. Two 0.3
  pulls gave pressed and 0.6, two full pulls gave 2. Traced the sign cases in the same expression.
- **Effort:** small, in `ReadActions` and `InputTests.cpp`.

### 9. [bug] [medium] A replaced default can still switch every prompt to its device

**Fixed 2026-12-20.**

- **Where:** `source/engine/input/src/Actions.cpp:254-267,368-378` (`BoundInputs`, `NoteDevice`) and
  `source/engine/app/src/GlfwInput.cpp:420-445` (`Feed`).
- **Now:** The feed includes both defaults and overrides. After replacing Space with Enter, Space
  still switches gamepad prompts to keyboard even when no action uses it. Listening widens the
  feed to every input and `NoteDevice` accepts those too. J121 limits switches to bound inputs
  (`docs/ui.md:167-173`). The wrong choice reaches every cap via
  `source/engine/ui/src/KeyElement.cpp:66-70` (`KeyNames::Name`).
- **Better:** Collect `Effective(bound)` once per entry. Keep the effective set available to
  `NoteDevice` so it ignores extra readings from listening and old entries in the raw map.
  Test replacing and clearing a default, then resetting it, with prompts on another device.
- **Checked:** The probe replaced three defaults with Enter. `BoundInputs` returned four codes
  and pressing the discarded Space switched `LastUsed` back to keyboard. Traced listening in `Poll`.
- **Effort:** small, in input and its tests. Keep the full listening feed for `Hear`.

### 10. [bug] [medium] Switching devices hides a fresh press on the next frame

**Fixed 2026-12-20.**

- **Where:** `source/engine/input/src/Actions.cpp:322-345,368-397` (`DevicesChanged`, `ReadRests`,
  `Moved`, `NoteDevice` and `Poll`).
- **Now:** Each switch clears every resting level. The next poll takes its own readings as rest
  before checking movement. Press Space one frame after using the pad and the action responds
  while the prompts stay on the pad. Holding Space cannot correct it, and releasing it only
  lowers its rest to zero.
- **Better:** On a change of device in hand, take the current poll's levels as the new rests
  immediately. Keep next-poll sampling for hot-plug and the start of listening. Test consecutive
  switches and check that releasing a control held through a switch still does nothing.
- **Checked:** The probe moved a trigger fully, then pressed Space on the next poll. Both polls
  reported gamepad. The helper in `source/engine/input/tests/InputTests.cpp:512-520` always
  inserts a released poll before the press, which masks the fault.
- **Effort:** small, in `NoteDevice` and the device tests.

### 11. [dry] [medium] Manifest repeats the engine's gamepad numbers to define its controls

**Fixed 2026-12-20** here: `Input::Gamepad` names the codes, each checked against GLFW's in the shell.
Manifest takes them with its next pin.

- **Where:** `source/engine/input/src/InputCode.cpp:76-87,161-164` (gamepad tables and `IsTwoWay`)
  and `../manifest/source/apps/client/src/PilotInput.cpp:20-36,53-62` (codes, `Stick` and `Pad`).
- **Now:** The engine knows each gamepad code but exposes only the device and an integer. The
  pilot repeats fifteen numbers and two constructors. Its tests repeat the mapping again, so a
  mistaken number copied into both can pass while the binding names a different control.
- **Better:** Give the mapped gamepad named `constexpr InputCode` values alongside `Keys`. Use them
  in the text tables, trigger classification and pilot defaults. Check the values against GLFW
  in `source/engine/app/src/GlfwInput.cpp:123-126`. Keep the choice of pilot actions in Manifest.
- **Checked:** Searched both source trees for `Device::Gamepad(Button|Axis)`. Test copies under
  `../manifest/source/apps/client/tests/` are `PilotInputTests.cpp:32-45`, `BindingsTests.cpp:36-42,271`
  and `ScreensTests.cpp:841-842`. Engine examples are `source/engine/input/tests/InputTests.cpp:19,62,441,503`
  and `source/engine/ui/tests/InputNamesTests.cpp:29-30`. Keep independent numeric checks of the format.
- **Effort:** medium, across the SDK, shell checks and Manifest's next SDK update.

## Looked at and sound

- The clang-debug build and input suite passed through `scripts/heavy.sh`, with CTest at `-j 24`.
- Traced key and mouse taps from the callbacks to the latch, and the search for the first mapped
  gamepad. No window was opened and no physical controller was tested.
- The suite covers naming the second of two identical sticks, continuous dead zones, held keys
  across context changes, both sides of a claimed pair and an override without defaults.
- Defaults and overrides now share one entry. Settings parse the joystick names and bindings
  before applying either. Checked the ground sample and Manifest's pilot and controls screen.
