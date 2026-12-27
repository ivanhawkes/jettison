#!/usr/bin/env python3
"""Records a run of an engine program as a video file, picture and sound in step (docs/recording.md).

    scripts/record-video.py out.mp4 --to 10 -- build/clang-debug/source/samples/ground/ground --run "sequence moves"

What follows -- is the program and its own arguments: its content, its console lines, its settings. The
engine draws offscreen, each picture a fixed step of time, and gives them raw down a pipe to ffmpeg, which it
waits for; then its sound joins them. The video is written under another name and takes its own only once it is
whole.
"""

import argparse
import fractions
import os
import shutil
import subprocess
import sys
import tempfile

# YouTube's recommended upload settings (support.google.com/youtube/answer/1722171, read 2026-12-27): H.264
# High, two B-frames, a closed group of pictures of half a second, 4:2:0, BT.709; AAC-LC at 48 kHz and 384 kbit/s in
# stereo; in an MP4 with its index first and no edit list. It asks for no limit on the bit rate, so the
# quality is held and the rate follows.
B_FRAMES = 2
SOUND_BIT_RATE = "384k"

# What AAC's encoder puts before the sound, which a player drops by the edit list there is none of: as much is
# taken from the sound's start in its place, so that what follows is in step.
AAC_PRIMING_FRAMES = 1024

# Of x264's scale: nothing to be seen lost, before YouTube encodes it again.
QUALITY = 16


class Failed(Exception):
    """Why there is no video."""


def pictures_command(size, rate, quality, preset, out):
    group = max(1, round(rate / 2))
    return ["ffmpeg", "-hide_banner", "-loglevel", "error", "-y",
            "-f", "rawvideo", "-pixel_format", "bgr0", "-video_size", size, "-framerate", str(rate), "-i", "pipe:0",
            "-vf", "scale=in_range=full:out_range=limited:out_color_matrix=bt709:"
                   "flags=accurate_rnd+full_chroma_int,format=yuv420p,"
                   "setparams=range=limited:color_primaries=bt709:color_trc=bt709:colorspace=bt709",
            "-c:v", "libx264", "-profile:v", "high", "-preset", preset, "-crf", str(quality), "-bf", str(B_FRAMES),
            "-g", str(group), "-flags", "+cgop", "-f", "mp4", out]


def join_command(pictures, sound, out):
    return ["ffmpeg", "-hide_banner", "-loglevel", "error", "-y", "-i", pictures, "-i", sound,
            "-map", "0:v", "-map", "1:a", "-c:v", "copy",
            "-af", f"atrim=start_sample={AAC_PRIMING_FRAMES},asetpts=N/SR/TB",
            "-c:a", "aac", "-b:a", SOUND_BIT_RATE,
            "-movflags", "+faststart+negative_cts_offsets", "-use_editlist", "0", "-f", "mp4", out]


def run(command, what):
    result = subprocess.run(command, stdin=subprocess.DEVNULL)
    if result.returncode != 0:
        raise Failed(f"{what} failed, exit {result.returncode}")


def record(engine, encoder, log):
    """The engine's pictures through the encoder. Both have to end well: the pictures of a run that failed make a
    video that looks whole."""
    read_end, write_end = os.pipe()
    with open(log, "wb") as said:
        encoding = subprocess.Popen(encoder, stdin=read_end)
        os.close(read_end)
        try:
            drawing = subprocess.Popen(
                engine + ["--record-pictures", f"/dev/fd/{write_end}"], pass_fds=[write_end],
                stdin=subprocess.DEVNULL, stdout=said, stderr=subprocess.STDOUT)
        except OSError as error:
            encoding.kill()
            encoding.wait()
            raise Failed(f"{engine[0]} did not start: {error}") from error
        finally:
            os.close(write_end)
        drawn = drawing.wait()
        encoded = encoding.wait()
    if encoded != 0:
        raise Failed(f"ffmpeg failed, exit {encoded}")
    if drawn != 0:
        with open(log, encoding="utf-8", errors="replace") as said:
            last = "".join(said.readlines()[-5:])
        raise Failed(f"the engine failed, exit {drawn}:\n{last}")


