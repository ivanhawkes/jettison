#!/usr/bin/env python3
# What the painted ground costs (docs/terrain.md, "Measured"): the ground sample over ground that is one
# material, or the same four everywhere, of which three or all four are blended at every pixel, flat and at 45
# degrees, where two projections of each are read, from 1.7 m up with nothing but ground in view; and the flat
# ground from 230 m up, all of it drawn by its far image and its materials' fine light and dark. Prints the
# benchmark's report of each. Run from the repository's root, on a quiet machine, with a release tree built:
#
#   python3 scripts/measure-ground.py [--gpu 5070] [--window 2560x1440] [--frames 600] [--maps]
import argparse
import shutil
import subprocess
from pathlib import Path

import numpy as np
from PIL import Image

parser = argparse.ArgumentParser()
parser.add_argument("--preset", default="clang-release")
parser.add_argument("--gpu", default="5070")
parser.add_argument("--window", default="2560x1440")
parser.add_argument("--frames", default="600")
parser.add_argument("--maps", action="store_true", help="with a colour and a normal map of 4096 laid over it all")
options = parser.parse_args()

BUILD = Path("build") / options.preset / "source"
SAMPLE = BUILD / "samples/ground"
WORK = Path("build/ground-cost").resolve()
SQUARES = 256  # a cluster's side, one tile of a sample a metre
HALF = SQUARES  # the ground's, two clusters by two

# Over grass, in turn: so that they have 0.36, 0.27, 0.21 and 0.16 of the ground.
PAINT = {"dirt": 0.43, "rock": 0.25, "gravel": 0.16}
# Where the camera is and what it looks at: 34 degrees down at the ground, and nearly straight down from far off.
VIEWS = {
    "flat": ([0, 1.7, 30], [0, 0.35, 32]),
    "slope": ([0, 2.4, 40], [2, 2.79, 40]),
    "far": ([0, 230, -10], [0, 0, 10]),
}


def make(shape, materials):
    """The sample's content with its hills replaced, cooked."""
    source, cooked = WORK / f"{shape}-source", WORK / f"{shape}-{materials}"
    shutil.rmtree(source, ignore_errors=True)
    shutil.copytree(SAMPLE / "assets-source", source)
    hills = source / "terrain/hills"
    shutil.rmtree(hills)
    for laid in ("roads", "landforms"):  # laid over the hills, of materials this ground has not
        shutil.rmtree(source / "defs" / laid)
    names = ["grass", *PAINT] if materials > 1 else ["grass"]
    listed = "".join(f"  - {{material: {name}}}\n" for name in names)
    (source / "terrain/hills.terrain.yaml").write_text(
        f"version: 1\nlowest: -{HALF}\nhighest: {HALF}\nsquares: {SQUARES}\ntiles: 1\nmaterials:\n{listed}"
    )
    for row in (-1, 0):
        for column in (-1, 0):
            x = np.arange(SQUARES + 1) + column * SQUARES if shape == "slope" else np.zeros(SQUARES + 1)
            heights = np.tile(np.round((x + HALF) / (2 * HALF) * 65535).astype(np.uint16), (SQUARES + 1, 1))
            hills.mkdir(exist_ok=True)
            Image.fromarray(heights).save(hills / f"r{row}-c{column}.png")
            for name in names[1:]:
                grey = np.full((2 * SQUARES, 2 * SQUARES), round(PAINT[name] * 255), np.uint8)
                (hills / name).mkdir(exist_ok=True)
                Image.fromarray(grey).save(hills / name / f"r{row}-c{column}.png")
    if options.maps:
        (hills / "over").mkdir()
        random = np.random.Generator(np.random.PCG64(1))
        for name, middle in (("color", [120, 105, 80]), ("normal", [128, 128, 240])):
            coarse = Image.fromarray((middle + random.integers(-15, 15, (512, 512, 3))).astype(np.uint8))
            coarse.resize((4096, 4096), Image.BICUBIC).save(hills / f"over/whole-{name}.png")
    subprocess.run([BUILD / "tools/cook/jettison_cook", source, cooked], check=True, stdout=subprocess.DEVNULL)
    if materials == 4:
        for material in (cooked / "materials/terrain/hills").glob("*.yaml"):
            text = material.read_text()
            material.write_text(
                text.replace("parameters:\n", "parameters:\n  - {name: fourth, value: [1, 0, 0, 0]}\n", 1)
            )
    eye, look = VIEWS[shape]
    (cooked / "cinematics/cost.sequence.yaml").write_text(
        f"version: 1\nshots:\n  - {{duration: 600, rail: [{eye}], lookAt: {look}, fov: [60]}}\n"
    )
    return cooked


for shape in VIEWS:
    for materials in (1, 3, 4):
        content = make(shape, materials)
        print(f"== {shape}, {materials} blended", flush=True)
        run = [SAMPLE / "ground", "--offscreen", "--gpu", options.gpu, "--window", options.window, "--no-sound",
               "--content", content, "--user-dir", WORK / "user", "--run", "sequence cost"]
        # The picture first, to see what is timed, and by itself: a run ends once its picture is taken.
        picture = [*run, "--screenshot", WORK / f"{shape}-{materials}.png"]
        subprocess.run(picture, check=True, stdout=subprocess.DEVNULL)
        subprocess.run([*run, "--benchmark", options.frames], check=True)
