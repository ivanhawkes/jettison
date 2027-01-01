# Video

A film plays on a [screen in the world](glossary.md#screen-in-the-world), its sound heard from an
entity: a briefing in a cabin, an advertisement on a station. A film is AV1 pictures and Opus sound in
a WebM file, read through the virtual file system and decoded on the CPU by
[dav1d](https://code.videolan.org/videolan/dav1d) and libopus, its container read by
[nestegg](https://github.com/mozilla/nestegg) ([decisions](decisions.md#rendering)).

Video is [presentation](glossary.md#presentation): nothing of it is saved, hashed or read by the
simulation.

## Concepts

| Term | What it is |
| --- | --- |
| Film | One file playing (`Video::Film`): its decoder, its clock, the picture due and its sound's feed. |
| Films | The films on the scene's screens (`Video::Films`), which the shell holds and a game plays its films through (`App::Shell::Films`). |
| Picture | A decoded picture's three 8-bit planes, luma and the two half-size colour differences, with its matrix and range (`Render::Picture`), which a screen shows under its overlay. |
| Clock | Where in the film it is: its sound's, as the mixer plays it, or the presentation's (`Video::FilmClock`). |

## How it works

### Reading and decoding

A film's file is read a 256 KiB window at a time (`Vfs::FileSystem::ReadRangeOf`), never whole, and a
pack stores `.webm` uncompressed so the windows are read in place ([packs](files-and-mods.md#packs)).
One compressed in a pack another way is refused.

Each film has a thread of its own, named `film`, which reads packets and decodes them a little
ahead of the clock: up to four pictures, and between a quarter of a second and a second of sound. dav1d
decodes the pictures on four threads of its own. The engine's workers are not used: they serve a
loop the main thread waits on, and a film decodes beside the frame, not inside it
([decisions](decisions.md#rendering)). When the pictures fall behind, the late ones are passed over
(`Film::PicturesDropped`); the sound is never dropped.

### The clock

The sound's clock leads. A film with sound, played by the audio's mixer
(`Audio::AudioSystem::PlayStream`), moves on as the mixer reads its sound, so its picture is the one
due by the sound heard: within 40 ms of it after ten minutes in the suite, the mixer's own blocks the
difference. With no sound, or with no audio, the presentation's clock leads: the seconds the frame is
given.

A run with `--frame-step` uses the presentation's clock for every film and waits for each picture due,
up to 10 s, so a capture shows the same picture at the same time in every run. Every other run shows
the newest picture decoded and goes on.

A WebM's times are in milliseconds, so a 30-a-second film's pictures are at 33, 67 and 100 ms; a
picture is shown half a millisecond early, or a clock stepped by exactly 1/30 s would find every third
one late.

### Seeking, looping and a screen no one sees

A seek goes to the key picture before the time asked, by the file's cues where it has them, or reads
again from the start where it has none, and decodes and passes over what is before the time. A looping
film reads again from its start at its end; its clock runs on, and `Film::Time` is within its length.

A screen not seen for 30 frames (`IRenderer::SeenScreens`) decodes no picture: the pictures in the file
are passed over unread, and its sound plays on. Seen again, it keeps its last picture until the next key
picture, and goes on from there. A run that waits for its pictures does not wait for one passed over: the next key
picture may lie past the second of sound decoded ahead, which is played only as the clock goes on.

### On a screen

`Films::Show` gives each screen a film plays on its picture (`Render::ScreenSource::picture`), and raises
its revision as the picture changes, so the screen is drawn again only then. The `screens` pass copies
the three planes to images of their own and turns them to colour into the screen's image, under its
overlay ([a screen in the world](rendering.md#a-screen-in-the-world)), by our own pass
(`screen_picture.frag`), not Vulkan's YCbCr samplers, which must be fixed in a descriptor set's layout.

- **Colour:** BT.709 and BT.601, full and limited range, 8 bits, 4:2:0. A file that names no matrix
  is taken as BT.601 up to 576 lines and BT.709 above. Any other matrix (BT.2020's, HDR), more bits or
  another layout stops the film at its first picture, saying why.
- **Fitting:** a picture is as large as it fits on its screen, centred, with black bars where its
  shape differs: a 4:3 film fills a 4:3 screen, and a 16:9 one has bars above and below.
- **Size:** up to 3840 pixels a side (`Video::kMaxPictureSize`), the largest a screen may be. A film of 3840 x 2160 on a screen of that
  size that fills a 4K frame shows each of its pixels (`films/test-pattern-3840.webm`, whose columns are a pixel wide).

### Untrusted files

A mod may hold a film, so its file is checked before anything is allocated for it
([what a loader checks](files-and-mods.md#what-a-loader-checks)): its length, its tracks, its picture's
size and codec, its sound's codec, channels and Opus header, each against `Video::FilmLimits`. One
refused throws `std::runtime_error`, naming the file and why. One that is cut off or damaged further in
stops as it is reached: `FilmState::Failed`, its last picture held, and `Films` logs why once. The suite
plays missing, not-WebM, cut-off, wrongly coded and randomly damaged files, and files past each limit.

nestegg allocates a packet as its file declares it, up to 256 MiB, before the engine's packet limit of
8 MiB is checked: the one allocation a file sizes before it is checked.

### Measured

2026-12-21 on the 3900X, a 1080p clip at 13 Mbit/s from SVT-AV1 (the debug build, dav1d's own release
build): 303 pictures a second decoded when waited for, and a film played in real time at 30 a second for
10 s showed 301 pictures and dropped none.

## Using it

### Playing a film in code

```cpp
Video::Films &films = *shell.Films();
const Scene::ScreenHandle screen = ui.CreateScreen(640, 480);
registry.get_or_emplace<Scene::ScreensComponent>(display).places.push_back({"face", screen});
Video::FilmPlay play;
play.loop = true;
const Video::FilmHandle film = films.Play("films/briefing.webm", screen, display, play);
films.Find(film)->Pause();
films.Find(film)->Seek(12.0);
films.Stop(film);
```

The film's sound is heard from the entity given, on the bus `FilmPlay` names, the effects bus by default. Its
[subtitles](ui.md#subtitles) are in `films/briefing.en.srt` beside it, and in the other languages' files. `Films::Followed`
lists the films whose words are shown: those the player can hear, or see where one has no sound.

### In the shell

The console's `film <entity> <place> <file> <width> <height> [from]` plays a film looped on a screen of
its own at an entity's place, as `display` shows a document; a scene's reload stops it.

### Films and git

A film is cooked content, kept out of git as the others are:

- **Converting:** an author's MP4 or MKV is converted by the content build with the `ffmpeg` tool, which
  the game neither holds nor links:
  `ffmpeg -i in.mp4 -c:v libsvtav1 -preset 6 -crf 32 -g 60 -c:a libopus -b:a 96k out.webm`. A key picture
  every two seconds keeps a seek and a screen seen again quick.
- **Kept:** a game's films go in its own content store, or in Git LFS, which `.gitattributes` routes
  `.webm` to; never as plain blobs.
- **The test films** are two of two seconds, 160 x 120, under 14 KB, made by
  `scripts/make-test-films.sh` (lossless, each picture's luma its number) into
  `source/test/content/films`.

## Limits and open work

- Decoding on the GPU: [J124](kanban/01-to-do/rendering/p5-ft-j124-video-decoded-on-the-gpu.md).
- One or two channels of sound; Opus's surround mappings are refused.
- No film over the whole screen, no video over the network. A film's subtitles are a file beside it, not a track in it.

## Decisions

The settled decisions are in [decisions](decisions.md#rendering) (nestegg, the decoding thread) and
[decisions](decisions.md#audio) (libopus).

## Source

- `source/engine/video`: the module, over `render` (the picture), `audio` (the sound's feed), `vfs`
  and `scene`. dav1d, libopus and nestegg are private libraries (`source/external/CMakeLists.txt`;
  dav1d builds with Meson and NASM).
- `source/engine/video/include/jettison/video/Film.h`: `Film`, its options, limits and states.
- `source/engine/video/include/jettison/video/Films.h`: `Films` and `FilmPlay`.
- `source/engine/render/src/vulkan/ScreenRenderer.cpp` and `assets/shaders/screen_picture.frag`: the
  planes' upload and the pass to colour.
- `source/engine/video/tests/VideoTests.cpp`: the suite.
