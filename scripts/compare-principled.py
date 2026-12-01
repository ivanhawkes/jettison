#!/usr/bin/env python3
"""Compares the engine's frame of the principled BSDF's material balls with Blender's, ball by ball.

  scripts/compare-principled.py [frame.png]

The frame is the engine's (default: the reference view's, source/test/frames/principled.png, which
scripts/capture.sh --references principled holds the engine to); the reference is Cycles' render of
the same balls at the same view, source/test/frames/principled-blender.png, made with the balls by
scripts/make-principled-balls.py, which also writes each ball's disc in the frame
(principled-balls.json). Within each disc, shrunk to keep off the silhouette, it measures in the
frame's sRGB levels (0 to 255): the mean colour's difference, the largest of its three channels, and
the mean of each pixel's difference, the three channels averaged. A ball passes when its mean colour
is within TOLERANCE, or a ball's own allowance in EXCEPTIONS; a mean pixel difference is reported, not judged, since Cycles' noise is in it.
A ball whose disc holds no pixel of the frame fails, as does a manifest of no balls. Exit 1 when any ball fails. Why this metric and tolerance: docs/rendering.md, "The principled lobes".
"""
import json
import os
import sys
import numpy
from PIL import Image

FRAMES = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'source', 'test', 'frames')

# The disc measured, a share of the ball's radius: the silhouette's antialiasing, and Cycles' pixel
# filter, differ between the two by a pixel or two.
INNER = 0.85

# The largest difference of a ball's mean colour allowed, in sRGB levels of 255, in any channel.
TOLERANCE = 6.0

# Balls allowed more, each by the user's decision, with what was measured (docs/decisions.md,
# "Rendering"). Sheen: Blender's sheen is a microfiber model (Zeltner, Burley and Chiang, 2022), glTF's
# and the engine's Charlie (Estevez and Kulla); 11.4 levels on 2026-12-01, accepted as the two models'
# difference.
EXCEPTIONS = {'sheen': 12.0}


def load(path):
	return numpy.asarray(Image.open(path).convert('RGB'), dtype=numpy.float64)


def main():
	frame = load(sys.argv[1] if len(sys.argv) > 1 else os.path.join(FRAMES, 'principled.png'))
	reference = load(os.path.join(FRAMES, 'principled-blender.png'))
	with open(os.path.join(FRAMES, 'principled-balls.json')) as file:
		balls = json.load(file)
	if not balls:
		sys.exit('compare-principled: principled-balls.json names no balls')
	if frame.shape != reference.shape:
		sys.exit(f'compare-principled: the frame is {frame.shape[1]}x{frame.shape[0]}, the reference '
		         f'{reference.shape[1]}x{reference.shape[0]}')
	rows, columns = numpy.mgrid[0:frame.shape[0], 0:frame.shape[1]]
	failed = 0
	print(f'{"ball":<14}{"engine":>18}{"blender":>18}{"mean":>8}{"pixels":>8}')
	for ball in balls:
		inside = (columns + 0.5 - ball['x']) ** 2 + (rows + 0.5 - ball['y']) ** 2 <= \
		    (INNER * ball['radius']) ** 2
		allowed = EXCEPTIONS.get(ball['name'], TOLERANCE)
		if not inside.any():
			failed += 1
			print(f'{ball["name"]:<14}  FAIL: its disc holds no pixel of the frame')
			continue
		ours = frame[inside].mean(axis=0)
		theirs = reference[inside].mean(axis=0)
		mean = numpy.abs(ours - theirs).max()
		pixels = numpy.abs(frame[inside] - reference[inside]).mean()
		passed = bool(mean <= allowed)
		verdict = ('ok' if passed else 'FAIL') + (f' (excepted, {allowed:g})' if allowed != TOLERANCE else '')
		failed += not passed
		print(f'{ball["name"]:<14}{str(ours.round().astype(int).tolist()):>18}'
		      f'{str(theirs.round().astype(int).tolist()):>18}{mean:>8.1f}{pixels:>8.1f}  {verdict}')
	print(f'compare-principled: {len(balls) - failed} of {len(balls)} balls within {TOLERANCE:g} levels, '
	      'or their exception\'s')
	return 1 if failed else 0


if __name__ == '__main__':
	sys.exit(main())
