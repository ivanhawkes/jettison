"""scripts/record-video.py against an engine that is not one: a program that takes its flags and writes pictures
and sound as it would, a white picture and a burst of sound together."""

import array
import importlib.util
import itertools
import os
import re
import shutil
import subprocess
import sys

import masters
import pytest

HERE = os.path.dirname(os.path.abspath(__file__))
SPEC = importlib.util.spec_from_file_location("record_video", os.path.join(HERE, "record-video.py"))
record_video = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(record_video)

RATE = 48000

# The least that NVENC takes is 129 pixels wide.
WIDTH, HEIGHT = 192, 128


def no_encoder():
    if shutil.which("ffmpeg") is None:
        return "no ffmpeg"
    try:
        masters.ffmpeg("-f", "lavfi", "-i", f"color=s={WIDTH}x{HEIGHT}:r=1:d=1", *masters.LOSSLESS, "-f", "null", "-")
    except masters.Failed:
        return "no graphics card that encodes HEVC"
    return ""


NO_ENCODER = no_encoder()
pytestmark = pytest.mark.skipif(bool(NO_ENCODER), reason=NO_ENCODER)

# The flash and the burst are of the run's time 2 s; FAIL is a picture it stops at, its exit a failure. GRAIN is the
# levels a picture's noise is of, a new one for each.
ENGINE = f'''
import array, fractions, os, random, sys, wave
words = sys.argv[1:]
def given(flag, count=1):
    at = words.index(flag) + 1
    return words[at] if count == 1 else words[at:at + count]
width, height = map(int, given("--window").split("x"))
step = float(fractions.Fraction(given("--frame-step")))
start, end = map(float, given("--record", 2))
first, last = round(start / step), round(end / step)
fail = int(os.environ.get("FAIL", -1))
late = int(os.environ.get("LATE", -1)) if "--record-careful" not in words else -1
with open(os.environ["RUNS"], "a") as runs:
    print(first, last, given("--gpu") if "--gpu" in words else "", "sound" if "--record-sound" in words else "", file=runs)
print("[info] [recording] Cut at 5.500000 s")
if "--record-sound" in words:
    with wave.open(given("--record-sound"), "wb") as sound:
        sound.setnchannels(2); sound.setsampwidth(2); sound.setframerate({RATE})
        frames = array.array("h")
        for frame in range(round(first * step * {RATE}), round(last * step * {RATE})):
            frames.extend([20000 if 0 <= frame - 2 * {RATE} < 2400 and frame // 24 % 2 else 0] * 2)
        sound.writeframes(frames.tobytes())
if "--record-pictures" in words:
    with open(given("--record-pictures"), "wb") as pictures:
        for frame in range(first, last):
            if frame == fail:
                sys.exit("the disk is full")
            if frame == late:
                sys.exit("found wanting late: sample 3 of picture 7, a mesh's page")
            if "GRAIN" in os.environ:
                levels = bytes((100 + at % int(os.environ["GRAIN"])) % 256 for at in range(256))
                pictures.write(random.Random(frame).randbytes(width * height * 4).translate(levels))
                continue
            pictures.write(bytes([255 if frame == round(2 / step) else 0]) * (width * height * 4))
'''


@pytest.fixture
def engine(tmp_path, monkeypatch):
    monkeypatch.setenv("RUNS", str(tmp_path / "runs"))
    path = tmp_path / "engine.py"
    path.write_text(ENGINE, encoding="utf-8")
    return [sys.executable, str(path)]


def make(tmp_path, engine, *words):
    out = tmp_path / "out.mp4"
    code = record_video.main([str(out), "--size", f"{WIDTH}x{HEIGHT}", *words, "--", *engine])
    return code, out


def decoded(video, *words):
    return subprocess.run(["ffmpeg", "-v", "error", "-i", video, *words, "-"], check=True, capture_output=True).stdout


@pytest.mark.parametrize("rate", ["60", "24000/1001"])
def test_the_picture_and_the_sound_are_whole_and_in_step(tmp_path, engine, rate):
    code, out = make(tmp_path, engine, "--from", "0.5", "--to", "12", "--rate", rate)
    assert code == 0
    step = 1 / record_video.rate_of(rate)
    first = round(0.5 / step)
    pictures = decoded(out, "-f", "rawvideo", "-pix_fmt", "gray")
    assert len(pictures) == (round(12 / step) - first) * WIDTH * HEIGHT
    flash = max(range(0, len(pictures), WIDTH * HEIGHT), key=lambda at: pictures[at]) // (WIDTH * HEIGHT)
    assert flash == round(2 / step) - first

    # The burst starts within a millisecond or so of where the flash is, a video begun at a whole picture.
    sound = array.array("h", decoded(out, "-f", "s16le", "-ac", "1"))
    burst = next(at for at, value in enumerate(sound) if abs(value) > 5000) / RATE
    assert abs(burst - (2 - float(first * step))) < 0.0015
    assert abs(len(sound) / RATE - float((round(12 / step) - first) * step)) < 0.05

    # As YouTube asks: its index first and no edit list.
    data = out.read_bytes()
    assert data.index(b"moov") < data.index(b"mdat")
    assert b"elst" not in data


