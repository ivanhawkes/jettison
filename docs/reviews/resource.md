# Review: resource

Reviewed at `f6642c96`, 2026-12-20, by Astra 6.3 at medium effort.

The three earlier fixes are in place. The main remaining risk is in the loader contract. Restrict
sources of derived resources to values that need no main-thread callbacks, as the model parse already is.

## Findings

### 4. [bug] [medium] Releasing a derived handle can retire its source while the worker reads it

**Fixed 2026-12-20.**

- **Where:** `source/engine/resource/src/ResourceManager.cpp:174-193,287-299` (`StartDerive`, `Supply`)
  and `:524-545` (`ReleaseRaw`), `source/engine/resource/include/jettison/resource/ResourceManager.h:45-56,77`
  (`Loader::retire`, `keep` and `DerivedLoader::derive`).
- **Now:** Ask for a derived type after its source is ready and kept. The worker holds the source
  by shared pointer. Release the last derived handle while the worker is busy and the main thread
  releases the source too. Its retire callback can move data out from under the worker. The pointer
  keeps the object alive but cannot prevent that race. The single worker orders reads against one
  another only. A source with a finish callback also gives different inputs depending on timing.
  The initial job derives before finish, a late job from a kept source after it.
- **Better:** In `LoadRaw` at `:459-463`, alongside the check for a derived source, reject a source
  with a finish or retire callback before allocating a slot. Also reject either callback on a
  non-kept loader at registration, since `FinishRead` at `:405-406` drops that value without retiring
  it. Document the constraint and test both registration orders. Keep callbacks on derived values.
- **Checked:** In `build/reviews/modules/resource/probe.cpp:2-28` I paused derive, released the last
  handle and observed retire clear the text before derive resumed. This tests the ordering safely.
  The only production source found by `rg 'DerivedLoader<' source ../manifest/source` is the parse
  at `source/engine/animation/src/RigLoader.cpp:296-304`, also used by
  `source/engine/render/src/vulkan/ModelCache.cpp:92`. It has neither callback. No open card needs them.
- **Effort:** small, in loader validation, the public contract and resource tests.

### 5. [tests] [medium] The suite misses an extra revision when a reload overtakes a late read

**Fixed 2026-12-20.**

- **Where:** `source/engine/resource/src/ResourceManager.cpp:275-278,313-315,331-335`
  (`TakeDependents`, `IsCurrent`, `Finish`) and `source/engine/resource/tests/ResourceTests.cpp:651-679`
  (a late request after a file change).
- **Now:** The test settles the late read before polling. The poll can also overtake a completed
  read waiting for the main thread. Both results then have the same generation. Only the ticket
  stops the old value reaching finish and adding a revision, which can mean an extra model upload.
- **Better:** Settle Length with a dropped source, load Shout and call `WaitIdle` without draining.
  Rewrite the file, call `CheckForChanges`, then settle. Check the new text and revision 1 for Shout.
  Checking only the final text misses the earlier publication.
- **Checked:** In `build/reviews/modules/resource/`, `without.cpp` omits the ticket comparison.
  All 26 existing cases passed against it. The case at `probe.cpp:29-47` got revision 2 there and
  revision 1 on HEAD, with the correct final text on both.
- **Effort:** small, one test using the existing fixtures.

## Looked at and sound

- The clang-debug build and resource suite passed through `scripts/heavy.sh` with CTest at `-j 24`.
  All 26 cases and 159 assertions passed.
- Late requests now read for themselves once the parse is dropped. The three-type test covers
  overlapping requests. Separate tests cover repeated polls, repeated reloads and the poll interval.
- Render, scene systems and UI now use `Held`. Manifest's helm, the ground sample and the belt
  benchmark give plain rig handles to scene components. Scene releases them on destruction or clear.
- Traced slot reuse, manager destruction with queued completions, pack replacement and failed reloads.
  The generation and weak state checks protect reuse and teardown. A failed reload keeps the last
  good value and revision.
