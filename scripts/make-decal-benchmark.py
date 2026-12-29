#!/usr/bin/env python3
# Writes the scenes that decals are timed by (docs/rendering.md, "Decals") beside scene/decals.yaml in a build tree:
# its corridor with no decal, with a hundred in view, and with the hundred behind the camera; one decal over the whole view,
# and that view without it; and the corridor seen whole in a mirror, with the hundred and with none.
#
#   python3 scripts/make-decal-benchmark.py build/clang-release/source/test/content/scene/decals.yaml
import pathlib
import re
import sys

source = pathlib.Path(sys.argv[1])
head, _, entities = source.read_text().partition('entities:\n')
parts = [part for part in re.split(r'(?m)^(?=  - id: )', entities) if part.startswith('  - id: ')]
corridor = ''.join(part for part in parts if 'decal:' not in part and 'id: camera' not in part)


def decal(name, material, at, turn, half):
	return (f'  - id: {name}\n    transform: {{translation: {at}, rotation: {turn}, scale: {half}}}\n'
	        f'    decal: {{material: materials/decals/{material}.material.yaml}}\n')


def camera(at, turn):
	return f'  - id: camera\n    camera: {{position: {at}, rotation: {turn}, fov: 60, near: 0.05, active: true}}\n'


def hundred(past=0.0):
	# Forty on the deck and thirty on each side, each 0.36 m broad and over a neighbour or two.
	made = []
	for index in range(40):
		made.append(([-0.8 + 0.23 * (index % 8), 0, past + 0.6 + 0.35 * (index // 8)], [-1.5707963, 0, index], [0.18, 0.18, 0.1]))
	for side, turn in ((-1, 1.5707963), (1, -1.5707963)):
		for index in range(30):
			made.append(([side * 1.2, 0.75 + 0.22 * (index % 5), past + 0.7 + 0.3 * (index // 5)], [0, turn, 0], [0.18, 0.18, 0.25]))
	return ''.join(decal(f'mark-{index}', ('scorch', 'door-number')[index % 2], *place) for index, place in enumerate(made))


view = camera([0.15, 1.62, 3.4], [-0.24, 0, 0])
close = camera([-0.7, 1.4, 0.75], [0, 0, 0])
mirrored = camera([0, 1.3, 2.6], [0, 0, 0])
mirror = ('  - id: mirror\n    transform: {translation: [0, 1.15, 1.9], scale: [1.4, 1.3, 0.01]}\n'
          '    mesh: {shape: box, material: materials/debug/mirror.material.yaml}\n')
for name, scene in {
    'none': corridor + view,
    'hundred': corridor + hundred() + view,
    'behind': corridor + hundred(4.0) + view,
    'close-none': corridor + close,
    'close-one': corridor + decal('one', 'scorch', [-0.7, 1.4, 0.36], [0, 0, 0], [1.2, 1.2, 0.2]) + close,
    'mirror-none': corridor + mirror + mirrored,
    'mirror-hundred': corridor + mirror + hundred(2.6) + mirrored,
}.items():
	(source.parent / f'decals-{name}.yaml').write_text(head + 'entities:\n' + scene)
