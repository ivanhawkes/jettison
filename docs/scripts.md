# Scripts

Scripts are how a [mod](glossary.md#mod) changes behaviour, not just data. A
[script](glossary.md#script) is a WebAssembly module, written in C or Rust, that the engine runs in
a sandbox. It hears the simulation's [events](glossary.md#event) and may answer with
[commands](glossary.md#command), and it can work out a number an AI decision weighs. It sees only
the game's types it is given, calls only the host functions it is granted, and every call is
bounded by [fuel](glossary.md#fuel), memory and a time limit.

The `script` module runs scripts in WAMR, the WebAssembly Micro Runtime, through its fast
interpreter, whose instruction count is the same on every run: one kind of call is made inside the
[step](glossary.md#step), where everything must be deterministic
([simulation code](coding-standards.md#simulation-code)).

## Concepts

### A script is a definition

A script is declared by a [definition](glossary.md#definition), `defs/scripts/<name>.yaml`, loaded
through the [definition registry](glossary.md#definition-registry), so it
[layers](glossary.md#layering) as any other: a mod adds a script with a file, and changes another
mod's grants or fuel with a [patch](glossary.md#patch)
([layering definitions](files-and-mods.md#layering-definitions)). Its name is the file's stem. A mod for the client alone has its
scripts [elsewhere](#a-script-of-the-clients-alone).

| Field | Default | What it says |
| --- | --- | --- |
| `module` | none | The `.wasm`'s virtual path, read through the VFS, usually from the same mod |
| `fuel` | 100,000 | The interpreter's instructions one call may run before it traps |
| `memoryPages` | 16 | The most the module's memory may grow to, in 64 KiB pages |
| `capabilities` | none | What the module may import: `log`, `store`, `settings`, `time`, `actions`, `ui`, `send:<Command>`, `read:<Component>`, `find:<Component>` |
| `events` | none | Handlers: `{event: <registered name>, function: <export>}` |
| `inputs` | none | Inputs it answers: `{input: <name>, function: <export>}` |
| `actions` | none | Names of keys of the mod's own ([below](#keys-of-the-mods-own)) |

A definition's fuel and pages must lie within the host's ceilings (below), or it does not load.

### What a script sees is generated from reflection

A script cannot read the engine's C++ objects. The host copies a value into the script's linear
memory as a plain struct, and a command out the same way, laid out from the reflection tables: a
type registered with `Reflect::Attribute::Script` is one scripts see, as an event a handler is
given or a command a script may be granted to send.

`Script::Bindings` lays each type out as a C compiler or rustc lays out a struct for wasm32: its
fields in registration order, each at its own alignment, the struct padded to its widest field.

| Field type in C++ | In a script's memory |
| --- | --- |
| `bool`, integers, `float`, `double` | Themselves |
| GLM vectors and quaternions | Their components (`jettison_vec3`, `jettison_dquat` and the rest) |
| `entt::entity` | Its 32-bit identifier, `jettison_entity` (`JETTISON_NO_ENTITY` for null) |
| A reflected enumeration | An unsigned integer of its size, its enumerators as constants |
| `std::string` | `jettison_string`: a pointer and a byte count, not terminated |
| A reflected class | Its own struct, nested |
| `std::vector` of any of these | A pointer to the elements and their count |
| Anything else (`std::optional`, a map) | Left out; the header says so, and a command read back keeps its default |

From the same layouts the host writes the bindings a script is compiled against, a C header
(`jettison_script.h`) and a Rust module (`jettison_script.rs`), each asserting every struct's size
and every field's offset, so a script built against another build's types fails to compile rather
than misread memory. A module compiled from them carries each type's layout identifier in a custom
section, `jettison_layouts` (`Script::LayoutIdentifier`: a hash of what the header declares for the
type and every type it holds, so a field's name, order, type or offset, an enumerator or a nested
layout changes it). As it loads, the host compares the identifier of each type a script handles,
sends or reads with its own, and refuses a module built against another layout, naming the type to
rebuild against. A module with no such section, built before modules carried one, loads with a
warning. In Rust a string, an array and a struct that holds either carry the lifetime
of the memory they point into, `'a`, with their pointer and count private: made from a `&str` or a
slice, or from a raw pointer only in `unsafe` (`jettison_string::from_raw`).

Every pointer and count a script hands back is checked against its memory's bounds, and every bool
and enumerator against its legal values. The strings and arrays of one value read no more bytes in
all than the script's memory holds, so pointers that share bytes cannot make the host copy more
than the script could have written. Only bytes cross the boundary.

The engine's own events that scripts see today are `Transit.PassageEnded`, `Transit.PortalLeft`,
`Dock.BerthGiven`, `Dock.BerthRefused`, `Dock.Landed` and `Dock.Left` ([Transit](transit.md),
[Docks](docks.md)). The engine marks no command for scripts: a game marks its own.

### A script of the client's alone

A mod for the client alone (`side: client`, [packages](files-and-mods.md#packages-and-modyaml)) defines its scripts under `ui/scripts/`, their modules beside them, since `defs/` and `scripts/` are the
world's, which a server compares with its players'. A server loads none of them and is not asked for them, so a player brings a meter to any server. A mod for both sides may have some
there too, for what only a screen needs.

Such a script may have every capability, `midi` and `files` being such a script's alone, and may not answer an [input](#two-kinds-of-call-handlers-and-inputs), which is inside the step: the definition is refused, naming the script and the input. So is one that has the name of a script
under `defs/scripts/`, which keeps it. A command it sends goes into the world its client runs, as one from a script of both sides does there, and a server hears only what the game sends it.

What a definition needs and is not there, a command, a component or an event of the game's or a function of another mod's, leaves the script out as it loads with a reason that names it: `it needs the event 'Dock.Landed', which this game does not give scripts`.

### Imports are capabilities

A script reaches the host only through imports from the module `jettison`, each needing a grant in
the definition:

| Capability | Imports | What they do |
| --- | --- | --- |
| `log` | `log` | A line in the game's log, under the script's name |
| `store` | `store`, `load` | Keep bytes under a key, and read them back (below) |
| `send:<Command>` | `send:<Command>` | Put a command of that registered type into the world's queue |
| `settings` | `setting_store`, `setting_load` | Keep bytes for the player, in no save ([below](#what-a-mod-keeps-for-the-player)) |
| `time` | `time_seconds`, `time_step`, `timer_start`, `timer_stop` | Read the time, and be called after a while or every so often ([below](#time-and-timers)) |
| `actions` | None: it lets the definition list `actions` | Hear keys of the mod's own ([below](#keys-of-the-mods-own)) |
| `ui` | `ui_open`, `ui_close`, `ui_text`, `ui_number`, `ui_flag`, `ui_rows` | Open a document of the script's own mod, and set what it shows ([below](#a-screen-of-the-mods-own)) |
| `midi` | `midi_port`, `midi_open`, `midi_send`, `midi_ask`, `midi_stop`, `midi_read`, `midi_gone`, `midi_coming`, `midi_pace` | Hear the player's instruments and send to them ([a mod for an instrument](midi-mods.md)). For a [script of the client's alone](#a-script-of-the-clients-alone) |
| `files` | `file_write`, `file_read`, `file_name` | Keep files in a folder of the mod's own ([below](#files-of-the-mods-own)). Likewise |
| `read:<Component>` | `read:<Component>` | Read an entity's copy of a component from the newest snapshot (below) |
| `find:<Component>` | `find:<Component>` | Which entities have a component in the newest snapshot (below) |
| `call:<mod>/<function>` | `call:<mod>/<function>` | Call a function that another mod offers ([below](#mods-that-serve-other-mods)) |
| (answering inputs) | `input` | Ask the game for one of the option's other inputs |

The `input` import is allowed when the definition lists inputs. A module that imports anything
not granted, from any module, is refused as it loads, naming the import. So is one that would run
code as it is instantiated, before any call's fuel and time limit: one with a start function, or
exporting `_initialize`, `__post_instantiate` or `__wasm_call_ctors`, which WAMR calls then.
Before WAMR reads a module at all, its size, header and sections are checked
([what a loader checks](files-and-mods.md#what-a-loader-checks)).

### Reading the world

A handler reads the world through the newest stepped [snapshot](glossary.md#snapshot), never the
step's state ([why](decisions.md#scripts)). A script granted `read:<Component>` imports
`jettison_read_<Component>`, which takes an entity and returns its copy of the component as the
snapshot has it, or null for an entity with none there; in Rust, `read_<Component>(entity, f)`
gives the copy to `f` for any lifetime at all and returns what `f` answers, so safe code can keep
nothing of it, the copy, a string in it or a reference: each is refused as the script compiles
(the suite's `kept.rs`). The component
is one Reflect marks `Script` and the world shows in its snapshots
(`Sim::SimWorld::ShowInSnapshots`), or the grant does not load. The game gives the host the
snapshot once, `ScriptHost::ReadFrom`, as the shell gives its stepper's current one, the one after
the step whose events it dispatches. A read is laid out as an event is, in the host's heap in the
script's memory, and is the handler's until it returns; the host frees it then. An input may not
read: its answer is the option's inputs' alone, so a read while answering one traps.

A script need not have heard of a thing to read it. One granted `find:<Component>` imports `jettison_find_<Component>`, which answers which entities have
the component in that snapshot: who is in my group, what is docked here. It fills an array with them in the order of their identifiers, from the first after the
entity given, or from the first of all for `JETTISON_NO_ENTITY`, and 256 at the most, so a script goes on after the last of an answer until it is given none:

```c
jettison_entity found[64];
jettison_entity last = JETTISON_NO_ENTITY;
for (uint32_t count; (count = jettison_find_Test_Hold(last, found, 64)) > 0; last = found[count - 1])
	for (uint32_t index = 0; index < count; ++index)
		look(found[index]);
```

In Rust `find_<Component>(after, &mut buffer)` returns the part of the buffer it filled. The same is refused as for a read: a component scripts do not see, or the world does not
show, and a find while answering an input. A client's snapshot holds only what its server lets it see, so a mod learns no more by this than its player could.

A call may be made from inside another, through an import: an input asks the game for another input
that a script answers. The inner call is held to its own rules, and the outer call's are put back as
it returns; each call keeps its own deadline, the watchdog stops the call running when any passes,
an inner call cut short by an outer call's deadline goes unanswered with its script neither stopped
nor charged a trap, and an outer call whose deadline passed while the inner one ran is stopped as the inner returns,
before it resumes with what the inner answered. A call that returns past its deadline is stopped,
not answered. Each call frees only its own reads.

WAMR is built without its libc (`printf`, `malloc` and the rest) and without WASI, so a script
has no files, clock or environment beyond what is granted. It is built with bulk memory and
reference types, which clang and rustc emit by default, and without SIMD, threads, AOT or JIT, so a
module that uses SIMD is refused at load (`source/external/wamr/CMakeLists.txt`).

### Two kinds of call: handlers and inputs

The host calls a script from two places, one outside the step and one inside it
([why](decisions.md#scripts)).

- **Handlers** run in [presentation](glossary.md#presentation). Once a frame the shell, or a
  server's loop, gives the host the simulation's events, and the host calls every script with a
  handler for each event's type, in name order. A handler acts by sending commands, which are queued for the next step and
  recorded with the player's, so a replay needs no script to run. A handler's instance is kept from
  call to call, so it may count what it has seen.
- **Inputs** run inside the [simulation](glossary.md#simulation). A utility-AI consideration names
  an input ([utility AI](ai.md#utility-ai)), and a script that answers the name works the value out.
  Each input call is made on a fresh instance, so its answer depends only on the option's inputs.
  An input call may ask for nothing else that the host gives: see the table.

The two are kept apart so that the world comes out the same from the same inputs, whoever plays it and on whatever
machine. What presentation or the player knows reaches the simulation in one way, as a command a handler sends, which is
queued, recorded and replayed as the player's own are. So, by the kind of call:

| What | A handler | An input |
| --- | --- | --- |
| The option's other inputs (`input`) | No: it traps | Yes |
| `log` | Yes | Yes |
| Commands, components read and found, `store` and `load`, screens, other mods' functions | Yes, as granted | No: it traps |
| The time and timers (`time`) | Yes, as granted | No: it traps |
| What is kept for the player (`settings`) | Yes, as granted | No: it traps |

A script may have both kinds, and its inputs still learn nothing of what its handlers do: an input call has an instance of
its own, fresh from the module.

Neither the `ai` module nor a decision knows scripts exist. The game wraps its own inputs with
`ScriptHost::WithScripts`, which routes an input a script answers to the script and any other to
the game. Only one script may answer a given input.

### What a script keeps

A handler's memory is not saved ([why](decisions.md#scripts)). A script keeps what must outlast its
instance by key, through `store` and `load`, in an encoding it chooses and migrates itself, so the
host never needs its types.

The keys are a [section](glossary.md#section) of the [save](glossary.md#save), `Script.Store`, at
its own [format version](glossary.md#format-version) ([the save
game](persistence.md#the-save-game)). They are not in the world's state, its hash or a replay, since
handlers run outside the step. The host keeps a script's keys whether it is loaded or not, so a
script left out of one run finds them in the next.

### What a mod keeps for the player

A meter's colours and a lesson's best score are the player's, whichever game is loaded. A script granted `settings` keeps them by
`setting_store` and `setting_load`, which work as `store` and `load` do, under the same limits. They differ in three ways:

- **They are in no save,** and loading one changes none of them. They are in `mod-settings.bin`, beside the player's
  `settings.yaml` ([the user's directories](app-shell.md#the-users-directories)).
- **They are the mod's,** by its name, and its scripts share them and the limits. No other mod reaches them.
- **They stay** when the mod is taken out or switched off, for when it comes back. One renamed starts with none, and what the old
  name kept stays under it.

The shell writes the file whole and durably, so a crash leaves the one before it: at once for the first change, then every five
seconds at the most while a script goes on changing them, and as the run ends. A server has no player, and keeps them for the run alone.

### Files of the mod's own

A script of the client's granted `files` writes, reads and lists files in the player's folder, `mod-files/<mod>/`, and can name no other place: a name is 1 to 64 letters, digits, spaces and `-_.()`, and any other traps. It is for what the player
may want to copy or give away, and for more than the 64 KiB of [what it keeps](#what-a-mod-keeps-for-the-player). None can be taken away by a script. The [functions, and why one wants them](midi-mods.md#copies-before-anything-is-stored).

### Time and timers

A script granted `time` reads presentation's seconds since the run began (`time_seconds`), which are the same all through a
frame, and the [step](glossary.md#step) its newest snapshot is after (`time_step`). What should follow the world, as a rate of
trade in the game's hours, counts steps: the seconds go on while the world is paused.

`timer_start(name, seconds, repeats)` starts a timer, and `Time.Due` tells the script alone when it is due, by its name. Starting one
again sets it back; `timer_stop` ends it. A timer is of 0.1 seconds to a day, and a script has eight at most; one past that, or of a
length out of those, traps. It is looked at once a frame, so it is due at the first frame after its time, and one several
intervals overdue, after a frame that took long, is heard once: count by `time_seconds` and not by the events.

Timers are not saved, and go with the script's instance. So a script starts them at `Script.Ready`, which any script may
hear, with no grant:

| Event | When | Holds |
| --- | --- | --- |
| `Script.Ready` | The first frame after the instance was made: as the script loads, as its module is loaded again and as a save is loaded. Not after a trap, or it would trap again | Nothing |
| `Time.Due` | A timer of its own is due | The name |

### Keys of the mod's own

A script granted `actions` names them in its definition, sixteen at most, each of letters, digits and underscores:

```yaml
capabilities: [actions, ui]
actions: [toggle, colour]
events:
  - {event: Action.Pressed, function: on_action}
```

- **The player chooses the key,** or a pad's button, and until then an action is on nothing. It is listed with the game's [bindings](ui.md#keys-of-the-mods)
  under the mod's name, `mods.meter.toggle`, and kept in the player's settings, where it stays while the mod is out.
- **It never takes a key from the game or from another mod.** A binding that would is refused, naming what has the key.
- **`Action.Pressed`** tells the scripts of the mod that declare it: the name, and what values came with it. It is the player's
  asking, so [a window it opens](#a-screen-of-the-mods-own) has the keyboard at once. Nothing is heard while a mod's window has the
  keyboard, the panels are arranged or the console is open.
- **The console does the same** by a command of the mod's name: `meter` lists its actions with their keys, and `meter colour 2` presses
  one, with up to eight values. Where the program has a command of that name already, the mod goes without, which is logged.

A mod's name is written here with an underscore for each character that is no letter, digit or underscore: `trade_ledger.open` for `trade-ledger`.

A document names the key as [any document does](ui.md#naming-an-input), `<key action="mods.meter.toggle"/>`. For a game's screen of bindings, which shows words
and not names, a mod puts them in its string tables under `actions.<mod>.<action>`.

### A screen of the mod's own

A script granted `ui` opens documents of its own mod, fills them and hears what the player does in them. It needs no
world and no other grant. What keeps one mod's screens from another's and from the game's is in
[UI](ui.md#a-mods-own-screens).

- **Opening.** `ui_open(document, place)` opens a document by its path in the mod's own files: over the game for an empty
  place, as a [panel of the HUD](ui.md#panels-on-the-hud) for the place `panel`, or in a place the game gives by that name (`App::Shell::GiveModsPlace`). It says no, and logs why once, where a
  script should go on without: there is no screen (a server), too many are open, the place is not given or is another
  mod's, or the player has just closed one of the mod's. A document that is not the mod's traps, naming whose it is.
- **What it shows.** What the game publishes needs no script at all: [a HUD mod with no code](ui.md#a-hud-mod-with-no-code). Else a
  document reads a [data model](ui.md#data-models-the-screen-and-the-simulation) of the script's name.
  `ui_text("title", 0, ...)` sets `{{title}}`; `ui_rows("bids", 2)` and then `ui_text("bids.who", 1, ...)` set the second
  row's `{{row.who}}` under `data-for="row : bids"`. A name not set reads as nothing. Call a row by no name that is set as a value,
  which RmlUi reads in its place.
- **What it hears,** by events that go to it alone, listed in its definition as any other:

| Event | When | Holds |
| --- | --- | --- |
| `Screen.Ready` | There is a screen to open on, and again each time the script's instance is made anew by a reload or a loaded save | Nothing |
| `Screen.Pressed` | `data-event-click="press('bid', row.who)"`, or another event's | The document, the name, and up to eight values as text and as numbers |
| `Screen.Typed` | The player changed what a control is bound to (`data-value="filter"`), which must have been set first | The name, the row, and the value as text, a number and a flag |
| `Screen.Closed` | The player closed it, or its place went | The document, and whether the player did |

- **When a script ends.** A trap, a stop, an unload or a loaded save closes its documents and forgets what it set. After a
  trap it does not hear `Screen.Ready` again, or it would trap again. A module saved anew keeps its documents open and
  hears `Screen.Ready`.

Who opened a window settles only whether it has the keyboard at once ([UI](ui.md#a-mods-own-screens)). No import and no
check asks that a press came first: **what a mod may do for the player is the game's to grant**, by the commands and
components it marks for scripts, and a game that wants its players to play by scripts grants more. Settle it early,
since players build on what they are given and a grant taken back takes their mods with it.

### Mods that serve other mods

A mod may be a library: what it does is done for other mods, as one that keeps a list they all show. It lists in its definition what it offers: functions, each
by a name, the export that does it, what that takes and what it answers, either of which may be left out; the events it [tells](#what-a-library-tells-and-publishes); and the values it publishes:

```yaml
version: 1
module: ui/scripts/tally.wasm
offers:
  - {name: add, function: on_add, takes: Script.Values}
  - {name: all, function: on_all, answers: Script.Values}
tells:
  - {name: changed, type: Script.Values}
publishes:
  - {name: total, type: Script.Values}
```

Another mod's script asks for each by a grant, `capabilities: ["call:tally/add", "call:tally/all"]`, and calls it as it calls the host.
`script_bindings` writes a header and a Rust module by the name of each mod loaded that offers something, `tally.h` and `tally.rs`:

```c
const Script_Values *all = jettison_call_tally_all(0);  /* null where there is none */
```

- **What is handed over is a registered type marked for [scripts](#what-a-script-sees-is-generated-from-reflection)**, the game's or the engine's, and never one of the
  mod's own making. `Script.Values`, a list of texts with numbers, is there for what none fits. The bytes are copied from one script's
  memory to the other's through the same checks as what a script gives the host, so neither sees the other's memory.
- **The export** is `void on_add(const Script_Values *value, const jettison_string *caller)`, or returns a pointer to its answer. It is told which mod calls.
  Its answer is read as it returns, and is the caller's until the caller's own handler returns.
- **A library acts by its own grants.** Its caller needs none of them, and a command it sends is from the same [sender](#who-a-scripts-commands-are-from).
  But what the player [holds a mod to](files-and-mods.md#how-far-a-mod-may-go) holds for what it has others do: a command of an area lowered for any script of the chain at
  work is not sent, and what such a script may not see is not answered to it. Only the call itself is followed: what a library does later, at an event of its own, is its own doing.
- **Calls may fail.** One gives null, or false, where the library is off or was stopped, traps, answers nothing, or is at work already: no call comes back into a script that has
  not returned. Each reason is logged once. So a mod that can do without another goes on without it, and one that cannot says so in `requires`.
- **A function or an event that is not there** while the mod is, or that has other shapes than the other's module was built against, leaves that one out as it loads, by name.
  The order that scripts load in does not count.
- **A version** that what was built against the one before cannot use is offered as another name, `add@2`, beside `add` for as long as its author likes, and is asked for as `call:tally/add@2`. The same goes for an event and a value.
  A mod that needs a later release of the library whole says `requires: [tally>=1.2.0]` ([describing a package](files-and-mods.md#describing-a-package)).
- **A library may come and go** while others run. `Mod.Ready`, which holds its name, tells each script that calls on it or hears it that it is there: once both have begun, and again when it is turned on, loaded anew or remade for a loaded save,
  with nothing of what it held in its memory. Until then calls fail, and the [mods' screen](files-and-mods.md#the-screen-of-the-mods) says which mod a script goes without. After a trap it is not told of again, so what should outlast one is kept [by key](#what-a-script-keeps).
- **The caller pays.** A library's call runs on the fuel of its own definition, so a caller with little left never has it trap midway and lose what it keeps for others, and what it used is taken from the caller's.
  The time is the caller's too: a caller that runs past the limit with a library at work is the one stopped.
- **The world's scripts may not call on a script [of the client's alone](#a-script-of-the-clients-alone)**, which a server does not have. The other way round is allowed.

Two scripts of one mod may offer different things, and not the same one. The console's `scripts` and a program's `--describe` list what is offered and its shapes.
The [mods' screen](files-and-mods.md#the-screen-of-the-mods) says for each mod what it can have done through its libraries, and the player may lower an area for it that it reaches by them alone.

The test content has all of it in three mods: `source/test/mods/larder`, in C, keeps one list for the player; `basket`, in C, and `pantry`, in Rust, add to it, show it and run on while it is off.

#### What a library tells and publishes

- **An event of its own** is told by `jettison_tell("changed", 7, &value)`, or `tell("changed", &value)` in Rust, and heard by every script with a handler for it by the mod's name:
  `events: [{event: tally/changed, function: on_changed}]`, for `void on_changed(const Script_Values *event)`. It is delivered once the frame's other events are, in the order told, and what is told meanwhile
  waits for the next frame, so two mods that answer each other never hold a frame up. A script tells 64 in a frame at the most. A command sent on hearing one is from whom the game says
  for an [event of no type](#who-a-scripts-commands-are-from), so no mod's event passes for one of the game's.
- **A value** is published by `jettison_publish("total", 5, &value)`, and every mod's documents, those [with no code](ui.md#a-hud-mod-with-no-code) too, show it from then on under `data-model="mods"`, by the mod's name and its own:
  `{{tally_total.values[0].number}}`, or `data-for="row : tally_total.values"`. A hyphen in the mod's name is an underscore there. It is nothing before it is published and once the library
  is off, was stopped or trapped. No script reads it, and none writes it.

A type that the player keeps from a mod is not heard by it in an event of a library's. What is published is every mod's, as what the game publishes is.

### Limits: fuel, memory and time

`Script::HostLimits` holds the host's ceilings, which no definition may exceed.

| Limit | Default | What it bounds |
| --- | --- | --- |
| `fuel` | 10,000,000 | The most fuel a definition may ask for, per call |
| `memoryPages` | 256 (16 MiB) | The most pages a definition may ask for |
| `storeBytes` | 64 KiB | A script's keys and their bytes together |
| `storeKeys` | 256 | How many keys a script may keep; a key is 1 to 64 bytes. Both hold again for what a mod keeps for the player |
| `documents` | 4 | Documents a script may have open at once |
| `values`, `rows` | 64, 1024 | Names a script may set, a list's columns each one, and rows in a list |
| `actions` | 16 | Actions a script may declare |
| `found` | 256 | Entities one find gives |
| `textBytes` | 64 KiB | All the text a script's documents show together |
| `timers` | 8 | Timers a script may have running at once |
| `handedBytes` | 32 KiB | What one script may hand another in one call, either way |
| `calls` | 8 | How deep calls from one script into another may go |
| `told` | 64 | Events of its own a script may tell in a frame. `values` bounds how many values it may publish |
| `time` | 250 ms | A call's wall time, the host's alone |

What bounds MIDI and files is in [a mod for an instrument](midi-mods.md#limits).

Fuel is WAMR's instruction metering, counted the same on every run, so a call out of fuel traps at
the same instruction in every build. The time limit covers what fuel cannot see: a stalled machine,
or a definition with fuel enough for seconds. A [watchdog](glossary.md#watchdog) thread
looks at the running call every 5 ms and terminates one past the limit.

The fuel each call used is counted: `ScriptStatus`'s `lastFuel`, and `mostFuel`, the most
one call has used, which the console's `scripts` command prints beside the calls and traps, so a
modder can set a definition's fuel from what its calls take. A call out of fuel used all of it.
WAMR's interpreter keeps what is left to itself, so the engine's build patches it to hand the
count back as a call ends, and to take a smaller one while a script waits for an import, which is how a caller pays for
[the library it calls](#mods-that-serve-other-mods) (`source/external/wamr/fuel-left.patch`).

Memory bounds are checked in software. WAMR's hardware checks would reserve 8 GiB of address space
an instance and install a SIGSEGV handler of their own, beneath the sanitisers and the engine's
[crash handler](runtime.md#crash-reports).

A handler call on its kept instance costs 0.27 µs, and an input call 9 to 10 µs, nearly all of it
WAMR's instance and environment (Release, 2026-11-13). An input instance has no host heap, since it
is given nothing to copy in: with one, the call took 41 µs.

## How it works

### Loading

`ScriptHost::LoadAll` loads every script the registry defines, in name order, through the checks
the diagram shows. A failure throws `ScriptError` naming the script and keeps nothing of it;
`LoadAll` logs it and carries on with the rest.

```mermaid
flowchart TD
    D[defs/scripts/name.yaml] --> L{fuel and pages within the host's limits?}
    L -- no --> X[ScriptError: left out, logged]
    L -- yes --> G{every grant known, each send: a command the world applies, each read: or find: a component it shows?}
    G -- no --> X
    G -- yes --> H{each handler an event scripts see, each input answered once?}
    H -- no --> X
    H -- yes --> M{module read and parsed?}
    M -- no --> X
    M -- yes --> I{every import granted, from module jettison, with the host's signature?}
    I -- no --> X
    I -- yes --> E{every handler and input exported with its signature?}
    E -- no --> X
    E -- yes --> N[handlers' instance made: loaded]
```

A handler is exported as `void f(const T *event)` and an input as `double f(void)`. A `send:` grant needs a world that applies the
command, and a `read:` or `find:` grant one that shows the component, given by `SendCommandsTo`.

### Loading again

A modder rebuilds a script while the game runs. `ScriptHost::ReloadChanged` looks at each loaded
script's module, as the resource manager looks at a file it loaded
([resources](files-and-mods.md#resources)): a changed file, or another mount's file now shadowing
it, loads the script again by the same checks. A script loaded again keeps its keys and makes its
handlers' instance afresh, so what a handler counted in memory is gone, and its inputs
answer from the new module from then on; a run that reloads is not one a replay repeats. A module
that no longer loads, cannot be read or has gone leaves the script loaded before it running, logged
once, and is not tried again until the file changes again. The shell looks every 500 ms where it hot-reloads its resources, and
never in a run with `--frame-step` (the frame system `scripts.reload`).

### The two call paths

The diagram shows where each kind of call sits.

```mermaid
sequenceDiagram
    participant Sim as Simulation step
    participant Shell as Shell (presentation)
    participant Host as ScriptHost
    participant Wasm as Script
    Note over Sim,Wasm: Inputs, inside the step
    Sim->>Host: input "x" (through WithScripts)
    Host->>Wasm: fresh instance, call the input's export
    Wasm->>Host: input("other")
    Host->>Sim: the game's value for "other"
    Wasm-->>Host: double
    Host-->>Sim: the value (0 on a trap)
    Note over Sim,Wasm: Handlers, after the step
    Sim-->>Shell: the step's events
    Shell->>Host: Dispatch(event)
    Host->>Wasm: event copied in, handler called on the kept instance
    Wasm->>Host: send:Command
    Host->>Sim: command queued for the next step
```

For a handler, the host copies the event into a heap it manages inside the instance's memory,
calls the handler, and reads each command it sends out into the engine's type.

### Who a script's commands are from

A command's sender is the host's to say, not the script's. The game gives `SendCommandsTo` a
`Sender`, which the host asks once an event, before the event's first handler, for the
[controller](glossary.md#controller) the event is for: the player whose ship docked, the NPC whose
order filled, or none. Every `Sim::Controller` the command holds is replaced by that answer: its
fields, the classes they nest and the elements of its arrays, since a game may read a sender anywhere
in a command. With none, such a command traps. A script can therefore command neither as no one in
particular, which may command anything, nor as a player or an NPC the game did not name. An export
called through `Call` is asked with an event of no type, and a game with one sender for every call
gives that one alone.

A session that runs scripts asks its game for the `Sender` once, `Host::Game::ScriptSender`
([host scripts in a game](#host-scripts-in-a-game)); a game that gives none has its scripts send
only commands that name no sender.

### A script's own reasons

A command a game lets scripts send may say why, as a `Sim::Reason` field
([events and reasons](simulation.md#events-and-reasons)): a trade refused, a berth turned down. The script gives the
reason's name and its arguments, and the host makes the key `reason.script.<script>.<name>`, in
every reason the command holds, wherever it nests, as it writes the sender. A script therefore words
only its own reasons, never an engine module's or another script's. A name is lower-case letters,
digits and underscores, as a module's enumerators are named; any other traps, and an empty key is
no reason and stays empty. The mod words its reasons in its own string tables, under
`reason.script.<script>`, beside the engine's in `strings/<language>/reasons.yaml`.

### Traps and stops

A call that traps loses its result. The causes are running out of fuel, an access out of bounds, an
`unreachable`, a stack overflow, or a host call the host refuses: a command whose memory does not
read, a store past the limits, a send or store while answering an input, or an input the game does
not know. An input that returns NaN or infinity counts as a trap. A trapped or stopped input reads
as 0.

```mermaid
stateDiagram-v2
    [*] --> Loaded: Load
    Loaded --> Loaded: call returns
    Loaded --> Remade: call traps (logged, counted)
    Remade --> Loaded: handlers' instance made again
    Loaded --> Stopped: call past the time limit
    Stopped --> [*]: not called again this run
```

A trap is not the script's end, but a call past the time limit stops it for the run, logged as an
error ([why](decisions.md#scripts)). The host logs a script's first ten traps one by one, then only
counts them. A handler's effects stop where it trapped, and its instance is made again from the
module, since a trap leaves its stack where it was.

Loading a save calls `SetStore`, which replaces every script's keys and makes each loaded script's
handlers' instance again, so what a script holds is the loaded game's.

## Using it

### Declare a script

The script suite writes this definition for its C module
(`source/engine/script/tests/ScriptTests.cpp`, "every script the registry defines loads"):

```yaml
version: 1
module: events.wasm
capabilities: [log, send:Test.Pong]
events:
  - {event: Test.Ping, function: on_ping}
inputs:
  - {input: doubled, function: doubled}
```

`fuel` and `memoryPages` are left at their defaults. In a mod the file is
`defs/scripts/events.yaml`, and `module` is a path under the world's directories
([files and mods](files-and-mods.md)), such as `scripts/events.wasm`: a session leaves out a script
whose module is elsewhere, which the mod's server pack and the world's digest would not hold.

### A handler and an input in C

From `source/engine/script/tests/scripts/events.c`, shortened. The handler sends a command made
from the event it hears; the input reads another input and doubles it.

```c
#include "jettison_script.h"

static int32_t s_pings;

JETTISON_EXPORT("on_ping") void on_ping(const Test_Ping *ping)
{
	++s_pings;
	int64_t total = ping->count;
	for (uint32_t index = 0; index < ping->numbers.size; ++index)
		total += ping->numbers.data[index];
	Test_Pong pong = {.ship = ping->ship, .total = total, .text = ping->text};
	jettison_send_Test_Pong(&pong);
	jettison_log(JETTISON_INFO, ping->text.data, ping->text.size);
}

JETTISON_EXPORT("doubled") double doubled(void)
{
	return 2.0 * jettison_input("base", 4);
}
```

`s_pings` survives between handler calls, as a handler's instance is kept; in an input it would
always start from zero.

### A window with a filter over a table

The engine's test mod, `source/test/mods/loot`, whole: its description, its definition, its document and stylesheet, its
strings, and its script in C (`src/loot.c`) and in Rust (`src/loot.rs`), which do the same. The app suite runs both. Its
definition grants `ui` alone:

```yaml
version: 1
module: scripts/loot.wasm
capabilities: [ui]
events:
  - {event: Screen.Ready, function: on_ready}
  - {event: Screen.Pressed, function: on_pressed}
  - {event: Screen.Typed, function: on_typed}
```

The document names the field to type in by `autofocus`, and each row's button presses with the row's name:

```xml
<body data-model="loot">
	<input type="text" autofocus data-value="filter"/>
	<tr data-for="good : goods">
		<td>{{good.name}}</td>
		<td><button data-event-click="press('choose', good.name)">Choose</button></td>
	</tr>
</body>
```

The script fills the rows again at each letter. In C, shortened:

```c
JETTISON_EXPORT("on_ready") void on_ready(const Screen_Ready *event)
{
	jettison_ui_text(TEXT("filter"), 0, s_filter, s_filterSize);
}

JETTISON_EXPORT("on_pressed") void on_pressed(const Screen_Pressed *event)
{
	if (is(&event->name, TEXT("open")))
	{
		fill();
		jettison_ui_open(TEXT("ui/loot/loot.rml"), TEXT(""));
	}
	else if (is(&event->name, TEXT("close")))
		jettison_ui_close(TEXT("ui/loot/loot.rml"));
}
```

The offers made are on a panel the player puts where they like, `ui/loot/offers.rml`, opened by
`jettison_ui_open(TEXT("ui/loot/offers.rml"), TEXT("panel"))`. And in Rust, the rows:

```rust
fn fill(&self) {
    let passing = || GOODS.iter().zip(self.offers).filter(|(name, _)| name.contains(self.filter()));
    ui_rows("goods", passing().count() as u32);
    for (row, (name, offer)) in (0u32..).zip(passing()) {
        ui_text("goods.name", row, name);
        ui_number("goods.offer", row, offer);
    }
}
```

Keep a mod's documents in a directory of its own, `ui/loot/`: a file at a path the game has takes the place of the game's.
The mod has no [key of its own](#keys-of-the-mods-own), so the console opens its window: `mod_screens press loot open`.

### A meter

The engine's other test mod with a script, `source/test/mods/meter`, in C and in Rust as well: a [panel](ui.md#panels-on-the-hud) of who did how much, each with its share, its rate a second and a bar
that moves. It is the everyday grants in one, and the app suite runs both (`source/engine/app/tests/MeterModTests.cpp`):

```yaml
version: 1
module: ui/scripts/meter.wasm
capabilities: [ui, time, settings, actions]
actions: [toggle, colour, add, clear]
events:
  - {event: Script.Ready, function: on_start}
  - {event: Screen.Ready, function: on_ready}
  - {event: Time.Due, function: on_due}
  - {event: Action.Pressed, function: on_action}
```

- **The amounts** are an event's: a game registers one for scripts with a name and an amount, and the definition gains a line for it, as the suite's does for its own,
  `- {event: Test.Ping, function: on_amount}`. An amount that is no number, or none, adds nothing.
- **The bars** move by a timer of a tenth of a second, which stops while the meter is put away. The document sets each one's width by `data-style-width`.
- **`on_start`** reads what the player settled, its colour and whether it is away, before `on_ready` opens it. Bytes that are not as it writes them count as none.
- **Its keys** are put on by the player: `bind mods meter.toggle Key.M`. `meter colour 3` in the console picks a colour by its number, and `meter add Ash 120` tries it in a game with no such event, as the
  ground sample is.

It is `side: client`, [its script](#a-script-of-the-clients-alone) at `ui/scripts/meter.yaml`, so a player has it on a server that has not.

### Keep a value across saves, in Rust

From `source/engine/script/tests/scripts/keys.rs`, shortened. The definition grants `store`.
Storing no bytes takes a key away; `load` returns how many bytes are kept, or nothing for no key.

```rust
#![no_std]

#[path = "jettison_script.rs"]
mod jettison;

use jettison::*;

#[unsafe(export_name = "remember")]
pub extern "C" fn remember(value: i32) {
    store("count", &value.to_le_bytes());
}

#[unsafe(export_name = "recall")]
pub extern "C" fn recall() -> i32 {
    let mut bytes = [0u8; 4];
    match load("count", &mut bytes) {
        None => -1,
        Some(4) => i32::from_le_bytes(bytes),
        Some(_) => -2,
    }
}

#[unsafe(export_name = "forget")]
pub extern "C" fn forget() {
    store("count", &[]);
}
```

A real script would put a version byte in front of its count, so it can read an older layout later.

### Build the module

`jettison_add_script` (`source/CMakeLists.txt`) builds a module from C or Rust sources. The
script suite builds its own so (`source/engine/script/CMakeLists.txt`, shown for one module):

```cmake
jettison_add_script(jettison_script_test_events ALL
	OUTPUT "${script_test_modules}/events.wasm"
	SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/tests/scripts/events.c"
	INCLUDES "${CMAKE_CURRENT_SOURCE_DIR}/tests/scripts")
```

| Language | Compiled and linked by | Sources |
| --- | --- | --- |
| C | clang `--target=wasm32 -ffreestanding -nostdlib`, then `wasm-ld --no-entry` | Any number; `INCLUDES` finds `jettison_script.h` |
| Rust | rustc, a `no_std` `cdylib` for `wasm32-unknown-unknown`, linked by the same `wasm-ld` | One, the crate's root, which includes `jettison_script.rs` by `#[path]` |

Both languages get a 16 KiB stack placed first in memory, below the data, so a stack that overflows
runs off the bottom of memory and traps rather than overwrite the data. The toolchain and the
suite's modules are in [scripts in the build](build-and-gates.md#scripts-in-the-build).

### Host scripts in a game

The scripts run in the [host session](simulation.md#the-host-session), beside the world, so a
dedicated server runs a mod's scripts as a client playing alone does, and their commands go into
the world's queue as any other's. A session whose `Host::Options::scripts` holds the host's limits
loads the scripts' definitions after the game's content (`Script::LoadDefinitions`), then, in its
scripts phase once the world is registered, makes the `ScriptHost` over its own file system, gives
it the world and the game's `Host::Game::ScriptSender`, and loads every script
(`source/engine/host/src/Session.cpp`). A script that does not load is logged and left out, with its reason kept (`ScriptHost::Refused`), one
whose definition does not read as much as one whose module does not, so a mod's misspelt field
does not stop the game; the
host goes before the world on shutdown. A server's session loads the scripts of the packages it
keeps, the client's alone left out.

What drives the world does the rest, as the shell does (`source/engine/app/src/Application.cpp`):

```cpp
Host::Options options{SessionMounts(m_assets), kSimStep, kSimSeed};
options.scripts = Script::HostLimits{};
m_pSession = std::make_unique<Host::Session>(std::move(options), std::move(game));
m_simStepper.emplace(m_pSession->World());
m_pSession->Scripts().ReadFrom(m_simStepper->Current());
```

It gives the host every event it takes from the simulation (`Dispatch`) and the time once a frame (`Advance`), from which the scripts
hear `Script.Ready` and their timers; a server's loop does both as well, with seconds of its own. It writes the keys into
each save (`AddSection(Script::kStoreSection, Script::WriteStore(...))`), and restores them on a
load (`SetStore(Script::ReadStore(...))`). A game reaches the host through
`Host::Session::Scripts()`. The script suite starts a
session with a both-side mod's script, as a client and as a server, and the world applies the
command its handler sends, from the game's sender.

To let scripts send a game's command, register the command with `Reflect::Attribute::Script` and
with the world (`SimWorld::RegisterCommand`). To let a script answer a consideration, give the
decision `host.WithScripts(gameInputs)` in place of the game's inputs. The suite does both
(`source/engine/script/tests/ScriptTests.cpp`, shortened):

```cpp
Script::ScriptHost host{files};
host.SendCommandsTo(world.world, kScripts);  // kScripts: Sim::Controller{Ai, 9}
host.Load("events", Events(module));

const Script::Inputs game = [](std::string_view input) -> double
{
	if (input == "base")
		return 21.0;
	throw std::invalid_argument{std::format("no input '{}'", input)};
};
const Script::Inputs inputs = host.WithScripts(game);
CHECK(inputs("doubled") == 42.0);  // the script's, from the game's "base"
CHECK(inputs("base") == 21.0);     // the game's
```

`ScriptHost::Call` calls any export that takes and returns `i32`s, under the script's limits: the
tests' and the console's way in.

### Write the bindings, and see what scripts did

The shell's console has two commands for script authors:

| Command | What it does |
| --- | --- |
| `script_bindings <directory>` | Writes `jettison_script.h` and `jettison_script.rs` for this build's types, `jettison_midi.h` and `.rs`, and `<mod>.h` and `<mod>.rs` for each mod loaded that [offers others something](#mods-that-serve-other-mods) |
| `mod_screens [close \| take \| return \| press <script> <name> [value...]]` | Lists the documents the scripts have open; closes the front window, gives it the keyboard or gives that back; or presses something for a script to hear |
| `<mod> [<action> [value...]]` | Lists the [keys of that mod's own](#keys-of-the-mods-own), or does what one does |
| `mods [on <name> [needs] \| off <name> \| up <name> \| down <name> \| all off \| all back]` | Lists the player's mods, and turns them [on and off](files-and-mods.md#on-and-off) |
| `panels [arrange \| done \| move <panel> <across> <down> \| size <panel> <width> <height> \| hide <panel> \| show <panel> \| reset <panel>]` | Lists the HUD's [panels](ui.md#panels-on-the-hud), or arranges them, across and down from 0 to 1; what changes is kept in the settings |
| `scripts` | Lists each loaded script: its calls, its traps, the fuel its last call and its dearest used, whether it is stopped, and its last trap; and what each offers other mods |

Write the bindings from the build a mod targets, and build the mod's scripts against them
([the guide](guide.md#build-the-script-if-there-is-one)).

## Limits and open work

- Scripts are not compiled ahead of time, and only a profile that finds them dear brings that
  back: WAMR's compiled code counts no fuel, so only handlers, outside the step, could run so.
  `wamrc` is in the devenv for then ([build and gates](build-and-gates.md#dependencies)).

## Decisions

The settled choices are in [decisions](decisions.md#scripts).

## Source

| Path | Holds |
| --- | --- |
| `source/engine/script/include/jettison/script/ScriptHost.h` | `ScriptHost`, `HostLimits`, `ScriptStore`, `ScriptStatus`, `ScriptError` |
| `source/engine/script/include/jettison/script/Screens.h` | `Screens`, what shows the scripts' documents, and the `Screen.` events |
| `source/engine/app/src/ModScreens.h` | The scripts' screens joined to the game UI |
| `source/engine/app/src/ModActions.h` | The mods' keys and console commands |
| `source/engine/app/src/ModSettings.h` | The file of what mods keep for the player |
| `source/engine/script/include/jettison/script/Midi.h`, `Files.h` | What does `midi` and `files` for a host, and the `Midi.` events |
| `source/engine/app/src/ModMidi.h`, `ModFiles.h` | Both for the shell, over `Input::MidiExchange` and the player's folder |
| `assets/bindings/` | `jettison_midi.h` and `.rs`, which `script_bindings` writes out |
| `source/engine/script/include/jettison/script/ScriptEvents.h` | `Script.Ready`, `Mod.Ready`, `Time.Due`, `Action.Pressed`, `Script.Values` |
| `source/engine/script/include/jettison/script/ScriptDefinition.h` | `ScriptDefinition`, `EventHandler`, `InputFunction`, `FunctionOffer`, `NamedShape` |
| `source/external/wamr/fuel-left.patch` | The change to WAMR that hands back the fuel a call left, and lets an import take some |
| `source/engine/script/src/Bindings.h` | The layouts, `Header`, `RustModule`, `LibraryHeader` and `LibraryRustModule`, private to the module: the host's `WriteHeader`, `WriteRustModule` and `WriteLibraries` generate the bindings |
| `source/engine/script/tests/` | The suite, its types (`TestTypes.h`) and its C and Rust modules (`scripts/`) |
| `source/external/wamr/CMakeLists.txt` | WAMR's build options, and why each |
| `source/CMakeLists.txt` | `jettison_add_script` |

The module depends on `core`, `reflect`, `serialise`, `sim` and `vfs`, and links WAMR privately.
It is built under the simulation's determinism rules.
