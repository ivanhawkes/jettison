"""A film kept as a master (docs/recording.md): 10-bit HEVC by the graphics card, at the smallest size that stays over a
floor of likeness to what it was made from. For scripts/record-video.py, and for film/cut and film/shrink in the devlog's
repository, which find this file in ~/projects/jettison/scripts.
"""

import collections
import os
import re
import subprocess
import tempfile

# The likeness is XPSNR of the brightness, in dB: over the whole film, and in its worst picture.
Likeness = collections.namedtuple("Likeness", "overall worst")

# What a new recording is held to, chosen over 42 and 48 by what is left after YouTube's own compression (J234).
FLOOR = Likeness(45.0, 43.0)

# NVENC's -cq, tried in this order until one is over the floor. Lower is better and larger.
QUALITIES = range(28, 0, -3)

# The engine's pictures, or any in RGB, to what the card encodes: 4:2:0 of 10 bits in BT.709.
CHANGE_COLOUR = ("scale=threads=8:in_range=full:out_range=limited:out_color_matrix=bt709:"
                 "flags=accurate_rnd+full_chroma_int,format=p010le,"
                 "setparams=range=limited:color_primaries=bt709:color_trc=bt709:colorspace=bt709")

# A picture's pixels of red, green and blue as they are, to the bit.
LOSSLESS = ["-pix_fmt", "gbrp", "-c:v", "hevc_nvenc", "-preset", "p2", "-tune", "lossless", "-bf", "0"]


class Failed(Exception):
    """Why there is no film."""


def encoding(quality, group):
    """The card's settings, with a whole picture every group of them. The ceiling matters: with none given NVENC holds 1440p
    to some 20 Mbit/s whatever the quality asked for."""
    return ["-c:v", "hevc_nvenc", "-profile:v", "main10", "-preset", "p7", "-tune", "hq", "-rc", "vbr", "-cq", str(quality),
            "-b:v", "0", "-maxrate", "400M", "-bufsize", "800M", "-multipass", "fullres", "-spatial-aq", "1",
            "-temporal-aq", "1", "-rc-lookahead", "32", "-bf", "4", "-b_ref_mode", "middle", "-split_encode_mode", "disabled",
            "-g", str(group), "-tag:v", "hvc1"]


def group_of(rate):
    """Half a second: little is drawn again at a cut, and it costs a few hundredths more than two seconds, or a third."""
    return max(1, round(rate / 2))


def card_environment(name=""):
    """For ffmpeg to use the card of this name, or part of it. CUDA takes the fastest where none is named, or none has it."""
    if name:
        try:
            told = subprocess.run(["nvidia-smi", "--query-gpu=uuid,name", "--format=csv,noheader"],
                                  capture_output=True, text=True, check=False).stdout
        except OSError:
            told = ""
        for line in told.splitlines():
            card, _, called = line.partition(", ")
            if name.lower() in called.lower():
                return dict(os.environ, CUDA_VISIBLE_DEVICES=card)
    return dict(os.environ)


def ffmpeg(*words, environment=None):
    done = subprocess.run(["ffmpeg", "-hide_banner", "-y", *words], stdin=subprocess.DEVNULL, capture_output=True, text=True,
                          env=environment, check=False)
    if done.returncode != 0:
        raise Failed(f"ffmpeg failed, exit {done.returncode}: {done.stderr.strip()[-500:]}")
    return done.stderr


def likeness(film, original, change="null"):
    """How like the original a film is. The original is ffmpeg's words for its input, and the change is what was done to its
    pictures before they were encoded. Both are decoded whole, so a film that is broken fails here."""
    with tempfile.NamedTemporaryFile(suffix=".log") as told:
        # Each picture with the one of its number, whatever their times were rounded to.
        said = ffmpeg(
            "-xerror", "-i", film, *original, "-lavfi",
            "[0:v]settb=1/1000,setpts=N,format=yuv420p10le[a];"
            f"[1:v]{change},settb=1/1000,setpts=N,format=yuv420p10le[b];[a][b]xpsnr=stats_file={told.name}",
            "-f", "null", "-")
        with open(told.name, encoding="utf-8") as file:
            each = [float(value) for value in re.findall(r"XPSNR y:\s*([0-9.]+|inf)", file.read())]
    overall = re.search(r"XPSNR\s+y:\s*([0-9.]+|inf)", said)
    if overall is None or not each:
        raise Failed(f"{film} could not be compared")
    return Likeness(float(overall[1]), min(each))


def over(like, floor):
    return like.overall >= floor.overall and like.worst >= floor.worst


def smallest(make, compare, floor=FLOOR, qualities=QUALITIES):
    """Makes a film at one quality after another, until its likeness is over the floor: the quality, and that likeness."""
    for quality in qualities:
        make(quality)
        like = compare()
        if over(like, floor):
            return quality, like
        print(f"under the floor at quality {quality}: {like.overall:.1f} dB, its worst picture {like.worst:.1f}", flush=True)
    raise Failed(f"no quality down to {qualities[-1]} is over {floor.overall:.0f} dB, and {floor.worst:.0f} in every picture")
