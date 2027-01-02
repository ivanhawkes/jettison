# Files, packs and mods

Every file the engine reads as content, a model, a scene, a definition or a string table, goes
through one virtual file system. It stacks several sources of files, called mounts, so that a
[game](glossary.md#game)'s content sits over the engine's assets and a player's
[mods](glossary.md#mod) sit over the game's. A mod changes the game by adding files or shadowing
existing ones, and never by editing them. A file may be loose in a directory, for its author, or
inside a [pack](glossary.md#pack), one file holding a whole tree, for its players. This document
also covers definition [layering](glossary.md#layering) and the resource manager; the modder's
how-to is in the [guide](guide.md#making-and-releasing-a-mod).

## Concepts

| Term | What it is |
| --- | --- |
| Virtual path | A file's name inside the file system: relative, forward-slashed, the same on every machine (`models/arm.glb`) |
| Mount | One source of files, a directory or a pack, with a name (`engine`, `base`, `mod:ships`, `user`) and a place in the stack |
| Shadowing | A later mount's file at a path hides an earlier mount's file at the same path |
| Resource | A value decoded from a file (a model, a rig, a material), loaded on the I/O worker and shared by handle |

The glossary defines the rest: [pack](glossary.md#pack), [package](glossary.md#package),
[mod](glossary.md#mod), [definition](glossary.md#definition), [patch](glossary.md#patch) and
[layering](glossary.md#layering).

### Virtual paths

A virtual path is relative to the root of every mount: `scene/main.yaml` names the same file in
the engine's assets, a game's content and a mod. Its segments are never empty, `.` or `..`, and it
holds no backslash, colon or control character, so data cannot name a file outside a mount and a
path means the same on every platform. Paths are case-sensitive, as the disk is. A path that breaks
the rules is a mistake in the data: every call on the file system throws `std::invalid_argument`
for one, rather than answering as if the file were absent. `FileSystem::IsValidPath` tests one.

## How it works

### The file system

`Vfs::FileSystem` holds the mounts in order and answers every read by walking them from the top,
whether a mount is a directory or a pack.

| Call | What it does |
| --- | --- |
| `AddMount` | Adds a mount on top. A regular file is mounted as a pack. Names must be unique |
| `SetHidden` | Hides a mount or shows it, while others read: no call but those given the mount itself finds a hidden one's files. Its index stays |
| `Exists`, `Find` | Whether a file is there; `Find` also gives its mount index, time and size, a loose file's device, inode and inode change time, and whether its pack holds it compressed |
| `Read` | The topmost file's bytes, or none |
| `FindInMount` | `Find` in one mount alone, absent though another mount has it: for a file used only with another from the same mount, as a model's [meshlet page file](rendering.md#the-meshlet-page-file) is with its GLB |
| `ReadInMount`, `EnumerateInMount` | A file's bytes, and the files under a directory, in one mount alone, as it was mounted: what a package's own description and world are (`Host::DescribePackage`, `Host::DescribeWorldContent`), where mounting its source again could read another pack put in its place |
| `ReadRangeInMount` | A range of the file's bytes in one mount alone, from an offset, for a size, without reading the rest ([packs](#packs)); a range past the file's end is refused, naming it |
| `ReadRangeOf` | A range of the file `Find` gave the info of, from that file alone, in its mount: none once the path there names another file or none, or the file has changed: a loose file whose size, time, inode or inode change time, read from the descriptor read, differs, or which is no longer a regular file (opened without blocking, so a FIFO is refused, not waited on); a pack opened again, or written over in place as the range was read (one unlinked is still the pack read), so what a reader checked and what it reads next are one file, as `Find` and then `ReadRangeInMount` need not be ([audio](audio.md#files-and-formats)) |
| `BytesRead` | The bytes every read of every mount has returned so far, for a test or a profile to take the difference of |
| `ReadLayers` | The file at the path in every mount that has one, the bottom mount's first |
| `ReadPatched` | A file with its patches, by the layering rules below: the topmost whole file, then the patches over it in mount order |
| `Refresh` | Opens again each pack whose file has changed on the disk ([packs](#packs)) |
| `Write` | Writes to the writable mount, replacing a file whole and durably |
| `Enumerate` | Every file under a directory, across all mounts, each once, sorted |

At most one mount is writable, and it must be the last, so a file written is the file read back.
A pack is never writable. `Write` replaces a file whole through `Core::WriteFileDurably`, so no
reader, crash or power cut finds half a file ([durable writes](persistence.md#durable-writes)).

`Enumerate` leaves out a file whose name is not a valid virtual path, since nothing could read it.
A symbolic link inside a mounted directory is followed. **A mod's may not lead out of its directory:** its mount is confined (`Mount::confined`), so that a mod from a stranger cannot have a file of the player's read through a link, and one with such a link is left out, the link named on the screen
of the mods. A link within the mod is followed, and `mods/<name>` may itself be a link, as it is the player who puts it there. In a development build a mod's links may lead anywhere (`Host::kModsConfined`), but a [set-up as text](#a-set-up-as-text) is never made with a file from outside. A game's own server, which mounts its mods itself, sets `confined` to the same.

Mounts are added at start-up, before anything reads; after that the `const` calls, `Refresh` too, are
safe from any thread, so the I/O worker and the main thread read at once.

### The shell's mounts

The [shell](glossary.md#shell) builds the stack in `App::MountAssets`, from the bottom up, as the
diagram shows; a read takes the first file it finds from the top.

```mermaid
flowchart BT
    engine["engine: the engine's assets<br/>(directory or assets.pack)"]
    base["base: the game's content<br/>(directory or pack; absent when none)"]
    mods["mod:identifier, one per enabled mod,<br/>in the order of mods.yaml"]
    user["user: the user's data directory<br/>(writable; saves go here)"]
    engine --> base --> mods --> user
```

1. **`engine`**: the engine's assets (`assets/`), what the shell needs to start and draw with no
   game: the compiled shaders and programs, the fonts, the saves screen and its stylesheets, and
   the engine's string tables. By default the staged directory beside the executable or, failing
   that, `assets.pack` beside it; `--assets` names either.
2. **`base`**, or the content's `identifier`: the game's content, its definitions, scenes, models and
   sounds, under the name its `mod.yaml` gives, so a mod can require it and a server's session names
   it the same. It is found the same
   way from the program's own subdirectory, or named with `--content`. The shell alone runs with none.
3. **`mod:<identifier>`**: each enabled mod, in the player's order (below).
4. **`user`**: the user's data directory, writable and last.

The shell logs every mount in order, with its kind of source. Mods live in
`~/.local/share/<game>/mods` and the list is `~/.config/<game>/mods.yaml`, by the game's name
([user directories](runtime.md#user-directories)). The user mount's root is the data directory, so
the mods also appear under `mods/` in the virtual tree, where nothing reads them.

A game or tool that composes its own start-up mounts content through `Host::Session` instead
([the host session](simulation.md#the-host-session)): `Options::content` lists read-only mounts in
order, each package's description checked the same way. A mod mounts as `mod:<identifier>` there
too (`Host::kModMountPrefix`, its identifier `Host::PackageIdentifier`'s), as the shell's session and
a game's server mount it, so one mod is one package to every check, the [world content](#the-servers-world-content)'s included.

### Engine assets and game content

The engine's assets and a game's content are two trees, each staged by the build and each
packable. No engine code reads the game's content by a host path. The default scene is the game's
(`Game::DefaultScene`, `scene/main.yaml` unless the game names another), read through the mounts.
The shell plays `audio/music/drift.flac` if the content has it. `--scene` alone still names a file
on disk, for the development scenes the reference views use
([the command line](app-shell.md#the-command-line)).

The build stages a tree with `jettison_add_assets`, which copies it beside the build on every build
of the target, so an edit reaches the running app's copy. `jettison_use_content` makes a staged tree
an executable's default content; each program's is listed in [the
programs](app-shell.md#the-programs). The test content is cooked after it is staged ([the engine's
content](dense-geometry-and-ray-tracing.md#the-cook)), and several engine suites read its sources,
through `JETTISON_TEST_CONTENT_DIR`.

### Packages and `mod.yaml`

A package may describe itself in `mod.yaml` at its root (`Host::PackageDescription`):

| Field | Meaning |
| --- | --- |
| `version` | The format of this file, 1 |
| `name` | What the log and the screen of the player's mods show |
| `release` | The package's own version, which a save records it by |
| `author` | Who made it, for that screen |
| `about` | A line on what it is, for that screen. All four are shown as plain text, cut to a length |
| `engine` | The oldest engine version it runs on, `major.minor.patch`; empty for any |
| `requires` | The packages that must be mounted before it: a mod by its identifier (`copper`, mounted as `mod:copper`), a game's content by its `identifier`, the engine's assets as `engine`. `copper>=1.2.0` asks for that release or a later one; the engine's version is asked for by `engine` |
| `side` | `both`, the default, or `client`: the player's own, its look, its screens and [their scripts](scripts.md#a-script-of-the-clients-alone), which a server leaves out and players need not match |
| `identifier` | A game's content only: the name it mounts under, which a mod's `requires` names it by (`manifest`); `base` when left out |

A `requires` names a mod the same on every end, by its identifier, and the engine finds it by its
mount (`Host::Fulfils`): `requires: [copper]` is met by `mod:copper`, mounted before it. A mod named
by its mount, `requires: [mod:copper]`, makes the description fail to read, the reason naming the
identifier form (`copper`); a mod it requires that is not mounted before it is refused, naming both.
One function keeps these rules, the engine version and the side for every package
(`Host::CheckPackage`), against the mounts before it: a session's content phase and the shell's
mounts call it alike, so `requires: [engine]` is met by the engine's assets on both.

A mod with no `mod.yaml` still mounts, under its identifier and of no release. A field the
description does not have, such as a misspelt `relase`, makes it fail to read. The engine version
is the project's version in the top `CMakeLists.txt` (`Core::EngineVersion`). The content is held
stricter than a mod: content for a newer engine stops the start-up, since a game cannot run without
it, and content may require only `engine`, the one mount below it.

A package's world is what a server reads, under `defs/`, `scripts/`, `collision/`, the collision
files baked from its models ([physics](physics.md#a-models-collision-shape)), and `navigation/`, the meshes
baked of those ([AI](ai.md#navigation-meshes)) (`Host::kWorldDirectories`); the rest (models, textures, scenes, UI, sounds and string tables) is
presentation ([decisions](decisions.md#files-packs-and-mods)). A package for the client alone may
hold no world, so one that does is refused: left out as a mod, a start-up failure as content. Its
[panels with no code](ui.md#a-hud-mod-with-no-code) are therefore defined under `ui/panels/`, and its
[scripts](scripts.md#a-script-of-the-clients-alone) under `ui/scripts/`.

A player joins a server with mods it has not got, and the server neither asks for them nor refuses the player for one ([the user's
rule](decisions.md#files-packs-and-mods)). What matters is what a mod needs and what is there: a client's mod may require another of the client's or one of both sides, and a script that needs what the game does not
have is left out, its reason naming that. A
server's session (`Host::Options::server`) leaves the client's packages out, logged, before its
content phase checks the rest, so a world package that requires a cosmetic one fails there.

### The server's world content

A client must run on the definitions its server plays by. `Host::DescribeWorldContent` lists the
packages a file system's world comes from, in mount order: each package holding world content, by
its mount name, its release and a digest of its world files' paths and bytes, each read from the
mount as it was mounted, so a pack replaced on the disk since does not change what a session says
it runs on. A package of presentation alone (the engine's assets, a client's cosmetic mod) is not
listed, so it need not match, and nor is the writable mount, the player's own, which no session runs
on. A server's game sends the list, `Host::EncodeWorldContent`'s bytes, in its own welcome to a
client it admits; the client compares it with its own, and `Host::ContentDifference` names the first
package that differs (one the server runs on and the client lacks, another release, other world
files, one only the client holds, or another order), which the client shows rather than a world it
cannot read. The engine's handshake does not carry it: what a welcome holds is the game's
([networking](networking.md#the-handshake)).

### The player's mod list

A mod is a directory or a `.pack` file in the mods directory. Its identifier is the directory's
name, or the pack's without `.pack`, so `ships/` and `ships.pack` are the same mod to a save and
to another mod's `requires`. If both are present, the pack is reported and the directory kept.
Anything else in the mods directory is reported and ignored.

The order is the player's, in `mods.yaml` (`App::ModList`) beside `settings.yaml`: the mods in
mount order, a later one winning, each enabled or not, and a signed mod's key
([signed packs](#signed-packs)). The console's `mods` writes it, and the player may
edit it by hand. The diagram shows how `MountAssets` reads it.

```mermaid
flowchart TD
    find["Find the mods in the mods directory"] --> list["Read mods.yaml"]
    list -->|"does not read"| broken["Report it, leave the file alone,<br/>mount every mod found by identifier"]
    list --> add["Add each mod found and not listed at the end,<br/>enabled, in identifier byte order;<br/>write the list again"]
    add --> each{"Each entry, in order"}
    each -->|"not in the directory"| missing["Report it; it keeps its place"]
    each -->|"disabled"| skip["Mount it hidden if it is of screens alone,<br/>or else skip it"]
    each -->|"found and enabled"| check{"Does its mod.yaml read,<br/>is the engine new enough, and is<br/>every mod it requires mounted before it?"}
    check -->|"no"| out["Report the reason; leave it out"]
    check -->|"yes"| mount["Mount it as mod:identifier;<br/>record its release for saves"]
```

A directory dropped into the mods directory works at once, and one bad mod, a damaged pack
included, never stops the game.
The list is not reordered to satisfy `requires`; the reason says which mod is missing.

Why a mod is not loaded is one answer, whoever asks (`App::Mods::Judge`): a kind (`App::ModWhy`), the names it is about and a line for the log. Its words are in the string tables, `mods.why`, in every language the
engine has. What a mod requires and lacks is told by name: another that is not here, is off, comes after it, is of an older release than it asks for or is itself not loaded, or two that require each other. A mod may also be loaded but for a part: a script that
needs a command, a component or an event the game does not give, or a function that [another mod](scripts.md#mods-that-serve-other-mods) does not (`ScriptHost::Refused`), one that was stopped, one that goes without [a mod it calls on](scripts.md#mods-that-serve-other-mods), a panel refused.

What a mod is, is found from its files, never declared. It is *live*, and may come and go as the game runs, if it holds only `ui/` and `strings/`, and no picture of its is at the path of another's, since a picture is read once.
What it asks for is its scripts' capabilities, events and inputs, its panels, whether it changes the game's own screens, and whether it holds content (`FoundMod::asks`).
What it can have done by the [libraries](scripts.md#mods-that-serve-other-mods) it calls on or hears is a line for each of them, all the way down (`App::Mods::Through`): what that one may do beyond its own windows, panels and keys, whether it is on or off.

#### On and off

The console has the list as `mods`, and what a player does to it (`App::ModDeed`):

| Command | What it does |
| --- | --- |
| `mods` | Every mod in order: on or off, loaded or not and why not, and what of it is left out |
| `mods on <name> [needs]` | Turns it on. Where it needs others that are off, all the way down, it is refused and names them, until `needs` says yes to them all; what comes after what needs it in the order is moved before it |
| `mods off <name>` | Turns it off, and says which others are not loaded without it. Those stay on in the list, so they are back once it is |
| `mods up <name>`, `mods down <name>` | Moves it one place, a later one winning; refused where one would then come before what it needs |
| `mods show`, `mods hide` | [The screen](#the-screen-of-the-mods) |
| `mods copy <name>`, `mods paste [text]` | [A set-up as text](#a-set-up-as-text): onto the clipboard, and from it or from the text given |
| `mods all off`, `mods all back` | Turns every mod off, to find the one at fault, and back on those that were, in that run |

A mod that needs one not here, one that cannot load, or one that needs it in turn is refused, naming that one. Each deed is a plan first (`App::Mods::Plan`), which the player says yes to, and is refused if the file was changed meanwhile so that the plan is another.

A live mod comes and goes at once (`App::ShowLiveMods`, `App::FollowMods`): its mount is shown or hidden in the shell's files and the session's, its scripts are loaded or unloaded, its windows and panels open or close, its keys work or rest, and the screens are read again with or without its looks and texts. Any other waits for the next start, and so does one that needs such a one, and a change of the order.

#### The screen of the mods

The shell's own, over the same list (`App::ModsScreen`, `ui/mods.rml`): F10, the gamepad's right stick pressed, `mods show` on the console, or a game's menu by `App::Shell::ShowMods`.
Each row is a mod by its name with whether it is loaded, off, loaded in part, waiting for the next start or not loaded. The one chosen has its author, its line, why it is not loaded, what of it is left out, what it does, in words, and does through others, what it needs and
its [keys](scripts.md#keys-of-the-mods-own) with what they are on. Typing in its field finds mods by their name, identifier or author.

It is gone over whole by the arrows, Enter and Tab, and by a gamepad as a [mod's window](scripts.md#a-screen-of-the-mods-own) is, in the context `windows`. What needs others, or takes others with it, is asked as one question with their names.
Escape, or the gamepad's B, says no to a question, and with none asked closes the screen. The keys stay on the row chosen where the screen is read again, as at a new language.

On a server, which the game tells it of (`App::Shell::SetServerMods`, with the `Host::WorldContent` of the welcome), it says which mods the server asks for, and that the player's own of screens alone stay.

The words of a mod's maker are text: no markup in them is read, a name of the string tables' among them is not looked up, and each is cut to a length, on one line.

#### A set-up as text

A mod of screens with no script goes out as one line of text, to send or to post, and comes in by being pasted: *Copy as text* and *Paste a set-up* on [the screen](#the-screen-of-the-mods), or `mods copy` and `mods paste`. The line is `jettison-hud:`, the mod's name, a colon, and its
[pack](#packs) as base64 of the letters that a link may have (`App::WriteSetup`, `App::ReadSetup`).

- **The player is shown it first:** its name and maker, its line, what it asks for in the words of the mod list, how many files and bytes it is, and that it holds no script. Nothing is put in until they say yes.
- **It is another mod,** a `.pack` in the mods directory, and never written over one: where there is a mod of its name it is `wings-2`. It is on, and there at the next start, as a mount is made at a start alone.
- **It is from a stranger, so it is held to less than a mod is.** It may hold `mod.yaml`, `ui/` and `strings/`, and not `ui/scripts/` or a `.wasm`. The text has 1,048,576 characters at the most, which is looked at before it is decoded, and its files are 256 and 8 MiB at the most, by what the pack says,
  before one is unpacked. A path out of its folder is refused as [any pack's](#packs) is. Then each file is read, so that a damaged one is known before it is put in.
- **What goes out** of a directory is what may come in: its maker's sources and whatever is beside `mod.yaml` stay, and a mod that holds more is refused, naming the file.

What is pasted is told apart by what it is: no set-up, damaged or cut short, too long, too large, or one that holds something else. Each has its words in `mods.screen.setup`.

#### How far a mod may go

Mods are trusted until the player says otherwise ([decisions](decisions.md#files-packs-and-mods)). The list keeps what each asked for when it was turned on (`asked`), or at the first start with it. One that asks for more later stays on, and the screen and the console say what is new
until the player has seen it, by `mods seen` or on the screen.

A game may name its parts (`App::Game::Areas`), each with the commands, components and events that are of it, by their registered names. For each that a mod asks for anything of, by itself or through a library, the player lets it do nothing, look or act (`App::Allowance`). It begins at act, all that it
asks for, unless the game begins the area lower (`Area::mods`), and a game may hold mods below act in one whatever the player says (`Area::modsMost`), or out of it. A mod that may only look has its commands dropped; one that may do nothing finds the components on no entity and hears of none of the events (`ScriptHost::Withhold`). Its scripts run on. The types of no area are not asked about, and what
the game [publishes](ui.md#a-hud-mod-with-no-code) is every mod's. An area's name has its words in the game's string tables, `areas.name.<name>`. One is the engine's, in every game: `midi`, [the player's instruments](midi-mods.md#for-a-game).

A mod's windows that open by themselves do not take the keyboard until the player says yes for that mod (`keyboard`).

| Command | What it does |
| --- | --- |
| `mods allow <name> <area> <nothing, look or act>` | How far it may go in an area |
| `mods keyboard <name> <on or off>` | Whether its windows take the keyboard as they open by themselves |
| `mods seen <name>` | What it newly asks for is new no longer |

#### A start that does not finish, and a save's mods

A mod turned on, or found, since the last start that went well is *fresh* in the list, and the list says while a start with one is under way. If the program ends before it has drawn its first 120 frames, by a crash, by a mod that stops the start or by being killed, the next start leaves
the fresh ones out and shows the screen, which offers to leave each off or try it again. A run that is a test's (`--smoke-test`, `--frame-step`) neither says so nor is stopped by it. `--check` and
`--describe` read the mods as a start would and leave the list's file as it is: a mod new to the directory is not added to it, and no key is pinned.
One turned on while those frames are drawn was not in that start, and stays fresh for the next.

A save loaded that was made with mods not loaded now shows the screen with those that are here, and what they need, to be turned on with one yes, and names those that are not here. It is asked once a run for the same ones, and not at all where none is here: the log has the
[differences](persistence.md#loading-in-the-shell). The save is loaded either way.

Turning a mod off erases nothing: its settings, its keys and what it keeps in a save are there when it is back.

The list is changed as its file has it at that moment (`App::Mods::Change`), so what the player changed by hand meanwhile is kept; a file that does not read is not written over. It is written whole, beside the old one and then in its place.

`MountAssets` returns the mods it mounted, with their releases (`Sim::ModVersion`), which a save
records ([loading in the shell](persistence.md#loading-in-the-shell)).

### Packs

A pack exists for shipping: one file to hand out instead of a tree, read without unpacking. Each
file in it is stored as it is or compressed as one zstd frame, so one file reads without the rest.

| Part | Contents (little-endian) |
| --- | --- |
| Header | `JETPACK` and a zero byte; u32 layout (1); u32 file count; u64 index offset; u64 index size |
| Data | Every file's bytes as stored, in the index's order |
| Index | For each file: u32 path length, the path, u8 method (0 stored, 1 zstd), u64 offset, u64 stored size, u64 size |
| Signature | In a [signed pack](#signed-packs) alone: the signer's Ed25519 public key (32 bytes), then the signature (64 bytes) of every byte before it |

The index is sorted by path, each path once, and every file's bytes lie between the header and the
index. The index is checked whole as the pack is mounted; a pack that breaks the layout, any
truncated prefix included (but a signed pack's without its signature, a pack not signed), is refused with a message naming what is wrong, and so is a compressed
file whose size is more than its stored bytes can hold: a zstd block regenerates at most 128 KiB
and takes four bytes at the least, so a size past 32,768 times the stored bytes is never allocated.
A compressed file's frame checksum and size are checked as it is read; a stored file is not checked.
`ReadRangeInMount` reads a stored file's range in place, from the pack's file, and a loose file's from the
disk. A compressed file's frame cannot be entered part-way, so its range is cut from the whole
file, decompressed: no cheaper than `Read`, and the whole file's range is `Read`'s buffer itself, not a
copy of it. So the packer stores a file read in ranges as it is,
however well it would compress (`PackOptions::storedSuffixes`: the cook's meshlet page files,
whose pages are read one at a time, sound files, `.wav`, `.flac`, `.mp3` and `.ogg`, read a
read-ahead at a time as they play, [audio](audio.md#files-and-formats), textures, `.ktx2`, read a
level at a time, [rendering](rendering.md#streaming-textures), and films, `.webm`, read a window at a
time, [video](video.md)), and its ranges are read in place. A
reader of ranges reads a file a pack made with other options holds compressed whole, once
(`FileInfo::compressed`).

A file is compressed only where that pays. The packer tries zstd at level 1 and stores the file as
it is unless that saves at least a thirty-second of it, then compresses the files that pass at the
chosen level, 19 by default. KTX 2 textures are already supercompressed, and glTF models and music
barely shrink, so the high level is spent only where it helps.

The pack's file stays open and is read with `pread`, which keeps no file position, so two threads
read at once. A pack replaced on the disk is still read as it was mounted, rather than at the old
offsets of the new file, until `FileSystem::Refresh`: it opens the file again when its time, size
or inode is no longer the open pack's, and reads from the new pack from then on, while a read
already begun finishes on the old one. The resource manager calls it before each hot-reload check
([resources](#resources)), so a development run sees a rebuilt mod without a restart; every file
in a rewritten pack counts as changed, since a pack has one time. A pack that does not open, a
copy half written, a damaged one or no regular file at all (a FIFO is refused, not waited on) keeps
the old pack and logs a warning, once, and is tried again when the file changes again. That holds
for a pack replaced by a new file, as `WritePack` writes one, renamed over the old: the old file is
still open, and read. A pack written over in place has no old file left to read, so its files fail
to read until it is whole again, and the warning says so: every read checks the open file's device,
inode, size and modification time against the pack opened, after its bytes are read, so `Read` and
`ReadRangeInMount` throw and `ReadRangeOf` gives none. A known limit: a pack written over in place at the
same size, its modification time put back, passes that check, since the change time, which
unlinking a pack also moves, is left out.
A pack removed from the disk is no change: the file still open is read, as it was, until a pack is
put back.
A file's info in a pack carries how many times the pack has been opened again, so even a pack
written to keep its time and its files' sizes counts as changed. With no `Refresh`, as in a shipped
build, a pack stays as mounted.

`Vfs::WritePack` writes a pack, the same files always giving the same bytes, to a partial file of its
own beside the output ([persistence](persistence.md)), renamed over it once complete, so a reader never
finds half a pack. An output inside a directory it packs is refused, since the next pack would hold this
one, and a file or a directory that cannot be looked up is an error, not a file left out. Files whose
names no virtual path could have are left out and listed in `PackSummary::skipped`.

### Signed packs

A pack can be signed as a whole, so that a player's game takes a mod's next release from whoever
released the one installed, and from no one else. `jettison_pack --new-key <key file>` makes an
author's key: its seed, 64 hexadecimal digits, in a file only its owner can read, and its public key
logged. `jettison_pack <directory> <pack> --sign <key file>` signs the pack it writes
(`PackOptions::signer`) with libsodium's Ed25519ph over every byte of it, and appends the public key
and the signature after the index. A key handed out in its own pack would let anyone sign as its author, so
the packer refuses a signed pack that would hold its key file, whatever that is called and through whatever link,
and one written over it.

As it is mounted, a signed pack is read whole and its signature checked against the key it names,
which `FileSystem::SignerOf` gives from then on; a pack with a byte changed since it was signed is
refused. A mount may name the key its source must be signed by (`Mount::key`), and then refuses a
directory, a pack not signed and a pack signed by another key. A pack opened again by `Refresh` must
have the signer it was mounted with, or the one before it is kept. A pack with its signature cut off
is a pack not signed, which only a mount naming a key refuses.

The player's mod list pins a signed mod's key, as an SSH client pins a host's: the first mount of it
signed writes the key into its entry in `mods.yaml` (`key`), and from then on a pack of it signed by
another key, or not signed, is left out, saying so, until the player removes the key. A mod not
signed mounts as before, and the log says it is not signed.

The signature is checked as the pack mounts, not as each file is read, so a pack written over in
place after its mount is not checked again until it is opened again. Checking reads the whole pack:
512 MiB took 1.1 s on the debug build (2026-12-02), and the shell checks a mod's pack twice, once to
read its description and check it, mounted alone, and once to mount it.

### What a loader checks

A mod can ship a file of any format the engine reads, so each loader checks what a file declares
before anything follows it ([loading bytes](coding-standards.md#errors)), in one function that names
the file in its refusal. Where a library parses the format, the engine's checks come first, and the
library's own refusals after them. The engine's own loaders are fuzzed on demand, not in the gate ([fuzzing](build-and-gates.md#fuzzing)).

| Format | Loader | Checked before it is read |
| --- | --- | --- |
| glTF model | `Geometry::GltfFile::Parse` | Every index, view, accessor and compressed view within the file, each accessor's type the one its use allows, the decoded sizes and the vertices bounded, and its extras and material factors as the format allows; the list, with the reasons, is [the cooked model](rendering.md#the-cooked-model)'s, and clip events' are in [clip events](animation.md#clip-events). A camera's animated lens (`KHR_animation_pointer`), read from the JSON fastgltf has already parsed, names a perspective camera of the file's or moves nothing, and its angles are from 0 to half a turn |
| MetaHuman DNA (the cook only) | `Cook::MetaHumanGlb` | Its file one the cook can open, since Epic's DNA library asserts on one it cannot; then the library's reader, its version one the library knows; every index the cook follows (a layout's attributes, a face's layouts, an influence's joint, a shape's channel and vertices, a joint's parent before it) within its DNA, and every value finite ([a MetaHuman from its DNA](characters.md#a-metahuman-from-its-dna)) |
| MetaHuman rig (`<name>.head.rig`, `.body.rig`) | `Animation::ControlRig::Read`, which the cook runs on each rig it writes | Epic's DNA library's reader, its version one it knows, which bounds every array it reads by the file's size; then every index RigLogic follows within the DNA (a control, a joint's attribute, a joint, a shape, a map, a solver, a pose), each mapping's arrays alike in length, a joint group's values its inputs times its outputs, each mapping's levels one a level and within its rows, a solver's and a twist's inputs quaternions of four controls named `<joint>.qx` to `<joint>.qw` for a joint of the DNA's (a refusal naming the control), every enumeration one RigLogic knows, a level at least, and no machine-learned behaviour, which RigLogic would assert or read past on otherwise ([RigLogic in the engine](characters.md#riglogic-in-the-engine)) |
| Meshlet page file | `Geometry::ReadMeshletFile`, or from its first bytes by range `ReadMeshletHeadSize` and `ReadMeshletHead` (given the file's size), `DecodeMeshletPage` | A head length within the file and equal to where the head's records end; the page data's length the file's size less the head's; every page within the page data in arithmetic that cannot overflow; every count bounded by the bytes left before anything is allocated; the parts tiling every table in order; every index within its part; the depths' trees reached from their roots, each node a child of one; a page's meshlets filling it in turn and decoding within 128 KiB; a stride of whole words its type fits; bounds and errors not negative or not a number; a decoded triangle within its meshlet's vertices ([the meshlet page file](rendering.md#the-meshlet-page-file)) |
| Opacity file | `Geometry::ReadOpacityFile` | Every count within the bytes left before anything is allocated; each triangle's index one of its part's or a state; no subdivision past 6; the states as long as those take, and no bytes left over; then that it is its GLB's cook and each part as long as its primitive ([opacity micromaps](rendering.md#opacity-micromaps)) |
| Ears (`audio/ears/<head>.bin`) | `Acoustics::Ears` | The one length it can have, each ear's delay within what the filter keeps, and each filter's first tap over nothing ([headphones](audio.md#headphones)) |
| Pack | `Vfs` (mount) | Its header and index whole, each file within the data, a compressed file's size within what its frame can hold, and a signed pack's signature over every byte before it ([packs](#packs), [signed packs](#signed-packs)) |
| A set-up's text | `App::ReadSetup` | Its mark, its length, its name of letters, digits, `-` and `_`, its base64; then as a pack, and its paths, files and bytes by the pack's index, before any is unpacked ([a set-up as text](#a-set-up-as-text)) |
| KTX 2 texture | `Render::DecodeKtx2`; read by range, `Ktx2HeadBytes` and `ReadKtx2Levels` | Its header, and every region its index names (data format, key/value, supercompression data, each level) within the file, before libktx allocates for any; 16,384 texels a side; each level within the bytes it has. Read by range ([streaming textures](rendering.md#streaming-textures)): the header's regions within the file's size before more is read, each level within it and no larger inflated than a texture of the largest size, and a range's bytes the length its levels take |
| PNG, JPEG and stb_image's others | `Render::DecodeImage` | Its size from its header, 4,096 texels a side, before stb_image allocates |
| IES profile (the cook only) | `Cook::ReadProfile` | LM-63 of type C with `TILT=NONE`, its vertical angles from 0 or 90 to 90 or 180 and its horizontal ones 0 alone or 0 to 90, 180 or 360, each rising; every count bounded before anything is allocated; no candela negative, and not all 0. A refusal names the line ([light shapes](rendering.md#light-shapes)) |
| World save, save game | `Sim::SimWorld::Load`, `Sim::SaveGame::Read` | Every count within the data; the entity storage's entities in use within its length, each entity once; a component's entities among them |
| Network message | `Net::Wire` | A message's kind and a snapshot's step within the opened bytes, a hello's fields within its body |
| Collision file | `Physics::ReadCollisionFile` | Its shape a compound of convex hulls, meshes and height fields; every size, point and offset finite and within 10^7 m, a mesh's indices within its vertices. A part kept as Jolt built it, of this Jolt, and all that Jolt goes by in it, before Jolt reads it ([parts kept so](physics.md#parts-kept-as-jolt-built-them)) |
| Clip file | `Animation::ReadClipFile` | Its version, names, nodes, times and values ([clips](animation.md)) |
| Control file | `Animation::ReadControlFile`, which the cook runs on each control file it copies | Its version, layers' names, each rule's tags, layer, clip, blend space or machine, fade, weight, speed and shapes; each machine's states and ways, none leading nowhere or led to by none, and no more than 256 states with those of the machines within it ([tags and the control file](animation.md#tags-and-the-control-file)) |
| Blend space | `Animation::ReadBlendSpace` | Its version, axes, and each sample's clip and point, no two at one, and two axes' samples not on one line ([blend spaces](characters.md#blend-spaces)) |
| String table | `Ui::StringTable::Load` | A table's shape and version, and a translation's arguments and expressions its base text's ([string tables](ui.md#string-tables)) |
| Script module | `Script::ScriptHost::Load` | At most 4 MiB; WebAssembly's magic and version 1; each section one of the format's, within the module, and a section of entries holding no more of them than it has bytes; then WAMR's validation, and its imports and exports ([scripts](scripts.md)) |
| Film | `Video::Film` | Not compressed in its pack; WebM, by nestegg; its length within 4 hours, at most 8 tracks, one AV1 picture track (not encrypted) of at most 2,048 pixels a side, and Opus sound of one or two channels with a whole Opus header, each a `Video::FilmLimits` a caller may tighten; as it plays, each packet within 8 MiB and each picture the track's size, 8-bit 4:2:0 and of a matrix it plays ([untrusted files](video.md#untrusted-files)) |
| Film's subtitles (`.srt`) | `Ui::ReadFilmText` | At most 1 MiB and 7,200 lines; UTF-8; each line its number, two times written as the format has them, the second later, and at most 4 KiB of text ([subtitles](ui.md#subtitles)) |
| Sound | `Audio::AudioSystem` (the VFS bridge) | At most 64 MiB; a WAV's RIFF size, chunks, format and data within the file, and its marks within their chunk; a FLAC's metadata blocks, the first its stream information; an MP3's tag and first frame header; an Ogg's first page, a Vorbis header of version 0, a channel at least, 8 to 192 kHz and its two block sizes, one stream, and a length no more than its bytes could give and than four hours of stereo |
| Font | `Render::CheckFontFile`, for the UI's and the dev tools' faces | At most 32 MiB; an sfnt version or a collection, and each table directory and table within the file |
| RML document, RCSS stylesheet | `Ui`'s file interface | At most 1 MiB; a document's elements nested at most 256 deep |

### Layering definitions

Shadowing works file by file, which is too coarse for game data: two mods that each change one
field of a definition would fight over the whole file. So the
[definition registry](glossary.md#definition-registry) (`Sim::DefinitionRegistry`) reads every
mount's files for a definition through `ReadLayers`, not only the topmost one.

A definition's name is its path under its directory without `.yaml`:
`defs/vehicles/military/corvette.yaml`, loaded from `defs/vehicles`, is `military/corvette`. In
each mount, for that name:

- a whole file at the same path, `military/corvette.yaml`, replaces the definition and everything
  below it;
- a patch beside it, `military/corvette.patch.yaml`, changes what it names and keeps the rest;
- a file at a new path adds a definition.

A mount's patch goes over its own whole file, if it has one. Patches then apply in mount order over
the topmost whole file. A patch with no whole file under it in any mount is refused, which is why a
definition's name cannot end in `.patch`.

```mermaid
flowchart LR
    whole["base:<br/>defs/ships/hauler.yaml<br/>(whole file)"] --> p1["mod:<br/>hauler.patch.yaml<br/>cargo: 1000"]
    p1 --> p2["later:<br/>hauler.patch.yaml<br/>displayName: Big Hauler"]
    p2 --> read["Merged YAML,<br/>read as one document"]
```

The diagram is the case from `source/engine/sim/tests/DefinitionTests.cpp`: the result has the base
file's mass, the first mod's cargo and the second mod's name.

The merge is on the YAML tree, before it is read into the type
(`Serialise::YamlArchive::ReadLayered`), so whole files and patches share one reader, its errors and
its line numbers, and a patch can say things a value cannot:

| In a patch | Effect on the layer below |
| --- | --- |
| A mapping | Merged key by key, all the way down (a class's fields, a map's entries), over an empty mapping where there is none below |
| `~` (null) | Removes the key, so the field reads as its default |
| A sequence tagged `!append` | Added to the end of the sequence below |
| A sequence of mappings tagged `!merge=<field>` | Merged element by element, matched by that field; an unmatched element is merged over an empty mapping and added at the end |
| A sequence of scalars tagged `!remove` | Takes out each element of the sequence below that equals one listed |
| A sequence tagged `!remove=<field>` | Takes out each element of the sequence below whose `<field>` equals a listed scalar |
| Anything else (a scalar, an untagged sequence) | Replaces what is below |

A `!remove` that names what is not in the sequence below is refused, naming the layer and the
value (`'mining' is not in the sequence below it`), as a patch naming what is not there is a
modder's mistake. A mod that wants a list as it likes replaces it whole. A patch changes only what it
names: where the file below shares a value under an anchor and its aliases (`&food`, `*food`), a
patch to one key leaves the others as they were.

Every patch has its own `version`, and each layer is checked against its type's
[format version](glossary.md#format-version) on its own before it is merged, so a
[migration](glossary.md#migration) step edits only what its layer has
([format versions and migrations](persistence.md#format-versions-and-migrations)).

The registry logs each definition a mount changes, naming the mounts, such as
`defs/ships/hauler: patched by 'mod', 'later'` or `replaced by 'later'`. An error names the file
and its mount, and the previous set of definitions stays loaded.

The rules are one function, `FileSystem::ReadPatched`, which the registry and the other readers
share, so a patch is named, ordered and refused the same everywhere it applies (a patch with no
whole file under it throws, naming the patch).

The registry keeps with each definition the layers that function selected, as
`DefinitionRegistry::Sources(type, name)`: the topmost whole file then the patches over it, each a
virtual path and a mount index (`DefinitionSource`). A game that finds a loaded definition broken
names its files from that, not by reading the file system again, which may have changed since.

Other data layers in its own way:

- A scene is read as a definition is, through `Scene::Load(files, path)`: a
  mod's `scene/main.patch.yaml` changes the base's scene, entity by entity with `!merge=id`,
  `!append` and `!remove=id`, and a whole `scene/main.yaml` replaces it. `--scene` names a file on
  disk and is read as it was.
- A [group](scene.md#groups) is read so too, and each placement's own `changes` go over the mods' as further patches.
- A stylesheet is replaced whole by shadowing, or changed by a `<name>.patch.rcss` beside it, which
  is appended after the text below it, the base's whole file first and each patch in mount order,
  so its rules win by the cascade. The same rules apply, a patch with no whole file under it being
  refused ([UI](ui.md)).
- A string table is one flat mapping, so a mod's file at the same path merges key by key with no
  `.patch.yaml` ([string tables](ui.md#string-tables)).
- A script is a definition, so a mod adds one with a file and changes another's grants with a patch
  ([scripts](scripts.md#a-script-is-a-definition)).
- A model or any other file is replaced whole by shadowing. The engine reads no YAML "system" of
  its own: a game's star systems are its content, layered as it chooses.

### Resources

`Resource::ResourceManager` loads files by virtual path on the I/O worker (`Jobs::IoWorker`),
shares them by handle and reloads them when they change. It runs on the main thread, apart from the
loaders' decoding. A module registers a `Loader<T>` for each type it owns, so the manager depends on
none of them:

| Stage | Thread | Job |
| --- | --- | --- |
| `decode` | I/O worker | The file's bytes to a value; throws for data it cannot use |
| `fits` (optional) | Main | Whether there is room to finish the value now, where `Update` has a limit |
| `finish` (optional) | Main | What must happen there first, such as a GPU upload |
| `retire` (optional) | Main | Hands off a replaced or released value that a frame in flight may still read |

A `decode` may read an archive, and so the reflection tables, because the shell closes them to new types
before the first load ([reflection](persistence.md#reflection)). A loader that does registers its own types
as it is registered (`animation/src/ClipFile.cpp`).

A `DerivedLoader<T, Source>` makes a type from another type's value of the same path rather than
from the file, so one read and one decode serve several types. The types made from a source as its
read starts are made by the same job, and one asked for while it is in flight once it lands; a
reload of the source makes them all again, and a source that fails fails them with its error. The
source's loader has no `finish` and no `retire`, since the worker may be reading its value. A source
whose `Loader::keep` is false is dropped once they have it, so a type asked for after that reads the
file again for itself, leaving the source and the others as they are. A model file is the case: one parse, a model and a rig
made from it ([models](rendering.md#models-and-textures)).

Today render registers models, materials and colour grades, animation registers a model file's
parse, rigs and clips, scene registers sequences, and ui a document's images.

`Load<T>(path)` returns a `ResourceHandle<T>` at once, and the value appears after a later
`Update()`. Each `Load` is paired with one `Release`, which an owner leaves to a `Held<T>`: it loads
as it is made and releases as it goes or is assigned over, the new loaded before the old is let go.
Loading a path already loaded returns the same handle and counts a reference. The last release frees the slot under a new generation, so old
handles go stale rather than name the next resource
([handles](runtime.md#hashes-string-ids-and-handles)). A
missing file or a throw in `decode` or `finish` fails the resource, and `ErrorOf` keeps the
reason.

`Update(limit)` finishes what the worker has read, in that order, until it has taken as long as the limit or the next
value does not fit. It always finishes one, and the rest wait, still loading, for a later `Update`. The shell gives it 4 ms a
frame, and no limit while a scene is held behind its fade. Without a limit, and where loads are settled
(`ResourceOptions::settleLoads`), it finishes all of them.

Hot reload is on in development builds. Every 500 ms, `Update()` first calls `FileSystem::Refresh`, so
a pack rewritten on the disk is opened again, then compares each loaded file's
`FileInfo` (mount, time and size) with what it read; a changed file, or a mod's file that now
shadows it or no longer does, starts a reload. A reload keeps the handle and raises `RevisionOf`,
which a cache rebuilds on. A reload that fails keeps the last good value.
UI documents and stylesheets, scripts, shader programs, scene groups and a mounted pack reload too.
`log resource debug` shows a line for every file read again, whichever module read it
([logging](runtime.md#logging)).

For a run with `--frame-step`, the shell turns hot reload off and settles every load within one
`Update()` (`ResourceOptions::settleLoads`), so its frames are the same every run. What else reads beside
the frame asks whether loads are settled (`ResourceManager::SettlesLoads`), as a terrain's groups do.

## Using it

### Mounting and reading

A stack of packs and directories, from `source/engine/vfs/tests/PackTests.cpp`:

```cpp
Vfs::FileSystem files;
files.AddMount({"base", scratch.Path("base.pack")});
files.AddMount({"dlc", scratch.Path("dlc.pack")});
files.AddMount({"mod", scratch.Path("mod")});
files.AddMount({"user", scratch.Path("user"), true});

// The mod's directory shadows the packs.
CHECK(Text(files.Read("defs/goods/beer.yaml")) == "a mod's beer");
CHECK(files.Find("defs/goods/beer.yaml")->mount == 2);
// Every mount's file at a path, the bottom mount's first.
const std::vector<Jettison::Vfs::Layer> wine = files.ReadLayers("defs/goods/wine.yaml");
```

### A mod that patches the content

From `source/engine/app/tests/MountsTests.cpp`, a mod called `louder` in the user's mods directory
makes one event sound louder and adds another, over content shipped as a pack:

```text
user/mods/louder/defs/sounds/closed.patch.yaml   version: 1
                                                 volume: 0.9
user/mods/louder/defs/sounds/held.yaml           version: 1
                                                 cue: clamp.held
                                                 sounds: [b.wav]
```

```cpp
Vfs::FileSystem files;
App::MountAssets(files, scratch.Path("engine"), scratch.Path("content.pack"), scratch.Path("user"));
// The mounts are "engine", "base", "mod:louder", "user".
Sim::DefinitionRegistry definitions{files};
definitions.Load<Audio::EventSound>(
    Audio::kEventSoundDirectory, Serialise::FormatVersion{Audio::kEventSoundVersion});
const auto *closed = definitions.Find<Audio::EventSound>("closed");
// closed->volume is the patch's 0.9; closed->sounds is still the pack's {"effects/closed.wav"}.
```

### Taking elements out of a list

A patch over the market of the next example, whose `goods` hold wheat seeds and beer, that drops the beer and a tag, from `LayerTests.cpp`:

```yaml
version: 1
goods: !remove=good [beer]
tags: !remove [hub]
```

Each listed value is matched against the `good` of each element below, and against each scalar of
`tags`; what is left keeps its order.

### Merging a list by key

A patch over a market whose `goods` list holds wheat seeds, then beer with a stock of 55, from
`source/engine/serialise/tests/LayerTests.cpp`:

```yaml
version: 1
goods: !merge=good
  - {good: beer, target: 25}
  - {good: wine, stock: 5, target: 10}
```

Each element is matched to the one below with the same `good`: beer keeps its place and stock of
55 and takes the target of 25, wine matches nothing and is appended, and the wheat seeds are
untouched. An element without the `good` field is refused,
naming the element (`Market.goods[0]`). Without the tag, the two-element list would replace the
whole list.

### Describing a package

The test content's `source/test/content/mod.yaml`:

```yaml
version: 1
name: Jettison test content
release: 1.0.0
engine: 0.1.0
```

A mod that needs another adds `requires: [base-goods]`, by its identifier rather than its mount
`mod:base-goods`, and must come after `base-goods` in the list. `requires: [base-goods>=1.2.0]` asks for that release of it or a later one.

### The mod list

A `mods.yaml` that mounts `gamma` before `alpha` and turns `beta` off, from
`source/engine/app/tests/MountsTests.cpp`:

```yaml
version: 1
mods:
  - {mod: gamma}
  - {mod: gone}
  - {mod: alpha}
  - {mod: beta, enabled: false}
```

`gone` is no longer in the mods directory, so it is reported and keeps its place. A mod `delta`
found in the directory is appended, enabled, and the file written again.

### Making a pack

By hand, with the packer tool (`source/tools/pack`):

```bash
cmake --build --preset clang-debug --target jettison_pack
build/clang-debug/source/tools/pack/jettison_pack path/to/mymod mymod.pack
# --level <1-22> sets zstd's level; --directory <virtual path>, repeated, packs only those, each a
# directory or a file; --server packs what a server reads: mod.yaml, defs/, scripts/ and collision/.
```

In the build, as the test content is packed in `source/test/CMakeLists.txt`:

```cmake
jettison_add_pack(jettison_test_content_pack
	SOURCE "${content_cooked}"
	OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/content.pack"
	DIRECTORIES ${content_packed}
	DEPENDS jettison_test_content
)
```

`content_packed` names what the game reads and not the cook's record (`cook-record.yaml`), which the
cooked tree holds beside it; the `test_content_pack` test packs the tree so and checks the record is
not in the pack.

A dedicated server's bundle packs a package's world alone, with `SERVER` (`Host::WriteServerPack`): its
`mod.yaml`, `defs/`, `scripts/` and `collision/`, and none of its presentation. A package for the client
alone, or one with no file under those directories (empty ones are not a world), has no server pack,
and the packer says so.

The engine's assets pack the same way as `jettison_assets_pack`, to `build/<preset>/assets.pack`.
Neither is built by default; `./scripts/smoke-test.sh --packed` builds both and runs the render test
from them, as a shipped build would ([packed](build-and-gates.md#packed)):

```bash
build/clang-debug/source/test/render_test --assets build/clang-debug/assets.pack \
    --content build/clang-debug/source/test/content.pack --user-dir "$(mktemp -d)"
```

### Loading a resource

Adapted from `source/engine/resource/tests/ResourceTests.cpp`, with a loader that turns bytes into
text:

```cpp
Resource::ResourceManager manager{files, worker, options};
manager.RegisterLoader(TextLoader());

const auto handle = manager.Load<Text>("greeting.txt");
// Loading: TryGet is null and the revision 0 until an Update() finishes it.
worker.WaitIdle();
manager.Update();
// Ready: TryGet(handle)->contents == "hello", RevisionOf(handle) == 1.
manager.Release(handle);
```

## Limits and open work

- A mod put in the directory, or changed in what it holds, as the game runs is found at the next start.
- The keys of a mod turned off as the game runs are not free for another mod until the next start.
- A mod new to the directory whose files crash the program as they are read, before the list names it, is not known for the one that did.
- What `mods all off` turned off is remembered for that run alone.
- A stored file in a pack not signed is not checked as it is read.
- A mod's pinned key shows that its releases come from one signer, not who the signer is: no list of
  authors' keys ships with a game. The game's own packs are not held to a key, and a server pack is
  not signed (`jettison_pack --server` takes no `--sign`).
- A range of a compressed file in a pack is cut from the whole file, so a file read in ranges is
  stored.

## Decisions

The settled choices are in [decisions](decisions.md#files-packs-and-mods); how this work was built
is in [history](history.md).

## Source

| Module | Key headers |
| --- | --- |
| `vfs` | `source/engine/vfs/include/jettison/vfs/FileSystem.h`, `Mount.h`, `Pack.h` |
| `resource` | `source/engine/resource/include/jettison/resource/ResourceManager.h`, `ResourceHandle.h` |
| `app` (the shell's mounts) | `source/engine/app/include/jettison/app/Mounts.h`; the list, `source/engine/app/src/Mods.h`, and its screen, `ModsScreen.h`, and a set-up's text, `SetupText.h` |
| `host` (package descriptions, the world content) | `source/engine/host/include/jettison/host/Package.h`, `WorldContent.h` |
| `sim` (definitions) | `source/engine/sim/include/jettison/sim/DefinitionRegistry.h` |
| `serialise` (the merge) | `source/engine/serialise/include/jettison/serialise/Archive.h` (`YamlArchive::ReadLayered`) |
| The packer | `source/tools/pack/main.cpp`; `jettison_add_assets`, `jettison_use_content` and `jettison_add_pack` in `source/CMakeLists.txt` |
