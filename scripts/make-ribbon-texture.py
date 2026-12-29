#!/usr/bin/env python3
# Rebuilds the test content's picture for a ribbon, source/test/content/textures/effects/ribbon-mask.png
# (docs/rendering-effects.md, "Ribbons"): wisps along a trail, which meet the next laying of it top and bottom.
#
#   python3 scripts/make-ribbon-texture.py
#
# Needs numpy and Pillow.
import pathlib

import numpy
from PIL import Image

HERE = pathlib.Path(__file__).resolve().parent.parent
HIGH, WIDE = 512, 128
chance = numpy.random.default_rng(145)


def wisps(fall, drawn):
	# Noise that repeats, drawn out along the trail, from 0 to 1.
	across = numpy.fft.fftfreq(WIDE, 1 / WIDE)[None, :]
	along = numpy.fft.fftfreq(HIGH, 1 / HIGH)[:, None]
	far = numpy.hypot(across, along * drawn)
	far[0, 0] = 1
	weight = far ** -fall
	weight[0, 0] = 0
	made = numpy.fft.ifft2(numpy.fft.fft2(chance.standard_normal((HIGH, WIDE))) * weight).real
	return numpy.clip(0.5 + made / made.std() * 0.25, 0, 1)


# Thickest in the middle, whose line wanders, and nothing at the sides.
across = ((numpy.arange(WIDE) + 0.5) / WIDE * 2 - 1)[None, :]
wander = 0.16 * (wisps(2.0, 1.0).mean(axis=1, keepdims=True) - 0.5)
body = numpy.clip(1 - (across + wander) ** 2, 0, 1) ** 1.5
sides = numpy.clip((1 - numpy.abs(across)) / 0.12, 0, 1)
cover = body * sides * (0.35 + 0.65 * wisps(1.3, 3.0))
glow = numpy.sqrt(numpy.clip(body ** 2 * sides * (0.25 + 0.75 * wisps(1.1, 5.0)), 0, 1))
facing = numpy.full_like(cover, 0.5)
pixels = numpy.dstack([facing, facing, glow, cover])
Image.fromarray(numpy.rint(pixels * 255).astype(numpy.uint8)).save(
    HERE / 'source/test/content/textures/effects/ribbon-mask.png', optimize=True)
