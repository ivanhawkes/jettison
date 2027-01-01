---
title: 'Screens of a mod''s own'
description: 'A script opens, fills and hears its own screens'
date: '2027-01-01'
author: Ivan Hawkes
params:
    completionDate: '2027-01-01'
    due: null
    dependencies: null
    references: null
---

A mod could restyle the game's screens and could not make one of its own that did anything. The user's (2027-01-01): "it seems important for mods to be able to make their
own specialised screens and that might be a real gap in jettison's feature set". Placed before [biomes](../../00-epics/rendering/p2-ep-j223-biomes.md).

<!--more-->

A mod now opens windows and panels by its script, which fills and hears them, and shows what the game publishes on panels with no script at all. The player puts every panel where they like.

## What was built

- **A, a script's own screens.** The capability `ui`, its six imports in C and Rust, the four `Screen.` events, a context a mod, the keyboard's rule with the shell's `take_window`, the console's `mod_screens`, and the player's way out
  ([scripts](../../../scripts.md#a-screen-of-the-mods-own), [UI](../../../ui.md#a-mods-own-screens)).
- **B, panels on the HUD.** A script opens one in the place `panel`, and a game allows one of its own. F8, the gamepad's Start, a game's menu or the console's `panels` arranges them: dragged, sized, hidden and put back, by the mouse, the keys
  or a gamepad ([UI](../../../ui.md#panels-on-the-hud)).
- **C, a HUD mod with no code.** `Game::Publish` binds the values any mod may show, read and never written, as the data model `game`; a file in `ui/panels/` names the document; `--describe` lists what is published; and each file is followed as it is saved
  ([UI](../../../ui.md#a-hud-mod-with-no-code)).
- **Two test mods:** `source/test/mods/loot`, whose whole text is the guide in [scripts](../../../scripts.md#a-window-with-a-filter-over-a-table), in C and in Rust, and `source/test/mods/gauge`, a speedometer with no code, over the ground sample's speed.

## What a mod may do is the game's to say, early

World of Warcraft's addons are the measure the user gave (2027-01-01): HUD graphics, windows for a raid's loot, damage meters. Its addons read fights so well that playing without them felt a handicap, and in
2026 Blizzard [took the live combat values from them](https://news.blizzard.com/en-us/article/24246290/combat-philosophy-and-addon-disarmament-in-midnight), and [WeakAuras left the game's main
version](https://www.wowhead.com/news/still-no-plans-for-weakauras-in-midnight-update-from-weakauras-379433). Here a game grants each thing, and decides early, since players build on what they are given and a grant taken back takes
their mods with it. Blizzard's rules against macro play "don't apply to us" (the user, 2027-01-01), who leans towards letting Manifest's players drive much of it by AI: an engine that forbids playing by a mod is
not what is wanted, so no import and no check demands that a press came first. The guide says so to a game's maker. The everyday extras are [J225](../network-and-scripts/p2-ft-j225-what-mods-need-every-day.md), and what players' mods say to each other
[J226](../../01-to-do/network-and-scripts/p6-ft-j226-messages-between-players-mods.md).

## Who asks

Oddkind: lessons are YAML for the usual kinds, and WebAssembly for a teacher who wants a new kind of exercise, which needs a screen of its own. Until this is built a game can join the two
in its own code, by a data model of its own and events it dispatches; that was read and not tried.

## The keyboard, by who opened the window (the user's, 2027-01-01)

- **Opened by the player,** it has the keyboard at once, and the field the document names is ready to type in. By the player: a press in one of the mod's own windows, a console command, a game's event the game says was
  the player's asking, and later a mod's own key (J225). The script cannot claim it.
- **Opened by itself,** it is shown without the keyboard, with a small sign that it waits; a click or one key of the shell's takes it, on a pad too. The player may come to allow a mod the keyboard for these: J230's setting.
- **Keys and buttons held as the keyboard passes,** either way, do nothing until let go and pressed anew.
- Tab, the arrows and a pad work from the first field, and a list set anew keeps the field's focus and its cursor.
- The rule is comfort, and not against automation. Mods that cover one another are not guarded against.

## What was decided

- **A mod is kept apart by a context of its own,** and its panels by another that has no input. **Who opened a window settles the keyboard.** **A panel's place is a share of the room beside it.** **What a game publishes is one model for every mod, with no grant.**
  Why, and what was turned down, is in [decisions](../../../decisions.md#scripts).
- **Mods are drawn under the game's documents,** and Escape closes a mod's window before the game's. Added for Oddkind, which is played on a document that hid every mod's window: one loaded with `UiSystem::kBehindMods` is behind them, and its menus stay in front.
- **A panel the player has hidden stays hidden** whoever shows it, a game's too, and gives up its mouse.
- **One its document holds by the bottom or the right** keeps its size as it is moved, and still grows with what it shows. The speedometer, seen in the program, was stretched down the screen by the first build.

What the code does not show: a name once set as a value cannot become a list for the rest of the run, as RmlUi unbinds nothing; a value a control is bound to must be set before it is typed in, or RmlUi drops the change; and
a mod's file at a path of the game's takes the game's place, as mods always have, so a mod's documents belong in a directory of its own. The outlines follow a dragged panel a frame behind.

## Done when, and how it is met

- **A panel with no code shows a value the test game publishes, and stands where it was dragged after a restart:** `PanelModTests.cpp`, and the ground sample under Xvfb at 1080p, closed and started again.
- **A mod with no line of game code for it opens a screen, shows a list, hears a press and a typed word, and closes it; and is refused the game's screen and another mod's:** `ModScreensTests.cpp`, by the C module and by the Rust one, and the Rust one in the render test and the
  ground sample. With W held as the window opens nothing is typed; the filter, the arrows, Enter, F7, its sign and Escape do as they should, at 1080p, and the window was looked at in 1440p.
- **A guide has it as its example, in C and in Rust:** [a window with a filter over a table](../../../scripts.md#a-window-with-a-filter-over-a-table).

Not tried: a real gamepad, whose bindings a suite holds. `Application`'s own part (`PollModWindows`, `PollArranging`, `SyncContexts`) has no test but those runs.

## Left to others

- **The player allowing a mod the keyboard for windows that open by themselves** is [J230](../../01-to-do/content-and-mods/p2-ft-j230-the-players-mods-on-a-screen.md)'s: `ModScreens::TakesKeyboard` is the one place that asks, and answers no.
- **Manifest, at its next pin:** its checked-in `source/game/host/tests/scripts/jettison_script.rs` wants writing again, as four events join every game's bindings. The shell has new actions on F7 and F8, and on a gamepad's Back and Start, with the contexts
  `windows` and `arranging`; its cockpit has Back already, and its `PadKeys` does for its own panels what `windows` does for mods'. It publishes nothing and gives no place until it says so (`Game::Publish`, `Shell::GiveModsPlace`).

**Feature docs:** [scripts](../../../scripts.md), [UI](../../../ui.md).
