#!/usr/bin/env bash
#
# Imports a MetaHuman as Unreal's MetaHuman export writes it (ExportManifest.json beside its body's and
# head's DNA, its maps and masks) into a cook source tree, under this repository's names
# (docs/coding-standards.md, "Content files"), with jq and ImageMagick from devenv:
#
#   scripts/import-metahuman.sh <export-dir> <source-dir>
#
# The manifest's metaHumanName, lower-cased, is <name>; the files the manifest lists are the ones read.
# It writes, under <source-dir>:
#   models/characters/<name>/<name>.metahuman.yaml, <name>-body.dna and <name>-head.dna;
#   textures/characters/<name>/<name>-<part>-<map>.png, as the table below maps them;
#   materials/characters/<name>/<name>-<part>.material.yaml, the mesh program over them, each bound to
#   its meshes by the .metahuman.yaml (docs/characters.md, "A MetaHuman from its DNA").
# The export has no maps for the eye's overlays, which Unreal shades procedurally: the eye shell
# takes a uniform shade of its own, and the eye edge the test content's eye-tear-line.
#
# Unreal's map              Ours                      How
# <Part>_Basecolor.png      <part>-color.png          as it is
# <Part>_Normal.png         <part>-normal.png         green flipped, Unreal's being green-down;
#                                                     Eyes_Normal is green-up already (measured on
#                                                     Betty's export, 2026-12-03)
# <Part>_SRMF.png           <part>-orm.png            roughness (green) and metallic (blue) where glTF's
#                                                     orm has them, occlusion white; its specular (red)
#                                                     and fuzz (alpha) are not read
# Eyes_Color.png            eye-color.png             as it is
# Eyelashes_Color.png       eyelashes-color.png       as it is, its alpha the lashes' cover
# The parts are Head as head and Body as body; Eyes as eye; Teeth as teeth; Eyelashes as eyelashes.
#
# Not imported, and named when present: the wrinkle normal maps (Head_Normal_Animated_WM<n>), the
# blood-flow colour maps (Head_Basecolor_Animated_CM<n>) and the wrinkle masks (Masks/), which want
# the wrinkle weights RigLogic gives (J81).
set -euo pipefail

if [[ $# -ne 2 ]]; then
	sed -n '2,32p' "$0" >&2
	exit 2
fi
export_dir=$(realpath "$1")
source_dir=$(realpath -m "$2")
manifest="$export_dir/ExportManifest.json"
[[ -f $manifest ]] || { echo "import-metahuman: $manifest is missing" >&2; exit 1; }

name=$(jq -r '.metaHumanName | ascii_downcase' "$manifest")
if [[ ! $name =~ ^[a-z0-9]+(-[a-z0-9]+)*$ ]]; then
	echo "import-metahuman: the name '$name' is not kebab-case" >&2
	exit 1
fi
maps_dir="$export_dir/$(jq -r '.folders.maps' "$manifest")"
listed=$(jq -r '.files.maps[]' "$manifest")

# Unreal's file, ours less <name>-, and how it is made.
table=(
	"Head_Basecolor.png head-color copy"
	"Head_Normal.png head-normal flip-green"
	"Head_SRMF.png head-orm orm"
	"Body_Basecolor.png body-color copy"
	"Body_Normal.png body-normal flip-green"
	"Body_SRMF.png body-orm orm"
	"Eyes_Color.png eye-color copy"
	"Eyes_Normal.png eye-normal copy"
	"Teeth_Color.png teeth-color copy"
	"Teeth_Normal.png teeth-normal flip-green"
	"Eyelashes_Color.png eyelashes-color copy"
)

models="$source_dir/models/characters/$name"
textures="$source_dir/textures/characters/$name"
materials="$source_dir/materials/characters/$name"
mkdir -p "$models" "$textures" "$materials"
cp "$export_dir/$(jq -r '.dna.body' "$manifest")" "$models/$name-body.dna"
cp "$export_dir/$(jq -r '.dna.head' "$manifest")" "$models/$name-head.dna"

mapped=()
for row in "${table[@]}"; do
	read -r unreal ours how <<<"$row"
	grep -qxF "$unreal" <<<"$listed" ||
		{ echo "import-metahuman: the manifest lists no $unreal" >&2; exit 1; }
	in="$maps_dir/$unreal"
	out="$textures/$name-$ours.png"
	case $how in
	copy) cp "$in" "$out" ;;
	flip-green) magick "$in" -alpha off -channel G -negate +channel "$out" ;;
	orm) magick "$in" -alpha off -channel R -evaluate set 100% +channel "$out" ;;
	esac
	mapped+=("$unreal")
