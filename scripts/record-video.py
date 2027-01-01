#!/usr/bin/env python3
"""Records a run of an engine program as a video file, picture and sound in step (docs/recording.md).

    scripts/record-video.py out.mp4 --to 10 -- build/clang-debug/source/samples/ground/ground --run "sequence moves"

What follows -- is the program and its own arguments: its content, its console lines, its settings. The
engine draws offscreen, each picture a fixed step of time, and gives them raw down a pipe to ffmpeg, which it
waits for. They are first kept as they are, to the bit, in stretches, each by an engine of its own on whichever graphics
card is free, beside the video (<out>.parts): a run that was stopped goes on with those it lacks. From them the video is
made once, by the smallest size that stays like them (masters.py), with the sound, which is mixed once for all of
it. It takes its name only once it is read back and compared, and the stretches go.
"""

import argparse
import fractions
import json
import os
import queue
import re
import shlex
import shutil
import signal
import subprocess
import sys
import threading
import time

import masters
from masters import Failed

# AAC-LC at 48 kHz in stereo, in an MP4 with its index first and no edit list, as YouTube recommends for an upload
# (support.google.com/youtube/answer/1722171, read 2026-12-27).
SOUND_BIT_RATE = "384k"

# What AAC's encoder puts before the sound, which a player drops by the edit list there is none of: as much is
# taken from the sound's start in its place, so that what follows is in step.
AAC_PRIMING_FRAMES = 1024

# What the disk needs is reckoned by: the stretches took 0.45 at the most, of water, 0.40 of a forest and 0.04 of a room with fog.
BYTES_A_PIXEL = 0.7

# Near what a frame takes at 3840 x 2160 with every costly setting on: what the cost said first is reckoned by.
FRAME_SECONDS = 0.03

# How the engine's log tells of a cut, and of a run ended by a sample that lacked something (App::Recorder).
CUT = re.compile(r"Cut at ([0-9.]+) s")
LATE = re.compile(r"found wanting late: (sample \d+ of picture \d+)")


class FoundLate(Failed):
    """A stretch to be made again with every sample waited for."""


def pictures_command(size, rate, out):
    return ["ffmpeg", "-hide_banner", "-loglevel", "error", "-y",
            "-f", "rawvideo", "-pixel_format", "bgr0", "-video_size", size, "-framerate", str(rate), "-i", "pipe:0",
            *masters.LOSSLESS, "-f", "mp4", out]


class Making:
    """The programs running, so that all of them stop with the script."""

    def __init__(self):
        self.lock = threading.Lock()
        self.running = set()
        self.stopped = False

    def start(self, command, **how):
        with self.lock:
            if self.stopped:
                raise Failed("stopped")
            try:
                program = subprocess.Popen(command, **how)
            except OSError as error:
                raise Failed(f"{command[0]} did not start: {error}") from error
            self.running.add(program)
            return program

    def wait(self, program):
        code = program.wait()
        with self.lock:
            self.running.discard(program)
        return code

    def stop(self):
        with self.lock:
            self.stopped = True
            for program in self.running:
                program.terminate()


def said_last(log):
    with open(log, encoding="utf-8", errors="replace") as said:
        return "".join(said.readlines()[-5:])


def record_pictures(making, engine, encoder, log, environment, card):
    """The engine's pictures through the encoder. Both have to end well: the pictures of a run that failed make a
    video that looks whole."""
    read_end, write_end = os.pipe()
    with open(log, "wb") as said:
        try:
            encoding = making.start(encoder, stdin=read_end, env=masters.card_environment(card))
        except Failed:
            os.close(write_end)
            raise
        finally:
            os.close(read_end)
        try:
            drawing = making.start(
                engine + ["--record-pictures", f"/dev/fd/{write_end}"], pass_fds=[write_end],
                stdin=subprocess.DEVNULL, stdout=said, stderr=subprocess.STDOUT, env=environment)
        except Failed:
            encoding.kill()
            making.wait(encoding)
            raise
        finally:
            os.close(write_end)
        drawn = making.wait(drawing)
        encoded = making.wait(encoding)
    if encoded != 0:
        raise Failed(f"ffmpeg failed, exit {encoded}")
    if drawn != 0:
        with open(log, encoding="utf-8", errors="replace") as said:
            late = LATE.search(said.read())
        if late:
            raise FoundLate(late[1])
        raise Failed(f"the engine failed, exit {drawn}:\n{said_last(log)}")


