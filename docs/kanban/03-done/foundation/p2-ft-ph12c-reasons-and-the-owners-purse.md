---
title: 'Reasons and the owner''s purse'
description: 'Phase 12c'
date: '2026-11-14'
author: Ivan Hawkes
params:
    completionDate: '2026-11-14'
    due: null
    dependencies: null
    references:
        - p2-ep-ph12-saves-and-the-steps-interface
---

Phase 12c, reasons and the owner's purse.

<!--more-->

## Work

Done 2026-11-14. Catalogue entry 30, 8b and 9f ([decided](../../../decisions.md): a reason and its
arguments, a player's fleet). `Sim::Reason` (`sim/Reason.h`) in place of the text the docks'
(`PadRefused`), lanes' (`LaneRefused`), steering's (`DestinationLost`) and trades' (`TradeRefused`)
events carried: a key and its arguments, each an integer, an entity or an identifier from the game's
data (a definition's, with its type, or a body's), registered with Reflect. Each module's reasons an
enumeration registered as `<Module>.Reason` (`Dock.Reason`, `Ai.Reason`, `Shell.Reason`), whose
enumerator names the key (`Sim::MakeReason`: `reason.dock.no_pad_fits`), an enumeration registered
otherwise refused; `Sim::ReasonKeys` lists them and `Sim::Describe` is a developer's reading. Worded
by presentation (`App::WordReason`, `app/src/Reasons.h`) from `strings/<language>/reasons.yaml`,
English and German: an integer by the language's numbers, an entity by its name in the snapshot (a
market's station, or the body a station rides the rails of, `Physics::OnRails` now shown in the
shell's snapshots), a good by its name, then by position (`StringTable::FormatArguments`), a key
with plural forms chosen by its first integer (`PluralArguments`); the market's answer, and the
shell's log lines of its ship's refusals. The purse on an entity of its owner's (`App::Owner`,
`MakeOwner`, `FindOwner`, `PurseOf`), found by the controller its ships are commanded by, the owners
and `Sim::ControlledBy` shown in snapshots so the market screen finds it: the player's and each
trader's. `Trade` carries its sender and is refused from one that does not command the ship, and for
a ship no one owns. A save from before keeps its purses on the ships, which the shell's load moves
to their owners (`MovePursesToOwners`). The scripts' bindings carry the reason and the trade's
sender. The traders' pinned hash moved with the owners' entities ([simulation and
presentation](../../../architecture.md#simulation-and-presentation),
[localisation](../../../ui.md#string-tables)).

## Exit criterion

Met: in the app suite, the market's refusals worded from the tables in English ("Ostra Highport has
6 crates", "4 crates cost more than the purse holds", "Ostra Highport does not deal in salt") and
the same six in German ("Ostra Highport hat 6 Kisten", "4 Kisten kosten mehr als das Guthaben"),
with no problem counted, and every reason of the docks, the AI and the trade with a text in both; a
trade sent for another's ship, by another player and by the AI, refused ("its sender does not own
the ship") with the purse and the hold as they were, the game's own rules' trade filled, a second
ship of the fleet paying from the same purse, which outlasts the first ship, and a ship no one owns
refused; a world saved with three purses on ships, two of them one player's, loads with them moved
to two owners, once, and trades on. Over seven hours of the seven traders, every trader's place to
17 digits, its runs, earnings and hold, every market's stock and ask and the number of events are
those of the build before. In the sim suite, a reason's key from its enumerator, three kinds of
misregistration refused, and its arguments kept through an archive; in the dock and AI suites, each
refusal by its reason; in the ui suite, arguments known only as the game runs formatted and
pluralised as a call's are, too few and too many counted.
