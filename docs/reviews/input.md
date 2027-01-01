# Review: input

Reviewed at `c5ac8795`, 2026-12-31, by Astra 6.3 at medium effort.

All four fixes from the last review hold. The main risk is in MIDI output when the game falls behind.
Bound the work a frame can spend replanning first, then make recovery skip the events whose time has passed.

## Findings

### 12. [bug] [high] A slow MIDI plan can trap the game thread in Update

**Fixed 2026-12-31.**

- **Where:** `source/engine/input/src/MidiOutput.cpp:356-369,497-519` (`Update`, `Plan`, `beginPart`).
- **Now:** With a sender, each attempt sets a cut 10 ms ahead and retries if less than 5 ms remain.
  Starting late in a part scans every earlier message to restore the controllers. If that alone takes
  over 5 ms, every retry does the same work or more. The frame cannot finish while this persists.
- **Better:** Index controller changes once in `SetPart` and look up the last of each at a jump.
  Bound the retries too. On exhaustion leave the existing queue intact, report the overrun once and
  retry next frame with a lead based on the measured cost. Keep the guard against double sends.
- **Checked:** `build/reviews/modules/input/plan.cpp` started just beyond a million controller updates
  in clang-debug. Four single plans took 6.66 to 9.78 ms each. The callback output runs one attempt.
  Traced the retry condition for the machine's sender. Test it with a clock advancing 6 ms per plan.
- **Effort:** medium, in part storage, scheduling and the output tests.

### 13. [bug] [high] A tempo edit after a stall sends the missed beats in one burst

**Fixed 2026-12-31.**

- **Where:** `source/engine/input/src/MidiOutput.cpp:357-366,440-469,548-550,571-604` (`Update`, `Plan`).
- **Now:** On a change, the future cut replaces the old queue end before the check for running dry.
  If the edit keeps the current place, the old tick and part indices survive. All missed ticks and
  notes are then due at the cut. A clock being followed changes regularly, including on recovery.
- **Better:** Decide whether the queue ran dry from `port.until` before choosing the cut. On a gap,
  release what sounded and restart at the current place even if the clock agrees there. Keep the
  short allowance for music that has just begun.
- **Checked:** In `build/reviews/modules/input/check.cpp` the music started at 100 ms at 120 a minute.
  After a seven-second frame, setting 121 at the resume time gave 241 ticks in the next 20 ms.
  Leaving the tempo alone gave two. `source/engine/input/tests/MidiOutputTests.cpp:336` covers only
  an unchanged clock. Repeat with a part too and check the keys at the cut.
- **Effort:** small, in the planner and its long-frame test.

### 14. [bug] [medium] Unplugging one of two matching instruments can leave the other sounding

- **Where:** `source/engine/input/src/MidiSender.cpp:122-137,175-181,227-233` (`JoinAll`, `Leave`,
  `Joined`, `SetSounding`) and `source/engine/input/src/MidiOutput.cpp:337-353,650-662` (`Update`,
  `TellSounding`).
- **Now:** A change to any target resets the whole named port. Hold a note on both instruments,
  unplug one and stop the part. The survivor's held keys and pedals have been forgotten and the
  next update overwrites its emergency release bits too. Even closing the output can leave it playing.
- **Better:** Keep the surviving targets' state. Before restarting a group, cancel its outstanding
  part events and release what can still sound on the survivors. Preserve independent sends to them.
  Initialise only new targets as silent.
- **Checked:** Traced the generation change through teardown. The pair case in
  `source/engine/input/tests/MidiSenderTests.cpp:386-438` counts ticks. Hold a note and pedal across
  removal and require both releases on the remaining port. No kernel sequencer here.
- **Effort:** medium, across sender, output and the two-instrument test.

### 15. [resilience] [medium] A failed MIDI write is recorded as a successful delivery

- **Where:** `source/engine/input/src/MidiSender.cpp:194-211,250-262` (`Give`, `Write`) and
  `source/engine/input/src/MidiOutput.cpp:409-435,613-647` (`Settle`, `GiveMusic`, `GiveOwn`).
- **Now:** The non-blocking write can accept a prefix and then fail. The sender logs the error but
  the output has already committed the whole batch. At the due time it tells the game that an unsent
  release went out and clears the key from the list used to silence the instrument on exit.
