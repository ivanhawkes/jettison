# Deliveries placed, 2026-11-25 to 2026-12-02

The roadmap's "Current deliveries" as it stood on 2026-12-02, when what it recorded was done but for
what the [roadmap](../roadmap.md#current-deliveries) still holds open: which deliveries the user
placed, when and in what order, and the cross-review of 2026-11-30. Each item's own record is its
row in the [history](../history.md). Paths, commits and links are as they were then.

Manifest's Stage 5 closed on the engine's commit `dfb44d0` (2026-11-25). Manifest now builds against
`8a45bd2`, the docs review's head; the four gaps its Stage 5 cross-review found were provisioned
by `cefda11` and the commit before it ([history](../history.md)). The user plays its first loop in its
graphical client ([its L15](../../../manifest/docs/delivery-order.md#l15)), not in the terminal UI,
which is mainly for administration (decided 2026-11-27); the engine work L15 stands on, the shell
started through a session, J30, is done. Encryption, J01, a script's sender,
J02, and dock control a game decides, J35, are done ([history](../history.md)), and of the backlog
behaviour trees, J03, scripts, J04, packs and mods, J05, picking against the snapshots, J06,
overlap queries and all-hit casts of J07, steering, J08, the way in to a berth, J09, and the shell's
log file, J10. Manifest's adoption of encryption, its server's key in
a file and the public half in its test builds' client configuration, is Manifest's.

Deliveries placed by the user on 2026-11-27, each in its own lane: the server's pack, client-side
mods and the content check, J63, the device's capabilities, J36, and bindless textures, J68, from
the dense-geometry track, are done ([history](../history.md)). J63 serves Manifest's graphical client
on a server ([its graphical client](../../../manifest/docs/roadmap.md#the-graphical-client)).

Placed by the user on 2026-11-28: the geometry module, the cook and levels of detail for model
files, [J37](../history.md#j37), the dense-geometry track's stage that the rest of that track, the
characters track and the art standards' support stand on, is done, and so is the cook's watch mode,
[J38](../history.md#j38), placed the same day.

Placed by the user on 2026-11-29, in this order: the meshlet hierarchy and its page file,
[J39](../history.md#j39), first, done the same day, then texture coordinate sets by role,
[J64](../history.md#j64), after it in the same lane, done the same day, since J39's pages and J64's
streams both shape the cooked mesh; J69's loose ends, [done](../history.md#j69), beside them, then the
character controller, [J56](../history.md#j56), done; the deform pass, [J51](../history.md#j51), on the
streams J64 fixed, done; then the material library, [J65](../history.md#j65), done, and the standard's
names in the cook, [J66](../history.md#j66), done, then a model's library materials drawn as it has
them, [J70](../history.md#j70), after it in the same lane, done.
J37, also named, was already done. The test content in the standard's layout,
[J67](../history.md#j67), placed later the same day, is done. Placed later still, each low in clash
with the work under review: music crossfades and playlists, [J21's row](../history.md#j21-music), a
sequence's events heard and a shot's roll, [J22's rows](../history.md#j22-events-and-roll), an emitter
started warm, [J24's row](../history.md#j24-warm), and ranged reads in the VFS,
[J43's first delivery](../history.md#j43-ranged-reads), all done and pushed (`a0ab2d3`).

Placed by the user on 2026-11-30, at high priority, ahead of the backlog, so Manifest can test a
model drawn by meshlets soon: GPU culling and mesh-shader drawing, [J40](../history.md#j40), first, done, then
streaming, [J43](../history.md#j43), done: its ranged reads, page pool ([J43a](../history.md#j43a)), pages
read on demand ([J43b](../history.md#j43b)), geometry budget ([J43c](../history.md#j43c)), overflow order
([J43d](../history.md#j43d)) and the default measured ([J43e](../history.md#j43e)), and its
cross-review (one round, 18 findings, answered in `bf027e1`; what it left open is [J73](../history.md#j73), done).
Manifest's [L58](../../../manifest/docs/history/tasks.md#l58) pinned them (`57d2359`) and draws its own
cooked model by meshlets, done and pushed on 2026-11-30. J40 was
built in lane C in five steps, the last the benchmark and the meshlet size timed, merged to
`feature-base` (`81c81e2`), gated and pushed on 2026-11-30, at the user's word before its
cross-review, which the round below did. The CPU's share of the frame it measured is [J72](../history.md#j72), done.

<a id="cross-review-2026-11-30"></a>**Cross-review, 2026-11-30.** One Codex round over everything merged since `1e999c8`, in five
scopes run together (`build/reviews/review-all/`): audio, scenes and the VFS; deform; materials and
the cook; meshlets; physics. Of 33 findings, 29 distinct, 27 were fixed, one disputed with evidence (a page
file of another mount, whose equal cook key is the same inputs) and one, the deform pass's CPU
reference, answered in the documents and then built as a device test (`c783cc9`, `9ad8672`,
`c58665a`, gated; the other device test, a failed upload freeing what it made, is built with it); the
replies are beside the findings. Physics had no
Codex round: the reviewer's safety filter flagged it three times, the one finding it saw (a speed
limit past light's) is fixed. Each review prompt now says what the work is
([cross-review](../build-and-gates.md#cross-review)), and a review is one round.

Placed by the user on 2026-12-01: J43's two loose ends, [J73](../history.md#j73), a model unloaded
within a scene once nothing has drawn it for `ModelCache::kModelIdleFrames` (300) frames and memory
needs its room, and a page
file's first read by range, its head and pinned pages alone, each in its own lane, done.

Placed by the user on 2026-12-02, each in its own lane: what loads late fades in, [J71](../history.md#j71), its
first step done ([J71a](../history.md#j71a)), its levels' and meshlet pages' ([J71b](../history.md#j71b),
[J71b's meshlets](../history.md#j71b-meshlets)) and its textures' ([J71c](../history.md#j71c)), and authored levels of detail, [J77](../roadmap.md#j77), done in two steps
([J77a](../history.md#j77a), [J77b](../history.md#j77b)).

**Next.** Placed by the user on 2026-12-01, as one group: the CPU's share of the frame, [J72](../history.md#j72),
done on 2026-12-02: 2,000 entities with a mesh and a body, half asleep, in 1.17 to 1.20 ms of CPU a
frame, the world stepped beside the frame and Jolt on several threads; and why the
workers run slower than it, [J75](../history.md#j75), done: a worker keeps its block of each loop and its
core, and the CPU's frame went from 1.84 ms to 1.56 ms; the principled BSDF Blender authors,
[J74](../history.md#j74), done the same day in seven steps, from normal mapping, which the faces'
wrinkle maps and skin stand on ([J74a](../history.md#j74a)), to Blender-made material balls drawn within
the tolerance of Cycles' render ([J74g](../history.md#j74g)); J74's cross-review ran at its close and
its findings are answered, and J75's, first refused by Codex's safety filter, ran four rounds on
2026-12-03 (`gpt-6.2-sol` at high effort), their findings fixed in `7732fda9`, `41d8df75`,
`4a712416` and `49882837`; J21, J22 and J23, pushed without a review, had one after: three rounds
on 2026-12-03 (`gpt-6.2-sol` at medium effort), the first's findings fixed in `6a6fb69b` to `eaca2d45`,
the second's in `54ce87a8` to `b04c1467`, and the third's settled by the user: six fixed in
`e0e8efda` to `0cfc6a5f`, F4 (a pack edited in place with its time put back) recorded as a known limit; and the
characters track's blend shapes, [J52](../roadmap.md#j52), four steps around animation authored in Blender and
replayed under tag-based control, J52a, J52b and J52d done ([J52a](../history.md#j52a),
[J52b](../history.md#j52b), [J52d](../history.md#j52d)). J75 and
J74a were taken
up first, each in its own lane. Manifest's queue starts at
[L01](../../../manifest/docs/delivery-order.md#l01).
