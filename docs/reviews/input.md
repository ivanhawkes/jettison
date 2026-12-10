# Review: input

Reviewed at `50d879cc`, 2026-12-08, by Fable at high effort.

The module is small and reads well: one class turns raw input into actions through a context stack, the text
form round-trips, and its failures are refused whole. Nothing in it is high. The one thing most worth doing is
to feed the tap latch it already has, so that a short press is no longer lost on a long frame; after that, the
two joystick bugs, each of which leaves a binding reading the wrong device or none.

## Findings

### 1. [resilience] [medium] The tap latch is built and tested, and the shell never feeds it

**Fixed 2026-12-10.** Proved in the app suite on GLFW's null platform, its callbacks called by the test; not
run in a window.

- **Where:** `source/engine/input/src/Actions.cpp:153-158` (`SetButton`) and `:228-229` (`Read`); the
  promise in `include/jettison/input/Actions.h:83-84`. The feeder:
  `source/engine/app/src/GlfwInput.cpp:208` and `:212`.
- **Now:** `SetButton` latches a press until the next poll, "so a tap shorter than a frame is not lost". The
  one feeder calls it once a frame with `glfwGetKey`'s level, so a press and release inside a frame never
  reaches it and the latch does nothing outside `InputTests.cpp:124-130`. The documents say both things:
  `docs/ui.md:88` has the tap counted, `docs/ui.md:55-57`, `:676` and `GlfwInput.h:43-45` have it missed.
  The cost is real on a long frame: a hitch while loading, and every lavapipe run, where `AGENTS.md:167-168`
  tells whoever drives the app to hold a key for 2.5 s.
- **Better:** `GlfwInput` already hears every key and button go down (`OnKey`, `OnMouseButton`,
  `GlfwInput.cpp:116-131`). Keep the codes that went down since the last feed, and have `Feed` call
  `input.SetButton(code, true)` for each before it polls the levels: the level then sets the value and the
  latch carries the tap through one poll, as the module's test already shows. About ten lines in `app`, none
  here. Then the limit leaves `docs/ui.md` and the two comments. The other way is to delete the latch and
  its sentence; I would feed it.
- **Checked:** read; `rg SetButton source` finds only the feeder's calls and the tests. GLFW releases held
  keys itself when the window loses focus (`glfw-src/src/window.c:51-69`), so nothing sticks either way.
  Not run in the window.
- **Effort:** small: `GlfwInput.h`, `GlfwInput.cpp`, `docs/ui.md`, the line in `AGENTS.md`.

### 2. [bug] [medium] Naming one of two sticks of a model hands its binding to the other stick

**Fixed 2026-12-10.**

- **Where:** `source/engine/input/src/Joysticks.cpp:97-113`, `JoystickMap::NameBound`, against `Assign` at
  `:66-78`.
- **Now:** `NameBound` names a bound number after the device that answers to it now. `Assign` then gives a
  named number the first device of that GUID in slot order. With two sticks of one model in slots 0 and 1,
  and the player binding only `Joystick2`, the name sends `Joystick2` to slot 0 and leaves slot 1 to
  `Joystick1`: the binding moves to the other hand at the save that follows the `bind`
  (`app/src/Application.cpp:2396`), and stays there. Two sticks of one model is the usual two-stick set-up.
  The header's rule (`Joysticks.h:37-38`) is kept; it is `NameBound` that breaks its own promise, "the
  device that answers to it now".
- **Better:** when `NameBound` names a number, name with it each lower number that has no name and whose
  device now has the same GUID. The named numbers then claim the twins in the order they already had:

  ```cpp
  // A twin under a lower number is named too, or this name would take the twin's device.
  for (std::uint8_t lower = 0; lower < code.joystick; ++lower)
      if (!m_names.contains(lower) && slots[lower] && GuidIn(connected, *slots[lower]) == device->guid)
          m_names[lower] = device->guid;
  ```

  And a test: twins in slots 0 and 1, an override on `Joysticks::Axis(1, 0)` alone, and `Assign` the same
  before and after `NameBound`.
- **Checked:** `build/reviews/modules/input/probe.cpp`, against the built library: before, Joystick1 is slot 0
  and Joystick2 slot 1; `NameBound` returns true; after, Joystick1 is slot 1 and Joystick2 slot 0.
- **Effort:** small: `Joysticks.cpp`, `JoystickTests.cpp`.