def test_a_slow_gradient_has_no_steps(tmp_path):
    # Four levels of grey across the picture, dithered as the engine's output pass does (colour.glsl).
    width, height, block = 512, 64, 32
    shade = [40 + 4 * x / width for x in range(width)]
    picture = bytearray()
    for y in range(height):
        for x in range(width):
            share = (0.75487767 * x + 0.56984029 * y) % 1 - 0.5
            picture += bytes([round(shade[x] + share * 0.98)] * 3 + [0])
    raw, out = tmp_path / "gradient.raw", tmp_path / "gradient.mp4"
    raw.write_bytes(bytes(picture) * 4)
    masters.ffmpeg("-f", "rawvideo", "-pixel_format", "bgr0", "-video_size", f"{width}x{height}", "-i", str(raw),
                   "-vf", masters.CHANGE_COLOUR, *masters.encoding(16, 30), str(out))
    luma = array.array("H", decoded(out, "-frames:v", "1", "-f", "rawvideo", "-pix_fmt", "yuv420p10le"))[:width * height]

    # What an eye makes of each block is the light that was drawn there, whatever level is nearest.
    for left in range(0, width, block):
        seen = sum(sum(luma[y * width + left:y * width + left + block]) for y in range(height)) / (height * block * 4)
        drawn = 16 + sum(shade[left:left + block]) / block * 219 / 255
        assert abs(seen - drawn) < 0.15, left


def test_the_stretches_are_the_engine_s_pictures_to_the_bit(tmp_path, engine, monkeypatch):
    monkeypatch.setenv("GRAIN", "256")
    code, _ = make(tmp_path, engine, "--to", "0.2", "--quality", "40", "--keep-lossless")
    assert code == 0
    drawn = tmp_path / "drawn"
    subprocess.run([*engine, "--window", f"{WIDTH}x{HEIGHT}", "--frame-step", "1/60", "--record", "0", "0.2",
                    "--record-pictures", str(drawn)], check=True, capture_output=True)
    rgb = bytearray(drawn.read_bytes())
    del rgb[3::4]
    (stretch,) = (tmp_path / "out.mp4.parts").glob("*.mp4")
    assert decoded(stretch, "-f", "rawvideo", "-pix_fmt", "bgr24") == rgb


def test_each_video_has_the_first_quality_over_the_floor_and_says_how_it_was_made(tmp_path, engine, monkeypatch, capsys):
    qualities = []
    for grain, stretch in (("1", "30"), ("12", "30"), ("12", "0.4")):
        monkeypatch.setenv("GRAIN", grain)
        code, out = make(tmp_path, engine, "--to", "1", "--stretch", stretch)
        assert code == 0
        said = capsys.readouterr().out
        quality, overall, worst = re.findall(r"MB at quality (\d+): (\S+) dB, its worst picture (\S+)", said)[0]
        assert float(overall) >= masters.FLOOR.overall and float(worst) >= masters.FLOOR.worst
        assert said.count("under the floor") == masters.QUALITIES.index(int(quality))
        qualities.append(int(quality))
        assert not (tmp_path / "out.mp4.parts").exists()
    # In several stretches too, where the hardest is tried first.
    assert qualities[0] > qualities[1] == qualities[2]

    comment = subprocess.run(["ffprobe", "-v", "error", "-show_entries", "format_tags=comment", "-of", "csv=p=0", out],
                             check=True, capture_output=True, text=True).stdout
    assert "--to 1 --stretch 0.4 -- " in comment and re.search(r"Commit: [0-9a-f]{40}", comment)
    about = subprocess.run(["ffprobe", "-v", "error", "-select_streams", "v", "-show_entries",
                            "stream=codec_name,profile,pix_fmt,color_space", "-of", "csv=p=0", out],
                           check=True, capture_output=True, text=True).stdout
    assert about.strip() == "hevc,Main 10,yuv420p10le,bt709"


def test_a_floor_no_quality_reaches_is_said_and_the_lossless_copy_stays(tmp_path, engine, monkeypatch, capsys):
    monkeypatch.setattr(masters, "FLOOR", masters.Likeness(1000, 1000))
    monkeypatch.setattr(masters, "QUALITIES", range(28, 24, -3))
    monkeypatch.setenv("GRAIN", "12")
    code, out = make(tmp_path, engine, "--to", "0.2")
    assert code == 1 and not out.exists()
    assert "no quality down to 25 is over" in capsys.readouterr().err
    assert len(list((tmp_path / "out.mp4.parts").glob("*.mp4"))) == 1


def test_a_disk_too_full_is_said_before_anything_is_drawn(tmp_path, engine, monkeypatch, capsys):
    monkeypatch.setattr(shutil, "disk_usage", lambda _: shutil._ntuple_diskusage(10, 10, 0))
    assert make(tmp_path, engine, "--to", "1")[0] == 1
    assert "the disk is too full" in capsys.readouterr().err
    assert not (tmp_path / "runs").exists()