done
skipped=$(jq -r '.files.maps[], .files.masks[]' "$manifest" | grep -vxF -f <(printf '%s\n' "${mapped[@]}") || true)
if [[ -n $skipped ]]; then
	echo "import-metahuman: not imported, wanting RigLogic's wrinkle weights (J81): $(tr '\n' ' ' <<<"$skipped")"
fi

# A material file: its name less <name>-, then its parameters and textures as YAML list items.
material() {
	local part=$1 parameters=$2 slots=$3
	{
		echo "# $name's $part, from Unreal's MetaHuman export, written by scripts/import-metahuman.sh."
		echo "version: 1"
		echo "program: mesh"
		echo "parameters:"
		printf '%s\n' "$parameters"
		if [[ -n $slots ]]; then
			echo "textures:"
			printf '%s\n' "$slots"
		fi
	} >"$materials/$name-$part.material.yaml"
}
slot() { printf '  - slot: %s\n    path: textures/characters/%s/%s-%s.png\n' "$1" "$name" "$name" "$2"; }

# Skin: the map's roughness as it is, and eye-lid's scattering (the test content's skin).
skin_parameters='  - name: metallicRoughness
    value: [1, 1, 0, 0]
  - name: skin
    value: [0.002, 0.0004, 0.0002, 1]'
for part in head body; do
	material "$part" "$skin_parameters" "$(slot baseColor "$part-color"; slot normal "$part-normal"; slot orm "$part-orm")"
done
# The eye as the test content's: wet, the cornea's IOR, an iris 6 mm in radius under a cornea 2.5 mm
# high, here 0.15 of the map (measured on Betty's), whose own limbal ring is painted.
material eye '  - name: metallicRoughness
    value: [0, 0.1, 0, 0]
  - name: ior
    value: [1.376, 0, 0, 0]
  - name: iris
    value: [0.15, 0.006, 0.0025, 0]
  - name: skin
    value: [0.001, 0.0002, 0.0001, 1]' "$(slot baseColor eye-color; slot normal eye-normal)"
material teeth '  - name: metallicRoughness
    value: [0, 0.3, 0, 0]' "$(slot baseColor teeth-color; slot normal teeth-normal)"
# Cards cut out of the map's alpha (J59a), both faces drawn: a cutoff low enough to keep the lashes'
# thinning tips, whose alpha falls well below a half.
material eyelashes '  - name: alphaTest
    value: [0.3, 0, 0, 0]
  - name: doubleSided
    value: [1, 0, 0, 0]' "$(slot baseColor eyelashes-color)"
# The eye's occlusion, a fifth of what is behind it covered in black, reflecting nothing: the test
# content's eye-occlusion paints its alpha for its own eye's texture coordinates, which MetaHuman's
# shell does not share, and covers the eye black.
material eyeshell '  - name: baseColor
    value: [0, 0, 0, 0.2]
  - name: specular
    value: [1, 1, 1, 0]
  - name: alphaBlend
    value: [1, 0, 0, 0]' ''

cat >"$models/$name.metahuman.yaml" <<EOF
# $name, from Unreal's MetaHuman export, written by scripts/import-metahuman.sh.
body: $name-body.dna
head: $name-head.dna
materials:
  head: $name-head
  body: $name-body
  eyeLeft: $name-eye
  eyeRight: $name-eye
  teeth: $name-teeth
  eyelashes: $name-eyelashes
  eyeshell: $name-eyeshell
  eyeEdge: eye-tear-line
EOF
echo "import-metahuman: $name imported into $source_dir"
