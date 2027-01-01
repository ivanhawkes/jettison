# Review: app

Reviewed at `68f6fee3`, 2027-01-01, by Astra 6.3 at medium effort.

The shell has strong windowless tests for world composition, restoration and frame completion.

## Findings

None open: 11 to 17 were fixed on 2027-01-02.

## Looked at and sound

- The debug build at `-j 5` and the app suite at `-j 4` passed through `scripts/heavy.sh`.
  Doctest reported 145 cases passed, four skipped and 6,442 assertions passed. The additional
  probes used no window. Display checks used the app suite's renderer double.
- Verified the fixes for 6–10. Screenshot destinations are retained and unsubmitted requests count
  as failures. Final step and renderer failures reach the run. Scene replacement releases console
  screens, fades retain the game's contribution and Manifest uses the shared shell actions.
- The shell and independent host agree on save bytes. The side-thread tests compare step hashes
  and delayed snapshots. The recording tests cover repeated draws, broken pipes and full disks.
