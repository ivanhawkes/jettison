# Review: resource

Reviewed at `c5ac8795`, 2026-12-31, by Astra 6.3 at medium effort.

Both previous fixes are in place. The main gap is when the manager checks that a result still belongs
to its slot. A callback can change the owner before publication, and a cancelled read can still delay
the next upload.

## Findings

### 6. [bug] [medium] A finish callback can publish one file under another file's handle

- **Where:** `source/engine/resource/src/ResourceManager.cpp:379-407` (`State::Finish`),
  `:530-545,589-610` (`LoadRaw` and `ReleaseRaw`).
- **Now:** The manager checks generation and ticket before calling finish. If finish releases the
  last reference to A and loads B of the same type, B reuses the slot. The manager finds the slot
  again by index and writes A into it. B looks ready, leaves the loading count and can be read as A
  until its own result arrives. A throw can likewise mark B failed.
- **Better:** Check `IsCurrent` again after finish, before touching the slot. If superseded, retire
  the successfully finished value through its loader and return false so `FinishRead` stops too.
  Test both success and throw, including the retire count and B's first revision.
- **Checked:** In `build/reviews/modules/resource/check.cpp:19-32`, B had a value immediately and
  reached revision 2 on its first read. This is a loader contract bug. The current model uploader
  already excludes its own path from eviction in
  `source/engine/render/src/vulkan/ModelCache.cpp:138-149,450-457`. I found no game trigger.
- **Effort:** small, in finish and the resource suite.

### 7. [bug] [medium] A cancelled upload can block the rest of a frame's loads

- **Where:** `source/engine/resource/src/ResourceManager.cpp:193-210,379-380` (`FinishLanded`, `Finish`)
  and `source/engine/render/src/vulkan/MaterialCache.cpp:341-342` (texture capacity check).
- **Now:** After one completion, the manager asks whether the next value fits before checking its
  generation. A released texture too large for the remaining staging space stops the queue even
  though it will never be uploaded. A stale first entry also consumes the one guaranteed finish.
- **Better:** Discard stale entries before asking what fits. Count live completions separately from
  entries removed, keeping the initial queue length as the bound. Check that a cancelled first
  entry followed by a live one makes progress even with a zero limit.
- **Checked:** In `build/reviews/modules/resource/check.cpp:2-17`, I queued A, B and C, released B
  and made only B fail the fit check. With an hour's limit the manager checked B and finished only A.
  `source/engine/resource/tests/ResourceTests.cpp:199-204` allows two updates to get past B.
  The shell uses a 4 ms limit outside prefetch (`source/engine/app/src/Application.cpp:125,1379-1380`).
- **Effort:** small, in the queue loop and its existing limit tests.

## Looked at and sound

- The clang-debug build at `-j 5` and resource suite at `-j 4` passed through `scripts/heavy.sh`.
  All 31 cases and 194 assertions passed. The two scratch cases above ran separately.
- Source loaders with finish or retire are refused in either registration order. The late-read
  regression now checks revision 1 after a poll overtakes the queued result.
- Traced the shared model and rig parse, Manifest's helm rig ownership and scene teardown.
  Dropping the parse and rereading it for a late request follows the settled decision.
- Failed reloads preserve the previous value and revision. Queued completions hold weak state
  and safely drop their results after manager destruction.
