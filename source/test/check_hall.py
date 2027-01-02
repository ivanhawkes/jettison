#!/usr/bin/env python3
"""The dark hall (content/scene/hall.yaml) recorded on lavapipe, its pictures held against its sound: a bank of lamps
and its clunk, then two strikes of the failing tube, each with its zap, its buzz and its sparks; the same with flashing
reduced; and the sparks again in a recording begun later.

    check_hall.py <render_test> <the cooked content> <a folder to write in>
"""

import array
import os
import subprocess
import sys

RATE = 60
SOUND_RATE = 48000
WIDTH, HEIGHT = 320, 180
SLOT = SOUND_RATE // RATE * 2

# Shares of the picture, left, right, top and bottom: a wall the tube lights, and where its sparks fall.
WALL = (0.05, 0.25, 0.2, 0.6)
SPARKS = (0.25, 0.55, 0.2, 0.85)

# No card's driver so much as opened, and the shell's lavapipe alone where it names one (docs/faults-of-others.md).
LAVAPIPE = ({"VK_DRIVER_FILES": os.environ["JETTISON_LAVAPIPE_ICD"]} if "JETTISON_LAVAPIPE_ICD" in os.environ
            else {"VK_LOADER_DRIVERS_SELECT": "*lvp*"})

program, content, folder = sys.argv[1:]


def record(name, start, end, lead, *arguments):
    """The pictures, and the sound's samples a picture's time at a time."""
    base = os.path.join(folder, name)
    with open(base + ".log", "w", encoding="utf-8") as log:
        run = subprocess.run(
            [program, "--offscreen", "--gpu", "llvmpipe", "--no-ray-tracing", "--user-dir", os.path.join(folder, "user"),
             "--window", f"{WIDTH}x{HEIGHT}", "--frame-step", f"1/{RATE}", "--scene", content + "/scene/hall.yaml",
             "--run", "volume music 0", "--run", "sequence hall", *arguments, "--record", str(start), str(end),
             "--record-lead", str(lead), "--record-pictures", base + ".raw", "--record-sound", base + ".wav"],
            stdout=log, stderr=subprocess.STDOUT, check=False,
            env={**LAVAPIPE, **os.environ})
    assert run.returncode == 0, f"the run failed: {base}.log"
    with open(base + ".raw", "rb") as file:
        raw = file.read()
    size = WIDTH * HEIGHT * 4
    pictures = [raw[at:at + size] for at in range(0, len(raw), size)]
    with open(base + ".wav", "rb") as file:
        wav = file.read()
    at = wav.index(b"data") + 8
    samples = array.array("f", wav[at:at + (len(wav) - at) // 4 * 4])
    assert len(pictures) == round((end - start) * RATE)
    return pictures, [samples[at * SLOT:(at + 1) * SLOT] for at in range(len(pictures))]


def pixels(picture, part):
    left, right, top, bottom = part
    for y in range(int(top * HEIGHT), int(bottom * HEIGHT)):
        row = picture[(y * WIDTH + int(left * WIDTH)) * 4:(y * WIDTH + int(right * WIDTH)) * 4]
        yield from zip(row[0::4], row[1::4], row[2::4])


def bright(picture, part):
    values = [green for _, green, _ in pixels(picture, part)]
    return sum(values) / len(values)


def hot(picture):
    return sum(green > 150 for _, green, _ in pixels(picture, SPARKS))


def loud(slot):
    return (sum(value * value for value in slot) / len(slot)) ** 0.5


def starts(values, times, least):
    """The places a value is so many times the one before it, and so much more."""
    return [at for at in range(1, len(values))
            if values[at] > values[at - 1] * times and values[at] - values[at - 1] > least]


# The first bank: silent and dark, then its clunk, and light in the same picture's time or the next.
pictures, sound = record("bank", 1.9, 2.1, 0.1)
lights = [bright(picture, (0, 1, 0, 1)) for picture in pictures]
clunk = next(at for at, slot in enumerate(sound) if max(map(abs, slot)) > 0.01)
lit = next(at for at, value in enumerate(lights) if value > lights[0] + 2)
assert 0 <= lit - clunk <= 1, f"the lamps are lit {lit - clunk} pictures after their clunk begins"

# Two strikes of the tube, and what it does between and after them.
SPAN = (13.3, 14.2)
pictures, sound = record("tube", *SPAN, 0.5)
walls = [bright(picture, WALL) for picture in pictures]
levels = [loud(slot) for slot in sound]
strikes = starts(walls, 1.5, 1.5)
zaps = starts(levels, 5, 0.05)
assert len(zaps) == 2, f"the zaps are at {zaps}"
for zap in zaps:
    assert strikes and min(abs(at - zap) for at in strikes) <= 1, f"a zap at {zap}, the strikes at {strikes}"

# It snaps on and off: nothing of the flash is left in the picture after it. The camera's own motion is a little.
last = max(at for at in range(1, len(walls)) if walls[at] < walls[at - 1] * 0.6)
assert walls[last] < walls[last - 1] * 0.45
assert abs(walls[last] - walls[last + 1]) < 0.5, f"the wall fades: {walls[last - 1:last + 4]}"

# The buzz is with the light: loud while it is lit, once the zap is over, and next to nothing when dark.
TAIL = 6
clear = [at for at in range(len(walls) - 1) if all(not 0 <= at - zap < TAIL for zap in zaps)]
middle = (max(walls) + min(walls)) / 2
buzzing = [levels[at] for at in clear if walls[at] > middle and walls[at + 1] > middle]
dark = [levels[at] for at in range(zaps[0])]
assert sum(buzzing) / len(buzzing) > 20 * sum(dark) / len(dark)

# With flashing reduced the wall does not leap, and the zaps and the sparks are when they were: the first of
# them in the picture the light would have been.
calm, calm_sound = record("calm", *SPAN, 0.5, "--run", "setting render.reduceFlashing true")
calm_walls = [bright(picture, WALL) for picture in calm]
leap = max(abs(after - before) for before, after in zip(walls, walls[1:]))
eased = max(abs(after - before) for before, after in zip(calm_walls, calm_walls[1:]))
assert eased < leap / 2, f"the wall leaps by {eased}, against {leap}"
assert starts([loud(slot) for slot in calm_sound], 5, 0.05) == zaps
first = min(strikes, key=lambda at: abs(at - zaps[0]))
assert hot(calm[first - 1]) == 0 and hot(calm[first]) > 0, "no spark in the picture of its strike"

# Begun later, with a lead as long as a spark lives, a recording has them where they were, the strikes before it
# counted and not drawn.
START = 14.1
late, _ = record("late", START, SPAN[1], 2.4)
for picture, whole in zip(late, pictures[round((START - SPAN[0]) * RATE):]):
    embers = [sum(red - blue > 40 for blue, _, red in pixels(one, SPARKS)) for one in (picture, whole)]
    assert min(embers) > 5 and max(embers) <= 1.3 * min(embers) + 2, f"the sparks differ: {embers}"

print(f"bank {lit - clunk}, strikes {strikes}, zaps {zaps}, leap {leap:.1f}, eased {eased:.1f}")
