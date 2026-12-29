#!/usr/bin/env python3
# Rebuilds the test content's decal textures in source/test/content/textures/decals (docs/rendering.md, "Decals"): a deck's
# hazard stripe, a door's stencilled number and a scorch, each a colour whose alpha is how much it covers, the scorch with a
# surface and a normal map besides. All are drawn here, the digits by the engine's own Roboto.
#
#   python3 scripts/make-decal-textures.py
#
# Needs numpy and Pillow.
import pathlib

import numpy
from PIL import Image, ImageDraw, ImageFont

ROOT = pathlib.Path(__file__).resolve().parent.parent
TEXTURES = ROOT / 'source/test/content/textures/decals'
FONT = ROOT / 'assets/fonts/Roboto-Medium.ttf'
chance = numpy.random.default_rng(1330)


def save(asset, word, pixels):
	# Of shares from 0 to 1, its rows from the top.
	folder = TEXTURES / asset
	folder.mkdir(parents=True, exist_ok=True)
	levels = numpy.clip(numpy.rint(pixels * 255), 0, 255).astype(numpy.uint8)
	Image.fromarray(levels).save(folder / f'{asset}-{word}.png', optimize=True)


def noise(high, wide, fall):
	# Noise that repeats, of a mean of 0 and a spread of 1, falling with the frequency.
	far = numpy.hypot(numpy.fft.fftfreq(wide, 1 / wide)[None, :], numpy.fft.fftfreq(high, 1 / high)[:, None])
	far[0, 0] = 1
	weight = far ** -fall
	weight[0, 0] = 0
	made = numpy.fft.ifft2(numpy.fft.fft2(chance.standard_normal((high, wide))) * weight).real
	return made / made.std()


def step(low, high, value):
	share = numpy.clip((value - low) / (high - low), 0, 1)
	return share * share * (3 - 2 * share)


def painted(colour, alpha):
	return numpy.dstack([colour, alpha])


def worn(high, wide):
	# How much of a coat of paint is left: scuffed in patches, and chipped to nothing in small ones.
	return (1 - 0.55 * step(0.5, 2.2, noise(high, wide, 1.1))) * (1 - step(1.75, 2.0, noise(high, wide, 0.75)))


def stripe():
	# One repeat of it, twice as long as it is broad: two black bars on yellow, aslant, that meet the next repeat's.
	high, wide = 256, 512
	down, along = numpy.mgrid[0:high, 0:wide]
	phase = ((along + down) / (wide / 2)) % 1
	soft = 1.5 / (wide / 2)
	yellow, black = numpy.array([0.86, 0.62, 0.08]), numpy.array([0.07, 0.07, 0.075])
	bar = step(0.25 - soft, 0.25 + soft, numpy.abs(phase - 0.5))[..., None]
	colour = (yellow * (1 - bar) + black * bar) * (1 - 0.05 * numpy.clip(noise(high, wide, 1.4), -2, 2))[..., None]
	edge = numpy.minimum(down + 0.5, high - down - 0.5) / high
	save('deck-stripe', 'color', painted(colour, worn(high, wide) * step(0.012, 0.03, edge)))


def number(text):
	size = 512
	scale = 4
	mask = Image.new('L', (size * scale, size * scale), 0)
	draw = ImageDraw.Draw(mask)
	draw.text((size * scale / 2, size * scale / 2), text, fill=255, font=ImageFont.truetype(str(FONT), int(size * scale * 0.80)), anchor='mm')
	# The bridges a stencil is held together by.
	left, _, right, _ = mask.getbbox()
	for digit in range(len(text)):
		middle = left + (right - left) * (digit + 0.5) / len(text)
		draw.rectangle((middle - size * scale * 0.016, 0, middle + size * scale * 0.016, size * scale), fill=0)
	letters = numpy.asarray(mask.resize((size, size), Image.LANCZOS)) / 255
	colour = numpy.broadcast_to(numpy.array([0.055, 0.075, 0.10]), (size, size, 3))
	save('door-number', 'color', painted(colour, letters * worn(size, size)))


def scorch():
	size = 512
	down, along = (numpy.mgrid[0:size, 0:size] + 0.5) / size * 2 - 1
	far = numpy.hypot(along, down)
	turn = numpy.arctan2(down, along)
	# Soot thrown out from the middle, by streaks that keep to their way and by billows.
	streaks = noise(8, 1024, 0.8)[0]
	thrown = numpy.interp((turn / (2 * numpy.pi)) % 1, numpy.arange(1024) / 1024, streaks, period=1)
	reach = 0.62 + 0.085 * thrown + 0.05 * noise(size, size, 1.5)
	soot = (1 - step(0.25, 1.0, far / reach)) * (0.88 + 0.12 * numpy.clip(noise(size, size, 0.9), -1, 1))
	soot *= 1 - step(0.86, 0.98, far)
	# The pit where it struck: bare metal, blued at its rim, and pushed in.
	pit = 1 - step(0.085, 0.115, far + 0.012 * noise(size, size, 1.3))
	alpha = numpy.clip(numpy.maximum(soot, pit), 0, 1)
	brown = step(0.2, 0.9, far / reach)[..., None]
	colour = numpy.array([0.10, 0.095, 0.09]) * (1 - brown) + numpy.array([0.24, 0.19, 0.15]) * brown
	colour = colour * (1 - pit[..., None]) + numpy.array([0.50, 0.48, 0.47]) * pit[..., None]
	save('scorch', 'color', painted(colour, alpha))
	save('scorch', 'orm', numpy.dstack([1 - 0.4 * pit, 0.92 - 0.5 * pit, pit]))
	depth = -0.06 * (1 - step(0.0, 0.13, far)) + 0.018 * numpy.exp(-((far - 0.15) / 0.03) ** 2) + 0.0012 * noise(size, size, 1.2) * (1 - step(0.15, 0.32, far))
	across, up = numpy.gradient(depth, 2 / size, axis=1), -numpy.gradient(depth, 2 / size, axis=0)
	normal = numpy.dstack([-across, -up, numpy.ones_like(depth)])
	save('scorch', 'normal', normal / numpy.linalg.norm(normal, axis=-1, keepdims=True) * 0.5 + 0.5)


stripe()
number('07')
scorch()
