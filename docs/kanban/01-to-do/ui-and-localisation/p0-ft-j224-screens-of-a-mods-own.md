---
title: 'Screens of a mod''s own'
description: 'A script opens, fills and hears its own screens'
date: '2027-01-01'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: null
    references: null
---

A mod can restyle the game's screens and cannot make one of its own that does anything. The user's (2027-01-01): "it seems important for mods to be able to make their
own specialised screens and that might be a real gap in jettison's feature set". Placed before [biomes](../../00-epics/rendering/p2-ep-j223-biomes.md).

<!--more-->

## What exists

- A mod restyles or replaces a document by its path, and layers strings and definitions ([UI](../../../ui.md#the-game-ui)). A new `.rml` of its own loads by `UiSystem::LoadDocument`, but only a game's code can ask for it.
- A [script](../../../scripts.md) may import `log`, `store`, `send:`, `read:` and `input`. None reaches the UI.
- `ScriptHost::Dispatch` takes any event a game registers for scripts, whether or not it has a simulation, so a game can tell a script what happened in its presentation already.
- Documents in one context share its data models, so a mod's document could name the game's.

## What remains

- **Open and close** a document of the script's own mod, over the game or in a place the game gives. A document of the game's or of another mod is refused.
- **Set what it shows:** text, numbers, flags, and lists of rows, by a data model of the script's own.
- **Hear it:** a press, a typed value and its closing come to the script as events, handled as its other events are.
- **A capability,** `ui`, granted in the script's definition as the others are, and checked as it loads. Limits in the host's: documents open at once, rows, and bytes of text.
- **Kept apart:** a mod's document sees its own data model and no other. How is the first thing to settle: a context a mod, or names held to the mod's own.
- **It cannot trap the player.** The shell's own way out works over any mod's screen; a script that traps, stops or is unloaded has its documents closed; a reload opens what was open.
- **A game without a simulation** has all of it: a script granted `ui` alone loads with no world.
- **Replays and servers:** handlers run in presentation, so nothing here enters the step. A server has no screens, and a script that asks for one there is told so and goes on.
- **`script` does not come to know `ui`:** they are joined above both, in the shell, as commands are joined to the world.

## Who asks

Oddkind: lessons are YAML for the usual kinds, and WebAssembly for a teacher who wants a new kind of exercise, which needs a screen of its own. Until this is built a game can join the two
in its own code, by a data model of its own and events it dispatches; that was read and not tried.

**Done when** a mod in the test content, with no line of game code for it, opens a screen, shows a list, hears a press and a typed word, and closes it; the same mod is refused the game's screen and
another mod's; and a guide in the documents has it as its example, in C and in Rust.

**Feature doc:** [scripts](../../../scripts.md).
