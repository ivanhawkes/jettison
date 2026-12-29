"""scripts/record-video.py against an engine that is not one: a program that takes its flags and writes pictures
and sound as it would, a white picture and a burst of sound together."""

import array
import importlib.util
import itertools
import os
import random
import shutil
import statistics
import subprocess
import sys

import pytest

HERE = os.path.dirname(os.path.abspath(__file__))
SPEC = importlib.util.spec_from_file_location("record_video", os.path.join(HERE, "record-video.py"))
record_video = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(record_video)

pytestmark = pytest.mark.skipif(shutil.which("ffmpeg") is None, reason="no ffmpeg")

RATE = 48000

# The flash and the burst are of the run's time 2 s; FAIL is a picture it stops at, its exit a failure.
ENGINE = f'''
import array, fractions, os, sys, wave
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
    code = record_video.main([str(out), "--size", "64x64", "--preset", "ultrafast", *words, "--", *engine])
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
    assert len(pictures) == (round(12 / step) - first) * 64 * 64
    flash = max(range(0, len(pictures), 64 * 64), key=lambda at: pictures[at]) // (64 * 64)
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


@pytest.mark.parametrize("bits", [8, 10])
def test_a_slow_gradient_has_no_steps(tmp_path, bits):
    # Four levels of grey across the picture, dithered as the engine's output pass does (colour.glsl). At a finer quality
    # than the default's: it is the change of colour that is held here, and so small a picture gives x264 little to go by.
    width, height, block = 512, 64, 32
    shade = [40 + 4 * x / width for x in range(width)]
    picture = bytearray()
    for y in range(height):
        for x in range(width):
            share = (0.75487767 * x + 0.56984029 * y) % 1 - 0.5
            picture += bytes([round(shade[x] + share * 0.98)] * 3 + [0])
    out = tmp_path / "gradient.mp4"
    subprocess.run(
        record_video.pictures_command(f"{width}x{height}", 60, bits, 10, "medium", str(out)),
        input=bytes(picture) * 4, check=True)
    form, kind = {8: ("yuv420p", "B"), 10: ("yuv420p10le", "H")}[bits]
    luma = array.array(kind, decoded(out, "-frames:v", "1", "-f", "rawvideo", "-pix_fmt", form))[:width * height]

    # What an eye makes of each block is the light that was drawn there, whatever level is nearest.
    for left in range(0, width, block):
        seen = sum(sum(luma[y * width + left:y * width + left + block]) for y in range(height))
        seen /= height * block * 2 ** (bits - 8)
        drawn = 16 + sum(shade[left:left + block]) / block * 219 / 255
        assert abs(seen - drawn) < 0.15, left


def test_what_is_plain_has_no_grid_fixed_to_the_screen():
    # A painted wall's grain, by chance, so that a pattern in the picture is the change of colour's own.
    size, cell = 512, 8
    chance = random.Random(1)
    picture = b"".join(bytes([round(chance.gauss(shade, 1.5)) for shade in (120, 126, 130)] + [0])
                       for _ in range(size * size))
    change = record_video.pictures_command(f"{size}x{size}", 60, 8, 10, "medium", "-")
    luma = subprocess.run(
        [*change[:change.index("-c:v")], "-pix_fmt", "yuv420p", "-f", "rawvideo", "-"],
        input=picture, check=True, capture_output=True).stdout[:size * size]
    places = [statistics.fmean(b"".join(luma[y * size + x:(y + 1) * size:cell] for y in range(top, size, cell)))
              for top in range(cell) for x in range(cell)]
    assert statistics.pstdev(places) < 0.05


def test_an_engine_that_fails_leaves_no_video(tmp_path, engine, monkeypatch, capsys):
    monkeypatch.setenv("FAIL", "40")
    code, out = make(tmp_path, engine, "--to", "3")
    assert code == 1
    assert "the disk is full" in capsys.readouterr().err
    assert not out.exists()
    assert not list(tmp_path.rglob("*.part.mp4"))


def test_an_encoder_that_fails_leaves_no_video(tmp_path, engine, capsys):
    code, out = make(tmp_path, engine, "--to", "3", "--preset", "none-such")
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
    assert len(pictures) == 270 * 64 * 64
    assert max(range(270), key=lambda at: pictures[at * 64 * 64]) == 60
    times = subprocess.run(
        ["ffprobe", "-v", "error", "-select_streams", "v", "-show_entries", "packet=pts_time", "-of", "csv=p=0", out],
        check=True, capture_output=True, text=True).stdout.split()
    assert sorted(round(float(time.strip(",")) * 30, 2) for time in times) == list(range(270))
    sound = array.array("h", decoded(out, "-f", "s16le", "-ac", "1"))
    burst = next(at for at, value in enumerate(sound) if abs(value) > 5000) / RATE
    assert abs(burst - 2) < 0.0015


def test_a_stretch_with_a_sample_found_wanting_late_is_made_again_and_said_so(tmp_path, engine, monkeypatch, capsys):
    monkeypatch.setenv("LATE", "40")
    code, out = make(tmp_path, engine, "--to", "4", "--stretch", "1", "--rate", "30")
    assert code == 0
    said = capsys.readouterr().out
    assert "pictures 30 to 60 are made again, slower: sample 3 of picture 7" in said
    assert "1 of 4 stretches were made again" in said
    assert sorted(runs(tmp_path)) == [(0, 30), (30, 60), (30, 60), (60, 90), (90, 120)]
    assert len(decoded(out, "-f", "rawvideo", "-pix_fmt", "gray")) == 120 * 64 * 64


def test_another_video_s_stretches_are_neither_used_nor_lost(tmp_path, engine, monkeypatch, capsys):
    monkeypatch.setenv("FAIL", "80")
    assert make(tmp_path, engine, "--to", "4", "--stretch", "1", "--rate", "30")[0] == 1
    kept = sorted(path.name for path in (tmp_path / "out.mp4.parts").iterdir())
    assert make(tmp_path, engine, "--to", "4", "--stretch", "1", "--rate", "30", "--samples", "4")[0] == 1
    assert "another video, by its samples" in capsys.readouterr().err
    assert sorted(path.name for path in (tmp_path / "out.mp4.parts").iterdir()) == kept