def pictures_in(video):
    counted = subprocess.run(
        ["ffprobe", "-v", "error", "-select_streams", "v:0", "-count_packets", "-show_entries",
         "stream=nb_read_packets", "-of", "csv=p=0", video], capture_output=True, text=True)
    text = counted.stdout.strip().rstrip(",")
    if counted.returncode != 0 or not text.isdigit():
        raise Failed(f"{video} cannot be read back: {counted.stderr.strip()}")
    return int(text)


def make(arguments, work):
    rate = arguments.rate
    engine = arguments.program + [
        "--window", arguments.size, "--frame-step", f"{rate.denominator}/{rate.numerator}",
        "--record", repr(float(arguments.start)), repr(float(arguments.end))]
    pictures = os.path.join(work, "pictures.mp4")
    sound = os.path.join(work, "sound.wav")
    record(engine + ["--record-sound", sound],
           pictures_command(arguments.size, rate, arguments.quality, arguments.preset, pictures),
           os.path.join(work, "engine.log"))
    expected = round(arguments.end * rate) - round(arguments.start * rate)
    unfinished = arguments.out + ".part"
    try:
        run(join_command(pictures, sound, unfinished), "joining the pictures and the sound")
        written = pictures_in(unfinished)
        if written != expected:
            raise Failed(f"{written} pictures were written of {expected}")
        os.replace(unfinished, arguments.out)
    finally:
        if os.path.exists(unfinished):
            os.remove(unfinished)
    print(f"{arguments.out}: {expected} pictures of {arguments.size}, {rate} a second")


def rate_of(text):
    try:
        rate = fractions.Fraction(text)
    except (ValueError, ZeroDivisionError) as error:
        raise argparse.ArgumentTypeError(f"'{text}' is no number or ratio") from error
    if rate <= 0:
        raise argparse.ArgumentTypeError("a rate is above zero")
    return rate


def seconds(text):
    # Exact, so that a time of 0.1 s is the picture it says at any rate.
    try:
        value = fractions.Fraction(text)
    except (ValueError, ZeroDivisionError) as error:
        raise argparse.ArgumentTypeError(f"'{text}' is no time in seconds") from error
    if value < 0:
        raise argparse.ArgumentTypeError("a time is not below zero")
    return value


def size_of(text):
    width, cross, height = text.partition("x")
    if not cross or not width.isdigit() or not height.isdigit():
        raise argparse.ArgumentTypeError(f"'{text}' is no size, as 3840x2160")
    if int(width) % 2 or int(height) % 2:
        raise argparse.ArgumentTypeError("a video's sides are even")
    return text


def parse(argv):
    parser = argparse.ArgumentParser(
        description=__doc__.split("\n", maxsplit=1)[0], formatter_class=argparse.ArgumentDefaultsHelpFormatter)
    parser.add_argument("out", help="the video, an .mp4")
    parser.add_argument("--from", dest="start", type=seconds, default="0", help="the run's time it begins at")
    parser.add_argument("--to", dest="end", type=seconds, required=True, help="the run's time it ends at")
    parser.add_argument("--size", type=size_of, default="3840x2160", help="its size in pixels")
    parser.add_argument("--rate", type=rate_of, default="60", help="its pictures a second, or a ratio: 60000/1001")
    parser.add_argument("--quality", type=int, default=QUALITY, help="x264's -crf: lower is better and larger")
    parser.add_argument("--preset", default="medium", help="x264's preset: how long it takes over the size")
    parser.add_argument("program", nargs="+", help="after --, the engine program and its arguments")
    arguments = parser.parse_args(argv)
    if arguments.end <= arguments.start:
        parser.error("--to is after --from")
    return arguments


def main(argv):
    arguments = parse(argv)
    for tool in ("ffmpeg", "ffprobe"):
        if shutil.which(tool) is None:
            print(f"{tool} is not on the path: the package is ffmpeg-headless", file=sys.stderr)
            return 1
    try:
        with tempfile.TemporaryDirectory(prefix="record-", dir=os.path.dirname(os.path.abspath(arguments.out))) as work:
            make(arguments, work)
    except (Failed, OSError) as failure:
        print(f"record-video: {failure}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
