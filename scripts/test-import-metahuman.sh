#!/usr/bin/env bash
#
# Checks scripts/import-metahuman.sh against a fixture export of one-pixel maps, outside the gate: a
# directory name ending in a newline beside its plain sibling, a sidecar with a key given twice and
# another whose scattering radius no 32-bit float holds. Prints one line a case; exits 1 if any fails.
#
#   scripts/test-import-metahuman.sh
# shellcheck disable=SC2329  # the checks' functions are run by check, indirectly
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")/.."

script=scripts/import-metahuman.sh
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
failures=0
check() { # check <description> <command...>: the command succeeds
	local description=$1
	shift
	if "$@"; then echo "ok: $description"; else echo "FAILED: $description"; failures=$((failures + 1)); fi
}

# The maps and masks the script's tables name, one pixel each.
magick -size 1x1 xc:white "$work/pixel.png"
mapfile -t map_names < <(sed -nE 's/^\t"([^ ]+\.png) .*"$/\1/p' "$script")
mapfile -t mask_names < <(sed -n '/^masks=(/,/)$/p' "$script" | grep -oE 'wm[0-9]+_msk_[0-9]+' |
	sed -E 's/^(.*)$/head_\1.tga/')
list() { printf '%s\n' "$@" | jq -R . | jq -sc .; }
export_dir="$work/export"
mkdir -p "$export_dir/Maps" "$export_dir/Masks"
for name in "${map_names[@]}"; do cp "$work/pixel.png" "$export_dir/Maps/$name"; done
for name in "${mask_names[@]}"; do magick "$work/pixel.png" "$export_dir/Masks/$name"; done
echo plain >"$export_dir/body.dna"
echo plain >"$export_dir/head.dna"
cat >"$export_dir/ExportManifest.json" <<EOF
{"metaHumanName": "Test", "folders": {"maps": "Maps", "masks": "Masks"},
 "files": {"maps": $(list "${map_names[@]}"), "masks": $(list "${mask_names[@]}")},
 "dna": {"head": "head.dna", "body": "body.dna"}}
EOF
run() { "$script" "$@" >"$work/log" 2>&1; }

# An export whose name ends in a newline, its own body DNA, beside the plain one.
body_is() { [[ $(cat "$1/models/characters/test/test-body.dna") == "$2" ]]; }
cp -r "$export_dir" "$work/export"$'\n'
echo intended >"$work/export"$'\n'/body.dna
run "$work/export"$'\n' "$work/out-export"
check "an export ending in a newline is the one imported" body_is "$work/out-export" intended

# A source tree whose name ends in a newline, beside the plain one: written there, not in the plain one.
written_only_to_newline() { [[ -d $work/out$'\n'/models && ! -e $work/out/models ]]; }
mkdir "$work/out"
run "$export_dir" "$work/out"$'\n'
check "a source tree ending in a newline is the one written" written_only_to_newline

# A sidecar is refused before anything is written.
sidecar="$export_dir/test.unreal.yaml"
refused() { # refused <sidecar text>
	printf '%s' "$1" >"$sidecar"
	rm -rf "$work/out-refused"
	! run "$export_dir" "$work/out-refused" && [[ ! -e $work/out-refused ]]
}
check "a key twice at the root" refused $'version: 1\nhead: {srmfAlpha: a}\nhead: {srmfAlpha: b}\n'
check "a key twice in a section, a bad value first" refused \
	$'version: 1\nsubsurfaceProfile:\n  asset: {typo: foo}\n  asset: valid\n'
check "a radius past a 32-bit float" refused \
	$'version: 1\nsubsurfaceProfile: {meanFreePathColor: [1, 0.5, 0.25], meanFreePathDistance: 1e40}\n'
check "a melanin above 1" refused $'version: 1\nhair: {melanin: 1.5}\n'
check "a lobe mix above 1" refused $'version: 1\nsubsurfaceProfile: {lobeMix: 1.5}\n'
check "a lobe's roughness not a number" refused $'version: 1\nsubsurfaceProfile: {roughness0: rough}\n'

# A mean free path is written as the root-mean-square distance light travels, 6.8831 times it at a white
# albedo and 4.0520 at a half, to a tenth of a micrometre; with the lobes, and the scatter map the sidecar
# names for the head, the body having none.
ordinary_radius() {
	grep -A1 'name: skin' "$work/out-ordinary/materials/characters/test/test-head.material.yaml" |
		grep -q 'value: \[0.0137662, 0.0016208, 0.0013766, 1\]' &&
		grep -q 'value: \[0.8, 1.1, 0.5, 0\]' "$work/out-ordinary/materials/characters/test/test-head.material.yaml" &&
		grep -q 'slot: skin$' "$work/out-ordinary/materials/characters/test/test-head.material.yaml" &&
		! grep -q 'slot: skin$' "$work/out-ordinary/materials/characters/test/test-body.material.yaml" &&
		[[ -f $work/out-ordinary/textures/characters/test/test-head-scatter-mask.png ]]
}
printf 'version: 1\nsubsurfaceProfile: {meanFreePathColor: [1, 0.2, 0.1], meanFreePathDistance: 0.002, surfaceAlbedo: [1, 0.5, 1], roughness0: 0.8, roughness1: 1.1, lobeMix: 0.5, extinctionScale: 6, normalScale: 0.3, scatteringDistribution: 0.5, ior: 1.55}\nhair: {melanin: 0.967, redness: 0.514}\nmaps: {headScatter: scatter.png}\n' \
	>"$sidecar"
