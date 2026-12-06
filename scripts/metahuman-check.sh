#!/usr/bin/env bash
#
# J76's check of a MetaHuman, outside the gate (docs/characters.md, "A MetaHuman from its DNA"): Unreal's
# MetaHuman export, from outside the repository, imported by scripts/import-metahuman.sh into a copy of
# the test content, cooked by jettison_cook and drawn by render_test on lavapipe under Xvfb
# (scripts/capture.sh): whole at rest, its face at rest, its face with a shape weighed, and its face
# driven by a clip of its rig's controls (J81, "RigLogic in the engine"), its grooms' cards beside it (J59b,
# "J59b. A MetaHuman's card hair"). No MetaHuman is committed; the
# frames and the cook's log go to the output directory.
#
#   scripts/metahuman-check.sh [--no-build] <export-dir> <out-dir>
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")/.."

preset="clang-headless"
build=1
if [ "${1:-}" = "--no-build" ]; then
	build=0
	shift
fi
if [ "$#" -ne 2 ]; then
	sed -n '2,8p' "$0" >&2
	exit 2
fi
export_dir="$(realpath "$1")"
out="$(realpath -m "$2")"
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
scripts/import-metahuman.sh "$export_dir" "$work/source"
name="$(jq -r '.metaHumanName | ascii_downcase' "$export_dir/ExportManifest.json")"
model="models/characters/$name/$name.glb"

# A clip of controls, keyed here as Blender would key them: the jaw half open, the brows raised, the
# mouth's corners up and the left eye shut, each from rest over a quarter of a second, then held to the
# clip's end at a second, past the half second capture.sh draws at (a clip loops).
cat >>"$work/source/models/characters/$name/$name.metahuman.yaml" <<'EOF'
clips:
  - name: talk
    tracks:
      - {control: CTRL_expressions.jawOpen, times: [0, 0.25, 1], values: [0, 0.5, 0.5]}
      - {control: CTRL_expressions.browRaiseInL, times: [0, 0.25, 1], values: [0, 1, 1]}
      - {control: CTRL_expressions.browRaiseInR, times: [0, 0.25, 1], values: [0, 1, 1]}
      - {control: CTRL_expressions.mouthCornerUpL, times: [0, 0.25, 1], values: [0, 1, 1]}
      - {control: CTRL_expressions.mouthCornerUpR, times: [0, 0.25, 1], values: [0, 1, 1]}
      - {control: CTRL_expressions.eyeBlinkL, times: [0, 0.25, 1], values: [0, 1, 1]}
EOF
sed "s|MODEL|$model|" >"$work/source/scene/metahuman.yaml" <<'EOF'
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
      model: MODEL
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
# The same, the MetaHuman playing the clip.
sed 's|^      model: .*|&\n    animation:\n      clip: talk|' "$work/source/scene/metahuman.yaml" \
	>"$work/source/scene/metahuman-clip.yaml"
# The grooms the import made models of (J59b), at the origin as the head is, in both scenes.
for groom in "$work/source/models/characters/$name/$name"-*.glb; do
	[ -e "$groom" ] || continue
	groom="$(basename "$groom" .glb)"
	printf '  - id: %s\n    mesh:\n      model: models/characters/%s/%s.glb\n' "$groom" "$name" "$groom" |
		tee -a "$work/source/scene/metahuman.yaml" >>"$work/source/scene/metahuman-clip.yaml"
done
start="$(date +%s.%N)"
"$build_dir/source/tools/cook/jettison_cook" "$work/source" "$work/content" >"$out/cook.log" 2>&1 ||
	{ tail -n 20 "$out/cook.log" >&2; echo "metahuman-check: the cook refused it (log: $out/cook.log)" >&2; exit 1; }
end="$(date +%s.%N)"
grep -E 'warning|metahuman' "$out/cook.log" || true
echo "metahuman-check: cooked in $(awk -v a="$start" -v b="$end" 'BEGIN { printf "%.1f", b - a }') s, $(du -h "$work/content/$model" | cut -f1) GLB"

scene="$work/content/scene/metahuman.yaml"
clip_scene="$work/content/scene/metahuman-clip.yaml"
scripts/capture.sh --no-build "$out/whole.png" --content "$work/content" --scene "$scene" \
	--run "orbit 0.4 0.05 3.2 middle"
scripts/capture.sh --no-build "$out/face.png" --content "$work/content" --scene "$scene"
# jaw_open, the head's largest shape, moves 17,789 vertices up to 5 mm: a MetaHuman's correctives are
# small, its joints, which RigLogic moves (J81), making its expressions.
scripts/capture.sh --no-build "$out/face-shape.png" --content "$work/content" --scene "$scene" \
	--run "shape metahuman jaw_open 1"
echo "metahuman-check: jaw_open changes $(magick compare -metric AE "$out/face.png" "$out/face-shape.png" \
	/dev/null 2>&1 | cut -d' ' -f1) pixels of the face"
scripts/capture.sh --no-build "$out/face-clip.png" --content "$work/content" --scene "$clip_scene"
echo "metahuman-check: the clip of controls changes $(magick compare -metric AE "$out/face.png" \
	"$out/face-clip.png" /dev/null 2>&1 | cut -d' ' -f1) pixels of the face"
