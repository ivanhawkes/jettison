#!/usr/bin/env python3
# Writes the meshlet benchmark's scene: the station kit (kit.yaml) inside a belt of 10,000 asteroids,
# each an instance of one of the three smaller rocks (models/asteroids), turned and scaled its own way
# (docs/dense-geometry-and-ray-tracing.md, J40). Timed with meshlets on and forced off
# (--no-meshlets), it measures the task stage's culling and the cut against the indexed path's
# levels. Like the light-budget scene it goes beside the scene it is made from, in a build tree's
# asset copy rather than the source tree:
#
#   python3 scripts/make-benchmark-scene.py build/clang-release/source/test/content/scene/kit.yaml
#   build/clang-release/source/test/render_test --offscreen --gpu 5060 \
#       --scene build/clang-release/source/test/content/scene/benchmark.yaml --benchmark 600
#
# The seed is fixed: the same script makes the same scene.
import math, os, random, sys

ROCKS = 10000
INNER = 60.0          # metres from the hab's centre: clear of the kit's wings
OUTER = 1500.0
THICKNESS = 0.12      # the belt's half-height, a share of the distance out
MODELS = ['asteroid-small', 'asteroid-shard', 'asteroid-chunk']

if len(sys.argv) != 2:
    sys.exit('usage: make-benchmark-scene.py <path to kit.yaml>')
source = sys.argv[1]
random.seed(40)

with open(source) as file:
    text = file.read()
marker = '  - id: camera\n'
if marker not in text:
    sys.exit('make-benchmark-scene: no camera entity to put the rocks before in ' + source)

entities = []
for index in range(ROCKS):
    # Even over the belt's area, so the near rocks are as dense as the far.
    radius = math.sqrt(random.uniform(INNER * INNER, OUTER * OUTER))
    angle = random.uniform(0.0, 2.0 * math.pi)
    height = random.uniform(-THICKNESS, THICKNESS) * radius
    x, y, z = radius * math.cos(angle), height, radius * math.sin(angle)
    turn = [random.uniform(0.0, 2.0 * math.pi) for _ in range(3)]
    scale = random.uniform(0.3, 1.6)
    model = random.choice(MODELS)
    entities.append(
        f'  - id: belt-{index:05d}\n'
        f'    transform:\n'
        f'      translation: [{x:.2f}, {y:.2f}, {z:.2f}]\n'
        f'      rotation: [{turn[0]:.4f}, {turn[1]:.4f}, {turn[2]:.4f}]\n'
        f'      scale: [{scale:.3f}, {scale:.3f}, {scale:.3f}]\n'
        f'    mesh:\n'
        f'      model: models/asteroids/{model}.glb\n')

text = text.replace(marker, ''.join(entities) + marker, 1)
target = os.path.join(os.path.dirname(source), 'benchmark.yaml')
with open(target, 'w') as file:
    file.write(text)
print(f'make-benchmark-scene: wrote {ROCKS} rocks around the kit to {target}')
