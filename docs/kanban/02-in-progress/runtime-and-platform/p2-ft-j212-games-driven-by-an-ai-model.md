---
title: 'Games driven by an AI model'
description: 'The part every game shares, taken from Oddkind'
date: '2026-12-30'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: null
    references: null
---

Claude, or another model, sees what a player sees of a game and works it for them, through tools. Oddkind has the first of it; what is not Oddkind's own belongs here, for every game.

<!--more-->

The user's, 2026-12-30: the games are to be controlled by Opus and other models, as Blender can be, from a client such as Claude Code or Claude Desktop, and in time by a chat in the game. It stands on their rule that [every key feature is reached by console and script](../../../coding-standards.md#reachable-without-a-screen).

**Done when** the ground sample, run with `--listen`, is asked by a model in Claude Code what is in front of the rover and answers with the names and a picture, and Oddkind's server is its own table of tools over the engine's part, with no protocol of its own. Manifest's part is its L136 and Lexagon's its X22.

## What exists

**Here,** since `d590fd94`: the [way in to a running game](../../../app-shell.md#a-way-in-to-a-running-game), a Unix socket that takes a console line and gives back `ok` or `error` and what was printed, and `scripts/console.py`, its client. Linux and development builds alone.

**In Oddkind** (its card K33, in `../oddkind`; on 2026-12-30 not yet committed, and not yet run against the real game, only against one that is pretended):

| File | What it is |
| --- | --- |
| `scripts/mcp_server.py` | The MCP server: Python's standard library alone, some 300 lines, of which about half is any game's |
| `scripts/test_mcp_server.py` | Its suite: both ways of speaking, refusals, a pretended game on a socket. No game and no GPU |
| `source/apps/client/ClientReports.cpp` | What `tell <now, song, result, takes, inputs, drums>` prints: one object of JSON on one line |
| `source/game/playing/include/oddkind/playing/Json.h` | A JSON object written field by field, over `Core::JsonQuote` |
| `docs/client.md`, "A teacher" | How a player sets it up |

## How it is made

```
model's client  --MCP by stdin and stdout-->  mcp_server.py  --a console line-->  console.sock  -->  the game's console
```

- **The game has the rules.** A tool is a few console lines and the server knows nothing else. A command refuses what makes no sense by throwing, with the reason in words, and the model reads that reason.
- **Few tools, not one a command.** Oddkind has five: `tell`, `play`, `stop`, `show_screen`, and `command` for the rest, by a list.
- **A list of what may be sent,** and not of what may not. Nothing that quits, writes a file by a path, deletes, or leads to something being deleted is on it.

## Plan

Proposed, each step of use alone.

1. **Done, 2026-12-30: the server's shared part** is `scripts/model_server.py`, with its suite, and [what a game's script gives it](../../../app-shell.md#a-model-at-a-game). Beside what Oddkind's had it takes numbers and yes or no as arguments, tells a game that ended from one that is not there, and is not ended by a call that is malformed. **Tried on Oddkind's:** its script rewritten over this is 102 lines for 295, passes its own suite, and answers the listing of tools, both ways of opening, a refusal and an error with the same JSON as before. That is not in Oddkind yet: it needs a pin with this in it. **And on a real game,** the ground sample drawn in software with `--listen`: its picture came (480 x 270, 180 KB), `at` named the ground and how far off it was, a line it refused came back with the reason, and `quit`, which was not listed, was never sent. No model has worked it yet: that is step 4's.
2. **Done, 2026-12-30: JSON from reflection.** `Serialise::ToJson` writes any value registered with `Reflect` as [JSON on one line](../../../persistence.md#describing-a-type). It has every field registered, saved or not, since a game's screens show those that are not saved too; an optional that is empty is left out, as `now` in Oddkind leaves out the bar when nothing plays. Oddkind's `Json.h` can go, its reports becoming structs, once its pin has this.
3. **Done, 2026-12-30: what every game can tell** is [four commands of the shell's](../../../app-shell.md#what-every-game-can-tell): `app.now`, `ui.elements`, `ui.press` and `console.log`. Decided: an element with no id is named by the way to it from the nearest that has one, so the third row's button is pressed by its place; a press that would do nothing is refused, as silence is no use to a model; and the engine's new commands carry their module's name before a dot, since `camera` stopped Manifest at its start. **Tried on the ground sample,** drawn in software with `--listen`: its settings panel is 94 elements in 9 KB, a palette was chosen by a press and told as chosen, a setting the run could not have was refused as disabled, and a save written was found in the saves panel. Not done: typing into a field, moving a slider, and knowing that a panel covers another. Manifest's `press` and `read` stay until its pin has this.
4. **Done, 2026-12-30: the engine's own server** is [`scripts/mcp_server.py`](../../../app-shell.md#the-engines-own-server), six tools over those, for the samples and for an agent at work on the engine. Decided: a point is one of the picture that the model was shown, so `at` takes that picture's width and the shell scales it; a body that the game names nothing for is told by its shape's name too, as `Entity 0xc` is no answer; and a tool that has nothing to say says *Done.* **Tried whole,** below.
5. **Done, 2026-12-30: a smaller picture.** `screenshot <file> [width]` brings the frame down to a width, each pixel the mean in linear light of what it covers, and `model_server.py` asks for 1280. Measured on the ground sample as lavapipe draws it, in MB of PNG: 2.6 at 1920 x 1080 and 4.5 at 2560 x 1440, a third more again as a client is sent it, and 1.2 from either at 1280 wide, with the settings panel's 15 pixel text still read from the larger. Written in 0.25 s in a debug build for the whole one's 0.7. The cook's own filter only halves, and stb's resizer has left the version pinned, so it is twenty lines beside that filter.

### The trial

The ground sample drawn in software with `--listen`, its window 1920 x 1080, and the script started and spoken to by its streams as a client does, by a program and not a model:

```
initialize                        -> 2025-11-25, and the instructions
tools/list                        -> tell, press, show_screen, look, at, command: 3.5 KB
tell now                          -> {"scene": "scene/main.yaml", "step": 130, "paused": false, "documents": []}
show_screen                       -> a picture, 1280 x 720, 1.2 MB: the rover from behind, a row of posts, a tower and a hall
at 640 450                        -> the rover, 8.2 m away
at 640 300                        -> the ground, 35.1 m away
at 802 336                        -> Entity 0xc (post), 19.8 m away
at 440 205                        -> Entity 0x2e (tower), 198.2 m away
at 818 230                        -> Entity 0x2f (hall), 200.4 m away
at 1300 300                       -> refused: the point is outside the window
look 0.6 -0.25 14                 -> refused: the scene has no orbit camera
command quit                      -> refused by the script, and never sent
command document ui/settings.rml  -> Done.
press latte                       -> {"name": "latte", "kind": "button", "text": "Latte", "enabled": true}, and told as chosen after
```

The posts were told by their shape in a second run, once the shell did so, its window 2560 x 1440 and the points the same. In `render_test`'s `targets` scene `look 0.9 -0.3 2 ball` brought the ball to the middle of the next picture. The first picture, 20 seconds after it began to listen, had no ground in it yet: software drawing was still loading it, and the log said so.

## What is left

- **A model in Claude Code has not been asked yet,** which is the first half of *Done when*. The user adds the server by the line in the docs, or not.
- **Oddkind's server over the engine's part** waits for its pin to have this, with Manifest's L136 and Lexagon's X22.
- [For every player](#for-every-player) and [the chat](#the-chat-in-the-game) are not begun, here or in any lane.

## What was learned

- **There are two protocols.** MCP's revision of 2026-07-28 has no `initialize`: each request carries its version in `_meta`, and a server must answer `server/discover`. Clients of 2025-11-25 and before open with `initialize`. The server answers both, as [the specification](https://modelcontextprotocol.io/specification/2026-07-28/basic/versioning) allows.
- **An answer has the log in it.** What was logged while a line ran comes back with what it printed, so the JSON is found as the last line that begins with `{`.
- **A screenshot is written after the next frame.** The server waits until the file ends with a PNG's last chunk, in a directory of its own that it then deletes.
- **An argument with a line's end in it would be a second line.** Control characters are refused, and quotes and backslashes escaped.
- **Commands that did nothing in silence** are no use to a model: a number out of range was clamped, and some were ignored while a song played. They now refuse and say why. Go through a game's commands for these first.
- **What a key cannot do a command can,** such as beginning with a panel open. Each command needs the checks that the key's handler had.
- **A suite holds the server's list to the commands that are registered,** by reading the source, so that a renamed one is found.

## Decided

The user's, 2026-12-30.

- **Every player is to have it,** so a shipped build has a way in, and it has to be safe.
- **Playing by a model, a macro or a mod is not something to be prevented** (the user's, 2027-01-01, who leans towards letting Manifest's players drive much of it by AI). The engine puts no rule in the way, such as a press for each
  command. A game may, and the player always says how far. One setting serves a model and a mod ([J230](../../03-done/content-and-mods/p2-ft-j230-the-players-mods-on-a-screen.md)).
- **A model may play the games too,** by the same interface. Each player gives their own API key, which is kept on their own machine alone; chooses the model and its effort; and says how much it may control, and where.

- **A chat in the game is the engine's to make,** for each game to dress and extend (the user's, 2027-01-01, by way of the Oddkind session: all four products want the same). A player talks to their own AI, on their machine or online by their key, in a panel of the game's UI, and it can do all that a
  client can by MCP. They suggested the OpenAI kind of interface. It has not been asked for yet: this is how it is to be made when it is.

## The chat in the game

What is whose, proposed by the Oddkind session (its K33) and agreed here:

| The engine's | A game's own |
| --- | --- |
| The panel, its settings, and the key that stops the model | The panel's style and its place |
| The helper program, which is the MCP server too | Its table of tools |
| How a model is asked, here or online | What the model is told it is |
| The player's key, what is allowed, and what it costs | The areas that may be allowed, and when the model may be asked |

- **The way in to a shipped build comes first** (steps 1 and 2 below): MCP and the chat both wait for it.
- **The table of tools is a file,** and not code in a script, since the helper is one program for every game. The same file serves a client that starts the helper itself, and the game that starts it for the chat.
- **The stop is in the game's own process:** it shuts the way in, whatever the helper is doing. The game also holds and lets go of the asking, since a model on the player's machine shares the graphics card (Oddkind's: between songs).
- **The engine lacks two things for it** (looked for on 2027-01-01): a client for HTTP with TLS, and a way to start a helper and speak to it, as only the crash reporter starts a program. The first is a new dependency and so the user's to say; it is linked to the helper alone, never to the engine or a game.
- **The panel** can share its text field, its copying and its scrolling with [the players' chat window](../../01-to-do/network-and-scripts/p6-ft-j227-a-chat-window.md), and the areas and their three settings with [the mods' screen](../../03-done/content-and-mods/p2-ft-j230-the-players-mods-on-a-screen.md): made, as `App::Area`, `App::Allowance` and `Game::Areas` (`app/Areas.h`), with their words in `areas.yaml`. Mods begin at act there; where a model begins is not settled by that, and is this card's.

**Decided by the user,** 2027-01-01:

- **The OpenAI kind first** (chat completions with tools), for how widely it is taken up; Claude's own by an adapter after it.
- **Typed.** [Spoken](../../01-to-do/runtime-and-platform/p6-ft-j231-speaking-to-a-model.md) is a card of its own, for later.
- The helper is in C++, so that no player needs Python, with `scripts/model_server.py` kept for development.

**The library,** approved by the user on 2027-01-01 for the helper alone, with [libcurl kept in view](../../../decisions.md#build-and-platform): [cpp-httplib](https://github.com/yhirose/cpp-httplib) v0.73.0 (MIT) over [Mbed TLS](https://github.com/Mbed-TLS/mbedtls) 4.3.0 (Apache-2.0 by choice), read and tried on 2027-01-01 beside libcurl 8.24.0 (its own MIT-like licence) over the same:

| | cpp-httplib | libcurl |
| --- | --- | --- |
| A streamed answer to a POST | Each piece as it was sent, and the player's stop ended it at the next | The same |
| Certificates out of date, signed by themselves, or for another host | Refused | Refused |
| The program, stripped, with TLS in it | 1.0 MB | 1.6 MB, HTTP alone built in |
| To build | One header, 16 s in the one file that has it | 335 s of CMake's checks and 19 s, other work beside |
| Its interface | C++: objects, results, lambdas | C: handles, and options by number |
| Windows' own store of certificates | Yes, by its documents | Yes |

- Against it: HTTP/1.1 alone, which every such server speaks; a thread held for each question, and there is one; and holes found in it in 2026, as in libcurl, so both are brought up to date with each release.
- By its documents a key is not sent on to another host by a redirect, which was a hole before (CVE-2026-33745).
- Mbed TLS is taken as its release's archive and not by its tag, which needs Python's jinja2 to make its sources. It needs `MBEDTLS_THREADING_C` if the helper asks from more than one thread.
- On NixOS it found the system's certificates by itself; other Linuxes are to be tried.

## For every player

Proposed, from what was decided. A part of its own, after the steps above. **Done when** a player with a shipped build sets a key, a model and what it may do, on screen; it does that and is refused the rest by the game; and the key is found in no log, save, crash report or picture.

1. **The game refuses, and not the server.** Any program of the player's can reach the socket, so a list in a script holds nobody to it. Each command says as it is registered what it does: tells, changes the game, spends or loses something, writes files, or ends the run. One that says nothing is not to be had from outside. A shipped build's way in takes only what the player has allowed; a development build's stays as it is.
2. **What it may do is the player's to say,** by area (the engine names none: a game gives its own, such as practice, trade or matches), each at one of three: nothing, look, or act. And whether it acts only when asked, or by itself. All of it is off until they turn it on.
3. **They can see it and stop it.** The screen shows that a model is connected and what it last did, and one key ends it at once.
4. **The key** is kept in a file of its own with mode 0600, or in the desktop's keyring, and never in `settings.yaml`, which players send to each other. It is typed into a masked field, and can be taken out again. No command prints it, and it goes to its maker alone: not to a log, a save, a crash report or a game's server.
5. **What it costs is shown,** in tokens for the session, with a limit that the player sets.
6. **The model is asked by a helper program,** as there is no Anthropic library for C++, with the same tools as the server's. [The OpenAI kind first](#the-chat-in-the-game); the rest of it knows no maker's name, so that another can be added.
7. **What a model reads may be written by somebody else:** another player's name, a song's title, a chat. It is given as what the game holds and never as instructions, and what may be done is held by step 1 whatever it says.
