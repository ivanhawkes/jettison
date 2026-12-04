# Kanban

The engine's work as cards, one Markdown file each: what is open, what is being delivered, and what
is done, with the record each item had when it closed. Settled choices are in
[decisions](../decisions.md); records that are not tasks (the system catalogue, architecture notes,
audits, retired decisions, the deliveries placed) are listed in the [history](../history.md).

The cards follow the kanban of the user's website (`~/projects/ivanhawkes.github.io`, its
`content/kanban`): the same stage folders, the same file names, and the same front matter, checked
against the same definition, copied here as [card-front-matter.yaml](card-front-matter.yaml).
`scripts/kanban.py check` holds every card to it, in the gate beside the link check.

## Stages

A card's stage is the folder that holds it; there is no status field, so moving the file is the
status change and git's history of the file is its audit trail.

| Folder | What it holds |
| --- | --- |
| `00-epics/` | Items built in steps. Not a stage: an epic lists its cards under "Cards" and stays open, its `completionDate` null, until each is done |
| `01-to-do/` | The backlog |
| `02-in-progress/` | What the user has placed and is being delivered |
| `03-done/` | Finished work, as it was recorded when it closed |

Each stage holds one folder per [group](#groups). `scripts/kanban.py move <card> <stage>` moves a
card, sets or clears its `completionDate`, and rewrites every link to it in this repository; it
names the files of Manifest's that link it, to be changed there. `--priority N` renames it to
another priority the same way.

## Cards

A card's file is `p<priority>-<kind>-<id>-<slug>.md`, for example
`p6-ft-j81d-riglogic-checked-against-unreal.md`, and its name without `.md` is how other cards'
`dependencies` and `references` name it. The name without its priority is unique.

- **The ID** is the item's J number, `j07`, with a step's letter, `j81f`. A number is given once,
  when an item is added, and never reused: the next is J105. Parts of one item done apart share its
  number and differ in their slug (`p2-ft-j07-collision-filtering`, `p2-ft-j07-layers-in-the-picker-and-steering`).
  Work from before the J numbers keeps its labels: the phases, `ph05a` (a
  [phase label](../glossary.md#phase-label)), and the neutral SDK's rows, by the Manifest task each
  provisioned (`h02`, `g01a`, `r09`).
- **The kind** is the website's: `ft` a feature, `ep` an epic, `is` an issue, `ts` a test, `dl`
  a deliverable.
- **The front matter:** `title` (40 characters at most), `description` (50), `date` (when the item
  was added), `author`, and `params`: `completionDate` (set when done), `due`, `dependencies`
  (cards to be done first) and `references` (its epic, and related cards); an unused one is
  `null`.
- **The body:** a short paragraph, `<!--more-->`, then the detail. Open work says what remains, what
  exists, why and its feature document; done work says what was built, what was decided, and the
  exit criterion as met. A card done is a record, so it is not updated as the code changes.
- **Citing a card:** code and comments cite its ID (`J81d`, phase `10d`), never its path, which
  changes as it moves; documents link its file, and the gate's link check finds a link a move
  missed.

## How the order is set

Work is ordered by what is expensive to change later, then by what later work stands on, never by
what looks good in a screenshot. A choice that fixes what a [save](../glossary.md#save) holds, or what
crosses into and out of the [step](../glossary.md#step), comes first: each save a player keeps, and
each player who sends [commands](../glossary.md#command), makes it dearer to change.

[Manifest](../game-integration.md), the engine's first production game, sets what is needed next; its
task queue is [its delivery order](../../../manifest/docs/delivery-order.md). A capability a Manifest
task needs and the engine lacks is provisioned here as a delivery, in Manifest's order, by the
workflow in [game integration](../game-integration.md#provisioning-a-capability). Game rules, prices
and content stay in Manifest. Work is done when the [gate](../glossary.md#gate-ci) covers it and its
card, in `03-done`, records the commit that did it.

A card's priority is its tier:

| Priority | What |
| --- | --- |
| p0 | Placed by the user: being delivered, or next |
| p1 | What saves and the step's interface hold |
| p2 | What a game's next work stands on |
| p3 | Robustness and tools: cheap to add when wanted, or waiting on a profile |
| p4 | Presentation, placed by the first scene or screen that needs it |
| p5 | Loose ends of the engine's own [samples](../sample-game.md) |
| p6 | A track's stages, scheduled apart until the user places them |

Within a priority the cards are not ordered; what is wanted first is placed, p0. The cards done
before the move to cards (2026-12-05) are p2, as the history did not record a tier. Manifest's
queue starts at [L01](../../../manifest/docs/delivery-order.md#l01).

## Groups

| Group | What |
| --- | --- |
| `characters` | Faces that talk and emote, people who walk, and the skin, eyes and hair to shade them: the track agreed on 2026-11-25, and J76 to J81 (the user's, 2026-12-01), a person made with Epic's MetaHuman, animated in Blender and drawn as authored ([characters](../characters.md#stages)) |
| `geometry-and-ray-tracing` | Meshlets, the cook, streaming and ray tracing: the track agreed on 2026-11-25, for Manifest's station kits, instance fields and asteroids ([dense geometry and ray tracing](../dense-geometry-and-ray-tracing.md#stages)) |
| `rendering` | The renderer's materials, effects, post chain and cinematics |
| `ui-and-localisation` | The game UI, the dev tools' theme, and text in each language |
| `audio-and-animation` | Sound, music, and rigs that are not characters' |
| `simulation` | Physics, steering, docks, transit and the scheduler |
| `runtime-and-platform` | Crash handling, files, logging, threads, the build and the platforms |
| `content-and-mods` | Packs, mods, the cook's names and the art standards' support |
| `network-and-scripts` | Encryption, sessions and scripts |
| `samples` | The engine's own [samples](../sample-game.md) |
| `process` | Reviews, audits and the documentation |
| `foundation` | The first plan's phases 0 to 13 and the neutral SDK built for Manifest |

## Waiting on the user

What needs the user's answer or action is a `## Waiting on the user` section in the card it holds
up, taken out when it is settled; `rg -l '^## Waiting on the user' docs/kanban` lists them.

## Workflow

1. An item is a card in `01-to-do/<group>/`, numbered with the next J number.
2. Placed by the user, it moves to `02-in-progress/` at p0; an item built in steps gets an epic and
   a card a step.
3. Done, it moves to `03-done/`, and its body records what was built, what was decided and its exit
   criterion as met, in the same commit as the work.
