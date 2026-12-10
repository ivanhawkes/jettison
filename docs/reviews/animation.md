# Review: animation

Reviewed at `e8a0a628`, 2026-12-10, by Sol at high effort.

The five findings from the first review are fixed. Blend playback still has two gaps at the point
where clips become a sync group. The first fix is to keep a single-key pose in the blend, so an
authored idle stays visible and movement can begin while the idle still has the most weight.

## Findings

### 6. [bug] [medium] A blend replaces a single-key idle with the rest pose and stalls the walk

**Fixed 2026-12-10.**

- **Where:** `source/engine/animation/src/Playback.cpp:399-415` (`MakeSyncGroup`),
  `:120-137` (`PhaseRate`) and `:229-235` (`PlayBlend`).
  `source/engine/animation/src/RigLoader.cpp:141-163` sets a clip's duration from its last key.
- **Now:** A glTF idle keyed only at time zero has duration zero and poses correctly when played
  directly. The sync group drops its clip pointer, so the blend uses the rig's rest pose and leaves
  its values uncovered. While that idle is the heaviest sample, its zero segment length also stops
  the clock, even when another weighted clip has enough travel to move it. An artist sees the wrong
  idle and the walk stuck in one pose at low speeds.
- **Better:** Keep a resolved clip for pose sampling even when it has no timed segments. Sample it at
  zero with its authored cover. Compute useful travel from the weighted timed samples before taking
  the near-still fallback. With a static leader that fallback can hold the clock. The static leader
  can still lead for event selection without producing events. Test a one-key idle both on its own
  and blended with a moving clip that has less weight.
- **Checked:** `build/reviews/modules/animation/probe.cpp` loaded a one-key glTF idle through
  `ReadGltfRig`. Its direct pose translated the node 2 m. The blend gave 0 m and no cover. At quarter
  walking speed, the blend's phase stayed at zero.
- **Effort:** Small. The sync group, phase rate and an animation test.

### 7. [bug] [medium] A blend can miss both footsteps when the feet land together

**Fixed 2026-12-10.**

- **Where:** `source/engine/animation/src/Playback.cpp:88-114` (`SegmentLength` and `LapTime`),
  `:205-220` (leader events) and `:399-439` (`MakeSyncGroup`).
  `source/engine/animation/src/Rig.cpp:342-349` emits a contact for each foot independently.
- **Now:** A hop can land on both feet in one sample, giving left and right markers at the same time.
  The sync group treats them as separate boundaries. `SegmentLength` counts a whole lap between
  them, while `LapTime` jumps back at the second boundary. A forwards frame across that boundary can
  therefore hand a backwards interval to `AdvanceClip`. The contact events can be missed and an
  event elsewhere in the clip can fire instead.
- **Better:** Only match cyclic marker lists with strictly increasing times once unwrapped. Let a clip
  with coincident markers use the existing normalised-time fallback, and keep both events in the clip.
  Derive the time sampled and the event interval from the same unwrapped mapping. Test a two-foot
  landing and an unrelated event elsewhere in the lap with the clip at full blend weight.
- **Checked:** `probe.cpp` advanced a blended hop from 0.2 s to 0.3 s across both contacts at 0.25 s.
  The blend reported only the event at 0.5 s. The same interval through `AdvanceClip` reported both
  contacts.
- **Effort:** Small to medium. Sync-group construction and the time mapping, plus a playback test.

## Looked at and sound

- The `clang-debug` build and the animation, geometry and scene suites passed through
  `scripts/heavy.sh`. The five original probes also gave the expected results on this revision
  (`build/reviews/modules/animation/recheck-probe.log`).
- The scene test plays a blend-only base player and a clip player added after the rig settles.
  Raw and cooked mirrored glTF nodes keep their transforms and place their child meshes and sockets.
- The animation tests cover a frame spanning unequal sync segments in either direction and a full lap
  of events. They also cover interrupted control fades and switching files of equal revision.
- The original review checked pose cover, masked layers, rig and geometry stamps, shared RigLogic
  behaviour across threads and the reflection loaders. The local Manifest tree has no direct
  animation-header consumers.
