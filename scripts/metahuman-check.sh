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
# Where the export directory holds Unreal's values of the face's rig, <name>.rig-evaluation.json, it
# first checks the engine's RigLogic against them (J81d, scripts/metahuman-rig-check.py).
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
	sed -n '2,12p' "$0" >&2
	exit 2
fi
export_dir="$(realpath "$1")"
out="$(realpath -m "$2")"
build_dir="build/$preset"
if [ "$build" -eq 1 ]; then
	cmake --preset "$preset" >/dev/null 2>&1
	scripts/heavy.sh cmake --build --preset "$preset" --target render_test jettison_cook jettison_test_content control_rig_dump \
		>/dev/null
fi

# The test content's sources, and, the first time, its cooked tree, whose record lets the cook skip all
# but the MetaHuman; after that the output's own, so the cook skips what of her has not changed (12
# minutes the first time, with Betty).
work="$out/work"
mkdir -p "$work"
rsync -a --delete "$build_dir/source/test/content-source/" "$work/source/"
[ -d "$work/content" ] || rsync -a "$build_dir/source/test/content/" "$work/content/"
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

unreal_values="$export_dir/$name.rig-evaluation.json"
if [ -e "$unreal_values" ]; then
	scripts/metahuman-rig-check.py "$build_dir/source/test/control_rig_dump" "$work/content/$model" \
		"$work/content/${model%.glb}.head.rig" "$unreal_values"
fi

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

# The views source/tools/unreal/capture-comparison.py renders in Unreal, to compare with its frames
# (docs/metahuman-shading.md, "Comparing with Unreal"): placed from the midpoint of her eyes, read from
# the cooked model's FACIAL_L_Eye and FACIAL_R_Eye, the camera 0.72 m in front, 5 cm to her right and 2 cm
# down, looking straight back, 21.62 degrees high; the sun of 8.6, from her right and front at 45 degrees
# level (key) or from straight behind her (back); no sky, no bloom and no tonemap (view linear). Keep the numbers as that script's.
eyes="$(python3 -I - "$work/content/$model" <<'EOF'
import json, struct, sys
import numpy as np
data = open(sys.argv[1], "rb").read()
gltf = json.loads(data[20:20 + struct.unpack_from("<I", data, 12)[0]])
nodes = gltf["nodes"]
parent = {child: i for i, node in enumerate(nodes) for child in node.get("children", [])}
def local(node):
    x, y, z, w = node.get("rotation", [0, 0, 0, 1])
    rotation = np.array([[1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
                         [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
                         [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)]])
    matrix = np.eye(4)
    matrix[:3, :3] = rotation * np.array(node.get("scale", [1, 1, 1]))
    matrix[:3, 3] = node.get("translation", [0, 0, 0])
    return matrix
def world(i):
    matrix = local(nodes[i])
    while i in parent:
        i = parent[i]
        matrix = local(nodes[i]) @ matrix
    return matrix[:3, 3]
index = {node.get("name"): i for i, node in enumerate(nodes)}
print(*((world(index["FACIAL_L_Eye"]) + world(index["FACIAL_R_Eye"])) / 2))
EOF
)" || { echo "metahuman-check: no eye joints in $model" >&2; exit 1; }
read -r eye_x eye_y eye_z <<<"$eyes"
for view in key back; do
	case $view in
	key) sun="[-7.07e10, 0, 7.07e10]" ;;
	back) sun="[0, 0, -1.0e11]" ;;
	esac
	{
		printf 'version: 3\nentities:\n  - id: sun\n    transform:\n      translation: %s\n' "$sun"
		printf '    sun:\n      color: [1, 1, 1]\n      intensity: 8.6\n'
		printf '  - id: metahuman\n    mesh:\n      model: %s\n' "$model"
		awk -v x="$eye_x" -v y="$eye_y" -v z="$eye_z" 'BEGIN {
			printf "  - id: camera\n    camera:\n      position: [%.4f, %.4f, %.4f]\n", x - 0.05, y - 0.02, z + 0.72
			printf "      rotation: [0, 0, 0]\n      fov: 21.62\n      near: 0.02\n      active: true\n" }'
		for groom in "$work/content/models/characters/$name/$name"-*.glb; do
			[ -e "$groom" ] || continue
			groom="$(basename "$groom" .glb)"
			printf '  - id: %s\n    mesh:\n      model: models/characters/%s/%s.glb\n' "$groom" "$name" "$groom"
		done
	} >"$work/content/scene/compare-$view.yaml"
	scripts/capture.sh --no-build --window 1920x1080 "$out/compare-$view.png" --content "$work/content" \
		--scene "$work/content/scene/compare-$view.yaml" --bloom 0 --run "view linear"
done