magick "$work/pixel.png" "$export_dir/scatter.png"
run "$export_dir" "$work/out-ordinary"
check "an ordinary radius is written" ordinary_radius

# Grooms (J59b): one with cards, a glTF binary of a mesh with two sets and Unreal's placeholder
# material, and one with none.
mkdir -p "$export_dir/Unreal/Grooms/Hair_Test"
python3 -I -c '
import json, struct, sys
text = json.dumps({"asset": {"version": "2.0"}, "materials": [{"name": "WorldGridMaterial"}],
    "images": [{"uri": "grid.png"}], "textures": [{"source": 0}],
    "meshes": [{"primitives": [{"attributes": {"POSITION": 0, "TEXCOORD_0": 1, "TEXCOORD_1": 2},
        "material": 0}]}]}).encode()
text += b" " * (-len(text) % 4)
open(sys.argv[1], "wb").write(struct.pack("<IIIII", 0x46546C67, 2, 20 + len(text), len(text), 0x4E4F534A) + text)
' "$export_dir/Unreal/Grooms/Hair_Test/Hair_Test_LOD0.glb"
magick "$work/pixel.png" "$export_dir/Unreal/Grooms/Hair_Test/Hair_Test_CardsAtlas_Attribute.png"
magick "$work/pixel.png" "$export_dir/Unreal/Grooms/Hair_Test/Hair_Test_CardsAtlas_Tangent.png"
grooms() { # grooms <the card level's mesh> [more of the material's scalars, as JSON members]
	cat >"$export_dir/Unreal/Grooms/GroomManifest.json" <<EOF
{"grooms": [
 {"asset": "/Game/Grooms/Hair_Test.Hair_Test", "materials": [],
  "cards": [{"level": 0, "mesh": "$1", "layout": "LAYOUT2",
   "textures": ["Hair_Test/Hair_Test_CardsAtlas_Tangent.png", "Hair_Test/Hair_Test_CardsAtlas_Attribute.png", null]}],
  "components": [{"materials": [{"slot": "MI_Hair", "scalars": {"hairMelanin": 0.967, "hairRedness": 0.514${2:+, $2}}}]}]},
 {"asset": "/Game/Grooms/Lashes_Test.Lashes_Test", "cards": [], "materials": []}]}
EOF
}
grooms Hair_Test/Hair_Test_LOD0.glb
run "$export_dir" "$work/out-grooms"
groom_imported() {
	local out=$work/out-grooms
	local material=$out/materials/characters/test/test-hair-test.material.yaml
	# M_hair_v4's colour of melanin 0.967 and redness 0.514 with no variation, MetaHuman's roughness, the
	# hair variant with M_hair_v4's R (twice its greatest Specular, 0.375), its clip and soft coverage,
	# and the strands' colour, roughness and direction maps.
	grep -q 'value: \[0.01254[0-9]*, 0.0001589[0-9]*, 2.0[0-9]*e-06, 1\]' "$material" &&
		grep -q 'value: \[0.75, 1, 0.2, 0\]' "$material" && grep -q 'value: \[0.33, 2, 0, 0\]' "$material" &&
		grep -q 'value: \[0, 0.37, 0, 0\]' "$material" && grep -q 'name: hair$' "$material" &&
		[[ -f $out/textures/characters/test/test-hair-test-orm.png &&
			-f $out/textures/characters/test/test-hair-test-strands-mask.png ]] &&
		grep -q 'uvSets: \[unique, root\]' "$out/models/characters/test/test-hair-test.glb.yaml" &&
		grep -q '"materials":\[{"name":"test-hair-test"}\]' "$out/models/characters/test/test-hair-test.glb" &&
		! grep -q '"images"' "$out/models/characters/test/test-hair-test.glb" &&
		[[ -f $out/textures/characters/test/test-hair-test-color.png && ! -e $out/models/characters/test/test-lashes-test.glb ]] &&
		grep -q 'groom lashes-test not imported: it has no cards' "$work/log"
}
check "a groom's cards are imported and one with none skipped" groom_imported
grooms ../body.dna
groom_refused() { ! run "$export_dir" "$work/out-groom-refused" && [[ ! -e $work/out-groom-refused ]]; }
check "a groom's mesh outside Grooms is refused" groom_refused
grooms Hair_Test/Hair_Test_LOD0.glb '"Spec0": 1.5'
check "a specular weight above 1" groom_refused
exit $((failures > 0))
