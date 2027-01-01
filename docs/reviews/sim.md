# Review: sim

Reviewed at `c5ac8795`, 2026-12-31, by Astra 6.3 at medium effort.

The previous prediction and ordering fixes hold. The most important remaining change is to
protect a good save when a system fails while skipping quiet steps. A refused rewind can also
leave the predictor applying a later correction to the wrong step.

## Findings

### 6. [resilience] [medium] A failed fast-forward leaves a partial world eligible for saving

- **Where:** `source/engine/sim/src/SimWorld.cpp:296-301,332-337` (`Step` and `FastForward`) and
  `source/engine/sim/src/SaveGame.cpp:84-94` (`SaveGame::Of`).
- **Now:** The clock reaches the target before the first skip runs. If a skip throws, earlier
  writes stand and later systems never catch up. Only an ordinary step sets `PartWay` on failure,
  so a caller that catches the error can write this mixed state over a good save.
- **Better:** Put the clock advance and skip loop under the same failure rule as the mutating
  part of `Step`. Set `m_partWay` and rethrow. Leave validation and the read-only search for
  the next step outside it. Test that a failed skip blocks saving until a successful load.
- **Checked:** In `build/reviews/modules/sim/dec31.cpp` a skip created an entity and threw.
  `PartWay()` returned false and `SaveGame::Of` accepted step 10. The existing failure test at
  `source/engine/sim/tests/SaveGameTests.cpp:172-182` calls `Step` only. Manifest uses skips for
  production progress in `../manifest/source/game/trade/src/Trade.cpp:4755-4773`. I injected
  the failure in the probe and saw no lost player save.
- **Effort:** small, in the world and the fast-forward suite.

### 7. [bug] [medium] A refused rewind can make the next correction load the wrong step

- **Where:** `source/engine/sim/src/Predictor.cpp:35-52` (`Predictor::Correct`) and
  `source/engine/sim/src/SimWorld.cpp:493-506` (`SimWorld::Load`).
- **Now:** The predictor removes the suffix of its history before the world accepts the save.
  A load check can refuse it and leave the live clock unchanged. Retrying immediately with
  earlier history still present trips the end-step check. Stepping once first hides the gap
  from that check, so indexing by distance from the oldest step selects the wrong save.
- **Better:** Copy the waiting commands and allocate space for the replay entries first.
  Load `from->save` while the history is intact. Only on success move the suffix into that
  space and erase it. Test refusal, retry and a further correction after another step.
- **Checked:** The same probe ran four steps, refused step 2 through `AddLoadCheck` and saw
  the clock stay at 4. After one more predicted step, correcting step 2 called the truth
  function at step 4. Manifest writes the received flight state in that callback at
  `../manifest/source/apps/client/src/Prediction.cpp:122`. I reproduced this in sim alone.
- **Effort:** small, in the predictor and its tests.

### 8. [bug] [medium] Refusing an unsaved component leaves an empty entity in the world

- **Where:** `source/engine/sim/src/Authored.cpp:84-94` (`AuthoredThings::Reconcile`) and
  `source/engine/sim/src/SimWorld.cpp:151-162` (`TakeComponents`).
- **Now:** A new thing gets a live entity before the world checks that it saves every component.
  On refusal the entity has no name or components, yet it changes the save and takes the
  identifier the next successful creation would have used. Retrying creates another entity.
- **Better:** Let `TakeComponents` take a null destination for a new thing and return the entity.
  Check the temporary registry first, then allocate if needed. Destroying the entity on failure
  would still change its generation. Keep earlier successful things as the contract allows.
- **Checked:** The probe gave the first thing an unregistered component. After refusal the
  registry held one live entity and the save differed. The same case in
  `source/engine/sim/tests/AuthoredTests.cpp:271-277` checks only the exception. Compare the
  save before and after it. `rg TakeComponents source ../manifest/source` found no other caller.
- **Effort:** small, in the world, authored things and their tests.

## Looked at and sound

- The clang-debug build at `-j 5` and the sim suite at `-j 4` passed through `scripts/heavy.sh`.
  The scratch probe also built and ran through that wrapper.
- Waiting input survives repeated corrections. A refused step keeps the oldest prediction, and
  a snap drops superseded events. The order test now mixes insertion order and repacks both stores.
- Checked snapshot publication against the shell's wait and resync paths. Reused transform slots
  check the full entity identifier, and interpolation stops at a change of frame.
- Successful quiet skips match stepped saves at every alarm boundary. Loading prepares services
  and checks the registry before committing either. Destroyed authored names survive a reload.
