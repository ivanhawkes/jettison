# Deliveries placed, 2026-11-25 to 2026-12-02

The roadmap's "Current deliveries" as it stood on 2026-12-02, when what it recorded was done but for
what the [roadmap](../kanban/README.md#stages) still holds open: which deliveries the user
placed, when and in what order, and the cross-review of 2026-11-30. Each item's own record is its
row in the [history](../history.md). Paths, commits and links are as they were then.

Manifest's Stage 5 closed on the engine's commit `dfb44d0` (2026-11-25). Manifest now builds against
`8a45bd2`, the docs review's head; the four gaps its Stage 5 cross-review found were provisioned
by `cefda11` and the commit before it ([history](../history.md)). The user plays its first loop in its
graphical client ([its L15](../../../manifest/docs/kanban/01-to-do/graphical-client/p3-ft-l15b-the-owners-screens.md)), not in the terminal UI,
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
on a server ([its graphical client](../../../manifest/docs/kanban/README.md#the-graphical-client)).

Placed by the user on 2026-11-28: the geometry module, the cook and levels of detail for model
files, [J37](../kanban/00-epics/geometry-and-ray-tracing/p6-ep-j37-geometry-the-cook-and-levels-of-detail.md), the dense-geometry track's stage that the rest of that track, the
characters track and the art standards' support stand on, is done, and so is the cook's watch mode,
[J38](../kanban/03-done/geometry-and-ray-tracing/p2-ft-j38-the-cooks-watch-mode.md), placed the same day.

Placed by the user on 2026-11-29, in this order: the meshlet hierarchy and its page file,
[J39](../kanban/03-done/geometry-and-ray-tracing/p2-ft-j39-the-meshlet-hierarchy-and-page-file.md), first, done the same day, then texture coordinate sets by role,
[J64](../kanban/03-done/content-and-mods/p2-ft-j64-texture-coordinate-sets-by-role.md), after it in the same lane, done the same day, since J39's pages and J64's
streams both shape the cooked mesh; J69's loose ends, [done](../kanban/03-done/geometry-and-ray-tracing/p2-ft-j69-loose-ends-from-j37-and-loading.md), beside them, then the
character controller, [J56](../kanban/03-done/characters/p2-ft-j56-the-character-controller.md), done; the deform pass, [J51](../kanban/03-done/characters/p2-ft-j51-the-deform-pass.md), on the
streams J64 fixed, done; then the material library, [J65](../kanban/03-done/content-and-mods/p2-ft-j65-the-material-library.md), done, and the standard's
names in the cook, [J66](../kanban/03-done/content-and-mods/p2-ft-j66-the-standards-names-in-the-cook.md), done, then a model's library materials drawn as it has
them, [J70](../kanban/03-done/content-and-mods/p2-ft-j70-library-materials-drawn-as-modelled.md), after it in the same lane, done.
J37, also named, was already done. The test content in the standard's layout,
[J67](../kanban/03-done/content-and-mods/p2-ft-j67-test-content-in-the-standards-layout.md), placed later the same day, is done. Placed later still, each low in clash
with the work under review: music crossfades and playlists, [J21's row](../kanban/03-done/audio-and-animation/p2-ft-j21-music-crossfades-and-playlists.md), a
sequence's events heard and a shot's roll, [J22's rows](../kanban/03-done/rendering/p2-ft-j22-sequence-events-heard-and-a-shots-roll.md), an emitter
started warm, [J24's row](../kanban/03-done/rendering/p2-ft-j24-an-emitter-started-warm.md), and ranged reads in the VFS,
[J43's first delivery](../kanban/03-done/geometry-and-ray-tracing/p2-ft-j43-ranged-reads-in-the-vfs.md), all done and pushed (`a0ab2d3`).

Placed by the user on 2026-11-30, at high priority, ahead of the backlog, so Manifest can test a
model drawn by meshlets soon: GPU culling and mesh-shader drawing, [J40](../kanban/03-done/geometry-and-ray-tracing/p2-ft-j40-gpu-culling-and-mesh-shader-drawing.md), first, done, then
streaming, [J43](../kanban/00-epics/geometry-and-ray-tracing/p6-ep-j43-geometry-streaming.md), done: its ranged reads, page pool ([J43a](../kanban/03-done/geometry-and-ray-tracing/p2-ft-j43a-the-meshlet-page-pool.md)), pages
read on demand ([J43b](../kanban/03-done/geometry-and-ray-tracing/p2-ft-j43b-meshlet-pages-read-on-demand.md)), geometry budget ([J43c](../kanban/03-done/geometry-and-ray-tracing/p2-ft-j43c-the-geometry-budget.md)), overflow order
([J43d](../kanban/03-done/geometry-and-ray-tracing/p2-ft-j43d-the-overflow-order.md)) and the default measured ([J43e](../kanban/03-done/geometry-and-ray-tracing/p2-ft-j43e-the-geometry-budgets-default-measured.md)), and its
cross-review (one round, 18 findings, answered in `bf027e1`; what it left open is [J73](../kanban/03-done/geometry-and-ray-tracing/p2-ft-j73-a-cooked-models-cost-in-a-scene.md), done).
Manifest's [L58](../../../manifest/docs/kanban/03-done/graphical-client/p2-ft-l58-manifests-model-drawn-by-meshlets.md) pinned them (`57d2359`) and draws its own
cooked model by meshlets, done and pushed on 2026-11-30. J40 was
built in lane C in five steps, the last the benchmark and the meshlet size timed, merged to
`feature-base` (`81c81e2`), gated and pushed on 2026-11-30, at the user's word before its
cross-review, which the round below did. The CPU's share of the frame it measured is [J72](../kanban/03-done/runtime-and-platform/p2-ft-j72-the-cpu-frame.md), done.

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

Placed by the user on 2026-12-01: J43's two loose ends, [J73](../kanban/03-done/geometry-and-ray-tracing/p2-ft-j73-a-cooked-models-cost-in-a-scene.md), a model unloaded
within a scene once nothing has drawn it for `ModelCache::kModelIdleFrames` (300) frames and memory
needs its room, and a page
file's first read by range, its head and pinned pages alone, each in its own lane, done.

Placed by the user on 2026-12-02, each in its own lane: what loads late fades in, [J71](../kanban/00-epics/rendering/p6-ep-j71-fades-for-what-loads-late.md), its
first step done ([J71a](../kanban/03-done/rendering/p2-ft-j71a-what-loads-late-fades-in.md)), its levels' and meshlet pages' ([J71b](../kanban/03-done/rendering/p2-ft-j71b-indexed-levels-cross-faded.md),
[J71b's meshlets](../kanban/03-done/rendering/p2-ft-j71b-meshlet-cuts-cross-faded.md)) and its textures' ([J71c](../kanban/03-done/rendering/p2-ft-j71c-a-model-drawn-once-its-textures-are-in.md)), and authored levels of detail, [J77](../kanban/00-epics/characters/p6-ep-j77-authored-levels-of-detail.md), done in two steps
([J77a](../kanban/03-done/characters/p2-ft-j77a-authored-levels-of-detail-cooked.md), [J77b](../kanban/03-done/characters/p2-ft-j77b-authored-levels-of-detail-drawn.md)).

**Next.** Placed by the user on 2026-12-01, as one group: the CPU's share of the frame, [J72](../kanban/03-done/runtime-and-platform/p2-ft-j72-the-cpu-frame.md),
done on 2026-12-02: 2,000 entities with a mesh and a body, half asleep, in 1.17 to 1.20 ms of CPU a
frame, the world stepped beside the frame and Jolt on several threads; and why the
workers run slower than it, [J75](../kanban/03-done/runtime-and-platform/p2-ft-j75-why-the-workers-ran-slower.md), done: a worker keeps its block of each loop and its
core, and the CPU's frame went from 1.84 ms to 1.56 ms; the principled BSDF Blender authors,
[J74](../kanban/00-epics/rendering/p6-ep-j74-the-principled-bsdf.md), done the same day in seven steps, from normal mapping, which the faces'
wrinkle maps and skin stand on ([J74a](../kanban/03-done/rendering/p2-ft-j74a-normal-mapping-in-mesh.md)), to Blender-made material balls drawn within
the tolerance of Cycles' render ([J74g](../kanban/03-done/rendering/p2-ft-j74g-the-principled-bsdf-against-blender.md)); J74's cross-review ran at its close and
its findings are answered, and J75's, first refused by Codex's safety filter, ran four rounds on
2026-12-03 (`gpt-6.2-sol` at high effort), their findings fixed in `7732fda9`, `41d8df75`,
`4a712416` and `49882837`; J21, J22 and J23, pushed without a review, had one after: three rounds
on 2026-12-03 (`gpt-6.2-sol` at medium effort), the first's findings fixed in `6a6fb69b` to `eaca2d45`,
the second's in `54ce87a8` to `b04c1467`, and the third's settled by the user: six fixed in
`e0e8efda` to `0cfc6a5f`, F4 (a pack edited in place with its time put back) recorded as a known limit; and the
characters track's blend shapes, [J52](../kanban/00-epics/characters/p0-ep-j52-blend-shapes-in-four-steps.md), four steps around animation authored in Blender and
replayed under tag-based control, J52a, J52b and J52d done ([J52a](../kanban/03-done/characters/p2-ft-j52a-blend-shapes.md),
[J52b](../kanban/03-done/characters/p2-ft-j52b-wrinkle-maps.md), [J52d](../kanban/03-done/characters/p2-ft-j52d-tag-based-control.md)). J75 and
J74a were taken
up first, each in its own lane. Manifest's queue starts at
[L01](../../../manifest/docs/kanban/01-to-do/hosting-and-recovery/p1-ft-l01-hardening-capacity-and-a-soak.md).
