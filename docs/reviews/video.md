# Review: video

Reviewed at `68f6fee3`, 2027-01-01, by Astra 6.3 at medium effort.

The decoder owns its resources clearly and the suite checks picture timing well during continuous play.
The first priority is to let a fixed-step frame finish when a returning screen has to hold its last picture.

## Findings

### 1. [bug] [high] A returning screen can stall each fixed-step frame for ten seconds

**Fixed 2027-01-01:** the frame keeps the last picture once the one due has been passed over.

- **Where:** `source/engine/video/src/Film.cpp:651-676,721-731,1106-1124` (`Run`, `WantsMore`, `Step`,
  `Film::Update`) and `source/engine/video/src/Films.cpp:128-131` (`Films::Update`).
- **Now:** After skipping unseen pictures the decoder needs a key picture. If that is more than a
  second ahead, the sound queue fills first. The worker sleeps until the clock advances. The frame
  advancing that clock waits for a picture the worker cannot reach. Only the timeout releases it.
  Later frames pay the same wait even though only the first logs it.
- **Better:** Track how far the worker has passed over pictures while waiting for a key picture.
  Wake the frame once it knows the old picture still holds at the requested time. Reset that progress
  on seek and keep the sound bound. Test the wait predicate with a full sound queue and a skipped
  picture beyond the frame time.
- **Checked:** In `build/reviews/modules/video/check.cpp` I used the test film re-encoded with a
  60-picture key interval as in `docs/video.md:127-128`. Returning at 0.476 s took 10.0002 s and
  logged the timeout. The case at `source/engine/video/tests/VideoTests.cpp:271-294` uses a one-second
  interval, within reach of the sound queue.
- **Effort:** medium, in decoder progress, the fixed-step wait and visibility tests.

### 2. [bug] [medium] A hidden silent film decodes its entire backlog when seen again

- **Where:** `source/engine/video/src/Film.cpp:668-676,1095-1124,1198-1209` (`WantsMore`, `Update`,
  `SetSeen`).
- **Now:** With no sound track and no visible screen the worker stops reading. Time still advances.
  On return it resumes at the old file position, decoding even whole loops that nobody will see.
  Live playback shows stale pictures while catching up. A capture waits for all that work.
- **Better:** On return, reposition silent playback using the current time within the loop and retain
  the elapsed loop offset. Use the existing cue seek and skip to the next key picture as promised in
  `docs/video.md:58-60`. Keep the previous picture until then.
- **Checked:** Hid the looping silent test film for 60 presentation seconds in `check.cpp`.
  The first visible update reported 1,798 dropped pictures. Test that the work stays bounded as the
  number of hidden loops grows and that the next picture belongs to the current loop.
- **Effort:** medium, in visibility handling, seek timing and tests.

### 3. [bug] [medium] Seeking into the last picture can leave an unrelated picture on screen

- **Where:** `source/engine/video/src/Film.cpp:839-850,887-908,1177-1195` (`Take`, `AtEnd`, `Seek`).
- **Now:** The last picture before the seek target stays in `preroll` until a later picture releases
  it. A non-looping film has no such picture when the target lies in the final frame. It ends with
  the previous view still showing, or with no picture when opened there.
- **Better:** After draining dav1d, queue any remaining preroll before publishing the end under the
  same generation and visibility checks. Share that operation with `Take`. Test both opening and
  seeking between the last timestamp and the duration.
- **Checked:** `check.cpp` showed picture zero, sought to 1.99 s in the silent test film and called
  `Update(0)`. The state was Ended with luma 16. Picture 59 has luma 193.
- **Effort:** small, in picture publication and seek tests.

### 4. [bug] [medium] Opus padding replaces the first samples of the next loop

- **Where:** `source/engine/video/src/Film.cpp:733-749,855-882,892-899` (`Step`, `SendSound`, `AtEnd`).
- **Now:** The decoder queues the whole final packet including its discard padding. The next loop
  starts at the declared duration, but `soundEnd` already extends past it. Overlap removal then
  throws away the beginning of the new sound.
- **Better:** Read `nestegg_packet_discard_padding` once per packet and trim the decoded span before
  publishing samples or advancing `soundEnd`. Account for all frames in a laced packet. Compare the
  first block after looping with a fresh start in the sound test.
- **Checked:** `ffprobe` reported 648 frames of final padding in `test-pattern.webm`. In `check.cpp`
  312 of the first 480 mono samples at 2.008 s differed from a restart at zero. The ten-minute test
  at `source/engine/video/tests/VideoTests.cpp:330-367` checks peak level and timing only.
- **Effort:** medium, in packet handling and sound tests.

### 5. [bug] [medium] Replacing a film can leave the previous film on a paused screen

- **Where:** `source/engine/video/src/Films.cpp:166-176` (`Show`) and
  `source/engine/render/src/vulkan/ScreenRenderer.cpp:397-409` (`Prepare`).
- **Now:** The revision adds a per-film picture count to the overlay revision. Stop a film and start
  another on the same screen between draws. Equal counts and an unchanged overlay give the renderer
  the same revision, so it skips the upload. Pausing there keeps the wrong picture indefinitely.
- **Better:** Give each newly shown picture a serial unique across playbacks in `Films`. Compare it
  separately from the overlay revision in the renderer, reserving zero for no picture. Test replacement
  without an intervening blank draw and check that a subsequent unchanged frame still skips the upload.
- **Checked:** In `check.cpp` two successive plays on one screen gave revision 1 for both luma 16 and
  luma 151. Traced the renderer skip without a GPU run. The console creates a fresh screen at
  `source/engine/app/src/Application.cpp:3544-3551`, so this affects callers reusing a screen.
- **Effort:** medium, across video, the screen source, renderer and tests.

## Looked at and sound

- The clang-debug build at `-j 5` and video suite at `-j 4` passed through `scripts/heavy.sh`.
  The scratch probes ran separately under the same lock.
- Range reads retain the original VFS file identity. Seek generations reject late results.
  Teardown joins the worker and releases queued pictures before closing dav1d.
- Checked the shell's screen and subtitle paths and both source trees for callers. Manifest has
  no direct use of the video headers.
