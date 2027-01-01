# Review: scene

Reviewed at `c5ac8795`, 2026-12-31, by Astra 6.3 at medium effort.

All six fixes from the last review hold. The first priority is to keep a failed group reload from
changing the live scene. Restoring the original file left a lamp without its light.

## Findings

### 13. [bug] [high] A refused group reload strips components from live entities

**Fixed 2026-12-31.**

- **Where:** `source/engine/scene/src/Scene.cpp:2659-2679` (`ReloadChangedGroups`),
  `:2214-2221,2268,2391,2402-2408` (`Make`, `Unmake`) and `:1322-1332` (`FlameColorOf`).
- **Now:** Change a lamp to use a flame material before that file is in the mount. The first pass
  strips every changed entity. The second reads the material and throws. Cleanup destroys only new
  entities, yet the log says every placement is unchanged. The old file is still the comparison
  baseline, so reverting the edit skips the damaged part. This breaks the guarantee in
  `source/engine/scene/include/jettison/scene/Scene.h:158-164`.
- **Better:** Prepare the replacement components and acquire their resources before taking out still
  models or stripping any entity. Keep the resolved flame colours for installation. Release staged
  handles on failure and old handles on success. Test two changed parts with the second read failing,
  then restore the file and check both original entities, their components and rig references.
- **Checked:** `build/reviews/modules/scene/check31.cpp` changed a range-6 lamp to range 9 with an
  absent flame. Reload returned zero. The entity survived without its light on refusal and on revert.
- **Effort:** medium, in group preparation, installation and the reload tests.

### 14. [speed] [medium] The scene retains the files of every terrain cluster visited

- **Where:** `source/engine/scene/src/Scene.cpp:1531-1536,1763-1782` (`GroupFile`, `FileOf`),
  `:2440,2470,2543-2545,2577-2585` (`AddGroup`, `Read`, `ContinueGroup`, `ReloadChangedGroups`)
  and `source/engine/scene/src/Terrain.cpp:94-108` (`LetGo`).
- **Now:** Leaving a cluster destroys its entities but keeps the full group text and patches.
  With unchanged files the cache grows for the whole journey. Each background request copies the
  entire map and stamp vectors on the frame thread, sharing the bytes. Each hot reload poll checks
  even the paths of clusters long gone.
- **Better:** Track the files each placement uses, including nested groups. Release a cache entry
  with its last placement, keeping any reader's shared snapshot alive. Keep watches needed to retry
  a refused edit separate. Test a journey through distinct groups with one shared nested file.
- **Checked:** Traced both installation paths and `DestroyUnder` at `Scene.cpp:2856-2871`. The map
  shrinks on a successful refresh or clear (`:2681,2911`). The crossing test at
  `source/engine/scene/tests/TerrainTests.cpp:206` counts clusters, with no check on retained files.
  I did not measure frame cost.
- **Effort:** medium, in group ownership, reload and streaming tests.

### 15. [bug] [medium] Playing a sequence backwards reports cuts at smooth transitions

- **Where:** `source/engine/scene/src/SceneSystems.cpp:1060-1096,1329-1332`
  (`Advance`, `SequenceSystem::Update`),
  `source/engine/scene/src/Sequence.cpp:1180-1199` (`SampleSequence`) and
  `source/engine/render/src/Temporal.cpp:100-104` (`PictureCut`).
- **Now:** The later shot owns the blend in either direction. On the return journey the cut test
  reads the earlier shot's blend. It can reset picture history during a continuous move or miss a
  real cut. Turning at zero also looks like wrapping round because the direction has already changed.
- **Better:** Have advancement distinguish a round wrap from a reversal. For a boundary crossed
  backwards, test the blend of the shot just left. Exercise both orders of a cut and a blend, and
  both turns, alongside the forward case in `source/engine/scene/tests/SequenceTests.cpp:1005-1015`.
- **Checked:** `build/reviews/modules/scene/check32.cpp` played two one-second shots with a half-second
  blend into the second. It reported no cut going out, a cut crossing back and another at the start
  without even changing shot.
- **Effort:** small, in sequence advancement and tests.

### 16. [bug] [medium] Terrain reports a failed cluster as ready for a camera move

- **Where:** `source/engine/scene/src/Terrain.cpp:94-119,259-275,319` (`LetGo`, `LeaveAsFar`,
  `ReadyTerrain`, `StreamTerrain`) and `source/engine/scene/include/jettison/scene/Terrain.h:63-70`.
- **Now:** A failed group leaves the cluster marked as requested and removes it from the queue.
  Those are the two conditions for readiness. A game waiting to move the camera gets the all-clear
  even though only the far model remains. The shell ignores the result at
  `source/engine/app/src/Application.cpp:2226`, so its own preview does not expose this.
- **Better:** Test `cluster.whole` for nearby clusters in ordinary streaming. Distinguish failure
  from pending work so a waiting game can choose the far model or cancel. Keep the settled-load
  shortcut. Extend the failure and recovery test at `source/engine/scene/tests/TerrainTests.cpp:547`.
- **Checked:** With one nearby cluster and a missing group, `build/reviews/modules/scene/check32.cpp`
  logged the fallback and printed `ready 1 whole 0`.
- **Effort:** small for the predicate and tests, medium if the public result gains a failure state.

## Looked at and sound

- The clang-debug build at `-j 5` and the scene suite at `-j 4` passed through `scripts/heavy.sh`.
  The two scratch checks ran under the same lock. No window was opened.
- Coincident aims have a fallback and eased key fractions stay bounded. Playback, the renderer
  and Manifest's client use the rig's resolved field of view.
- Failed physical reads clear the scene. The tests use shared scratch directories and the sequence
  loader documents worker parsing. Group save tests preserve placement patches across an update.