def record_sound(making, engine, out, log):
    unfinished = out + ".part"
    with open(log, "wb") as said:
        mixing = making.start(
            engine + ["--record-sound", unfinished], stdin=subprocess.DEVNULL, stdout=said, stderr=subprocess.STDOUT)
        code = making.wait(mixing)
    if code != 0:
        raise Failed(f"the engine failed as it mixed the sound, exit {code}:\n{said_last(log)}")
    os.replace(unfinished, out)


def pictures_in(video):
    counted = subprocess.run(
        ["ffprobe", "-v", "error", "-select_streams", "v:0", "-count_packets", "-show_entries",
         "stream=nb_read_packets", "-of", "csv=p=0", video], capture_output=True, text=True, check=False)
    text = counted.stdout.strip().rstrip(",")
    if counted.returncode != 0 or not text.isdigit():
        raise Failed(f"{video} cannot be read back: {counted.stderr.strip()}")
    return int(text)


def check_pictures(video, expected):
    written = pictures_in(video)
    if written != expected:
        raise Failed(f"{written} pictures were written of {expected}")


def stretches_of(first, last, length, cuts):
    """The pictures first to last in stretches near the length, each ending at a cut where there is one within a half
    of the length either way: what differs across a join, if anything does, is then not seen."""
    stretches = []
    while last - first > length * 3 // 2:
        want = first + length
        near = [cut for cut in cuts if abs(cut - want) <= length // 2 and first < cut < last]
        end = min(near, key=lambda cut: abs(cut - want), default=want)
        stretches.append((first, end))
        first = end
    stretches.append((first, last))
    return stretches


def plan_of(arguments):
    """What the stretches are made of: any other, and they are another video's."""
    program = shutil.which(arguments.program[0])
    if program is None:
        raise Failed(f"there is no program {arguments.program[0]}")
    built = os.stat(program)
    return {
        "program": arguments.program, "built": [built.st_size, built.st_mtime_ns],
        "from": str(arguments.start), "to": str(arguments.end), "size": arguments.size, "rate": str(arguments.rate),
        "samples": arguments.samples, "shutter": arguments.shutter, "lead": arguments.lead, "best": arguments.best,
        "stretch": arguments.stretch}


def commit_of(folder):
    told = subprocess.run(["git", "-C", folder, "describe", "--always", "--dirty", "--abbrev=40", "--exclude=*"],
                          capture_output=True, text=True, check=False)
    return told.stdout.strip() if told.returncode == 0 else "no commit"


def commits_of(program):
    """What was checked out when the first stretch was begun: this script's repository, and the program's."""
    places = [os.path.dirname(os.path.abspath(path)) for path in (__file__, shutil.which(program))]
    return ", ".join(dict.fromkeys(commit_of(place) for place in places))


def open_parts(parts, plan):
    """The folder of this video's stretches, and the commits they are made at."""
    os.makedirs(parts, exist_ok=True)
    path = os.path.join(parts, "plan.json")
    if os.path.exists(path):
        with open(path, encoding="utf-8") as file:
            kept = json.load(file)
        commits = kept.pop("commits")
        if kept != plan:
            other = ", ".join(key for key in plan if kept.get(key) != plan[key])
            raise Failed(f"{parts} holds stretches of another video, by its {other}: delete it, or make that one")
        return commits
    if os.listdir(parts):
        raise Failed(f"{parts} is not one of this script's")
    commits = commits_of(plan["program"][0])
    with open(path + ".part", "w", encoding="utf-8") as file:
        json.dump({**plan, "commits": commits}, file, indent=1)
    os.replace(path + ".part", path)
    return commits


def check_disk(arguments, parts, pictures):
    """Before anything is drawn: whether there is room for the stretches that are not there yet."""
    width, height = map(int, arguments.size.split("x"))
    there = sum(entry.stat().st_size for entry in os.scandir(parts) if entry.name.endswith(".mp4"))
    need = max(0, pictures * width * height * BYTES_A_PIXEL - there)
    free = shutil.disk_usage(parts).free
    told = f"{need / 1e9:.1f} GB at the most for the lossless copy, of {free / 1e9:.1f} GB free"
    if need > free:
        raise Failed(f"the disk is too full: {told}")
    print(told, flush=True)


def hours(seconds):
    return f"{seconds / 3600:.1f} h" if seconds >= 3600 else f"{seconds / 60:.0f} min"


def draw(arguments, parts, stretches, making):
    """Every stretch that is not there yet, each by the next card that is free."""
    rate = arguments.rate
    left = queue.SimpleQueue()
    names = [os.path.join(parts, f"{first:08d}-{last:08d}.mp4") for first, last in stretches]
    lacking = [index for index, name in enumerate(names) if not os.path.exists(name)]
    for index in lacking:
        left.put(index)
    if len(lacking) < len(stretches):
        print(f"{len(stretches) - len(lacking)} of {len(stretches)} stretches are there already", flush=True)
    failures = []
    drawn = [0]
    again = []
    began = time.monotonic()
    pictures = sum(stretches[index][1] - stretches[index][0] for index in lacking)

    def work(card, number):
        # The log is one file of the user's own, which two engines would write over each other.
        environment = dict(os.environ, XDG_STATE_HOME=os.path.join(parts, f"state-{number}"))
        while not failures:
            try:
                index = left.get_nowait()
            except queue.Empty:
                return
            first, last = stretches[index]
            unfinished = names[index] + ".part"
            engine = [*arguments.program, *engine_flags(arguments, first / rate, last / rate, card),
                      "--record-samples", str(arguments.samples), "--record-shutter", str(arguments.shutter),
                      "--record-lead", str(arguments.lead)]
            encoder = pictures_command(arguments.size, rate, unfinished)
            log = os.path.join(parts, f"engine-{number}.log")
            try:
                try:
                    record_pictures(making, engine, encoder, log, environment, card)
                except FoundLate as late:
                    again.append(index)
                    print(f"pictures {first} to {last} are made again, slower: {late} lacked part of a mesh", flush=True)
                    record_pictures(making, engine + ["--record-careful"], encoder, log, environment, card)
                check_pictures(unfinished, last - first)
                os.replace(unfinished, names[index])
            except (Failed, OSError) as failure:
                failures.append(Failed(f"{card or 'the card'}, pictures {first} to {last}: {failure}"))
                return
            with making.lock:
                drawn[0] += last - first
                spent = time.monotonic() - began
                print(f"{drawn[0]} of {pictures} pictures in {hours(spent)}, "
                      f"{hours(spent * (pictures - drawn[0]) / drawn[0])} to go"
                      f"{' (' + card + ')' if card else ''}", flush=True)

    workers = [threading.Thread(target=work, args=(card, number), daemon=True)
               for number, card in enumerate(arguments.gpu or [""])]
    for worker in workers:
        worker.start()
    for worker in workers:
        worker.join()
    if again:
        print(f"{len(again)} of {len(lacking)} stretches were made again", flush=True)
    if failures:
        raise failures[0]
    return names


def engine_flags(arguments, start, end, card):
    rate = arguments.rate
    return ["--window", arguments.size, "--frame-step", f"{rate.denominator}/{rate.numerator}",
            "--record", repr(float(start)), repr(float(end)), *(["--best"] if arguments.best else []),
            *(["--gpu", card] if card else [])]


def compress(arguments, names, sound, comment, out):
    """The video out of its stretches, compressed once, and how like them it is. Told is at which quality."""
    rate = arguments.rate
    environment = masters.card_environment(arguments.gpu[0] if arguments.gpu else "")
    listed = os.path.join(os.path.dirname(names[0]), "stretches.txt")
    with open(listed, "w", encoding="utf-8") as file:
        file.writelines(f"file '{os.path.basename(name)}'\n" for name in names)

    def trying(original, *more):
        def encode(quality):
            masters.ffmpeg(*original, *more, "-vf", f"{masters.CHANGE_COLOUR},settb=1/({rate}),setpts=N",
                           "-fps_mode", "passthrough", *masters.encoding(quality, masters.group_of(rate)),
                           "-movflags", "+faststart+negative_cts_offsets", "-use_editlist", "0", "-f", "mp4", out,
                           environment=environment)
        return encode, lambda: masters.likeness(out, original, masters.CHANGE_COLOUR)

    encode, compare = trying(
        ["-f", "concat", "-safe", "0", "-i", listed], "-i", sound, "-map", "0:v", "-map", "1:a",
        "-af", f"atrim=start_sample={AAC_PRIMING_FRAMES},asetpts=N/SR/TB", "-c:a", "aac", "-b:a", SOUND_BIT_RATE,
        "-metadata", f"comment={comment}")
    if arguments.quality is not None:
        encode(arguments.quality)
        return arguments.quality, compare()
    qualities = masters.QUALITIES
    if len(names) > 1:
        # A quality at which the stretch that is hardest to compress has a picture under the floor is not for the whole.
        hardest = max(names, key=lambda name: os.path.getsize(name) / pictures_in(name))
        first, _ = masters.smallest(*trying(["-i", hardest]), masters.Likeness(0, masters.FLOOR.worst))
        qualities = qualities[qualities.index(first):]
    return masters.smallest(encode, compare, qualities=qualities)


def make(arguments, making):
    rate = arguments.rate
    parts = arguments.out + ".parts"
    first, last = round(arguments.start * rate), round(arguments.end * rate)
    frames = (last - first) * arguments.samples
    print(f"{last - first} pictures of {arguments.size}, {frames} frames to draw: near "
          f"{hours(frames * FRAME_SECONDS)} on one card at {FRAME_SECONDS * 1000:.0f} ms each", flush=True)
    commits = open_parts(parts, plan_of(arguments))
    check_disk(arguments, parts, last - first)
    sound = os.path.join(parts, "sound.wav")
    log = os.path.join(parts, "sound.log")
    if not os.path.exists(sound):
        card = arguments.gpu[0] if arguments.gpu else ""
        record_sound(making, arguments.program + engine_flags(arguments, first / rate, last / rate, card), sound, log)
    with open(log, encoding="utf-8", errors="replace") as said:
        cuts = [round(float(at) * float(rate)) for at in CUT.findall(said.read())]
    names = draw(
        arguments, parts, stretches_of(first, last, max(1, round(arguments.stretch * rate)), cuts), making)
    unfinished = arguments.out + ".part"
    try:
        quality, like = compress(
            arguments, names, sound, f"{shlex.join(['scripts/record-video.py', *arguments.words])}\nCommit: {commits}",
            unfinished)
        check_pictures(unfinished, last - first)
        os.replace(unfinished, arguments.out)
    finally:
        if os.path.exists(unfinished):
            os.remove(unfinished)
    if not arguments.keep_lossless:
        shutil.rmtree(parts)
    print(f"{arguments.out}: {last - first} pictures of {arguments.size}, {rate} a second, "
          f"{os.path.getsize(arguments.out) / 1e6:.1f} MB at quality {quality}: {like.overall:.1f} dB, "
          f"its worst picture {like.worst:.1f}")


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
    parser.add_argument("--size", type=size_of, default="2560x1440", help="its size in pixels")
    parser.add_argument("--rate", type=rate_of, default="60", help="its pictures a second, or a ratio: 60000/1001")
    parser.add_argument("--samples", type=int, default=1, help="frames drawn for each picture, their mean: 16, say")
    parser.add_argument("--shutter", type=float, default=0.5, help="the share of a picture's time they are spread over")
    parser.add_argument("--best", action="store_true", help="every costly setting at its best")
    parser.add_argument("--gpu", action="append", help="part of a graphics card's name; again for each to use")
    parser.add_argument("--stretch", type=float, default=30, help="the seconds each engine makes at a time, or near")
    parser.add_argument("--lead", type=float, default=5, help="the seconds each draws, unwritten, before them")
    parser.add_argument("--quality", type=int, choices=range(1, 52), metavar="1..51",
                        help="NVENC's -cq, lower is better and larger, in place of the first that is over the floor")
    parser.add_argument("--keep-lossless", action="store_true",
                        help="leave the lossless stretches, in <out>.parts: the same command makes the video of them again")
    parser.add_argument("program", nargs="+", help="after --, the engine program and its arguments")
    arguments = parser.parse_args(argv)
    arguments.words = argv
    if arguments.end <= arguments.start:
        parser.error("--to is after --from")
    if arguments.samples < 1 or arguments.stretch <= 0 or not 0 < arguments.shutter <= 1 or arguments.lead < 0:
        parser.error("a picture has a sample or more, a shutter up to 1, and a stretch some time")
    return arguments


def main(argv):
    arguments = parse(argv)
    for tool in ("ffmpeg", "ffprobe"):
        if shutil.which(tool) is None:
            print(f"{tool} is not on the path: the package is ffmpeg-headless", file=sys.stderr)
            return 1
    making = Making()

    def stop(_signal, _frame):
        raise KeyboardInterrupt

    signal.signal(signal.SIGTERM, stop)
    try:
        make(arguments, making)
    except KeyboardInterrupt:
        making.stop()
        print(f"record-video: stopped; the same command goes on from {arguments.out}.parts", file=sys.stderr)
        return 130
    except (Failed, OSError) as failure:
        making.stop()
        print(f"record-video: {failure}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