### 3. [bug] [medium] The gamepad is read from GLFW's first slot only, not "the first one connected"

**Fixed 2026-12-10.** Untested: GLFW's null platform has no joysticks, and none was plugged in here.

- **Where:** `source/engine/app/src/GlfwInput.cpp:220-221`; the contract in
  `source/engine/input/include/jettison/input/InputCode.h:16-17` and `docs/ui.md:95`.
- **Now:** `Feed` asks `glfwJoystickIsGamepad(GLFW_JOYSTICK_1)` and nothing else. A gamepad plugged in beside
  a stick or a throttle, or after any device Linux lists as a joystick, sits in a later slot, and every
  `Gamepad.*` and `GamepadAxis.*` binding reads released and centred, with no word in the log.
- **Better:** take the first slot that is a gamepad, as both documents say:
  `for (int id = GLFW_JOYSTICK_1; id <= GLFW_JOYSTICK_LAST && !hasGamepad; ++id)` over the same two calls.
- **Checked:** read; `glfwJoystickIsGamepad` answers for the slot it is given and no other
  (`glfw-src/src/input.c:1328-1353`). Not confirmed with two devices plugged in, which would settle it.
- **Effort:** small: `GlfwInput.cpp`.

### 4. [resilience] [medium] A dead zone cuts the reading off rather than starting it from zero

**Fixed 2026-12-10.**

- **Where:** `source/engine/input/src/Actions.cpp:221-231`, `InputSystem::Read`; the rule in
  `include/jettison/input/InputCode.h:102`.
- **Now:** a reading inside the dead zone is 0 and one just outside is itself, so an axis bound `~0.15` steps
  from 0 to 0.15 with nothing between: the fine movement around a stick's centre, which is what flying by
  one wants, cannot be had. The dead zone is also laid over the sum of a level and a mouse's motion, so it
  swallows slow mouse motion on a binding that has one.
- **Better:** apply it to the level only, and rescale what is left so the action starts at 0 at the zone's
  edge and still reaches 1:

  ```cpp
  const float size = std::abs(level);
  const float live = size <= deadZone ? 0.0f : std::copysign((size - deadZone) / (1.0f - deadZone), level);
  return live + raw.delta;
  ```

  `ParseBinding` and `Check` then refuse a dead zone of 1 or more, which no binding can want.
  `InputTests.cpp:153-155` expects 0.6 through a zone of 0.1 and would read 0.556.
- **Checked:** the probe: with `~0.15`, a stick at 0.149 reads 0 and at 0.151 reads 0.151.
- **Effort:** small: `Actions.cpp`, `InputCode.cpp`, one test, two sentences in `InputCode.h` and
  `docs/ui.md:83`. It changes how an axis feels, so it is the developer's call.

### 5. [resilience] [medium] A key held while the stack changes is a fresh press in the context it lands in

**Fixed 2026-12-10.**

- **Where:** `source/engine/input/src/Actions.cpp:234-240` and `:285-291`, `InputSystem::Poll`.
- **Now:** edges are an action's state between two polls, whatever made it change. Flight binds E to "open",
  the menu it opens binds E to "confirm": the frame after the push, with E still down from the press that
  opened the menu, "confirm" reports `WasPressedThisFrame`. The same on a pop. Nothing bound today does
  it, since the shell binds its three shared keys to the same actions in both its contexts
  (`app/src/Application.cpp:366-371`), but it is the first thing a game with a menu context meets, and it
  would be worked around game by game.
- **Better:** `PushContext` and `PopContext` set a flag, and the poll that follows gives no press edge:

  ```cpp
  // A key held through a change of context is not a press in the context it lands in.
  if (std::exchange(m_stackChanged, false))
      for (ActionState &action : m_actions)
          action.wasPressed = action.wasPressed || action.pressed;
  ```

  Levels and release edges stay as they are, so a held W still throttles the moment the map closes
  (`InputTests.cpp:214-217`). The cost is a real press in the very frame of the change showing as held
  without an edge.
- **Checked:** the probe: "open" pressed; the menu pushed with E still held; "confirm" pressed this frame.
- **Effort:** small: `Actions.h`, `Actions.cpp`, one test, a sentence in the class comment.

### 6. [simplify] [medium] An action's defaults and its override are in two maps that every reader merges

**Fixed 2026-12-10.**

- **Where:** `source/engine/input/include/jettison/input/Actions.h:135-137`; the readers at
  `src/Actions.cpp:127-135` (`Bindings`), `:198-218`, `:252-266` (`Poll`) and `:332-345`.
