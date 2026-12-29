#!/usr/bin/env python3
"""The sound lab's tiles (source/samples/sound-lab/assets/textures/lab/tiles-color.png): eight by eight glazed ones to
a repeat, each a little lighter or darker than the next, with grout between. The same to the byte every run.

  python3 scripts/make-lab-tiles.py
"""

import os
import random
import struct
import zlib

SIZE = 512
TILES = 8
GROUT = 3
FOLDER = os.path.join(os.path.dirname(__file__), '../source/samples/sound-lab/assets/textures/lab')


def chunk(kind, data):
	return struct.pack('>I', len(data)) + kind + data + struct.pack('>I', zlib.crc32(kind + data))


def main():
	draw = random.Random(200)
	side = SIZE // TILES
	shades = [[draw.randint(-7, 7) for _ in range(TILES)] for _ in range(TILES)]
	rows = bytearray()
	for y in range(SIZE):
		rows.append(0)
		for x in range(SIZE):
			grout = x % side < GROUT or y % side < GROUT
			shade = shades[y // side][x // side]
			rows += bytes((120, 118, 112) if grout else (214 + shade, 222 + shade, 220 + shade))
	os.makedirs(FOLDER, exist_ok=True)
	with open(os.path.join(FOLDER, 'tiles-color.png'), 'wb') as file:
		file.write(
			b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', SIZE, SIZE, 8, 2, 0, 0, 0)) +
			chunk(b'IDAT', zlib.compress(bytes(rows), 9)) + chunk(b'IEND', b''))


if __name__ == '__main__':
	main()
