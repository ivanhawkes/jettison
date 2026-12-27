# Recording a run as video

A run written out as it is drawn, at any size and of any length, its picture and its sound in step: a trailer, a
developer's video, a bug report. It is not made in real time: it may be slow, and is never wrong.

## Making a video

```bash
scripts/record-video.py moves.mp4 --to 10 -- \
    build/clang-debug/source/samples/ground/ground --run "sequence moves"
```

This is ten seconds of the ground sample at 3840 x 2160 and 60 pictures a second. What follows `--` is the program and
its own arguments ([the command line](app-shell.md#the-command-line)): its content, console lines at their times, its
settings.

| Option | Meaning, and the default |
| --- | --- |
| `--from`, `--to` | The run's times it begins and ends at, in seconds: 0, and the end is asked for |
| `--size` | 3840x2160, whatever the monitor |
| `--rate` | 60 pictures a second; a ratio too, as 60000/1001 |
| `--quality`, `--preset` | x264's `-crf`, 16, and its preset, `medium` |

The encoder is `ffmpeg`, a program of its own: the engine neither holds nor links one. The settings are those YouTube
recommends for an upload ([its help](https://support.google.com/youtube/answer/1722171), read 2026-12-27): H.264 High
with two B-frames in closed groups of half a second, 4:2:0 in BT.709, AAC-LC at 48 kHz and 384 kbit/s, in an MP4 with
its index first and no edit list. It sets no limit on the bit rate, so the quality is held and the rate follows. With no edit list
to say that AAC's first 1,024 samples are the encoder's own, as many are taken from the sound's start, and what follows is in
step.

The video is written under another name and takes its own once it is whole: the engine and the encoder ended well, and it
has every picture asked for. A run that failed leaves none.

## What the engine does

`--record <from> <to>` records a stretch of the run (`App::Recorder`), with `--frame-step`, a picture's share of
a second, best given as a ratio (`1/60`): a decimal is out by a picture in some minutes.

- **`--record-pictures <file>`**: each picture whole and raw, one after another, 8 bits a channel, blue, green, red and one unused,
  rows from the top: 33 MB at 3840 x 2160. The file may be a pipe, and the run waits for its reader.
- **`--record-sound <file.wav>`**: the mix, 48 kHz stereo in 32-bit floats.

A recording is offscreen and unheard. It draws as every run with a fixed step does, whatever the player's
[display settings](app-shell.md#display-settings), but for the subtitles and captions, which are as the player has them;
`--run "setting ui.subtitles false"` leaves them out, and keeps that.

**Time.** The first picture is of the time `from`, and there is none of `to`. The run goes from its own start
always, since a world cannot be jumped into: until five seconds before `from` it draws nothing, which is quick, and
from there it draws without writing, so that what builds up over frames has settled. The particles' births go on in their
order meanwhile. Times are counted in pictures and not summed, so neither the picture nor the sound drifts.

**Whole pictures.** After each picture the run waits for the graphics card and asks whether it had all its view
wanted: a level of detail or a texture not in yet, or a view with no history, as after a cut. If not, the time stands and it
is drawn again, its history kept, until it has, or until nothing more is on its way. So no picture shows a thing
sharpening, and nothing is faded in for having come late.

**Failure.** A closed pipe, a full disk or a run that something ends early ends the program in failure, saying which.
What was written until then may look whole and is not: the exit status says so, and the script goes by it.

## Source

`source/engine/app/src/Recorder.h` and `.cpp`; `source/engine/render/src/vulkan/RendererRecording.cpp`;
`scripts/record-video.py`. Tests: `RecorderTests.cpp`, `RecordingTests.cpp`, `scripts/test_record_video.py`.
