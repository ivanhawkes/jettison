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

# An ordinary radius is written to a tenth of a micrometre.
ordinary_radius() {
	grep -A1 'name: skin' "$work/out-ordinary/materials/characters/test/test-head.material.yaml" |
		grep -q 'value: \[0.002, 0.0004, 0.0002, 1\]'
}
printf 'version: 1\nsubsurfaceProfile: {meanFreePathColor: [1, 0.2, 0.1], meanFreePathDistance: 0.002}\nhair: {melanin: 0.967, redness: 0.514}\n' \
	>"$sidecar"
run "$export_dir" "$work/out-ordinary"
check "an ordinary radius is written" ordinary_radius
exit $((failures > 0))