- **Better:** Return how many events were accepted, accounting for a message going to several targets.
  Keep the unsent suffix for retry without repeating the prefix. On permanent failure report the
  affected target and retain its outstanding releases. Advance delivery records only for accepted work.
- **Checked:** Traced both queues and the release bits. No live failure observed. Inject a short
  write followed by `EAGAIN` between a strike and release and check both the wire events and `Tell`.
- **Effort:** medium, in the sender, both output queues and fault tests.

### 16. [bug] [medium] Raw MIDI messages can send a clock back to its source

- **Where:** `source/engine/input/src/MidiOutput.cpp:65-104,288-325` (`Check`, `SetPart`, `SendClock`,
  `Send`) and `source/engine/input/src/MidiClaim.cpp:24-44` (`MidiClaim`).
- **Now:** Only `SendClock` claims the port. A recorded part or a forwarded message can send ticks
  to a port being followed, breaking the one-way clock decision in `docs/decisions.md:1853`.
  Equipment that echoes the ticks can then drive its own follower.
- **Better:** Share the transport status classification with `MidiFollower::Hear`. Claim the sending
  direction for a part containing clock messages and for queued individual clock messages until
  they go or are cancelled. Keep notes free to travel both ways.
- **Checked:** With a named follower alive, `check.cpp` received two 0xF8 messages on the callback
  output of that name, one from each path. `source/engine/input/tests/MidiOutputTests.cpp:490`
  checks the conflict only through `SendClock`. Test both orders of acquisition for raw sends too.
- **Effort:** medium, in clock ownership, message classification and output tests.

### 17. [bug] [medium] A long frame can defeat the request to stop on clock loss

- **Where:** `source/engine/input/src/MidiFollower.cpp:129-143,157-175` (`Update`, `Tick`).
- **Now:** A tick after half a second of silence counts the missing ticks and replaces the last
  timestamp. If the game took the whole gap in one frame, the following `Update` sees no loss.
  With `WhenLost::Stop` playback continues without a start or continue, and neither mode warns.
- **Better:** Apply the same silence check before consuming a later timestamp and at frame end.
  Stop at the timeout, warn once and keep estimating tempo from resumed ticks. Honour a fresh
  start or continue in the batch by checking for the gap before processing that command.
- **Checked:** In `check.cpp`, after 48 ticks 20 ms apart, the next tick at two seconds followed by
  `Update` left `Runs()` true in stop mode. `source/engine/input/tests/MidiFollowerTests.cpp:345`
  calls `Update` repeatedly during the gap. Compare the same messages batched and split.
- **Effort:** small, in the follower and its tests.

### 18. [bug] [medium] A button prompt can tell the player to move the stick the wrong way

- **Where:** `source/engine/input/src/Actions.cpp:175-192,474-482` (`InputsOf`, `ReadActions`) and
  `source/engine/ui/src/InputNames.cpp:34-36` (`InputName`).
- **Now:** A button always reports direction +1. Bind it through the console to
  `GamepadAxis.LeftY*-1` and the English prompt says “Left stick down”. Only up activates it.
  A subtracted key is also listed even when pressing it can only cancel the action.
- **Better:** For buttons use the positive action direction and apply the same sign rule as for
  axes, including the negative half of a pair. Update the contract in
  `source/engine/input/include/jettison/input/Actions.h:128-131` and test the displayed direction.
- **Checked:** `check.cpp` read +1 from the prompt and false then true from the action at +1 and −1.
  Checked `assets/strings/en/input.yaml:80-81` and `source/engine/app/src/Settings.cpp:99-123`.
  Manifest's screen filters two-way button inputs in `../manifest/source/apps/client/src/Bindings.cpp:246`.
- **Effort:** small, in input and the prompt tests.

## Looked at and sound

- The clang-debug build at `-j 5` and input CTest at `-j 4` passed through `scripts/heavy.sh`.
  All 402,254 assertions passed. Thirteen cases returned early without `/dev/snd/seq`. The benchmark
  was skipped. No window or physical device was used.
- Verified separate button thresholds, effective bindings, consecutive device switches and named
  gamepad codes against GLFW and Manifest. Checked per-player reads in ground and release edges in input.
- The time review already records the interval rounding and queue timestamp retry issues as 8 and 9.
