# UI, input and localisation

This document covers what the player touches and reads: the input system, which turns keys, mice,
gamepads and joysticks into the game's actions; the game UI, which draws a game's screens from its
data; the string tables, which put the player's text in their language; and the developer console
and dev tools. A game defines its actions and screens. The engine owns the mechanism, the reading of
files through the virtual file system, and the rule that a screen never reads the
[simulation](glossary.md#simulation)'s state directly.

## Concepts

| Term | What it is |
| --- | --- |
| Action | What the game asks about, such as "drive" or "toggle the saves screen": a button, an axis from -1 to 1, or a two-dimensional vector. Looked up by name once and queried every frame by `Input::ActionId`. |
| Binding | One way to drive an action: an input, an optional negative input (two keys make an axis), a scale, a dead zone, and a vector's component. |
| Input context | A named set of bindings, such as `shell`, `rover` or `console`. Contexts are pushed and popped on a stack; the top one claims the inputs it binds. An *opaque* context hides everything below it. |
| Override | A binding the player chose, which replaces a context's defaults for one action. Only overrides are saved. |
| Document | An RmlUi screen (`.rml`) with its stylesheets (`.rcss`), read through the VFS. Loaded hidden, then shown or hidden by a generational `Ui::DocumentHandle`. |
| Data model | A named view of the game's data that a document reads (`data-model="saves"`): variables bound by address and events bound by name. |
| Overlay | The game UI's drawing as a plain draw list (`Render::Overlay`), which the renderer draws over the tonemapped scene. |
| String table | The player's text by key, per language, from YAML under `strings/<language>/`. |
| Base language | English, `en`. It must have every key; every other language falls back to it. |
| Subtitle, caption | A line of speech in words, and a sound named in words ([subtitles](#subtitles)). |
| Problem | A warning or error RmlUi logged, a key no table has, a translation refused, a `<key>` of no action, or a character in a document's text that no font loaded has. The [smoke test](glossary.md#smoke-test) holds the count at none. |
| Console | The developer's command line: the log, commands, and variables bound through reflection. |
| Dev tools | The ImGui windows F1 opens: the Dev tools window (checkboxes for the console, ImGui's demo and metrics and the game UI's debugger, and the theme's palette, console mono face and scale), and the Renderer, Scene, Cues, Animation, [Views](rendering.md#the-debug-views) and [What costs most](rendering.md#the-worst-first) panels. |

Two UI libraries are in use, each for one audience. The game UI, which a player sees, is
[RmlUi](https://github.com/mikke89/RmlUi): HTML-like documents and CSS-like stylesheets, which a
[mod](glossary.md#mod) can restyle ([the game UI](#the-game-ui)). The console and the dev tools are
Dear ImGui, which is quick to write a tool in and needs no assets. Developer text (the log, the
console, the dev tools) stays English and never goes through the string tables.

## How it works

### The frame's input

Each frame the [shell](glossary.md#shell) reads the window once, in its input phase, before the
[step](glossary.md#step). The diagram shows the order, and who claims the mouse and keyboard first.

```mermaid
flowchart TD
    W[GLFW window] -->|callbacks: keys, buttons, text, wheel| E[GlfwInput event queue]
    W -->|polled: every bound input, the cursor| F[GlfwInput::Feed]
    E --> I{ImGui wants the mouse or keyboard?}
    I -->|no| U["UiSystem::MouseMove, Key...: the frame's documents, then the mods'"]
    I -->|yes| X[the game UI is not given it]
    U --> M{"WantsMouse()?"}
    M --> F
    F --> P[InputSystem::Poll: the context stack]
    P --> S[the shell's actions: toggle_ui, back, quicksave...]
    P --> G["Game::PollInput: the game's actions"]
    G --> C[commands to the step]
```

`App::GlfwInput` feeds the actions by polling every input any context binds, once a frame. It polls
rather than listens because an action wants a level ("is W held?"). A key or button that went down
since the last feed, as GLFW's callbacks heard it, is fed as pressed before its level, so a tap
inside one frame latches and counts as pressed for one poll.
The wheel has no state to poll, and the UI wants each key, button and character in order, so those
come from GLFW callbacks, installed over the ImGui backend's and passing every event on to it. The
shell hands them to RmlUi's context itself (`App::FeedRml`), a GLFW key as RmlUi names it, and a
button or the wheel at the cursor's position when it moved, which a cursor callback keeps, so a click
is the element's the cursor was over then, however far it moved before the frame read the queue.
While the input system [listens](#listening-for-an-input), the feed is every key, gamepad and joystick
input, bound or not, and the game UI is not given the keys pressed (`App::GivenToUi`).

The dev tools come first: what ImGui wants, the game UI is not given. The game UI comes next: a
click on one of a shown document's elements is the UI's (`UiSystem::WantsMouse`), so it is not a
pick or a camera drag. Each press and each step of the wheel is settled where the cursor was then
(`App::SceneMouse`), and a button stays with whichever had its press until it is released: a click
that closes a panel does not also pick what was behind it, and a drag begun on the scene goes on
across a panel, and presses no button there as it ends. A document covers the frame but lets the mouse through everywhere except its
panels, so a click beside a panel still reaches the scene. `UiSystem::WantsKeyboard` says a text
field has focus. While one does, every key but Escape and the function keys reads as released to the
actions, the shell's and the game's, so an action a player puts on a letter does not act as the letter
is typed. The console is apart from this: it has its own context, and its keys work in its own line. A text field's Ctrl+V reads the desktop's clipboard and its Ctrl+C and Ctrl+X write it
(`UiSystem::SetClipboard`, which the shell binds to GLFW's, as the ImGui backend's is), so a player
pastes a server's key or a token; a UI given none, a suite's or an offscreen run's, keeps RmlUi's own.

### Actions, contexts and bindings

`Input::InputSystem` (`input/Actions.h`) turns raw input into actions. The game defines its
actions and contexts at start-up and binds their defaults. `Poll()` then reads the context stack
from the top: a context claims the inputs it binds, so a lower context does not see them. The
`InputTests.cpp` example is a map pushed over flight: the map's W pans, so flight's W does not
throttle, while flight's Space still fires. An opaque context, the console, hides everything below
it, so the keys typed into the console drive nothing else. The poll after a push or a pop gives no
press edge: a key held through it is held, not pressed, in the context it lands in, so the E that
opened a menu does not also confirm in it; a press in that very poll reads as held.

The shell's stack, bottom first, is `mods` ([the mods' keys](#keys-of-the-mods)), `shell`, the game's own context if it set one
(`Shell::SetGameContext`), then `arranging` while [the HUD's panels](#panels-on-the-hud) are arranged or `windows` while
[a mod's window](#a-mods-own-screens) has the keyboard, then `console` while the console is open.

A binding reads its input (1 for a button held, the value for an axis), subtracts its negative
input if it has one, and multiplies by its scale. A level inside the dead zone (from 0 up to 1) reads
0, and one outside it starts again from 0 at the zone's edge, still reaching 1, so the fine movement
past it is kept; a mouse's motion has no dead zone.
How the bindings of one action combine depends on its type:

| Type | Value |
| --- | --- |
| Button | Pressed while any binding reads at least 0.5. A press and release between two polls counts as pressed for one frame. |
| Axis | The sum of its bindings, clamped to [-1, 1]. |
| Vector | Each component the sum of its bindings, not clamped, so mouse motion comes through whole. |

Input codes are GLFW's own numbers (`input/InputCode.h`), so the module does not include GLFW. The
shell checks a sample of the codes against GLFW's headers with `static_assert`. The mouse's axes
are the module's own: 0 and 1 the cursor's motion in pixels since the last poll, 2 and 3 the
wheel's. The gamepad is the first one connected, through GLFW's mapping; its triggers read 0 released
to 1 pressed home, not GLFW's -1 to 1, so one can be bound alone and a dead zone holds its rest. It is
the gamepad alone: no joystick number is given to it, nor to the motion sensors and touchpad a
DualSense shows as joysticks under its GUID. A joystick that is not a
gamepad, such as a HOTAS's stick or throttle, is a device of its own, read by its raw axes and
buttons.

### Keys of the mods

A mod's [script](scripts.md#keys-of-the-mods-own) declares actions of its own, all of them buttons. The shell defines each in the context `mods`, at the bottom of the
stack, under its mod's name (`InputSystem::DefineModAction`): `mods.meter.toggle`. It has no default.

- **A binding is refused** where the game, the shell or another mod has the input, in any context that is not opaque, whether or not it is up
  (`HolderOf`). No mod's action is read under an opaque context, so a pad's A, which `windows` has, is free to one where the game does not use it.
- **Where the game comes to have the key later,** as the player changes a binding or an update does, the game has it. The mod's action
  does nothing (`GivesUpTo`), its binding is kept, and it is back once the key is free. Of two mods whose actions were kept on one key, the
  first by the scripts' names has it. Both are said: by the console as the change is made, and in the log at the start.
- **What a mod left in the settings stays** when it is taken out, and is applied when it comes back.

A game's own screen of bindings goes through `Contexts()` and `ActionsOf(context)`, which give the mods' as they give the game's, asks `HolderOf` of an input it has heard for a mod's, and
calls `Rebind` as for any other. The words are the mod's: `actions.<mod>.<action>` in the string tables.

### Several players

Two or more at one screen share the actions, the bindings and the contexts, and each read says whose devices it is
for (`Input::PlayerDevice`). The actions are defined and bound once, and a binding on a gamepad is then on that
player's:

```cpp
input.Axis(drive);                                    // All: the keyboard, the joysticks and the first gamepad
input.Axis(drive, Input::PlayerDevice::KeyboardMouse); // the player on the keyboard
input.Axis(drive, Input::Pad(1));                     // the player with gamepad 1
```

`ConnectedPads` lists the gamepads there are, and one plugged in or pulled out is that list changing. Which one a button
was pressed on is the same read asked of each, as a game does for the next player to join:

```cpp
for (const Input::PlayerDevice pad : input.ConnectedPads())
	if (input.WasPressedThisFrame(join, pad))
		...
```

A gamepad's number is GLFW's slot, which it keeps until it is disconnected, so numbers may have gaps, two of one model
stay apart and one pulled out moves no other. Pulled out, it reads as released from that frame's poll on, and the next
one plugged in takes the lowest free number, so the same one put back is its player's again. Who has which is the
game's to say.

What stays one player's: `LastUsed`, and so the input a text names, and [listening](#listening-for-an-input) follow
the first gamepad connected, and a joystick is read only by `All`. A second gamepad of another model also still answers to
a joystick number, as a stick that GLFW has a mapping for must.

### The shell's actions

Every action the shell defines, for a game that lists them or changes them. They are defined by
`Input::DefineShellActions` (`input/ShellActions.h`), which a game's suites call too, so what they
check of their own bindings beside the shell's is checked against the shell's:

| Action | Type | Default | Context | What it does |
| --- | --- | --- | --- | --- |
| `toggle_ui` | Button | F1 | `shell`, `console` | Shows or hides the dev tools: the Dev tools window (the console, ImGui's demo and metrics, the theme), the Renderer and Scene panels (the scene's layers), the [Views](rendering.md#the-debug-views) and [What costs most](rendering.md#the-worst-first) panels, and the game's panels |
| `toggle_console` | Button | ` (grave accent) | `shell`, `console` | Opens or closes the console |
| `back` | Button | Escape | `shell`, `console` | Closes the first that is open: the console, the dev tools, the saves screen, the mods', the arranging of the panels, a mod's front window, the game's (`Game::Back`), a cinematic; otherwise ends the run |
| `toggle_debug_draw` | Button | F2 | `shell` | Shows or hides the axes and the lights' reach, the overlay `lights` ([the views](rendering.md#the-debug-views)) |
| `cycle_debug_view` | Button | F3 | `shell` | The next debug view, then each overlay by itself, and then the shaded scene ([the views](rendering.md#the-debug-views)) |
| `camera_orbit` | Vector | x: D, A; y: W, S | `shell` | Turns the orbit camera |
| `camera_zoom` | Axis | E, Q | `shell` | Zooms the orbit camera in and out |
| `camera_next` | Button | C | `shell` | Moves the orbit camera to the next target (`App::OrbitTarget`) |
| `camera_drag` | Button | Right mouse button | `shell` | While held, `camera_look` turns the orbit camera, or looks about from the pilot's seat |
| `camera_look` | Vector | The cursor's motion | `shell` | How far a drag goes |
| `camera_wheel` | Vector | x: the wheel | `shell` | Zooms the orbit camera a step a notch |
| `pick` | Button | Left mouse button | `shell` | Picks what is under the cursor, where `Game::PickIn` gives a frame |
| `toggle_saves` | Button | L | `shell` | Shows or hides the saved games |
| `toggle_mods` | Button | F10 in both, the gamepad's right stick pressed in `shell` | `shell`, `windows` | Shows or hides [the player's mods](files-and-mods.md#the-screen-of-the-mods), during which `windows` is up |
| `quicksave`, `quickload` | Button | F5, F9 | `shell` | Saves to `quicksave`; loads it |
| `take_window` | Button | F7, the gamepad's Back | `shell`, `windows` | The keyboard to the front window of a mod's, and back to the game |
| `window_up`, `window_down`, `window_left`, `window_right` | Button | The d-pad | `windows` | The arrows, in a mod's window that has the keyboard |
| `window_choose`, `window_next`, `window_previous`, `window_close` | Button | The gamepad's A, right bumper, left bumper, B | `windows` | Enter, Tab, Shift and Tab, and closing the window |
| `arrange` | Button | F8, the gamepad's Start | `shell`, `windows` (F8), `arranging` | Begins [arranging the HUD's panels](#panels-on-the-hud), and ends it. A game that has Start for its own takes it, and opens this from its menu |
| `arrange_move` | Vector | The arrows, the d-pad, the left stick | `arranging` | Moves the panel chosen |
| `arrange_size` | Button | Left Shift, the right trigger | `arranging` | While held, `arrange_move` sizes it |
| `arrange_hide`, `arrange_put_back` | Button | H, Backspace; the gamepad's X, Y | `arranging` | Hides it or shows it; puts it back as its document has it |
| `window_next`, `window_previous`, `window_close` | Button | Tab, Page up; the gamepad's bumpers and B | `arranging` | The next panel, the one before, and the end of it |

The three in `console` too work while the console hides the rest, and in `windows` and `arranging` while those do. A change to one is made in both
contexts, or the console opens by one key and closes by another.

A game puts one on an input of its own in `Game::Register`, where the shell's are already defined and
the player's settings are not yet read:

```cpp
Input::InputSystem &input = shell.Input();
input.SetDefaults("shell", input.Action("quicksave"), {{Input::Keys::F6}});
```

`SetDefaults` replaces the bindings, where `Bind` adds one. It is a default as the shell's own was: the
player's change stands over it, undoing that comes back to it, and it is not written to the settings.

The player changes one in the game's own screen, which lists `Bindings`, [listens](#listening-for-an-input)
and calls `Rebind`, `ResetBindings` and `Shell::SaveSettings`, or with the console's
[`bind`](#rebinding-from-the-console). The engine has no such screen. A higher context that binds a
key of the shell's takes it, so a screen should keep one input off two actions that are wanted together.

### Listening for an input

A screen that binds what the player presses calls `InputSystem::Listen`, then `TakeHeard` after each
poll until it gives an `Input::HeardInput`: the input, and for an axis which way it moved. The first
poll takes the readings as they stand. After it a key or button is heard as it goes down, and an axis
once it has moved past 0.6 of its travel, so what was held as listening began, or a throttle lever
left forward, is not heard until it has come back. The mouse is not listened to, since the pointer
works the screen.

While it listens, and for the poll that hears, every action reads nothing, the shell's among them, so
Escape can be the screen's way to cancel. What is still held as listening ends gives no press edge, so
the input heard does not also act where it is now bound. A screen that wants one device's inputs calls
`Listen` again when another's is heard, and `StopListening` gives up.

### The device in hand

`InputSystem::LastUsed` is the device the player last used: the keyboard and mouse as one, the gamepad,
or the joysticks. It starts as the keyboard and changes when a bound key or button of another goes down,
or a bound axis moves as far as [listening](#listening-for-an-input) would hear. A stick that drifts, a
lever resting at its end, a device plugged in or pulled out, a held input let go and the mouse's motion
change nothing.

### Rumble

What a [cue](cues.md) feels like in the hands is data, an `App::Shake` in `defs/shakes`, as what it sounds like is an
[event sound](audio.md#event-sounds):

```yaml
# defs/shakes/jolt.yaml
version: 1
cue: vehicle.jolt     # and every cue beneath it
low: 1.0              # the heavy motor, a thump, from 0 to 1
high: 0.5             # the light one, a buzz
seconds: 0.06         # held so long, and then
fadeSeconds: 0.2      # fading away over this; each 10 s at most
swell: {by: pull, least: 0.05, full: 80}  # its strength by one of the cue's values, as a sound's volume
```

`App::Rumble` answers each cue and adds up what is under way on each gamepad, to a motor's most, and then takes the
player's strength of it, the setting `pad.rumble` ([display settings](app-shell.md#display-settings)). A game sends
the cue and says whose hands it is in (`App::Game::Feels`), an `Input::PlayerDevice`: one gamepad of
[several](#several-players), or all the devices, a one-player game's and the default, which is the first gamepad while it is
the [device in hand](#the-device-in-hand). A player on the keyboard feels nothing. Neither does anyone while the window has
not the focus, nor once the world has stood still for a tenth of a second (`App::ShownSteps::seconds` giving 0, a game's
pause): what was under way is over, and does not come back.

`App::PadMotors` turns the motors, by the kernel's force feedback on the event device the gamepad is read through:

- **Which device** is GLFW's own record of it for the gamepad's number, so two of one model are never confused. GLFW's
  interface does not give it, so a few lines compiled into GLFW do (`source/external/glfw/JoystickPath.c`).
- **The right to** is the one GLFW reads it by: logind gives whoever sits at the machine a gamepad's event device to read and
  write (`70-uaccess.rules`). One that cannot be opened, or has no motors, is logged once, and the run goes on.
- **They stop with the run**, however it ends: the kernel stops and drops a file's effects as it is closed, a killed
  process's too. A run that hangs, or is a while writing its crash report, holds each for half a second at most, which is
  as long as one is asked for at a time.
- **No frame waits.** The devices are asked on a thread of their own, made when something first shakes, at most every 15 ms.
  An upload to a pad another program makes, as Steam's are, waits for that program; the newest levels are what
  it is given next.

The `app` suite has all above the device with a stand-in for it. The device's own cases make a gamepad (`/dev/uinput`),
and so are asked for by name. They need no window; the one with two of a model needs a display for GLFW, Xvfb's ([one Debug tree](build-and-gates.md#one-debug-tree)):

```bash
build/clang-debug/source/engine/app/jettison_app_tests -ns -tc='Pad device*' -tce='*two of one model*'
```

### MIDI

What is played on a piano, or any instrument that speaks MIDI, is not an action: a game judges when and how hard, so it is
given each message with its time (`Input::MidiInput`, `input/Midi.h`). A game that wants it makes one and takes what has come once a frame:

```cpp
Input::MidiInput midi;
midi.Open("MidiSport 4x4 MIDI 1"); // one of midi.Ports()
for (const Input::MidiMessage &message : midi.Take())
	if (const std::optional<Input::MidiNote> note = Input::NoteOf(message); note && note->on)
		Judge(note->key, note->strength, message.at);
```

- **A message** is its bytes, whole, as MIDI 1.0 has them, the port it came from and when it came. `NoteOf` reads a note struck or let
  go, with its strength, and `PedalOf` the sustain, sostenuto and soft pedals. All else is given too, an instrument's
  clock and its sign of life several times a second among it, so a game passes over what it does not know.
- **None is lost.** A thread of its own takes each as it comes and keeps it until `Take`, however long a frame is. The kernel
  holds 2000 for that thread; if ever it runs out, the log says so.
- **The time** is the kernel's as the instrument's bytes came in, by the steady clock, whenever the game looks. Of 5000
  messages, in each of nine runs, half were stamped within 0.6 µs of being sent, 99 in 100 within 4, and the worst of all 64 (2026-12-30, by a port of the test's own on a busy machine). Before that is
  the instrument's cable, which takes 0.96 ms over a message of three bytes, and USB, which is asked every millisecond.
  Where the music was then is [the mixer's to say](audio.md#the-time-of-a-note).
- **A port is kept by its name** through being unplugged and put back; one not there yet is taken up when it is.
  `Connected` says whether it is there. Keys held as one goes are let go by no message, so a game lets go of them
  itself. Two instruments of one model have the same names, and a name is both of them.
- **A performance is fed** with `Feed`, message by message, each with a time of its own, by a test or from a recording. A `MidiInput` touches
  nothing of the machine's until `Ports` or `Open`.
- **A machine with no MIDI** has no ports, and says so in a warning only as one is opened.

It is the kernel's sequencer, `/dev/snd/seq` ([why](decisions.md#ui-input-and-localisation)): every instrument by USB or a sound card, and
every program that plays MIDI by ALSA. A Bluetooth instrument that PipeWire alone has, or a program that has only JACK's MIDI, is not heard.
The [sound lab](sample-game.md#the-sound-lab) shows what comes, and sends.

### MIDI output

An instrument plays a part in the music, or other gear keeps in time with it, by `Input::MidiOutput` (`input/MidiOutput.h`). A game that wants it makes one for all its ports, and opens
only what the player has chosen: a real instrument sounds in the room it stands in.

```cpp
Input::MidiOutput output;
const std::uint32_t bass = output.Open("MidiSport 4x4 MIDI 2"); // one of output.Ports()
output.SetPart(bass, {{0.0, {0xC0, 32}}, {0.0, {0x90, 40, 90}}, {0.75, {0x80, 40, 64}}}); // places in crotchets
output.SendClock(bass, true);
output.SetDelay(bass, -5ms);  // the player's to turn: this one sounds late
output.Update(music);         // once a frame, a Time::MusicClock, or follower.Music()
```

- **It goes at its time, not a frame's.** The kernel is given what is to come two seconds ahead and sends each message itself, so a frame of less than that makes nothing late.
- **The music is whoever's leads**: the engine's own `MusicClock`, or a `MidiFollower`'s.
- **What is no longer right is taken back**, as the music stops, jumps or changes tempo, a delay is turned or a part is another, and what is right is given instead; but not what is due within 10 ms, which goes as it
  was, or longer where that took longer to work out: past three tries in a frame, what was given goes on and the next frame tries again. After a frame of more than the two seconds, what was missed is not made up for: the gear is told anew where the music is. As it stops or jumps, what sounds is let go, pedals too. As it begins or jumps, the last of each controller, programme, channel pressure and bend before that place is sent first, so that the part sounds as if played from its start.
- **The clock** is 24 ticks a crotchet, with a start at the music's beginning and a stop as it stands. From any other place it is a song position and a continue. That counts in semiquavers, so gear goes on from the next one, and is at
  most 4096 crotchets.
- **`Send`** gives one message at a time of its own, which is never taken back. A [system exclusive message](#system-exclusive-messages) goes by `SendExclusive`.
- **One port goes both ways**: a piano is listened to and played on at once by its one USB port. Of the clock alone it is one way: `SendClock` throws, and says why, for a port whose clock is followed, and `MidiFollower` for one that is sent ours, since gear may send it back and the music would follow itself. Only the port's name counts: a loop by way of another port is the player's to undo.
- **What an instrument sends back cannot be told from what is played on it.** MIDI has no word for where a message is from. Few pianos do it, but gear set to echo, or to MIDI thru, does, and so do two ports joined by a cable: a game then sees each note it sent as a message like any other, a few milliseconds later, with the same bytes.
  A game that judges what is played can pass over what `Tell` told it of just before, and so loses a player's own note that is the same key at the same moment. And a key that the player and the part both hold is let go by either's release.
- **A port is kept by its name**, as an input's is: one plugged back in starts anew where the music is.
- **No note is left sounding**, and gear that follows is told to stop, as a part or the output ends, or as the program does: by a crash, an abort, or SIGINT, SIGTERM or SIGHUP ([how](runtime.md#crash-reports)). `kill -9`, or the power going, leaves what was
  struck sounding, and its pedal down, until the instrument is told otherwise or turned off.
- **What has gone is told**, for a game to show or record, by `Tell`: each message, at the `Update` after its time.
- **For a test**, `MidiOutput` made with a function gives that each message instead and touches nothing of the machine's.

How late a tick is at 120 a minute, in milliseconds, over five minutes of each, by [a benchmark](build-and-gates.md#benchmark), since it is the machine's to say and no suite's: a debug build on a busy machine, 60 frames a second and slower, to a port of the suite's own (2026-12-30). An instrument's cable and USB come after, and are not in it:

| Clock | Late by: middle | Spread (root mean square) | Least to most | From one tick to the next out by: middle | 99 in 100 | Most |
| --- | --- | --- | --- | --- | --- | --- |
| The engine's | 0.08 | 0.05 | -0.03 to 0.24 | 0.03 | 0.13 | 0.20 |
| Another's that is followed, spread by 1 | 0.09 | 0.23 | -0.67 to 0.86 | 0.03 | 0.14 | 0.43 |

The best gear's own is 0.00 at a sample's fineness, by [an Innerclock Sync-Gen](https://www.innerclocksystems.com/litmus), and a Pioneer Squid's at most 0.30; by [one test of programs](https://simntonic.com/blogs/blog/how-much-does-u-sync-2-0-reduce-your-daw-s-midi-clock-jitter), by
USB, their spread is 0.04 at the best, 1 in the middle and 5 at the worst. The kernel looks at what is due each 0.16 ms, its finest, which is most of ours.

### System exclusive messages

What an instrument has in its memory, and what its knobs and buttons do, is got at by its maker's own messages, of any length, from `F0` to `F7`:

```cpp
output.SetPace(port, {.piece = 28, .every = 8960us, .between = 50ms}); // the first two are a cable's own
const std::uint64_t dump = output.SendExclusive(port, std::move(bytes),
	[](Input::MidiEnd how, auto when) { /* Gone, Stopped or Lost, by an Update */ });
output.Progress(dump); // how many bytes have gone, for a bar
```

- **It changes what an instrument has stored**, and nothing takes that back. A game sends one only as the player asks for it, to the port the player chose.
- **It goes in pieces, at a pace.** An instrument's cable takes 3125 bytes a second, 256 KiB in 84 seconds, and [what does not fit in the kernel's 4 KiB for a port is lost with no word of it](decisions.md#ui-input-and-localisation). A piece is at most 1024 bytes. Gear by USB alone
  takes more at a time than a cable; old gear wants a rest between messages, which is `between`.
- **A frame does not wait for it.** The kernel is given half a second of it ahead: an `Update` takes 0.05 ms in the middle with a dump under way and 0.02 without, in a debug build (2027-01-02).
- **The clock goes through it**, between its pieces, as MIDI lets it and nothing else: a tick of 24 a crotchet at 120 is late by what it is without, 0.08 ms in the middle, by [the benchmark](build-and-gates.md#benchmark). Notes wait for its end, and a part that would wait longer than
  50 ms stands until then and is taken up where the music is.
- **It is never left open**, or an instrument would take what comes next for its rest: it is ended with `F7` as it is stopped, as the output or the program ends, by a crash too, and as a port that went half way through comes back.
- **One that comes** is a `MidiMessage` like any other, whole; `MidiInput::Coming` says how much there is of one that has not ended.

### Asking an instrument

An answer has nothing in it that says what it answers, so `Input::MidiExchange` (`input/MidiExchange.h`) asks one question at a time at each port, over a `MidiInput` and a `MidiOutput` it is given:

```cpp
exchange.Ask({.port = port, .message = ask, .last = {0xF0, 0x7D, 0x02}, .more = {}, .wait = 1s, .tries = 2},
	replied); // told of each answer, or that none came
output.Update(music);
exchange.Update(now); // after the output's
```

- **The asker says how the answers begin**: those that end the question, and those after which more come, since one question may bring a stream of messages and then one that says it is over. `FF` stands for any byte, as a device's number.
- **The time runs from the last byte**, of the question or of what comes, so an answer may take as long as it likes: one bank of a Korg Triton is a message of 79,004 bytes and 25 seconds. `Coming` says how much there is so far. A question is asked again only while no answer has come. That nothing came is an ordinary outcome, and apart from a port that went.
- **What fits no question is told to all**: a knob turned at the instrument, a note, an answer that came too late.
- **A system exclusive message by the exchange's `Send` has its turn among the questions**, so that what comes of it is not taken for an answer to one. A note goes at once.

[Mods have both](midi-mods.md) by their scripts.

### Following another's clock

A drum machine or a sequencer leads by a MIDI clock: 24 ticks a crotchet, with start, stop, continue and song position. `Input::MidiFollower` (`input/MidiFollower.h`)
makes of one port's a tempo and a place in the music, a [`Time::MusicClock`](audio.md#the-time-of-a-note), by which a note is judged, a sound given its time or [recorded music played](audio.md#music-by-a-clock) as by the game's own:

```cpp
Input::MidiFollower follower{midi, "MidiSport 4x4 MIDI 2", Input::WhenLost::Stop};
const auto now = std::chrono::steady_clock::now(); // before the Take
for (const Input::MidiMessage &message : midi.Take())
	follower.Hear(message);
follower.Update(now);
follower.Music().TimeOf(16.0); // when the 17th crotchet will be, once it was started
```

- **One tempo of many ticks.** A line is fitted to them: at first to all there have been, and from two crotchets on it is a phase-locked loop of the second order. It is
  `Locked` from half a crotchet on.
- **A tick far off the line is left out until three say why**: ticks were lost, and are counted, or the tempo has changed, and the line is laid anew from where it did.
- **The music never jumps for it.** It goes a little faster or slower and is where the clock has it within a semiquaver or two. It jumps by what it is told alone: the first tick after a start is its beginning, after
  a continue the tick after the last before the stop, and after a song position that place, as MIDI 1.0 has them. `PlaceAt` is nothing until then; the tempo is known before, from gear that ticks as it stands.
- **No tick for half a second**, by its fault or the cable's, is warned of once. `WhenLost::GoOn` keeps the last tempo, and as ticks come again counts those there would have been, so that it is on the beat
  still if the gear kept its tempo; `WhenLost::Stop` stands until a start or a continue. Gear that was stopped first may be silent.
- **A port that is followed is not led**: [sending](#midi-output) its clock back to it is refused, while notes may be. Other gear is kept in time with it by a port of its own.

How far the music is from the gear's own, by the suite, in milliseconds, over eight runs of 2000 ticks at 120 a minute (2026-12-30):

| What is fed | Mostly (root mean square) | At worst |
| --- | --- | --- |
| Even ticks | 0.00 | 0.00 |
| A sequencer's, each up to 0.3 out (the [worst sent by a Pioneer Squid](https://www.innerclocksystems.com/litmus)) | 0.04 | 0.14 |
| The same by USB, which asks each millisecond and so is half of one late | 0.50 | 0.78 |
| A computer's, spread by 1 ([the middle of 15 programs](https://simntonic.com/blogs/blog/how-much-does-u-sync-2-0-reduce-your-daw-s-midi-clock-jitter)) | 0.24 | 0.95 |
| A computer's, spread by 2.1 | 0.50 | 2.0 |
| A computer's, spread by 5, the worst of them | 1.2 | 4.8 |
| Ten ticks lost, up to six in a row, by USB; of a computer's, 1; and 2.1 | 0.51; 0.24; 0.50 | 0.78; 0.95; 2.0 |

A change of tempo, by USB and of a computer's with 1 ms, in the time it takes and two crotchets after; from then on it is as above but for the longer ones, 1.2 and 1.9 at worst:

| Tempo | At worst, by USB | At worst, a computer's |
| --- | --- | --- |
| At once, 120 to 125 | 3.6 | 4.5 |
| At once, 120 to 140 | 8.1 | 10 |
| At once, 140 to 100 | 29 | 30 |
| At once, 60 to 120 | 31 | 32 |
| At once, 120 to 60 | 124 | 125 |
| In 4 crotchets, 100 to 140 | 4.5 | 6.8 |
| In 16 crotchets, 100 to 140 | 2.9 | 4.6 |
| In 64 crotchets, 140 to 100 | 1.4 | 3.4 |

At a steady tempo the music's speed strays by 0.14 % by USB and 0.5 % by a computer's, at worst: 2 and 8 cents, were a recording to be played by it.

What it cannot do: half the tempo at once looks like lost ticks until the third, so the music is ahead by then. A tick lost in the first half crotchet is not seen, and leaves the music one behind until the next start.
Gear that ticks only once it is started has no tempo at its first tick, and the music stands until the second.

### Bindings as settings

Bindings are written as text, which is what the settings file and the console's `bind` hold:

| Text | Means |
| --- | --- |
| `Key.W` | The W key. |
| `Key.W/Key.S` | W positive, S negative: an axis from two keys. |
| `GamepadAxis.LeftY*-1~0.15` | The left stick's Y, scaled by -1, with a dead zone of 0.15. |
| `y:MouseAxis.Y*0.5` | The vector's y component, from the cursor's vertical motion at half scale. |
| `Joystick2.Axis2` | The second joystick's axis 2: joysticks count from 1 in text, their axes and buttons from 0. |
| `Key.Up/Key.Down, Joystick2.Axis2` | Two bindings of one action, separated by a comma. |

`SaveBindings` writes only the overrides, under `input.<context>.<action>` in the user's settings,
so a default changed in a later version still reaches a player who never touched it. An action reset
to its defaults (`ResetBindings`, the console's `unbind`) is taken out of the settings, so it stays
reset on the next load. `LoadBindings` applies nothing if any key fails to read, and names the key
that failed.

A binding names a joystick by number, but GLFW's slot numbers change as devices are plugged in.
`Input::JoystickMap` (`input/Joysticks.h`) fixes that: a number the player has bound is named
after the GUID of the device that answered to it then, under `input.devices.joystick<N>`. From then
on that number is that device wherever it is plugged in. Numbers no name claims take the unclaimed
devices in slot order, which with nothing named is GLFW's own order. Two devices of the same model
share a GUID; a name then takes the first of them still free.

### The game UI

`Ui::UiSystem` (`ui/UiSystem.h`) is RmlUi with what RmlUi cannot keep by itself: the adapters that
read its files through the VFS, log and translate through the engine and draw into the overlay; data
models bound by reflection; and the generational `DocumentHandle`, as a closed document's pointer
dangles. The rest is RmlUi's own interface, reached through `UiSystem::Context` by the shell, which
gives it the window's input, and by a game. RmlUi is one library-wide instance, so a process has
one `UiSystem` at a time; a second throws `std::logic_error`. It runs on the main
thread, in the presentation phase. Its messages go to the log under the `ui` category, and its
warnings and errors are counted as problems.

Documents, stylesheets, templates, fonts and images are all read through the
[virtual file system](files-and-mods.md). A mod's mount over the base therefore restyles a screen
by shadowing its stylesheet, with no code, or changes it with a `<name>.patch.rcss` beside it, which
is appended after the stylesheet below it so its rules win
([layering](files-and-mods.md#layering-definitions)). Mods are mounted before the UI is made, as
the shell mounts them; a file changed under a mount already there is read again in development
([reloading](#reloading-and-the-debugger)). Fonts are FreeType's, one build that RmlUi's font engine
and ImGui's rasteriser (`imgui_freetype`) both link. The shell loads
Roboto Medium, Roboto Italic and Hack, with Droid Sans as the fallback face for any glyph the others
lack (`UiSystem::LoadFont`, which checks a face's file, as the dev tools do theirs, before
FreeType reads it: [what a loader checks](files-and-mods.md#what-a-loader-checks)). RmlUi picks a
face by family and style, the nearest weight within the
style, and gives a style its family has no face of none at all: its text draws as nothing, and the
fallback does not fill in, since that is per glyph within a face. Roboto Italic is there for `em`;
RmlUi logs each text it lays out with no face, naming the element and the face it asked for, which
counts as a problem.

**A game's fonts.** The engine's faces cover Latin, Greek and Cyrillic, and no Chinese, Japanese or
Korean. A game whose tables need another script ships the face itself: every `.ttf` and `.otf`
under `fonts/` in its content or a mod is loaded as a fallback face after Droid Sans, in path order
(`UiSystem::LoadFallbackFonts`, from the mount above the engine's; `App::LoadShellFonts` loads the
engine's faces and then these, as the shell does and a game's own UI tests can), so RmlUi draws a character
the document's own family lacks from the first of them that has it. A document names no game
face: it keeps its family, and the fallback fills in. For Manifest's Japanese table that is a Noto
Sans JP subset of Manifest's, whose licence travels with the game, not the engine. A character no face loaded has would draw as
a box, RmlUi's replacement, and RmlUi says nothing; the UI therefore reads each face's characters
as it loads it (FreeType, RmlUi's own) and checks every text RmlUi reads against them, data views'
included. Such a character is logged once, with the language it was read in, and counted as a
problem, so the smoke test fails on it:

```text
No font loaded has U+65E5 '日', which the 'ja' text draws as a box: a game ships a face for it under fonts/
```

The dev tools' ImGui faces are not checked: developer text stays English.

**Drawing.** RmlUi's compiled geometry stays in the UI and is copied into a `Render::Overlay`
(`render/Overlay.h`) each time it is drawn. The overlay is a plain draw list: vertices in the
frame's pixels, indices, and draws with a translation, a scissor, an optional transform and a clip
mask (below). Textures
(a font's glyph atlas, an image) are held by identifiers the overlay never gives out twice, so a
draw cannot name a removed texture's successor. Because the overlay names no device and no UI
library, the UI's suite reads what a document drew with no GPU. The renderer draws the overlay in
the output pass, after the tonemap and the fade and before the dev tools
(`vulkan/OverlayRenderer.h`, and [rendering](rendering.md) for the pass). It writes the overlay into
the frame slot's buffers, uploads a texture the first time a draw names it, and releases its copy
once the overlay no longer holds it and the frames in flight are done with it.

Colours arrive as a stylesheet gives them: encoded sRGB, with alpha premultiplied. They are
multiplied and filtered as encoded, as a browser does. On an sRGB swapchain the fragment shader
decodes the colour before it is written, so blending happens in linear light; a browser blends the
encoded values, which leaves the half-covered edge of light text on dark a little brighter here.

**Layers, filters and gradients.** RmlUi draws an element's `filter` and `mask-image`, a
`backdrop-filter` and a blurred `box-shadow` through layers: its render interface pushes a layer,
draws into it, and composites it onto the one below through filters. These are operations of the
overlay's draw list (`Render::OverlayOperation`): a layer is numbered as it is pushed, layer 0 being
the frame; a composite names its two layers and a run of `Render::OverlayFilter`s and is clipped
to the scissor and the clip mask; a layer saved as a texture (a box shadow's, which RmlUi makes once
and keeps) is a texture with no texels, which the renderer makes; and a layer saved as a mask is what
a mask image's filter multiplies by. CSS's filter functions are drawn: `opacity`, `blur`,
`drop-shadow`, and `brightness`, `contrast`, `invert`, `grayscale`, `sepia`, `hue-rotate` and
`saturate` as the Filter Effects spec's colour matrices, applied to the encoded colour as a browser
applies them; a blur is a Gaussian in the frame's light, as the blending is. A gradient decorator
(`linear-gradient`, `radial-gradient`, `conic-gradient` and their `repeating-` forms) is a draw
coloured by a `Render::OverlayGradient`, its stops mixed as encoded; a decorator's own
`shader(...)` is logged and draws nothing. In a frame whose overlay has layers the output pass
draws the scene into a base target of the overlay's own, each layer is a target the frame's size,
and a composite runs its filters between three more, each step a full-screen triangle within the
scissor; the base is copied into the swapchain image at the end, and the dev tools are drawn over it
there. The overlay orders its targets with a barrier between each rendering and the next, since the
pass list orders the output pass as a whole. At most
`Render::kMaxOverlayLayers` (8) are pushed at once; one past them is logged and drawn in the layer
under it. The test content's `ui/effects.rml` is the `ui-effects` reference view.

**Clipping.** RmlUi clips an element's overflow by the scissor where a rectangle holds it, and by a
clip mask where one cannot: an element with a rounded border, or a transformed one, whose scissor
would be projected elsewhere. A transformed element is clipped by its mask only when content in its
flow overflows it; an absolutely positioned child alone does not make it clip. The mask is a stencil
the output pass holds for the UI alone (`ui-stencil`, or one of [as many samples](#the-game-ui) as the UI is drawn at, at the swapchain's size,
`S8_UINT` where the device has it and a depth format's stencil where not, [chosen with the device's
capabilities](rendering.md#the-device-and-its-capabilities)), cleared to 0 as the pass begins. A mask
draw (`Render::OverlayMask`) writes the stencil and no colour: `Set` clears it and writes 1 inside
its geometry, `SetInverse` clears it to 1 and writes 0, and `Intersect` raises by
one what holds the current value inside its geometry, so each nested clip is a value higher. A draw
under the mask is drawn where the stencil holds the value the last mask draw left, and the scissor
still applies. The mask itself is written over the whole frame, not through the scissor: RmlUi keeps
a mask while the scissor changes, so a sibling under a wider scissor reuses one written under a
narrower one. The dev tools are drawn after the overlay in the same rendering, since a second one
loading what the first stored would need a barrier between them; ImGui's pipelines declare the
stencil and do not test it. The test content's `ui/clip-masks.rml`, shown with the console's
`document`, is the `clip-masks` reference view.

**Edges.** A curve, a slope or an end that stops partway through a pixel is blended with whatever is behind it (J245). The overlay, its layers and its clip mask have four samples a pixel: two shapes that share an edge share
the samples between them, so there is no line between a border and what it holds, and what a mask cuts is cut by samples too, at any angle and in a mirror. What lies along the pixels, text and pictures among it, is the same to the
byte as with one. How a frame with any UI is drawn: the scene into the base, as with layers; the base laid under the draws in the target of four samples; and that, resolved in linear light, in the swapchain's image. One with none is as it was.
A gradient's hard edge, as an arc's and a sweep's, is no edge of a triangle, so the shader mixes it across the pixel it goes through.

- **It costs** 0.075 ms of the output pass at 2560x1440 on an RTX 5070 Ti, whatever the UI has: 0.157 ms with the test mod's wings up in place of 0.082, and with no UI 0.038 as before (2027-01-02, Release). Eight samples cost 0.184 ms, and looked the same enlarged six times.
  It holds 88 MB of the card's memory there, and each layer 59 MB in place of 15.
- **`render.smoothUi`** turns it off, or `--no-smooth-ui`; the next start has it. On a CPU it is on only where `--smooth-ui` asks, since [the shell's lavapipe](faults-of-others.md#drivers-and-tools-gone-round) does not draw it, so the reference views are without it. A screen in the world has it as the window does.
- **The tests** of the edges, `OverlayRenderer: …` in `render`, are therefore run on a card, by the gate [as it tries the views](build-and-gates.md#tried-on-the-cards) or by hand: `JETTISON_PROBE_GPU=5070 jettison_render_tests -tc='OverlayRenderer:*'`.
- **RmlUi is patched** for it ([why](faults-of-others.md#libraries-patched)): a round corner is round whatever the border's width, and a glow is laid under its box and not in one picture with it.

**What glides.** A property that `data-style-…` sets, and the `value` of a `progress`, go to a new value by the element's own `transition`, and with none are there at once. The attribute, and so what a rule or a script reads, is the true value
all along. A glide that has ended asks for nothing: the frames after it draw the same list. An end that fills moves by parts of a pixel, the picture it uncovers staying where it is.

**Images.** A document's image (`<img src>`) is read and decoded on the I/O worker by the
[resource manager](files-and-mods.md#resources) the shell gives the UI, which registers the loader
(`UiSystem`'s last argument). RmlUi asks for an image's texture once a path, as the first element
that uses it lays out, and keeps the size it is given for every element that shares it: an `img`, a
sprite of a sprite sheet and a decorator. So the size is read from the head of the file then, on the
main thread (`Render::ImageSize`), from the whole of it only where the head does not hold it, and RmlUi is given a texture of its own that draws nothing until
`UiSystem::Update` finds the decoded texels arrived, and then draws them, with no element laid out
again. Only the top level is decoded (`Render::DecodeImageTopLevel`): the overlay draws an image at
its own size, with no mip chain. One that is missing, or that stb_image cannot read, is logged once
and counted as a problem, and its element stays blank, the document read again included. A UI made
with no resource manager, as a suite's is, decodes every image on the main thread, as the document
lays out. An image whose file changed size between the two reads has its surface's documents read
again, since RmlUi keeps a sprite's coordinates with its document.

A PNG under `ui/` is the UI's own: the cook copies it as it is, with no map word asked of its name, where every other becomes a texture of the world's.

The loads are the resource manager's, so `ResourceManager::Loading` counts them, and a captured
frame waits for a screen's images as it waits for a scene's models: a run with `--frame-step` (the
reference views) holds its clocks while anything loads and settles a load in the next frame's
`resource.update`, so the frame an image appears on is set by the frame count, and the screenshot
is taken after a run of frames with nothing loading.

### A document on a screen

A document can be shown on a model in the world instead of over the frame ([a screen in the
world](rendering.md#a-screen-in-the-world)). `UiSystem::CreateScreen(width, height)` makes the screen,
`CreateDataModel(name, screen)` and `LoadDocument(path, screen)` put a model and a document on it, and
`DestroyScreen` takes them all with it:

```cpp
const Scene::ScreenHandle screen = ui.CreateScreen(780, 360);
ui.CreateDataModel("flight", screen).Bind("speed", &m_speed);
ui.Show(ui.LoadDocument("ui/flight.rml", screen));
registry.emplace<Scene::ScreensComponent>(cockpit, Scene::ScreensComponent{{{"left", screen, 1.0f}}});
```

It is the same RmlUi: the fonts, the language, the theme, `<key>` and the reload reach every screen.
What is a screen's own:

- **A context, so its data models.** Two screens that show one reading each need a model made for
  them, bound to the same value, and `Changed` on both.
- **A size in pixels** that is the document's `100%`, with 1dp to a pixel, whatever the window is.
- **Layout when something asks for it:** a model's change, a document shown, an animation, an image
  arriving, the language, the theme, a key or a reload. One whose drawing comes out the same is not
  drawn again, and one at rest costs neither layout nor drawing.
- **No input.** The mouse, the keys and focus are the frame's documents'.

**Type that can be read.** Type has the size on the player's screen that the display's size there gives it, so
it is chosen from that. Measured on the test content's `ui/screen-text.rml`, a document of 780 x 360, on
a display 320 pixels wide in a 1920 x 1080 frame and 427 in a 2560 x 1440 one, seen square on
(captures at their own scale, 2026-12-13):

| Document's font | On 1080p | On 1440p | Capitals on a 24-inch monitor | Read |
| --- | --- | --- | --- | --- |
| 39 px | 16 px | 21 px | 3.1 mm | At once: main figures, labels read in flight |
| 29 px | 12 px | 16 px | 2.3 mm | Easily: the floor for secondary labels |
| 24 px | 10 px | 13 px | 1.9 mm | Clear |
| 20 px | 8 px | 11 px | 1.6 mm | The smallest still clear at 1080p |
| 17 px | 7 px | 9 px | 1.4 mm | Clear at 1440p; letters close up at 1080p |
| 14 px | 6 px | 8 px | 1.1 mm | Guessed at on 1080p, with care on 1440p |

The pixels hold down to about 8 of font size; what the eye needs at 65 cm, capitals of about 3 mm, comes
first on a 24-inch monitor, and 1440p makes type sharper there, not larger. A display at an angle needs
more.

### A view in a document

A document over the frame shows what a camera sees, an item turning in a panel say, by an image whose source is
`screen:` and a name. `UiSystem::NameScreen(name, screen)` says which screen that is, one that a camera of the scene is
[drawn onto](rendering.md#views):

```cpp
const Scene::ScreenHandle screen = ui.CreateScreen(306, 408);
registry.emplace<Scene::ScreenCameraComponent>(camera, Scene::ScreenCameraComponent{.screen = screen, .rate = 0.0f});
ui.NameScreen("item", screen); // <img src="screen:item"/>
```

- **The size.** The image is as large as the screen, unless the style says; a name given to a screen of another size has the
  documents that show it read again, as an image that arrives does. It is not made smaller by levels, so a screen near the panel's
  size is sharpest and cheapest.
- **Any screen will do**, a film's or a document's too. One that is gone, or a name not given yet, shows nothing.
- **Over the frame only.** A document on a screen that asks for one shows nothing there, so no screen shows itself.
- **The item is the scene's**, lit and placed out of the player's sight. `source/test/content/scene/item.yaml` has a figure so,
  and `ui/item.rml` the panel.

### A mod's own screens

A [script](scripts.md#a-screen-of-the-mods-own) opens documents of its mod's. `UiSystem` keeps them apart, whoever asks:

- **A context a mod.** RmlUi shares data models, and names, within a context, so each mod has one, drawn into the frame's
  overlay under the game's own documents. It sees no data model but its scripts' and, to read alone,
  [what the game publishes](#a-hud-mod-with-no-code).
- **A game played on a document,** and not in a scene, loads that one as `LoadDocument(path, UiSystem::kBehindMods)`, its data
  model made with the same, or it would cover every mod's window and panel. It has the mouse where nothing is over it,
  and never the keyboard. The game's menus stay over the mods as they are.
- **Files of its own.** RmlUi keeps stylesheets, templates and pictures by path for every context at once. A mod's paths
  are therefore known to it with the mod before them (`@copper/ui/bids.rcss`), and are read from the mod's own files over
  the engine's and the game's, never another mod's nor the player's. A template is refused, since RmlUi has one table of
  them by name and a mod's would take the place of the game's; so are `data-rml`, a `screen:` image and a font.
- **Bounded.** A mod whose documents make more than 20,000 elements in one update has them closed.

**Who opened a window settles whether it has the keyboard.**

- *Opened by the player,* it has the keyboard at once, in the field its document marks `autofocus`: from a press in one of
  the mod's own windows, from the console, or at an event the game says was the player's asking
  (`App::Game::AskedByPlayer`). The script cannot say so for itself.
- *Opened by itself,* it is shown and waits, with a small sign naming the key, unless the player [lets that mod's windows take the keyboard](files-and-mods.md#how-far-a-mod-may-go). The player goes to it by a click or by
  `take_window`; the same action, or a click on the game, gives the keyboard back.
- *One that waits goes on waiting* beside another of its mod's that has the keyboard: as that one is read again, in
  another language say, it has its place and the keyboard as before, and as it closes the keyboard is the game's again.
- *What is held* as the keyboard passes, either way, does nothing until it is let go and pressed anew: no letters in a
  field from the key a player walks by, and no figure that walks on.
- *While it has the keyboard* the game hears no key or gamepad button (the opaque context `windows`). Tab, the arrows and a
  gamepad go from the first field to the rows and back, though the stylesheet says nothing of it.

`back` closes the front window, whatever its mod does, and for two seconds that mod opens none by itself. A gamepad's B
closes the one that has the keyboard.

**A known limit:** a mod's picture that lets the mouse through can lie over another mod's button. Mods are not guarded from
covering each other: the player chooses which to have.

### Tabs

RmlUi's own `tabset` does, with the look of `ui/base.rcss`: one `tab` and one `panel` after another, of which the first is in use as the document opens.

```xml
<tabset>
	<tab>Sounds</tab> <panel> ... </panel>
	<tab>Edit</tab>   <panel> ... </panel>
</tabset>
```

- **By the keys and a gamepad** a tab is a stop like a button: the arrows go along the row and down into what it shows, and Enter, Space or the pad's button that chooses takes the one it is on.
- **Give `panel` a height**, or the window grows and shrinks from one tab to the next.
- **A program** presses one by its `id` as a player does, and is told which is in use (`ElementInfo::chosen`).
- **Only what is under the tab in use is drawn**; the rest keeps what was typed in it.

A **fader** is `<input type="range" min="0" max="127" step="1" data-value="cutoff"/>`, moved by the mouse or by the left and right arrows while it has the keys. `source/test/mods/synth` has both.

### Panels on the HUD

A panel is a document that lies over the game and takes no input. The player puts each where they like: F8, or a game's menu by
`App::Shell::ArrangePanels`, outlines them all with their names, to be dragged, sized by a corner, hidden and put back. A
gamepad and the keys do the same, and so does the console's `panels`.

- **A mod's** is opened by its [script](scripts.md#a-screen-of-the-mods-own) in the place `panel`. It is drawn under every
  window, in a context apart (`UiSystem::OpenPanel`), so neither the mouse nor the keyboard reaches it whatever its stylesheet says.
- **The game's,** where it allows it: `App::Shell::AllowPanel(document)`. The game goes on showing and hiding it. One the player
  has hidden stays hidden and takes no mouse, and its room is another's.
- **A panel is its document's body,** as large as what it shows, up to the room there is, and as small again once it shows less. `ui/base.rcss` makes a body the size of the frame, so a
  panel's stylesheet gives it a width and a place of its own, and a colour by the class `panel`:

```xml
<style> body { right: 24dp; top: 96dp; width: 220dp; height: auto; } </style>
<body data-model="loot" class="panel"> ... </body>
```

- **Where one stands** is the player's setting, by its document (`panels.` in `settings.yaml`), and is there when the mod
  opens it again. It is kept as a share of the room left beside the panel, so one at an edge stays at the edge, and every one is
  whole on the screen, at any size of the frame and of the interface. A size is in dp. One never moved stands where its document has it.
  It is written once a drag has ended, or as the run does.
- **The game says where on the screen they may stand:** `UiSystem::SetPanelRoom`, in shares of the frame, all of it unless
  it is called. A game whose readings are on a cabin's screens gives mods a [screen](#a-document-on-a-screen) instead
  (`Shell::GiveModsPlace`), and no one drags those.

While the panels are arranged the game hears no key (the opaque context `arranging`), and a mod's window the player asks for ends it.

### A HUD mod with no code

A game publishes values for any mod to show, and a mod shows them by a document and a small file that names it, with no script
and nothing for the game to grant. The engine's example is a speedometer, `source/test/mods/gauge`, over the ground sample:

```text
mods/gauge/mod.yaml                   name: Speedometer, side: client
mods/gauge/ui/panels/speed.yaml       version: 1
                                      document: ui/gauge/speed.rml
mods/gauge/ui/gauge/speed.rml         <body data-model="game" class="panel"> ... {{speed.now | decimal(0)}} km/h
```

- **For a mod's author.** `<game> --describe` lists what the game publishes, each value with its type and a line on what it is. Every document
  of every mod, a script's too, reads them by `data-model="game"`, and none can write one. A document has one model on an element,
  so a script's document names `game` on a part of its own beside the script's.
- **The file** in `ui/panels/` (`App.PanelDefinition`) is apart from `defs/`, which is the world's, so that a mod for the client alone may have it.
  Its panel is on the HUD, [the player's to arrange](#panels-on-the-hud), or in a `place` the game gives by that name, once it is given. A mod has 16 at most.
- **Each is followed as it is saved,** where the program reloads its content: changed, added or taken away. One that cannot be read, or whose document is the game's or
  another mod's, is logged by its mod and file and left out, and the rest go on; it is tried again once it or its document changes. The console's `mod_screens` says
  how each stands.
- **For a game.** `Game::Publish` binds what it is content for every player to have on the screen, by address as a
  [data model](#data-models-the-screen-and-the-simulation)'s values are, and `Ui::Published::Changed(name)` says that one has moved:

```cpp
void MyGame::Publish(Ui::Published &values)
{
	values.Bind("speed", &m_shownSpeed, "How fast the vehicle driven goes, in kilometres an hour");
}
```

Choose them early, as players build on what they are given. A value published is published with every field it has.

How an author makes one, step by step, is in [making a HUD mod](hud-mods.md).

#### The forms of what is published

Three forms let a display of a mod's move, and say when it matters, with no code. A game's own documents and data models have them too.

| What | In the game | What a document reads |
| --- | --- | --- |
| A value and its bounds | `Ui::Amount{now, least, most}` | `health.now`, `health.least`, `health.most`, and `health.share`: 0 at the least, 1 at the most |
| A wait | `Ui::Wait{began, ends}` | `dash.left`, the seconds left, and `dash.share`: 1 as it begins, 0 as it ends or with none |
| A list whose rows have a name that stays | A `std::vector` of a type with a text field `id` | `abilities.dash.wait.left`, wherever the row is; `abilities.dash` by itself is whether it is there |

- **A wait is told once.** Its two times are of the game's clock, which is the world's, as far as it is shown (`Snapshot::time`). A document that reads one is brought up to date each frame while it runs, and costs nothing once it has ended. It stands
  as the world does. A program without the shell tells the clock itself, by `UiSystem::SetGameTime`.
- **A row that is not there** is nothing, 0 and false, and so is each field of it. A field that its type has not is a mistake, and the log says which there are.
- **An `id`** is said in a document as it is, so it is made of letters, digits and underscores, begins with a letter, and is not `size`. It is not shown: a name the player reads is another field.
- **Lists apart.** What changes is told by the name bound, so a list with a wait that runs is read whole each frame. Keep waits out of a long list that seldom changes.

#### Rules in a document

An element's `data-rule-<class>` gives it the class while an expression is so, by one mark or two, for a least time, with a sound as it turns on: [how they are written](hud-mods.md#rules-in-a-document). Any document has them, a game's own
too. They are data views of RmlUi's (`ui/src/Rules.h`), and the expressions are RmlUi's own.

- **Looked at when told.** A rule is worked out again as a value it names is told of (`Changed`), while a wait it reads runs, and while its least time holds it; at no other time. A hundred rules at rest cost nothing that could be measured, and one
  that is told 0.4 µs, so a hundred told in one frame 40 µs, shown or in a group that is hidden (2027-01-02, a Debug build on a busy machine; `jettison_ui_tests -tc='Rules benchmark*' --no-skip`).
- **How one stands is kept by its document, its text and the `id` of the row it is about,** not by its element. It so outlives a row's move and the document read again, for a language or as it is saved.
- **Checked as the document loads,** each name and field by its type, whether or not the row is there. One refused is told of by `UiSystem::RefusedRules`, and the screen of the mods has it.
- **`UiSystem::SetSounds`** says what plays their sounds. The shell plays them on the `ui` bus, each once a frame however many rows turned.
- **500 a document** (`kMaxRules`) bounds what a list of rules repeated by another can cost a frame.

#### Pieces for a display

Every document has three functions of the engine's (`ui/src/Shapes.cpp`), `arc`, `sweep` and `along`, which make a share or a place in a list into the text of a `mask-image`, a `decorator` and a `transform`; and `ui/hud.rcss` has a few boxes to use them on
([how](hud-mods.md#bars-sweeps-and-arcs)). They add no pass: a ring and its mask, a gradient and a transform are drawn already. What an arc is of is the author's, so a ring, a picture or a list may all be cut by one.

The model `mods` is the same for [what mods publish for each other](scripts.md#what-a-library-tells-and-publishes), and may be read before there is anything in it.

### Data models: the screen and the simulation

A document never reads the world. It reads a data model (`ui/DataModel.h`), whose variables are
[presentation](glossary.md#presentation)'s copies of what the simulation's
[snapshots](glossary.md#snapshot) carry. This keeps a screen correct when the simulation runs on
another thread or another machine. The diagram shows the loop from a snapshot to a screen and back.

```mermaid
sequenceDiagram
    participant Sim as Simulation step
    participant Pres as Presentation (the game)
    participant Model as Ui::DataModel
    participant Doc as Document
    Sim->>Pres: a new snapshot
    Pres->>Pres: build the screen's struct from the snapshot
    Pres->>Model: Changed("screen"), only if it differs
    Model->>Doc: re-read on the next UiSystem::Update
    Doc->>Model: data-event-click="load(save.name)"
    Model->>Pres: the bound event's handler
    Pres->>Sim: a command, applied by the next step
    Sim->>Pres: an event, or a reason it was refused
```

A variable is bound by address to a value presentation owns. Its type is any type registered with
Reflect, read in place through the reflection tables: a field's address comes from its member
pointer, a `std::vector` is shown by its elements (but one of `bool`, whose elements have no address, is
refused), and a leaf (a bool, an integer, a float, a
string, a registered enumeration by its name) as a value. Binding a type therefore needs nothing
beyond its registration. A type that cannot be shown is refused as it is bound, naming it, so a
binding that cannot work fails at start-up rather than as an empty screen.

A world shows a component to presentation with `SimWorld::ShowInSnapshots<T>()`, after which every
snapshot holds every entity's copy of it (`Snapshot::Components<T>`, `Snapshot::Get<T>`). See
[simulation](simulation.md) for snapshots, [commands](glossary.md#command) and
[events](glossary.md#event). Presentation tells the model only when what it shows has changed
(`Changed`), so a still screen costs one comparison a step. An event a document raises carries its
arguments as RmlUi's own values (`Rml::VariantList`), read with `Rml::Variant::Get`.

`UiSystem::Update` runs once a frame in the presentation phase: it applies the models' changes,
lays the documents out, and draws them into the overlay, which it clears first.
`UiSystem::ElementText` and `UiSystem::Click` read and press an element by id, which is how the
tests and the smoke sequence drive a screen. `UiSystem::Elements` and `UiSystem::Press` are for a program that knows
nothing of the document ([what every game can tell](app-shell.md#what-every-game-can-tell)).

### Reloading and the debugger

A UI author changes a document or a stylesheet and sees it on the next look, with no restart.
`UiSystem::ReloadChanged` notices a change as the resource manager does
([resources](files-and-mods.md#resources)): it calls `FileSystem::Refresh`, then compares the
`FileInfo` of every file RmlUi has opened through the UI's file interface (documents, stylesheets,
a stylesheet's `.patch.rcss` beside it, templates) with what it was when RmlUi read it. A changed
file, one added or gone, or another mount's file now shadowing it, clears RmlUi's stylesheet and
template caches, which otherwise keep a file for the run, and reads every open document again, each
keeping its handle, whether it is shown, its place among the others and the keyboard if it has it, as `SetLanguage` does. Every document is read again,
not only those that read the file, because a stylesheet or template is shared by path. The data
models are the context's, not a document's, so a document read again reads the same bound values
and raises the same events. One that no longer loads, or that has lost a stylesheet or a template it
had, which RmlUi would show without, keeps the document read before, logged, and is tried again once a
file changes again; `SetLanguage` refuses one by the same check. Only the topmost file of a path is compared, as the resource
manager compares it, so a patch edited under another mount's patch of the same stylesheet is seen
when something above it changes.

The shell looks every 500 ms where the resources hot-reload (development builds) and never in a
run with `--frame-step`, in `ui.update` before `Game::UpdateUi`, so a document read again is
filled and drawn that frame. Images and fonts are not read again.

RmlUi's debugger (its Debugger library, `Rml::Debugger`) is the dev tools' "Game UI debugger"
checkbox: its menu, an element's styles and box, the event log and the data models, drawn into the
overlay over the documents, while the dev tools are open and the box is ticked
(`UiSystem::ShowDebugger`). It is made the first time it is shown, so a run that never shows it,
the smoke test and the reference views included, loads none of its fonts or documents. It answers
the mouse as a document does, so a click on it is not the scene's.

### Naming an input

A text that tells the player what to press names the action, not the key. The `<key>` element shows the
input the action is on now, in the player's language, as a key cap. It works in any document and in any
string a document reads, in a `data-for` row too:

```yaml
footer: 'Press <key action="shell.toggle_saves"/> to close this list.'
```

| Attribute | What it names |
| --- | --- |
| `action` | The action as the settings name it, `<context>.<action>` |
| `way` | An axis's way: `+`, the default, or `-` |
| `component` | A vector's component: `x`, the default, or `y` |

- **Which input.** The first the action has on [the device in hand](#the-device-in-hand), or its first on
  any, or the words for "not set" (`input.unset`).
- **Live.** A remap, a reset or another device changes the text with no reload of the document, and a
  change of language reads it again with the rest. In a frame where none changed, each element compares
  one number (`InputSystem::Revision`).
- **A wrong name** shows the name and is a [problem](#concepts), counted and logged once: an action or
  context there is not, or an action the context was never given. An action with no default is given to
  its context with `SetDefaults` and no bindings.
- **In code.** What a data model binds, and an attribute, are not read as markup. Code that builds a text
  calls `UiSystem::KeyName` with the same names, again when `Revision` changes, or `Ui::InputName` for an
  input it has in hand, as a controls screen does for its table.

The names are the engine's, in `strings/<language>/input.yaml`. The cap's look is the `key` rule of
`ui/base.rcss`, for a game to restate.

### String tables

The text a player reads comes from string tables (`ui/StringTable.h`), read through the VFS:
every YAML file under `strings/<language>/`. A file holds a `version` and nested mappings, joined
into keys by dots. A key with plural forms holds them as children:

```yaml
# assets/strings/en/saves.yaml
version: 1
saves:
  title: Saved games
  footer: 'Press <key action="shell.toggle_saves"/> to close this list.'
  column:
    save: Save
```

This file gives `saves.title`, `saves.footer` and `saves.column.save`. A language is read over
its primary language, and that over the base, so a key a translation lacks reads the base's text.
A key no table has reads as the key itself and counts as a problem. A base with no tables is
refused. The diagram shows where a key is looked for, for a player reading Brazilian Portuguese.

```mermaid
flowchart LR
    K["Text(key)"] --> A{"in pt-BR?"}
    A -->|no| B{"in pt?"}
    B -->|no| C{"in en, the base?"}
    C -->|no| D["the key itself, counted as a problem"]
    A -->|yes| T[the text]
    B -->|yes| T
    C -->|yes| T
```

The same file in several mounts is merged key by key, the bottom mount's first. A mod therefore
changes only the strings it names, adds a file for its own screens, or adds a language as a new
directory. A table is one flat mapping, so a mod's file is already a patch of it, and string tables
have no `.patch.yaml` (unlike [definitions](files-and-mods.md#layering-definitions)). One key
defined by two files of the same language is refused, because the files' order would otherwise
decide it.

**In documents.** A document names a key as `[[saves.title]]`. RmlUi hands every text it reads to
the UI's system interface (`TranslateString`), and the table replaces the keys before RmlUi
parses the text for markup and data expressions. A translation may therefore move
`{{screen.used}}` within its sentence or wrap a word in a `<span>`. An attribute that holds a key,
`placeholder="[[saves.name]]"`, a `title` or a `value`, is handed over the same way as its element
is made (a plugin's `OnElementCreate`, `Detail::AttributeTranslator`), so it reads in the language
too and is reread by `SetLanguage`'s reload. A `data-` attribute is an expression, not text, and an
attribute a data binding sets (`data-attr-title`) is not translated; a binding that wants words
binds them already translated.

**In code.** The game formats its text with `Format`, which takes `std::format`'s positional
arguments (`{0}`, `{1:>8}`), so a translation orders them its own way. `Plural` chooses
`key.one`, `key.few`, `key.other` and the rest by the CLDR's plural rule for a whole number in
the language, with the count as `{0}`. `FormatArguments` and `PluralArguments` do the same for arguments
known only at run time, already in words, up to eight of them.

**Numbers, dates and times.** The table's `numbers.*` keys (`strings/<language>/numbers.yaml`) hold
the language's forms, so a game's language adds its own; no `std::locale` or C library locale is
read, so a machine's locale never changes them.

| Call | Document transform | Keys | English | German | French | Japanese |
| --- | --- | --- | --- | --- | --- | --- |
| `Number(1250000)` | `{{v \| thousands}}` | `thousands` | 1,250,000 | 1.250.000 | 1 250 000 | 1,250,000 |
| `Decimal(1250.5, 2)` | `{{v \| decimal(2)}}` | `thousands`, `decimal` | 1,250.50 | 1.250,50 | 1 250,50 | 1,250.50 |
| `Decimal(std::ceil(2.1), 0)` | `{{v \| ceil}}`, for a time left: 0 is none | `thousands` | 3 | 3 | 3 | 3 |
| `Date(2026y / November / 27d)` | `{{days \| date}}` | `date` | 11/27/2026 | 27.11.2026 | 27/11/2026 | 2026/11/27 |
| `Time(15h + 5min)` | `{{minutes \| time}}` | `time`, `clock`, `am`, `pm` | 3:05 PM | 15:05 | 15:05 | 15:05 |

French groups by a no-break space. `Decimal` rounds to the digits after the point the caller asks for (`std::format`'s, the same on
every machine), and a value that rounds to nothing has no minus sign. `numbers.date` formats the
year `{0}`, the month `{1}` and the day `{2}`; `numbers.time` the hour `{0}` on the clock
`numbers.clock` counts (`"12"` or `"24"`), the minute `{1}`, and on a 12-hour clock `numbers.am` or
`numbers.pm` as `{2}`. These are held to the base's text as every translation is, which is why the
base, English, names all three, and since their arguments are known a translated form that cannot
format them (`{0:s}` for the year) is refused as it is read. A document's `date` takes days since 1970-01-01, its `time` minutes
since midnight, and `decimal` with no digits asked writes none. A table with none of these keys
writes English's separators and ISO 8601's `2026-11-27` and `15:05`. Month and weekday names are
not written.

**Refused translations.** A translation that names an argument or a data expression its base text
does not, or holds a brace that is neither, is refused as it is read, and the base's text stands. An
argument past the eight a text formats (`StringTable::kMaxArguments`) is no argument, in a base text
too. The table keeps the regional, primary and base texts apart, so a translation whose format the
call's arguments do not suit (`{0:d}` given a station's name), which only a call can show, is logged
once and the text below it is formatted instead, down to the base; a plural form a translation
lacks is chosen again by the rule of the language whose table has the key, so a Japanese table
with no entry reads English's `one` for one. No translation can show a player a pattern in place of
its text or make a document read a variable its screen does not bind.

### The language

The language is the player's setting, `ui.language` in the settings file. At the first start, with
none set, an interactive run takes the environment's locale (`LC_ALL`, `LC_MESSAGES`, then
`LANG`): its region's table where there is one, else its language's (`pt_BR.UTF-8` reads `pt-BR`,
then `pt`), kept as the setting from then on; a locale no table is in leaves the base's, unkept.
The smoke test and a run of a fixed frame step never read the locale, so a
[reference frame](glossary.md#reference-frame-image) or the smoke test reads the same on every
machine. `UiSystem::SetLanguage` reads the
tables and reloads every open document, each keeping its handle and whether it is shown, because
RmlUi translates a document's text as it reads it. Every document is read in the new language,
hidden and from the path it was loaded from, before any is replaced; if the tables or one document
fail to load, it throws, and the language and every document before it stay. The console's
`language [tag]` lists the languages or sets one and saves the setting. The engine ships English, German, French and Japanese tables for its own text: the saves screen,
the number format and the engine's reasons (the user's, 2026-11-27, so every game has them; a game
adds its own languages beside them). Japanese draws only with a font that has its characters, which a
game supplies.

### Subtitles

What is said and heard, in words. The engine finds the text, cuts it and times it, and says who speaks and from which
way; how it looks and where it goes are a document's, `ui/subtitles.rml` in a game's content. The engine ships
none, and the test content's is the pattern (`source/test/content/ui/subtitles.rml`).

**A line's text goes by its voice.** A sound that plays once on the voice [bus](audio.md#buses) is a line, whoever plays it: an
entity's `SoundComponent`, an [event sound](audio.md#event-sounds) a sequence's event sets off, or a game's own call. Its
key is `voice.` and the file's name with no directory or extension, the name its [lip sync](characters.md#lip-sync) goes
by too: `audio/voice/hail.wav` says `voice.hail`. So two lines may not share a file name.

```yaml
# strings/de/voice.yaml
version: 1
voice:
  hail: "Hallo. Sie dürfen an Bord kommen."
speakers:
  guide: "Lotse"
```

A key no table has is shown as nothing, logged once and listed in the dev tools' Cues panel. It is not a
[problem](#concepts): a voice may have no words.

**Who speaks** is the sound's `speaker`, a key of the tables, or the name itself where no table has it, as a character a
game named is. An entity's line that says none is by the scene's own name for the entity: `guide` is
`speakers.guide`, and nobody where no table has that.

**A sound's caption** is the `caption` of its event sound, a key too: `[A door closes]`. The player has them off until
they are asked for. One heard again while its caption is up is not listed twice, and a loop's is up as it
begins, for as long as it takes to read.

**Cutting.** `Ui::CutSubtitle` makes parts of two rows at most, 42 columns each, a letter of Chinese, Japanese or Korean
taking two. RmlUi breaks a text only at spaces, or anywhere, so the rows are the engine's and a document
sets each unwrapped. A row ends at a space, or between two letters of Chinese or Japanese, never before a mark that may
not begin a row (`。`, `」`, `ー`, a small kana) or after one that may not end it (`「`). Sentences and clauses are kept
whole where they fit, then words, a word in Japanese beginning where kana gives way to another letter; and two rows are near
in length. A newline in the text ends a row.

**Timing.** A line is up for as long as its voice plays and for as long as it takes to read: 17 letters a second, or 6 of
Chinese and Japanese, and a second at least. A part gives way to the next when the voice gets there and it could be read:

- by the voice's own marks, the cue points an editor writes in a WAV: one for each part after the first where
  there are as many, else the one nearest the part's share;
- with no marks, by the share of the text before it.

A line cut short goes no further than the part it had got to. What is too far off to be heard is not shown
(`AudioSystem::CanBeHeard`: 40 dB under itself, by its distance and its own volume); what the player has muted is.

**Films** ([video](video.md)) have a SubRip file beside them for each language: `films/briefing.de.srt` for
`films/briefing.webm`, the nearest language there is as a [string's](#string-tables) is, English last. It is the simplest
format there is, a number, two times and the text, and every subtitle editor and `ffmpeg` write it. Its lines are by the
film's own time, so a seek, a pause and a loop keep to it, and are cut as any other. `<i>`, `<b>`, `<u>` and
`<font>` are taken out. A file that is anything else is refused, naming the row, and the film plays without.

**Which way.** A line said from a place off the screen has the direction to it. In the document a line's `way`
is `left`, `right`, `above`, `below` or `behind`; in code `Ui::Subtitle::towards` is the direction itself in the camera's axes.

**In a document.** The shell's data model `subtitles` has `screen`:

| Variable | What it is |
| --- | --- |
| `screen.lines` | A line each, in the order they began: `speaker`, `way`, `caption` (a sound's, not speech) and `rows`, one or two |
| `screen.size` | The player's size, 1 as the document has it |
| `screen.backing` | How solid what is behind them is, from 0 to 1 |

The document is shown for the whole run, empty while nothing is said. A game that draws them itself, on a cabin's screen say,
reads `Shell::Subtitles` in `Game::UpdateUi` instead. Whether they are shown, captions, the size and the backing are the player's
[display settings](app-shell.md#display-settings), listed where the content has the document. Off, there is nothing in the
frame, and the mix is the same to the bit either way.

### Wording a reason

A [reason](glossary.md#reason) is the simulation's explanation of a refusal: a key such as
`reason.dock.no_berth_fits` and a list of typed arguments (an integer, an entity, an identifier).
The simulation does not word it, because wording depends on the player's language and on names only
presentation knows. The engine's reasons have their words in `strings/<language>/reasons.yaml`, and
a game words one from the table under its key: each argument put in words first, as only it can
name its entities and identifiers, then into the text by position (`FormatArguments`), or by the
first integer's plural form (`PluralArguments`). The arguments are positional, as the tables' are,
so the check that holds a translation to its base text holds it to the reason's arguments.

### The console

`Console::Console` (`console/Console.h`, the `console` module) is the developer's command line. It
draws nothing and needs no presentation, so the CPU engine, a server's, has it too: `DrawConsole`
and `DrawDevTools` (`devtools/Views.h`) put it on screen with ImGui, and the tests drive it as
text. It captures the log through a log callback, under its own lock because a
message can come from any thread, and keeps the most recent lines (2000 by default).

A line is a command or a variable followed by its arguments, separated by spaces; double quotes
hold spaces. A command that throws prints its error rather than ending the run. A variable alone
prints its value; a variable and one argument sets it. `BindVariables(prefix, object)` makes each
field of a reflected object that carries `Reflect::Attribute::Console` a variable named
`<prefix>.<field>`. A field may be a bool, an integer, a float, a double, a string or a
registered enumeration; any other type is refused before any field is bound. History keeps each
line once in a row, Up and Down walk it (`Console::Recall`, which keeps the line being typed and
gives it back past the newest), and Tab extends the first word as far as the candidates
agree. The console registers `help`, `clear` and `vars` itself; the shell's own commands are
in [the app shell](app-shell.md).

### The dev tools' theme

The dev tools' style is built by `devtools/Theme.cpp`, not left at ImGui's stock look. Its colour
roles are named as a Tailwind/shadcn stylesheet names them (`Background`, `Surface`, `Primary`,
`Border` and the rest, `DevTools::Token`). Their values are one of Catppuccin's four palettes:
Latte, Frappé, Macchiato and Mocha, the default and the one the design is drawn against. The spacing
is set against 16 px body text: a 4 px spacing scale, radii of 6 px for a control and 8 px for a
panel, a hairline border, and tabs marked by an overline.

`DevTools::ThemeSettings` holds the choice: the palette, the scale and whether the console's lines
are in the mono face. The console binds it as `dev.palette`, `dev.ui_scale` and
`dev.console_mono`, and the dev tools window's controls write the same fields, so the mouse and
the console cannot disagree. The shell calls `ApplyThemeIfChanged` from `DrawUI` every frame,
which does nothing when nothing changed, so a change lands on the next frame. It is applied there
rather than at start-up because the style belongs to the ImGui context, which the renderer makes.

Two rules in the theme are easy to break, so the code states them:

- **"Changed" is read from the style, not remembered by the context's address.** A context made
  after a themed one can reuse its address and start with ImGui's stock style, so the check
  compares the last settings applied, then reads the style's own fields.
- **The palette goes to ImGui as written, and the UI's shader decodes it.** ImGui packs a vertex
  colour into 8-bit bytes, so the style hands over the palette's own bytes. The dev tools draw
  straight into the swapchain; on an sRGB one, which encodes what it is given, the backend's
  fragment stage (`assets/shaders/imgui.frag`) decodes the colour in floats first, and on a UNORM
  one, which a compositor may hand over, ImGui's own stage stores the bytes as they are. The game
  UI's `overlay.frag` follows the same contract. Decoded before the packing instead, as the style
  was until 2026-11-28, the darkest tones landed up to four steps off (`#1e1e2e` as `#1c1c2e`).

Every palette colour lands on the frame as written, which `ThemeTests.cpp` checks over all 264
channels, and a capture shows (2026-11-28, lavapipe): the panel ground `#1e1e2e`, the title bar
`#181825` and the input field `#11111b`, where the frame before the change read `#1c1c2e`,
`#161626` and `#0d0d1c`. A panel is 97 % opaque, so it reads exactly where what is under it is
as dark as it is. `dev.ui_scale` is clamped to 0.25 to 4, because a scale far enough below that
drives ImGui's metrics past what `NewFrame` accepts.

The fonts are rasterised at the size the spacing assumes (`ImGuiRenderer::kFontSize`, 16): Roboto
Medium for the UI and Hack for the console's lines. `render/src/vulkan/imgui/FontFaces.h` records
a fact about ImGui 1.93 that the loading depends on: ImGui draws with the *first* face added unless
`io.FontDefault` names another, so the UI face is named and the order carries no meaning. The
renderer hands the console its mono face (`IRenderer::ConsoleFace`), which the shell puts in the
console's state (`ConsoleViewState::monoFace`) once the renderer is made.

### The game UI's palette

The game UI wears the dev tools' palette, so a game's screens and the tools read as one design.
`assets/ui/base.rcss` holds every colour the engine's screens are drawn in, each one of Mocha's
roles (`DevTools::Token`), and `ThemeTests.cpp` holds every hex in `base.rcss` and `saves.rcss`
to its palette's table:

| Where | Role |
| --- | --- |
| Text (`body`), a heading | `Foreground` |
| `.panel` | `Background` at 97 %, the tools' window ground, with a `Border` hairline |
| `.muted`, `.faint`, `.warning`, `.danger` | Their roles, as the console's lines take them |
| `thead td`, `tbody td` | `Border`, and `Border` at 60 %: the tools' strong and light table lines |
| `button` | `Subtle` on a `Border` hairline; `Hover` under the mouse; `Primary` with `OnPrimary` text while pressed; `Surface` with `Faint` text when `.disabled` |

RmlUi 6.3 has no variables and no `@import` (`StyleSheetParser.cpp`, read 2026-11-28), so the
palette is the cascade's. The base gives the colours and a screen the metrics: `saves.rcss` sets a
border's width and the base its colour, and a screen's text takes a role by class. A mod changes
the palette for every screen by restating the rules that carry a colour in `ui/base.patch.rcss`,
which comes after the base and wins ([the game UI](#the-game-ui)). A screen's own colour, written in
a rule more specific than the base's (an id's `border` or `background-color`), keeps it.

The colours land on the frame as written, through the overlay's decode (`overlay.frag`): captured
on lavapipe (2026-11-28), a button's ground reads `#45475a` and a disabled one's `#181825`. A
panel is 97 % opaque, as the tools' are, so its ground is exact only over a dark enough scene.

The game UI follows `dev.palette` as the tools do. The rules above are Mocha's, and the base ends
with an `@media (theme: latte)` block, and one for Frappé and Macchiato, each restating every rule
that carries a colour in its palette's roles (`ThemeTests` holds each block to its table, and to as
many colours as the plain rules have). `UiSystem::SetTheme` activates one theme by name, RmlUi's
`Rml::Context::ActivateTheme`, deactivating the one before; the shell sets the palette's name
(`DevTools::PaletteName`) where it applies the dev tools' theme, every frame, and it does nothing
when the name is unchanged, so a change lands on the next frame. Mocha has no block: its name, or
none, draws the plain rules, so a run that never changes the palette draws as before. A mod's
`base.patch.rcss` changes a variety by restating its block.

The palette is the player's setting, `ui.palette` in the settings file, which the shell reads as it
starts. A game's settings screen offers it through `Shell::SetPalette` (`app/Game.h`), by the name
`latte`, `frappe`, `macchiato` or `mocha`, and shows the one in use by `Shell::Palette`. The shell's
theme takes it, so the game UI and the dev tools change on the next frame, and the settings keep it; a
name of no palette throws and changes nothing, and settings that cannot keep it are logged while the
run stays in it. `dev.palette` changes the same theme for the run alone. The ground sample's
`ui/settings.rml` is such a screen: a button a palette on its `settings` data model, the one in use
marked by `base.rcss`'s `button.chosen`, above the [display settings](app-shell.md#display-settings)
(`GroundGame::OpenUi`).

## Using it

### Looking about by the mouse

A game seen in the first person asks for the mouse each frame, `shell.HoldMouse(true)`: the cursor is hidden and held in the window, its motion and its buttons are the game's by its actions (`Input::Device::MouseAxis`, `MouseButton`), no document has it, and a click picks nothing. `HoldMouse(false)` gives it back, for a panel. The console, the dev tools and the saves screen have it while one is open, whatever is asked.

### Defining actions and a game's context

The ground sample's drive keys (`source/samples/ground/src/RoverInput.cpp`) define two axis
actions in a context of the game's own, and bind W/S and A/D as key pairs:

```cpp
RoverInput::RoverInput(Input::InputSystem &input)
    : m_drive{input.DefineAction("drive", Input::ActionType::Axis)},
      m_steer{input.DefineAction("steer", Input::ActionType::Axis)},
      m_handbrake{input.DefineAction("handbrake", Input::ActionType::Button)}
{
	using Input::Keys::Character;
	input.DefineContext(std::string{kContext}); // "rover"
	input.Bind(kContext, m_drive, {Character('w'), Character('s')});
	input.Bind(kContext, m_steer, {Character('a'), Character('d')});
	input.Bind(kContext, m_handbrake, {Input::Keys::Space});
}
```

The game makes it from `Shell::Input()` in `Game::Register`, and calls
`shell.SetGameContext(RoverInput::kContext)` in `Game::SceneLoaded`. Each frame the shell calls
`Game::PollInput`, where the sample reads the actions and pushes a command only when the controls
changed (shortened from `source/samples/ground/src/GroundGame.cpp`):

```cpp
controls = m_input->Read(input); // drive and steer into Physics::FlightControls
if (controls == driven.sent)
	return;
driven.sent = controls;
shell.World().Commands().Push(Physics::SetFlightControls{shell.Player(), m_driven, controls});
```

### Rebinding from the console

The console's `bind` and `unbind` change a binding and save the settings at once:

```text
bind rover drive                      # says what it is bound to: rover.drive is Key.W/Key.S
bind rover drive Key.Up/Key.Down      # an override, saved under input.rover.drive
bind rover drive Key.Up/Key.Down Joystick2.Axis2   # two bindings
unbind rover drive                    # back to the defaults, and out of the settings
bind rover                            # every action of the context; "bind" alone, of all, the mods' last
bind mods meter.toggle Key.M          # a mod's, refused where something else has the key
```

The same round trip in code, from `source/engine/input/tests/InputTests.cpp`:

```cpp
input.Rebind("flight", fixture.fire, {{Keys::Enter}});
Jettison::Core::Config config;
input.SaveBindings(config);
CHECK(config.GetString("input.flight.fire") == "Key.Enter");
CHECK_FALSE(config.GetString("input.flight.throttle")); // a default is not written
```

### A screen and its data model

The shell's saved-games screen is the engine's own example of a document over a data model. The
shell makes the model, binds a reflected struct and an event, and then loads the document
(`source/engine/app/src/Application.cpp`, `InitUi`):

```cpp
Ui::DataModel &saves = m_pUi->CreateDataModel("saves");
saves.Bind("screen", &m_savesScreen); // App::SavesScreen, registered with Reflect
saves.BindEvent(
    "load",
    [this](const Rml::VariantList &arguments)
    {
	    if (!arguments.empty() && LoadFrom(arguments[0].Get<std::string>()))
		    ShowSaves(false);
    });
m_savesDocument = m_pUi->LoadDocument("ui/saves.rml");
```

The document (`assets/ui/saves.rml`) names the model, reads the rows, takes its text from the
string table, and raises the event:

```html
<body data-model="saves">
  <h1>[[saves.title]]</h1>
  <p id="empty" data-if="screen.saves.size == 0">[[saves.empty]]</p>
  <tr data-for="save, i : screen.saves">
    <td class="name" data-attr-id="'save-' + i">{{save.name}}</td>
    <button data-attr-id="'load-' + i" data-event-click="load(save.name)">[[saves.load]]</button>
  </tr>
</body>
```

A data model must exist before the documents that name it load. `source/engine/ui/tests/UiTests.cpp`
shows a bound value moved and the screen unchanged until `model.Changed("screen")`. A game makes its
own models and documents in `Game::OpenUi` and refreshes them in `Game::UpdateUi` ([the app
shell](app-shell.md)).

### Formatting text in code

From `source/engine/ui/tests/StringTableTests.cpp`, over a table holding
`docked: Docked at {0}` and a `crossing` key with `one` and `other` forms:

```cpp
StringTable strings;
strings.Load(files, "en");
CHECK(strings.Format("market.docked", "Ostra Highport") == "Docked at Ostra Highport");
CHECK(strings.Plural("market.crossing", 1) == "; 1 crate crossing the deck");
CHECK(strings.Plural("market.crossing", 12) == "; 12 crates crossing the deck");
```

A Russian table there gives `one`, `few` and `many` forms and moves the arguments
(`pays: "{1} платит {0}"`), and the same calls read correctly in Russian. Inside a running shell,
use the game UI's table (`UiSystem::Strings`, of the UI a game is given at `Game::OpenUi`), so the
code and the documents read the same language.

### Adding a language, or changing words in a mod

To add a language, put a directory of tables under `strings/<tag>/` in a mod or the game's assets,
with the same file names and keys as the base. Keys it lacks read in English. A script the engine's
fonts lack needs a face under `fonts/` beside the tables ([a game's fonts](#the-game-ui)); a
subset of the characters the tables use keeps it small. The German tables
the engine ships are the pattern (`assets/strings/de/`):

```yaml
# assets/strings/de/numbers.yaml
version: 1
numbers:
  thousands: "."
  decimal: ","
  date: "{2:02}.{1:02}.{0}"
  time: "{0:02}:{1:02}"
  clock: "24"
```

To change words, a mod ships the same file path holding only the keys it changes. `language de`
then shows the screens in German ([the language](#the-language)).

### Console variables

Any reflected struct whose fields carry `Attribute::Console` becomes variables
(`source/engine/ui/imgui/tests/ConsoleTests.cpp`):

```cpp
console.BindVariables("render", settings);
console.Execute("render.max_frames 2");    // sets settings.maxFrames
console.Execute("render.quality Low");     // an enumeration, by its registered name
console.Execute("render.samples 300");     // refused: a whole number, and the value stays
```

The theme's `dev.` variables ([the dev tools' theme](#the-dev-tools-theme)) are bound so.

## Limits and open work

- Right-to-left and shaped scripts, and a first-start language from the platform:
  [J15](kanban/01-to-do/ui-and-localisation/p3-ft-j15-right-to-left-scripts-steams-language.md).
- A blur reaches 96 pixels either side at most, three standard deviations of 32: a wider one is cut
  short, where a browser's halves the frame first.
- A subtitle breaks at spaces alone in a language with neither spaces nor Chinese letters, as Thai, and only a WAV has marks.
- One `UiSystem` at a time in a process, because RmlUi is one library-wide instance.
- Two joysticks of one model cannot be told apart from one run to the next. Two gamepads are, while connected.
- A shake is of a moment: nothing hums for as long as a tag holds, as a looped sound does, though a cue sent again and again
  adds up. Triggers that resist, a PS5 pad's fine haptics and its speaker are not reached.
- The context stack is one for [all the players](#several-players): one cannot be in a menu as another plays by the
  contexts alone.

## Decisions

The settled choices are in [decisions](decisions.md#ui-input-and-localisation). How the modules came
to be is in [history](history.md).

## Source

- Module `input` (`source/engine/input`): `input/Actions.h` (`InputSystem`, actions and
  contexts), `input/InputCode.h` (codes, `Binding`, the text form), `input/Joysticks.h`
  (`JoystickMap`), `input/Midi.h` (`MidiInput`), `input/MidiExchange.h`, `input/MidiFollower.h`, `input/MidiOutput.h`, `src/MidiSequencer.h` and `src/MidiSender.h` (the kernel's). Tests: `InputTests.cpp`, `JoystickTests.cpp`, `MidiTests.cpp`, `MidiExchangeTests.cpp`, `MidiFollowerTests.cpp`, `MidiOutputTests.cpp`, `MidiSenderTests.cpp`.
- Rumble, in `app`: `app/Rumble.h` (`Shake`, `Rumble`), `src/PadMotors.h`. Tests: `RumbleTests.cpp`, `PadMotorsTests.cpp`.
- Module `ui` (`source/engine/ui`), with RmlUi public through it: `ui/UiSystem.h`,
  `ui/DataModel.h`, `ui/Published.h` (what a game publishes for mods), `ui/Amount.h` (a value with its bounds, and a wait), `ui/PanelPlace.h` (where a panel stands), `ui/StringTable.h`, `ui/InputNames.h`, `ui/Subtitles.h` (which lines are up now),
  `ui/SubtitleText.h` (cutting a line, reading a film's); `src/KeyElement.cpp` (the `<key>` element), `src/Rules.h` (the rules in a document), `src/Shapes.h` (arcs and sweeps),
  `src/RmlInterfaces.cpp` (RmlUi's file, system and
  render interfaces over the VFS, the log and the overlay). Tests: `UiTests.cpp`,
  `ScreenTests.cpp`, `ModUiTests.cpp`, `PanelTests.cpp`, `PublishedTests.cpp`, `RuleTests.cpp`, `ShapeTests.cpp`, `InputNamesTests.cpp`, `StringTableTests.cpp`, `SubtitlesTests.cpp`, which run RmlUi with no device (a stylesheet and a document changed on
  the disk and read again, and the debugger, among them); `UiTests.cpp` writes a font of its own
  for a game's fallback face, generated, so it carries no one's licence.
- Module `console` (`source/engine/console`), in the CPU engine: `console/Console.h`. Tests:
  `ConsoleTests.cpp`, which drive it as text.
- Module `devtools` (`source/engine/ui/imgui`), on `console`: `devtools/Views.h`,
  `devtools/Theme.h`. Tests: `ViewTests.cpp`, `ThemeTests.cpp`, which run ImGui with no renderer.
- Rendering side: `source/engine/render/include/jettison/render/Overlay.h`,
  `source/engine/render/src/vulkan/OverlayRenderer.h`,
  `source/engine/render/src/vulkan/imgui/FontFaces.h`.
- Shell side: `source/engine/app/src/GlfwInput.h` (the window's input),
  `source/engine/app/src/Settings.h` (`bind`, `unbind`, the settings file),
  `source/engine/app/src/HudPanels.h` (the panels arranged and kept),
  `source/engine/app/src/ModActions.h` (the mods' keys and commands),
  `source/engine/app/src/ModScreens.h` (a mod's windows, and its panels with no code),
  `source/engine/app/src/ModsScreen.h` (the screen of the player's mods),
  `source/engine/app/src/Saves.h`
  (the saves screen's data), `source/engine/app/src/SubtitlesScreen.h` (the subtitles').
- Assets: `assets/ui` (`base.rcss`, `hud.rcss`, `saves.rml`, `saves.rcss`, `arrange.rml`, `arrange.rcss`, `mods.rml`, `mods.rcss`, `window-waits.rml`), `assets/strings/en`,
  `assets/strings/de`, `assets/strings/fr`, `assets/strings/ja`.
