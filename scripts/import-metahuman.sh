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
# Head_Normal_Animated_WM<n>.png  head-wrinkle<n>-normal.png  green flipped, as Head_Normal's
# Head_Basecolor_Animated_CM<n>.png  head-wrinkle<n>-color.png  as it is
# Masks/head_wm<f>_msk_<k>.tga  head-wm<f>-<k>-mask.png   as it is, a PNG
# The parts are Head as head and Body as body; Eyes as eye; Teeth as teeth; Eyelashes as eyelashes.
#
# The wrinkle maps (WM<n>) and their blood-flow colour maps (CM<n>) are the head's whole normal and
# colour maps at an expression; the head's material reads them with the masks, wrinkle map n-1 reading
# masks wm<n> and, for n 1 and 3, wm13 (docs/characters.md, "Wrinkle maps"). The masks' channels are
# the regions RigLogic's animated maps weigh, head_wm<n>_normal.head_wm<f>_<region>, each family's
# regions in their names' order from the first mask's red, the left side's before the right's (read
# from the channels' centroids on Betty's masks, 2026-12-03); the .metahuman.yaml lists them so for the
# head's meshes. A colour map's own animated maps (head_cm<n>_color.*) weigh as its wrinkle map's do
# (Betty's DNA gives each the same conditions), so the engine reads none of them.
set -euo pipefail