def test_an_engine_that_fails_leaves_no_video(tmp_path, engine, monkeypatch, capsys):
    monkeypatch.setenv("FAIL", "40")
    code, out = make(tmp_path, engine, "--to", "3")
    assert code == 1
    assert "the disk is full" in capsys.readouterr().err
    assert not out.exists()
    assert not list(tmp_path.rglob("*.part.mp4"))


def test_an_encoder_that_fails_leaves_no_video(tmp_path, engine, capsys):
    code, out = make(tmp_path, engine, "--to", "3", "--size", "64x64")
    assert code == 1
    assert "ffmpeg failed" in capsys.readouterr().err
    assert not out.exists()


def runs(tmp_path):
    lines = (tmp_path / "runs").read_text(encoding="utf-8").splitlines()
    return [tuple(map(int, line.split()[:2])) for line in lines if "sound" not in line]


def test_stretches_end_at_the_cuts_near_them():
    assert record_video.stretches_of(0, 100, 30, []) == [(0, 30), (30, 60), (60, 100)]
    assert record_video.stretches_of(0, 100, 30, [5, 41, 44, 97]) == [(0, 41), (41, 71), (71, 100)]
    assert record_video.stretches_of(10, 20, 30, [12]) == [(10, 20)]
    for length in (1, 7, 64):
        stretches = record_video.stretches_of(3, 500, length, range(0, 500, 11))
        assert stretches[0][0] == 3 and stretches[-1][1] == 500
        assert all(before[1] == after[0] for before, after in itertools.pairwise(stretches))


def test_a_run_that_failed_goes_on_with_the_stretches_it_lacks_and_joins_without_a_seam(
        tmp_path, engine, monkeypatch):
    words = ("--to", "9", "--rate", "30", "--stretch", "2", "--gpu", "one", "--gpu", "two")
    monkeypatch.setenv("FAIL", "170")
    code, out = make(tmp_path, engine, *words)
    assert code == 1 and not out.exists()
    made = {path.name for path in (tmp_path / "out.mp4.parts").glob("*.mp4")}
    assert made and "00000165-00000225.mp4" not in made

    monkeypatch.delenv("FAIL")
    before = len(runs(tmp_path))
    code, out = make(tmp_path, engine, *words)
    assert code == 0
    again = runs(tmp_path)[before:]
    assert (165, 225) in again
    assert not {f"{first:08d}-{last:08d}.mp4" for first, last in again} & made
    assert not (tmp_path / "out.mp4.parts").exists()

    # Each picture once, in its place, over five stretches; the flash in the second of them.
    pictures = decoded(out, "-f", "rawvideo", "-pix_fmt", "gray")
    assert len(pictures) == 270 * WIDTH * HEIGHT
    assert max(range(270), key=lambda at: pictures[at * WIDTH * HEIGHT]) == 60
    times = subprocess.run(
        ["ffprobe", "-v", "error", "-select_streams", "v", "-show_entries", "packet=pts_time", "-of", "csv=p=0", out],
        check=True, capture_output=True, text=True).stdout.split()
    assert sorted(round(float(time.strip(",")) * 30, 2) for time in times) == list(range(270))
    sound = array.array("h", decoded(out, "-f", "s16le", "-ac", "1"))
    burst = next(at for at, value in enumerate(sound) if abs(value) > 5000) / RATE
    assert abs(burst - 2) < 0.0015

    # The same film as of a run that was not stopped.
    stopped = out.read_bytes()
    assert make(tmp_path, engine, *words)[0] == 0
    assert out.read_bytes() == stopped


def test_a_stretch_with_a_sample_found_wanting_late_is_made_again_and_said_so(tmp_path, engine, monkeypatch, capsys):
    monkeypatch.setenv("LATE", "40")
    code, out = make(tmp_path, engine, "--to", "4", "--stretch", "1", "--rate", "30")
    assert code == 0
    said = capsys.readouterr().out
    assert "pictures 30 to 60 are made again, slower: sample 3 of picture 7" in said
    assert "1 of 4 stretches were made again" in said
    assert sorted(runs(tmp_path)) == [(0, 30), (30, 60), (30, 60), (60, 90), (90, 120)]
    assert len(decoded(out, "-f", "rawvideo", "-pix_fmt", "gray")) == 120 * WIDTH * HEIGHT


def test_another_video_s_stretches_are_neither_used_nor_lost(tmp_path, engine, monkeypatch, capsys):
    monkeypatch.setenv("FAIL", "80")
    assert make(tmp_path, engine, "--to", "4", "--stretch", "1", "--rate", "30")[0] == 1
    kept = sorted(path.name for path in (tmp_path / "out.mp4.parts").iterdir())
    assert make(tmp_path, engine, "--to", "4", "--stretch", "1", "--rate", "30", "--samples", "4")[0] == 1
    assert "another video, by its samples" in capsys.readouterr().err
    assert sorted(path.name for path in (tmp_path / "out.mp4.parts").iterdir()) == kept