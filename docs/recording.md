# Recording a run as video

A run written out as it is drawn, at any size and of any length, its picture and its sound in step: a trailer, a
developer's video, a bug report. It is not made in real time: it may be slow, and is never wrong. What comes of it is a master: good enough to
be cut into films, used again in others and kept, and no larger than its own pictures need.

## Making a video

```bash
scripts/record-video.py moves.mp4 --to 10 -- \
    build/clang-debug/source/samples/ground/ground --run "sequence moves"
```

This is ten seconds of the ground sample at 2560 x 1440 and 60 pictures a second. What follows `--` is the program and
its own arguments ([the command line](app-shell.md#the-command-line)): its content, console lines at their times, its
settings.

| Option | Meaning, and the default |
| --- | --- |
| `--from`, `--to` | The run's times it begins and ends at, in seconds: 0, and the end is asked for |
| `--size` | 2560x1440, whatever the monitor. Films of a game played, and shots that show the engine off, are at 3840x2160 |
| `--rate` | 60 pictures a second; a ratio too, as 60000/1001 |
| `--samples`, `--shutter` | Frames drawn for each picture, which is [their mean](#many-drawn-for-each-written), over this share of its time: 1 and 0.5 |
| `--best` | [Every costly setting at its best](#at-its-best) |
| `--gpu` | A graphics card to draw on, by part of its name; again for each |
| `--stretch`, `--lead` | The seconds each engine makes at a time, 30, and draws unwritten before them, 5 |
| `--quality` | [Found for each film](#each-films-own-quality); a number, 1 to 51, is used as it is, and lower is better and larger |
| `--keep-lossless` | Leaves [the lossless copy](#in-stretches), off |

A preview is one frame a picture. The video itself is `--best --samples 16`, on every card there is:

```bash
scripts/record-video.py film.mp4 --to 600 --best --samples 16 --gpu 5070 --gpu 5060 -- \
    build/clang-release/source/samples/ground/ground --run "sequence moves"
```

It says first what it will draw: ten minutes at 60 a second is 36,000 pictures, or 576,000 frames at 16 each, near five hours on
one card if each takes 30 ms. And it says what the disk needs for the lossless copy, and stops there if that is not free.

The encoder is `ffmpeg`, a program of its own: the engine neither holds nor links one. It writes 10-bit HEVC by the graphics card, an NVIDIA one, and no other kind;
what will not play that is not catered for, and YouTube makes its own films of whatever it is given. The sound is AAC-LC at 48 kHz and 384 kbit/s, in an MP4 with
its index first and no edit list. With no edit list to say that AAC's first 1,024 samples are the encoder's own, as many are taken from the sound's start, and what follows is in
step.

The video is written under another name and takes its own once it is whole: the engines and the encoders ended well, it
has every picture asked for, and it was read back and compared with them. A run that failed leaves none.

**It says how it was made:** the command, and the commits of the repositories of the script and of the program as its first stretch was begun, with `-dirty` where something was not
committed. `ffprobe -show_entries format_tags=comment <film>` tells it, so that a film can be made again, larger or otherwise. The command has the paths it was given.

### Each film's own quality

No one quality suits all: a room with fog in it passed at 28, water at 25 and a forest at 19, where the forest took 35 times the fog's room. So the video is made at one after another
(`masters.QUALITIES`), the smallest first, until it is like enough to the engine's own pictures: **45 dB over all, and 43 at the worst picture**, by XPSNR of the
brightness (`masters.FLOOR`, [chosen by measurement](kanban/01-to-do/rendering/p0-ft-j234-recordings-kept-as-masters.md#the-floor-of-a-master)). One that passes at none is not made, and the lossless
copy stays. In a video of several stretches the one hardest to compress is tried first by itself, which spares the whole the qualities that cannot do. A quality given by hand is used whatever comes of it; the script tells
what did.

What does this is `scripts/masters.py`, used by the devlog's `film/cut` and `film/shrink` too, so a film cut of recordings is encoded as they are.

- **10 bits:** the engine's pictures are dithered as they are rounded to 8 bits ([the frame](rendering.md#the-frame)), so what lies between two levels is in them, and the
  change of colour would round that off at 8. At 10 there is no way down, no second dither, and a sky is as smooth in a smaller file ([J175](kanban/03-done/rendering/p4-ft-j175-the-last-rounding-dithered.md)).
- **A quarter of the colour (4:2:0):** whole colour (4:4:4) was measured and not taken. At the same quality it adds 3 to 9% to a forest and to water, whose colour it mends by 2.7 dB at the most, and up to 11% to coloured letters and thin red lines, whose red is 8 to 18 dB nearer and which
  were still not to be told apart enlarged three times. Words are drawn at a finished film's full size besides.
- **A whole picture every half second:** a film is cut at any picture, and only what lies between a cut and the next whole picture is [compressed again](#cutting). One every two
  seconds takes a quarter less of a forest and a twentieth of water; every tenth of a second, near three times the forest.

### Cutting

Films are cut by `film/cut` in the devlog's repository. Where a scene shows a recording as it is, at the film's size and rate, its pictures are copied to the bit, from one whole picture to another,
and only the few at either end are drawn again. Recordings are made at 2560 x 1440, which a finished film of 3840 x 2160 enlarges, with its words and graphics drawn at the full size.

### In stretches

The sound is mixed first, in one run for the whole video that draws nothing. Then the pictures are made in stretches,
each by a run of its own, and each card takes the next as it finishes one, so a faster card does more and no picture
is shared between two. A stretch ends at a cut where there is one within half its length: the run that mixes the sound logs those the
camera makes.

Each is kept as the engine drew it, to the bit, compressed by the graphics card that drew it (HEVC without loss, in red, green and blue), and the video is made from them, with the sound: one compression, of perfect pictures.
At 2560 x 1440 and 60 pictures a second the copy takes 5.2 GB a minute of a forest, 5.9 of water and half a gigabyte of a room with fog, for as long as the recording is made. A try at one quality takes some 0.06 s a picture there, half to encode it and half to compare it.

They are kept in `<out>.parts` until the video is made, then removed. A video that was stopped, or failed, goes on with those it lacks
when the same command is given again, and with `--keep-lossless` they stay after it: the same command, at another `--quality` say, makes the video from them with nothing drawn. The folder is bound to the command and to the program's file, and another's are
refused rather than mixed in or thrown away; content that has changed is not noticed, so delete the folder then.

Each run goes from the world's start, undrawn until its lead, so a stretch far into a long video takes the time its simulation
does first. A run's frames are numbered by their time, so its samples are where they would have been. Measured on the ground
sample at 640 x 360, a picture on either side of a join and the same picture of a run in one piece differ by at most 2 levels of 255 at sixteen
samples and 4 at one. Smoke that lives longer than the lead is thinner after a join: give it a longer one.
The RTX 5070 Ti and the RTX 5060 Ti drew the same pictures to the byte; a card of another make rounds otherwise.

## What the engine does

`--record <from> <to>` records a stretch of the run (`App::Recorder`), with `--frame-step`, a picture's share of
a second, best given as a ratio (`1/60`): a decimal is out by a picture in some minutes.

- **`--record-pictures <file>`**: each picture whole and raw, one after another, 8 bits a channel, blue, green, red and one unused,
  rows from the top: 33 MB at 3840 x 2160. The file may be a pipe. One picture is written while the next is drawn, and the run waits for a reader further behind than that.
- **`--record-sound <file.wav>`**: the mix, 48 kHz stereo in 32-bit floats.

A recording is offscreen and unheard. It draws as every run with a fixed step does, whatever the player's
[display settings](app-shell.md#display-settings), but for the subtitles and captions, which are as the player has them;
`--run "setting ui.subtitles false"` leaves them out, and keeps that.

**Time.** The first picture is of the time `from`, and there is none of `to`. The run goes from its own start
always, since a world cannot be jumped into: until five seconds before `from` it draws nothing, which is quick, and
from there (`--record-lead`) it draws without writing, so that what builds up over frames has settled. The particles' births go on in their
order meanwhile. Times are counted in pictures and not summed, so neither the picture nor the sound drifts.

**Console lines.** A line given a time runs once the world is at the first picture's time that reaches it, and one given a frame at that frame,
counted in pictures from the run's start, whatever loads meanwhile. Either runs before any of that picture is drawn, so its work
is in the same picture, and as far along, with one sample or many, in the lead and after it, and the cut it makes is told of there.

**Whole pictures.** After each picture or sample the run asks whether it had all its view
wanted: a level of detail or a texture not in yet, or a view with no history, as after a cut. If not, the time stands and it
is drawn again, its history kept, until it has, or until nothing more is on its way. So no picture shows a thing
sharpening, and nothing is faded in for having come late. The log names each found wanting as it is kept, with what it lacked and how often it was
drawn again, and ends with how many there were in the lead and after it.

**No wait for the graphics card.** All of that the run knows as soon as it has asked for the frame, but for one thing: the finer parts of
meshes, which only the card finds missing. A recording's frames ask for those [ahead of the view](rendering.md#streaming-meshlets), so it is rare, and the next frame is
begun while the card draws the last. The run waits, and draws again for a part missing too, where much is asked for at once: in the lead, for the first sample of the
recording and the first after a cut, and for any drawn again. Of the others it learns two frames later, always before the picture they are in is
written. One that lacked a part then ends the run, which cannot go back ("found wanting late"), and the script makes that stretch again
with `--record-careful`, which waits for every sample and is slower. It says so, and at the end how many there were.

**The same again.** A program makes the same video twice, to the byte. From eight samples a picture, how often a frame was drawn again
does not show. Below that it does, as each drawing goes into the history the next is smoothed by, so a version of the engine that draws fewer
again makes a video that differs a little.

### Many drawn for each written

`--record-samples <n>` draws `n` frames for each picture, which is their mean: motion blurs as it does on film, edges are
smooth, and the grain of what is traced by few rays goes. Each is of a time of its own, spread evenly over the open part
of the shutter, which is half the picture's step from its start, or the share `--record-shutter` gives. The simulation, the sequences
and the films are shown at those times and otherwise do what they do. A shot is cut on
a picture's own time: a tick there draws nothing and comes before the samples. Where the camera is cut within them, by a shot whose length is
no whole number of pictures, the picture is of the view cut to alone.

- **The mean is of linear light, before the tonemap** (`FrameMean`), as light falls on film while a shutter is open:
  a lamp that streaks across the frame leaves its light along the streak, where a mean after the tonemap, which has already
  cut the lamp to white, would leave a grey smear. The lens and the bloom are in it, for each is of the moment. The exposure is the last sample's
  for all of them, as a camera has one for a picture, so one that moves on within the shutter weighs no sample more; the grade, the
  letterbox, a fade and the UI are laid over the mean once. It stays on the graphics card, in two images of 32-bit floats (253 MiB
  at 3840 x 2160), and only the picture written is read back.
- **From eight samples, no frame is smoothed by those before it,** but for glossy reflections. Temporal anti-aliasing and the history of soft shadows
  are for one frame a picture. In a mean they are softer than it and trail what moves. A glossy reflection is of one ray a pixel, so eight samples
  alone are eight rays where a frame in play has thirty-two frames' of them; its history finds for itself what has moved, and is kept. Measured on a truss turning
  once a second over a deck, 960 x 540, against 1,024 samples with no history at all, in 8-bit levels (the root of the mean square):

  | Samples | With the histories | Without |
  | --- | --- | --- |
  | 1 | 20.3 | |
  | 16 | 12.8 | 4.9 |

  A soft shadow keeps a blur of one pixel (`kMeanShadowBlur`), which takes out the grain that sixteen rays a pixel leave in a wide edge: its
  error there is 2.6 with it and 1.9 without, but as a softness and not as grain.
  Fewer samples than eight keep all three, as a preview should look like what is played.
- **[Motion blur](rendering-effects.md#motion-blur) is left out from two samples,** a shot's and the player's: the mean has the shutter's blur of itself, and the two would add. How long the
  shutter is open is then `--record-shutter`'s, not the shot's.

**Failure.** A closed pipe, a full disk or a run that something ends early ends the program in failure, saying which.
What was written until then may look whole and is not: the exit status says so, and the script goes by it.

## At its best

`--best` turns on, in any run, what is otherwise chosen for a frame rate: shadows, ambient occlusion and reflections by rays,
soft shadows, glossy reflections and a room's [bounced light](rendering.md#probes-follow) at `high`, [fine ambient occlusion](rendering-effects.md#two-levels-of-ambient-occlusion), cinematic hair, fine smoke, fine water, a level of detail's error held to a quarter of a pixel
(`kBestLodThreshold`), and 4 GiB for geometry and 6 GiB for textures. What a flag of its own says stands over it.

At 3840 x 2160 on a card of 16 GB the test content's station kit, its polished interior and the ground sample each draw so, at 2.4 GiB with sixteen
samples a picture (2026-12-27): the budgets are limits, taken only as content needs them.

## Source

`source/engine/app/src/Recorder.h` and `.cpp`; `source/engine/render/src/vulkan/RendererRecording.cpp`;
`scripts/record-video.py` and `scripts/masters.py`. Tests: `RecorderTests.cpp`, `RecordingTests.cpp`, `scripts/test_record_video.py`.