if [[ $# -ne 2 ]]; then
	sed -n '2,41p' "$0" >&2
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

# What Unreal keeps in .uasset files and the export leaves out, typed by hand into <name>.unreal.yaml
# beside the manifest (docs/characters.md, "Unreal's values beside an export"). Optional; an empty value
# is not given. Read with yq; a key it does not know is refused, so a typo is not silently ignored.
sidecar="$export_dir/$name.unreal.yaml"
known_keys='["version","subsurfaceProfile","head","subsurfaceProfile.asset","subsurfaceProfile.meanFreePathColor","subsurfaceProfile.meanFreePathDistance","subsurfaceProfile.worldUnitScale","subsurfaceProfile.surfaceAlbedo","subsurfaceProfile.transmissionTintColor","head.srmfAlpha"]'
# The test content's scattering radii, in metres, where the sidecar gives none; to a tenth of a micrometre.
skin_radius="0.002, 0.0004, 0.0002"
if [[ -f $sidecar ]]; then
	sidecar_error() { echo "import-metahuman: $sidecar: $1" >&2; exit 1; }
	[[ $(yq '.version' "$sidecar") == 1 ]] || sidecar_error "its version is not 1"
	unknown=$(yq -o=json '.' "$sidecar" | jq -r --argjson known "$known_keys" \
		'[paths | select(length <= 2) | map(tostring) | join(".")] - $known | .[]')
	[[ -z $unknown ]] || sidecar_error "keys it does not know: $(tr '\n' ' ' <<<"$unknown")"
	color=$(yq -o=json -I=0 '.subsurfaceProfile.meanFreePathColor' "$sidecar")
	distance=$(yq '.subsurfaceProfile.meanFreePathDistance' "$sidecar")
	if [[ $color != null && $distance != null ]]; then
		# Unreal's mean free path, its colour times its distance (typed in metres, converted from
		# Unreal's centimetres by hand), is the radius Blender's subsurface gives the skin
		# (docs/rendering.md, "Skin").
		skin_radius=$(jq -r --argjson d "$distance" 'if (length == 3 and all(type == "number" and . >= 0 and . <= 1))
			and ($d | type == "number" and . > 0) then map(. * $d * 1e7 | round / 1e7) | join(", ")
			else error("meanFreePathColor wants three numbers from 0 to 1, meanFreePathDistance one above 0") end' \
			<<<"$color" 2>&1) || sidecar_error "$skin_radius"
		echo "import-metahuman: the skin's scattering radii from $sidecar: [$skin_radius] m"
	fi
fi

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
	"Head_Normal_Animated_WM1.png head-wrinkle1-normal flip-green"
	"Head_Normal_Animated_WM2.png head-wrinkle2-normal flip-green"
	"Head_Normal_Animated_WM3.png head-wrinkle3-normal flip-green"
	"Head_Basecolor_Animated_CM1.png head-wrinkle1-color copy"
	"Head_Basecolor_Animated_CM2.png head-wrinkle2-color copy"
	"Head_Basecolor_Animated_CM3.png head-wrinkle3-color copy"
)

# The masks in the head material's slots, wrinkleMask0 to wrinkleMask9: wrinkle map 0 reads slots 0
# to 3 and 9, map 1 slots 4 to 6, map 2 slots 7 to 9 (wrinkleMasks' bits, below).
masks=(wm1_msk_01 wm1_msk_02 wm1_msk_03 wm1_msk_04 wm2_msk_01 wm2_msk_02 wm2_msk_03 wm3_msk_01
	wm3_msk_02 wm13_msk_01)
mask_bits="[527, 112, 896, 0]"
# The head's wrinkle regions, four a mask in the order the maps read them, '' a channel no region
# uses: map 0's masks, 1 to 4 of wm1 and wm13's, map 1's, wm2's, and map 2's, wm3's and wm13's.
wm1=head_wm1_normal
wm2=head_wm2_normal
wm3=head_wm3_normal
regions=(
	"$wm1.head_wm1_blink_L" "$wm1.head_wm1_blink_R"
	"$wm1.head_wm1_browsRaiseInner_L" "$wm1.head_wm1_browsRaiseInner_R"
	"$wm1.head_wm1_browsRaiseOuter_L" "$wm1.head_wm1_browsRaiseOuter_R"
	"$wm1.head_wm1_chinRaise_L" "$wm1.head_wm1_chinRaise_R"
	"$wm1.head_wm1_jawOpen" "$wm1.head_wm1_purse_DL" "$wm1.head_wm1_purse_DR" "$wm1.head_wm1_purse_UL"
	"$wm1.head_wm1_purse_UR" "$wm1.head_wm1_squintInner_L" "$wm1.head_wm1_squintInner_R" ""
	"$wm1.head_wm13_lips_DL" "$wm1.head_wm13_lips_DR" "$wm1.head_wm13_lips_UL" "$wm1.head_wm13_lips_UR"
	"$wm2.head_wm2_browsDown_L" "$wm2.head_wm2_browsDown_R"
	"$wm2.head_wm2_browsLateral_L" "$wm2.head_wm2_browsLateral_R"
	"$wm2.head_wm2_mouthStretch_L" "$wm2.head_wm2_mouthStretch_R"
	"$wm2.head_wm2_neckStretch_L" "$wm2.head_wm2_neckStretch_R"
	"$wm2.head_wm2_noseWrinkler_L" "$wm2.head_wm2_noseWrinkler_R" "" ""
	"$wm3.head_wm3_cheekRaiseInner_L" "$wm3.head_wm3_cheekRaiseInner_R"
	"$wm3.head_wm3_cheekRaiseOuter_L" "$wm3.head_wm3_cheekRaiseOuter_R"
	"$wm3.head_wm3_cheekRaiseUpper_L" "$wm3.head_wm3_cheekRaiseUpper_R"
	"$wm3.head_wm3_smile_L" "$wm3.head_wm3_smile_R"
	"$wm3.head_wm13_lips_DL" "$wm3.head_wm13_lips_DR" "$wm3.head_wm13_lips_UL" "$wm3.head_wm13_lips_UR"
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
masks_dir="$export_dir/$(jq -r '.folders.masks' "$manifest")"
listed_masks=$(jq -r '.files.masks[]' "$manifest")
mask_slots=""
for slot in "${!masks[@]}"; do
	unreal="head_${masks[$slot]}.tga"
	grep -qxF "$unreal" <<<"$listed_masks" ||
		{ echo "import-metahuman: the manifest lists no mask $unreal" >&2; exit 1; }
	ours=$(sed -E 's/^(wm[0-9]+)_msk_0*([0-9]+)$/head-\1-\2-mask/' <<<"${masks[$slot]}")
	magick "$masks_dir/$unreal" "$textures/$name-$ours.png"
	mask_slots+="$(printf '  - slot: wrinkleMask%s\n    path: textures/characters/%s/%s-%s.png' \
		"$slot" "$name" "$name" "$ours")"$'\n'
	mapped+=("$unreal")
done
skipped=$(jq -r '.files.maps[], .files.masks[]' "$manifest" | grep -vxF -f <(printf '%s\n' "${mapped[@]}") || true)
if [[ -n $skipped ]]; then
	echo "import-metahuman: not imported, the table naming none: $(tr '\n' ' ' <<<"$skipped")"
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

# Skin: the map's roughness as it is, and the scattering the sidecar gives, else the test content's.
skin_parameters="  - name: metallicRoughness
    value: [1, 1, 0, 0]
  - name: skin
    value: [$skin_radius, 1]"
material body "$skin_parameters" "$(slot baseColor body-color; slot normal body-normal; slot orm body-orm)"
material head "$skin_parameters
  - name: wrinkleMasks
    value: $mask_bits" "$(slot baseColor head-color; slot normal head-normal; slot orm head-orm
	for n in 1 2 3; do
		slot "wrinkle$((n - 1))" "head-wrinkle$n-normal"
		slot "wrinkleColor$((n - 1))" "head-wrinkle$n-color"
	done
	printf '%s' "$mask_slots")"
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
wrinkleRegions:
  head:
$(printf "    - '%s'\n" "${regions[@]}")
EOF
echo "import-metahuman: $name imported into $source_dir"