- **Now:** `Poll` builds, for each context and every frame, a sorted and deduplicated list of the indices in
  either map, then asks `Bindings(context.name, ...)` for each, which finds by name the context it already
  holds and searches both maps again. The sort buys nothing: each action sums only its own bindings, so the
  order the actions are visited in decides no value. An action with an override and no default is a path of
  its own that no test takes (finding 7).
- **Better:** one map a context, `std::map<std::uint32_t, Bound>` with
  `struct Bound { std::vector<Binding> defaults; std::optional<std::vector<Binding>> chosen; }`, and one
  private `Effective(const Bound &)`. `Poll` walks the map and loses its ten lines of merging and the name
  lookup; `Bindings`, `BoundInputs`, `OverriddenInputs` and `SaveBindings` each read one place.
- **Checked:** read. Not measured: with a few dozen actions the gain is in the reading, not the frame.
- **Effort:** small: `Actions.h`, `Actions.cpp`; no caller changes.

### 7. [tests] [medium] Three of the claim rules are held by no test

**Fixed 2026-12-10.**

- **Where:** `source/engine/input/tests/InputTests.cpp:185-219`, the one test of claiming.
- **Now:** the suite passes with each of these broken, one at a time (`run.sh`'s mutants):
  a binding's negative input no longer claims it (`Actions.cpp:269-270` removed); a lower binding whose
  negative input is claimed is read all the same (`:271`); an action that has an override and no default
  in a context is never read (`:257-258`). The first two are the shell's own case, the rover's A/D over the
  camera's D/A. The third is `bind rover camera_next Key.N`, an action given to a context that did not
  bind it. Thirteen of the nineteen mutants were caught, the latch, the clamp, opacity, the saves and
  the joystick names among them.
- **Better:** in the fixture's map, bind `pan`'s x to a key pair whose negative key is one flight binds alone,
  and check flight's action does not move; bind a flight pair whose negative key the map claims, and check
  it reads 0; `Rebind("map", fixture.fire, {{Keys::Enter}})` and check Enter fires with the map pushed.
- **Checked:** `build/reviews/modules/input/run.sh`: each mutant is the module's sources with one line
  changed, built with the module's two test files. `no-negative-claim`, `no-claim-of-negative` and
  `override-not-claiming` survive. So do a button threshold of any reading above 0, a negative input read
  without the dead zone, and `JoystickMap::Load` merging rather than replacing; those are not worth a test.
- **Effort:** small: `InputTests.cpp`.

## Looked at and sound

- **The text form:** every GLFW key has a name or a rule (letters, digits, F1 to F25, the keypad), the two
  world keys go by number, and what `FormatBindings` writes `ParseBindings` reads, scales and dead zones
  through `to_chars` and `from_chars`. An action unbound by an empty override comes back empty through the
  settings file (probe).
- **Loading whole or not at all:** `LoadBindings` and `JoystickMap::Load` parse everything before applying
  any, and `Settings::Load` parses the joysticks before the bindings apply, so a bad key leaves both alone.
- **Load order:** `LoadBindings` reads only the actions defined so far, and `SaveBindings` unsets what it has
  no override for, so an action defined after the load would lose its saved override at the next save
  (probe). The shell cannot do it: `Game::Register` runs in `Application`'s constructor
  (`Application.cpp:728`) and the load in `InitUser` (`:1277`). It holds only while that order does.
- **Stale raw state:** `m_raw` keeps the last reading of an input nothing binds any more, but the feed writes
  every bound input before every poll, and an unplugged gamepad or joystick is fed as centred and released
  (`GlfwInput.cpp:224-249`), so nothing stale is read.
- **The stack:** only `Application::SyncContexts` pushes and pops, rebuilding from the shell's context up, so
  the unnamed `PopContext` cannot take the wrong one. One input on two actions of one context drives both
  (probe).
- **`Assign`:** naming a number after its own device moves no other number, twins apart (finding 2); the
  unsorted and the gapped device lists are tested. `Name`, `Forget` and `NameOf` have no caller but tests,
  so a player who replaces a named stick with another model has only the settings file to take the name back.
- **Dependencies:** `core` for `Config` and glm for `vec2` are used; `math` is listed in
  `CMakeLists.txt:4` and no file of the module includes it. Manifest does not use the module yet; the shell
  and the ground sample are its callers.
