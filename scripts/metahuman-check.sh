#!/usr/bin/env bash
#
# J76's check of a MetaHuman, outside the gate (docs/characters.md, "A MetaHuman from its DNA"): its
# body's and head's DNA, as Unreal exports them, from outside the repository, cooked by jettison_cook
# into a copy of the test content and drawn by render_test on lavapipe under Xvfb (scripts/capture.sh):
# whole at rest, its face at rest, and its face with a shape weighed. No MetaHuman is committed; the
# frames and the cook's log go to the output directory.
#
#   scripts/metahuman-check.sh [--no-build] <body.dna> <head.dna> <out-dir>
#
# It binds the test content's library materials by name, skin to the head and body and the eye's to
# the eyes and their overlays, until a MetaHuman's own textures are exported with it.
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")/.."

preset="clang-headless"
build=1
if [ "${1:-}" = "--no-build" ]; then
	build=0
	shift
fi
if [ "$#" -ne 3 ]; then
	sed -n '2,13p' "$0" >&2
	exit 2
fi
body="$(realpath "$1")"
head="$(realpath "$2")"
out="$(realpath -m "$3")"
build_dir="build/$preset"
if [ "$build" -eq 1 ]; then
	cmake --preset "$preset" >/dev/null 2>&1
	scripts/heavy.sh cmake --build --preset "$preset" --target render_test jettison_cook jettison_test_content \
		>/dev/null
fi

# The test content's sources and its cooked tree, whose record lets the cook skip all but the MetaHuman.
work="$out/work"
mkdir -p "$work"
rsync -a --delete "$build_dir/source/test/content-source/" "$work/source/"
rsync -a --delete "$build_dir/source/test/content/" "$work/content/"
character="$work/source/models/characters/metahuman"
mkdir -p "$character"
cp "$body" "$character/metahuman-body.dna"
cp "$head" "$character/metahuman-head.dna"
cat >"$character/metahuman.metahuman.yaml" <<'EOF'
body: metahuman-body.dna
head: metahuman-head.dna
materials:
  head: face-skin
  body: face-skin
  eyeLeft: eye
  eyeRight: eye
  eyeshell: eye-occlusion
  eyeEdge: eye-tear-line
EOF
# One level: the generated ones are picked too coarse for a skinned face close up (J76's finding), and
# a MetaHuman's own levels wait on J77.
printf 'version: 1\nlod:\n  maxLevels: 1\n' >"$character/metahuman.metahuman.yaml.yaml"
cat >"$work/source/scene/metahuman.yaml" <<'EOF'
version: 3
entities:
  - id: sun
    transform:
      translation: [-6.0e10, 9.0e10, 8.0e10]
    sun:
      color: [1, 0.95, 0.88]
      intensity: 3.4
  - id: metahuman
    mesh:
      model: models/characters/metahuman/metahuman.glb
  - id: face
    transform:
      translation: [0, 1.6, 0]
  - id: middle
    transform:
      translation: [0, 0.9, 0]
  - id: camera
    camera:
      fov: 45
      near: 0.05
      active: true
      orbit:
        target: face
        distance: 0.7
        yaw: 0.4
        pitch: 0.05
        minDistance: 0.2
EOF
start="$(date +%s.%N)"
"$build_dir/source/tools/cook/jettison_cook" "$work/source" "$work/content" >"$out/cook.log" 2>&1 ||
	{ tail -n 20 "$out/cook.log" >&2; echo "metahuman-check: the cook refused it (log: $out/cook.log)" >&2; exit 1; }
end="$(date +%s.%N)"
grep -E 'warning|metahuman' "$out/cook.log" || true
echo "metahuman-check: cooked in $(awk -v a="$start" -v b="$end" 'BEGIN { printf "%.1f", b - a }') s, $(du -h "$work/content/models/characters/metahuman/metahuman.glb" | cut -f1) GLB"

scene="$work/content/scene/metahuman.yaml"
scripts/capture.sh --no-build "$out/whole.png" --content "$work/content" --scene "$scene" \
	--run "orbit 0.4 0.05 3.2 middle"
scripts/capture.sh --no-build "$out/face.png" --content "$work/content" --scene "$scene"
# jaw_open, the head's largest shape, moves 17,789 vertices up to 5 mm: a MetaHuman's correctives are
# small, its joints, which RigLogic moves (J81), making its expressions.
scripts/capture.sh --no-build "$out/face-shape.png" --content "$work/content" --scene "$scene" \
	--run "shape metahuman jaw_open 1"
echo "metahuman-check: jaw_open changes $(magick compare -metric AE "$out/face.png" "$out/face-shape.png" \
	/dev/null 2>&1 | cut -d' ' -f1) pixels of the face"
