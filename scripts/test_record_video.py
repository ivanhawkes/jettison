"""scripts/record-video.py against an engine that is not one: a program that takes its flags and writes pictures
and sound as it would, a white picture and a burst of sound together."""

import array
import importlib.util
import os
import shutil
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
            pictures.write(bytes([255 if frame == round(2 / step) else 0]) * (width * height * 4))
'''


@pytest.fixture
def engine(tmp_path):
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


def test_an_engine_that_fails_leaves_no_video(tmp_path, engine, monkeypatch, capsys):
    monkeypatch.setenv("FAIL", "40")
    code, out = make(tmp_path, engine, "--to", "3")
    assert code == 1
    assert "the disk is full" in capsys.readouterr().err
    assert not out.exists()
    assert sorted(path.name for path in tmp_path.iterdir()) == ["engine.py"]


def test_an_encoder_that_fails_leaves_no_video(tmp_path, engine, capsys):
    code, out = make(tmp_path, engine, "--to", "3", "--preset", "none-such")
    assert code == 1
    assert "ffmpeg failed" in capsys.readouterr().err
    assert not out.exists()
