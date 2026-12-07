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
fail() {
	echo "import-metahuman: $1" >&2
	exit 1
}
# Both directories read NUL-delimited, so their exact names are kept: a command substitution would
# strip a trailing newline, and the sibling without it would be the one imported from or into.
export_dir=
IFS= read -r -d '' export_dir < <(realpath -z -- "$1" 2>/dev/null) || true
[[ -n $export_dir ]] || fail "$1 does not exist"
source_dir=
IFS= read -r -d '' source_dir < <(realpath -mz -- "$2" 2>/dev/null) || true
[[ -n $source_dir ]] || fail "$2 cannot be resolved"
manifest="$export_dir/ExportManifest.json"
[[ -f $manifest ]] || fail "$manifest is missing"

# The manifest read whole before anything is written: its name kebab-case, its folders and its DNA's
# paths relative paths, its lists lists of names. A path or name is refused if it has a control character
# (a trailing newline would be stripped by the command substitutions that read it, so the importer would
# copy another file from the one named), a ".." component, or is absolute: checked here, on the
# manifest's own text, before realpath normalises anything away.
problems=$(jq -r '
	def at($path): try getpath($path) catch null;
	def text: type == "string" and length > 0 and (test("[[:cntrl:]]") | not);
	def relative: text and (startswith("/") | not) and (split("/") | all(. != ".."));
	def names: type == "array" and all(.[]; relative);
	if type != "object" then "it is not a JSON object" else
		[(if (at(["metaHumanName"]) | strings | ascii_downcase | test("\\A[a-z0-9]+(-[a-z0-9]+)*\\z")) // false
			then empty else "metaHumanName is not kebab-case" end),
		 (at(["folders", "maps"]) | if relative then empty else "folders.maps is not a relative path" end),
		 (at(["folders", "masks"]) | if relative then empty else "folders.masks is not a relative path" end),
		 (at(["dna", "body"]) | if relative then empty else "dna.body is not a relative path" end),
		 (at(["dna", "head"]) | if relative then empty else "dna.head is not a relative path" end),
		 (at(["files", "maps"]) | if names then empty else "files.maps is not a list of relative paths" end),
		 (at(["files", "masks"]) | if names then empty else "files.masks is not a list of relative paths" end)]
		| join("; ")
	end' "$manifest" 2>&1) || fail "$manifest: $problems"
[[ -z $problems ]] || fail "$manifest: $problems"
name=$(jq -r '.metaHumanName | ascii_downcase' "$manifest")

# What Unreal keeps in .uasset files and the export leaves out, typed by hand into <name>.unreal.yaml
# beside the manifest (docs/characters.md, "Unreal's values beside an export"). Optional; an empty value
# is not given. Read with yq; a key it does not know is refused, so a typo is not silently ignored.
sidecar="$export_dir/$name.unreal.yaml"
# Each key it may have, at each depth, and the kind of value it takes: a key not here is refused, and a
# map where a leaf belongs, or a leaf where a map does. A key is an exact name, so one with a dot in it
# is not the nested one. The skin's, the teeth's and the eyes' Subsurface Profiles have the same keys.
profile_schema='{"asset": "string", "meanFreePathColor": "color", "meanFreePathDistance": "distance",
	"worldUnitScale": "number", "surfaceAlbedo": "color", "transmissionTintColor": "color",
	"roughness0": "number", "roughness1": "number", "lobeMix": "unit", "extinctionScale": "number",
	"distanceScale": "number", "normalScale": "number", "scatteringDistribution": "number", "ior": "number"}'
sidecar_schema='{"version": "version",
	"subsurfaceProfile": '$profile_schema',
	"teethProfile": '$profile_schema',
	"eyeProfile": '$profile_schema',
	"head": {"srmfAlpha": "string"},
	"hair": {"melanin": "unit", "redness": "unit"}, "brows": {"melanin": "unit", "redness": "unit"},
	"eyes": {"ior": "number", "refractionDepthScale": "number", "corneaSize": "number",
		"corneaRoughness": "number", "irisConcavityPower": "number", "irisConcavityScale": "number",
		"irisMaskSoftness": "number", "irisMaskOffset": "number", "irisScale": "number",
		"irisNormalStrength": "number", "scleraNormalStrength": "number", "pupilDilation": "number",
		"pupilFeatherStrength": "number", "pupilFeatherSoftness": "number",
		"pupilFunnelNormalStrength": "number", "cornealLimbusSize": "number",
		"cornealLimbusSoftness": "number", "cornealLimbusDensity": "number", "cornealLimbusColor": "color",
		"limbalRingSize": "number", "limbalRingSoftness": "number", "limbalRingColor": "color",
		"scleraTransmissionSpread": "number", "scleraTransmissionColor": "color",
		"causticsCompensationDepth": "number", "causticsCompensationFresnelExponent": "number",
		"causticsCompensationBasecolorMultiply": "number"},
	"eyeOcclusion": {"blurSize": "number", "outerBlurRadius": "number", "outerBlurHardness": "number",
		"innerBlurHardness": "number", "innerBlurRadius": "number", "topBlurHardness": "number",
		"topBlurRadius": "number", "bottomBlurHardness": "number", "bottomBlurRadius": "number",
		"outerBlurBorderRadius": "number", "outerBlurBorderHardness": "number",
		"innerBlurBorderHardness": "number", "innerBlurBorderRadius": "number",
		"topBlurBorderHardness": "number", "topBlurBorderRadius": "number",
		"bottomBlurBorderHardness": "number", "bottomBlurBorderRadius": "number",
		"outerShadowRadius": "number", "outerShadowHardness": "number", "innerShadowHardness": "number",
		"innerShadowRadius": "number", "topShadowHardness": "number", "topShadowRadius": "number",
		"bottomShadowHardness": "number", "bottomShadowRadius": "number",
		"outerShadowBorderRadius": "number", "outerShadowBorderHardness": "number",
		"innerShadowBorderHardness": "number", "innerShadowBorderRadius": "number",
		"topShadowBorderHardness": "number", "topShadowBorderRadius": "number",
		"bottomShadowBorderHardness": "number", "bottomShadowBorderRadius": "number",
		"shadowMultiply": "number", "blurColor": "color", "shadowTint": "color"},
	"tearLine": {"metallic": "number", "fadeStart": "number", "fadeEnd": "number", "opacity": "number",
		"depthOffset": "number"},
	"teeth": {"mouthOcclusionAmount": "number", "dimReflectionsInfluence": "number",
		"dimReflectionsRange": "number"},
	"lashes": {"melanin": "unit", "redness": "unit", "roughness": "unit", "specular": "unit"},
	"bodyMicroDetail": {"tiling": "number", "normalStrength": "number", "roughness": "number",
		"cavitySpecular": "number"},
	"maps": {"headScatter": "string", "bodyScatter": "string", "headBentNormalOcclusion": "string",
		"microNormal": "string", "microCavity": "string", "bodyMicroMask": "string", "irisColor": "string",
		"irisNormal": "string", "leftScleraColor": "string", "rightScleraColor": "string",
		"scleraNormal": "string", "eyeNormal": "string", "eyeMidPlane": "string", "tearNormal": "string",
		"teethSrm": "string", "eyeMidPlaneScale": "number"}}'
# The test content's scattering radii, in metres, where the sidecar gives none; to a tenth of a micrometre.
skin_radius="0.002, 0.0004, 0.0002"
# The tint on the light through the skin where the sidecar gives one; white, the material's default, else.
skin_tint=
# The largest finite 32-bit float: the material's parameters are read at that width, and refuse a value
# past it.
float_max=3.4028234663852886e38
if [[ -f $sidecar ]]; then
	sidecar_error() { fail "$sidecar: $1"; }
	sidecar_json=$(yq -o=json -I=0 '.' "$sidecar" 2>&1) || sidecar_error "it is not YAML: $sidecar_json"
	# A key given twice in one map, at any depth: JSON keeps the last of them, so the one before would
	# go unchecked, whatever it held.
	duplicated=$(yq '[.. | select(tag == "!!map") | keys | length != (unique | length)] | any' "$sidecar")
	[[ $duplicated == false ]] || sidecar_error "a map gives a key twice"

	# Each value it gives is checked as the kind it is, on its own and whatever else is given: a colour is
	# an array of three numbers from 0 to 1, a distance a number above 0, a scale a number, a name a string,
	# a hair material's melanin or redness, or the mix of the skin's two highlights, a number from 0 to 1.
	problems=$(jq -r --argjson schema "$sidecar_schema" '
		def unit: type == "number" and . >= 0 and . <= 1;
		def wants: {string: "a string", color: "three numbers from 0 to 1",
			distance: "one number above 0", number: "a number", unit: "a number from 0 to 1"};
		def fits($kind):
			if $kind == "string" then type == "string"
			elif $kind == "color" then type == "array" and length == 3 and all(.[]; unit)
			elif $kind == "distance" then type == "number" and . > 0
			elif $kind == "number" then type == "number"
			elif $kind == "unit" then unit
			else . == 1 end;
		def problems($schema; $path):
			if . == null then empty
			elif ($schema | type) == "string" then
				if fits($schema) then empty else "\($path | join(".")) wants \(wants[$schema])" end
			elif type != "object" then "\($path | join(".")) is not a map"
			else to_entries[] | .key as $key
				| if $schema | has($key) then .value | problems($schema[$key]; $path + [$key])
				  else "key it does not know: \(($path + [$key]) | map(@json) | join("."))" end
			end;
		if type != "object" then "it is not a map"
		elif .version != 1 then "its version is not 1"
		else [problems($schema; [])] | join("; ") end' <<<"${sidecar_json:-null}" 2>&1) || sidecar_error "$problems"
	[[ -z $problems ]] || sidecar_error "$problems"
	color=$(jq -c '.subsurfaceProfile.meanFreePathColor' <<<"$sidecar_json")
	distance=$(jq -c '.subsurfaceProfile.meanFreePathDistance' <<<"$sidecar_json")
	if [[ $color != null && $distance != null ]]; then
		# Unreal's mean free path, its colour times its distance (typed in metres, converted from
		# Unreal's centimetres by hand), is the radius Blender's subsurface gives the skin
		# (docs/rendering.md, "Skin").
		skin_radius=$(jq -r --argjson d "$distance" --argjson max "$float_max" '
			map(. * $d * 1e7 | round / 1e7) | if all(.[]; . <= $max) then join(", ") else empty end' <<<"$color")
		[[ -n $skin_radius ]] || sidecar_error "its scattering radii do not fit a 32-bit float"
		echo "import-metahuman: the skin's scattering radii from $sidecar: [$skin_radius] m"
	fi
	# The tint on the light the skin lets through (docs/rendering.md, "Light through skin"), as the
	# Subsurface Profile's Transmission Tint Color.
	tint=$(jq -c '.subsurfaceProfile.transmissionTintColor' <<<"$sidecar_json")
	if [[ $tint != null ]]; then
		skin_tint=$(jq -r 'join(", ")' <<<"$tint")
		echo "import-metahuman: the light through the skin tinted [$skin_tint] from $sidecar"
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
# to 3 and 9, map 1 slots 4 to 6, map 2 slots 7 to 9 (wrinkleMapMasks' bits, below).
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

# Every input resolved under the export before anything is written: the manifest lists the maps and
# the masks the tables below need, and each file it leads to, and each folder and DNA it names, exists
# as that kind and, symlinks followed, lies inside the export, so a path with a ".." or a link out is
# refused, and an export the importer does not know leaves the source tree as it was.
resolve() {
	# NUL-delimited, so the exact path is kept: a command substitution would strip the newline from a
	# link's target, and the file checked and copied would be another's.
	resolved=
	IFS= read -r -d '' resolved < <(realpath -ez -- "$export_dir/$1" 2>/dev/null) || true
	[[ -n $resolved ]] || fail "the manifest names $1, which does not exist"
	[[ $resolved == "$export_dir"/* ]] || fail "the manifest names $1, which is outside the export"
	case $2 in
	file) [[ -f $resolved ]] || fail "the manifest names $1, which is not a file" ;;
	dir) [[ -d $resolved ]] || fail "the manifest names $1, which is not a folder" ;;
	esac
}
needed_maps=()
for row in "${table[@]}"; do
	read -r unreal _ <<<"$row"
	needed_maps+=("$unreal")
done
needed_masks=()
for slot in "${!masks[@]}"; do
	needed_masks+=("head_${masks[$slot]}.tga")
done
missing=$(jq -r --argjson maps "$(jq -nc '$ARGS.positional' --args "${needed_maps[@]}")" \
	--argjson masks "$(jq -nc '$ARGS.positional' --args "${needed_masks[@]}")" '
	def lacks($need; $have): [$need[] | select(. as $n | $have | any(. == $n) | not)];
	[(lacks($maps; .files.maps) | map("no " + .)), (lacks($masks; .files.masks) | map("no mask " + .))]
	| flatten | join(", ")' "$manifest")
[[ -z $missing ]] || fail "the manifest lists $missing"
maps_folder=$(jq -r '.folders.maps' "$manifest")
masks_folder=$(jq -r '.folders.masks' "$manifest")
resolve "$maps_folder" dir
resolve "$masks_folder" dir
declare -A input
for unreal in "${needed_maps[@]}"; do
	resolve "$maps_folder/$unreal" file
	input[$unreal]=$resolved
done
for unreal in "${needed_masks[@]}"; do
	resolve "$masks_folder/$unreal" file
	input[$unreal]=$resolved
done
resolve "$(jq -r '.dna.body' "$manifest")" file
body_dna=$resolved
resolve "$(jq -r '.dna.head' "$manifest")" file
head_dna=$resolved

# A MetaHuman's grooms as cards (J59b), where source/tools/unreal/export-grooms.py wrote
# Unreal/Grooms/GroomManifest.json into the export: each groom with cards is a model of its finest card
# level, <name>-<groom>.glb, sitting on the head as exported; cut out of its Attribute atlas's red, the cards'
# coverage in Unreal's LAYOUT2 (read on Betty's atlases, 2026-12-06); coloured by the melanin and redness
# of the material its Blueprint's groom component uses, else its own. A groom with no cards, or another
# layout, is named and skipped.
# shortcut: the finest card level alone, not simplified, and unskinned, so brows stay put as the face
# moves; import the levels as authored levels and bind the cards to the head's joints when a game
# draws a MetaHuman at a distance or animates her face.
groom_names=()
groom_sets=()
groom_atlases=()
groom_tangents=()
groom_hair=()
# M_hair_v4's opacity mask clip (its OpacityMaskClipValue, read from the asset 2026-12-06).
hair_clip=0.33
groom_work=$(mktemp -d)
trap 'rm -rf "$groom_work"' EXIT
if [[ -e $export_dir/Unreal/Grooms/GroomManifest.json ]]; then
	resolve Unreal/Grooms/GroomManifest.json file
	# A row a groom: groom or skip, its name, and the finest level's mesh and atlases, and its material's
	# melanin, redness, HairRoughness (else MetaHuman's 0.37), MelaninVariationFine and
	# RoughnessVariation (else none), which the bake below makes its maps of, and Spec0, Spec1, SpecEdge,
	# SpecFront, OpacityNear and OpacityPowNear (else M_hair_v4's 0.45, 0.75, 0.5, 0.5, 2 and 0.5), which
	# its material and its coverage take; or why it is skipped.
	rows=$(jq -r '
		def relative: type == "string" and length > 0 and (test("[[:cntrl:]]") | not)
			and (startswith("/") | not) and (split("/") | all(. != ".."));
		def unit: type == "number" and . >= 0 and . <= 1;
		def hair: [(.components // [])[].materials[]?.scalars, (.materials // [])[].scalars]
			| map(select(.hairMelanin? != null)) | first // null;
		def amount: type == "number" and . >= 0 and . <= 4;
		def scale: type == "number" and . > 0 and . <= 16;
		if (.grooms | type) != "array" then error("grooms is not a list") else .grooms[]
		| (.asset | tostring | split(".") | last | ascii_downcase | gsub("_"; "-")) as $groom
		| if ($groom | test("\\A[a-z0-9]+(-[a-z0-9]+)*\\z") | not) then error("\(.asset) gives no kebab-case name")
		  elif (.cards // []) == [] then ["skip", $groom, "it has no cards"]
		  else (.cards | min_by(.level)) as $card | hair as $h
		  | if $card.layout != "LAYOUT2" then ["skip", $groom, "its cards are \($card.layout), not LAYOUT2"]
		    elif ($card.mesh | relative | not) or ($card.textures[0] | relative | not)
		      or ($card.textures[1] | relative | not) then
		      error("\($groom)'"'"'s finest cards name no relative mesh and atlases")
		    elif $h == null then ["skip", $groom, "no material gives its melanin"]
		    elif ($h.hairMelanin | unit | not) or ($h.hairRedness | unit | not) then
		      error("\($groom)'"'"'s melanin and redness are not numbers from 0 to 1")
		    elif ($h.HairRoughness != null) and ($h.HairRoughness | unit | not) then
		      error("\($groom)'"'"'s HairRoughness is not a number from 0 to 1")
		    elif [$h.MelaninVariationFine, $h.RoughnessVariation] | map(. == null or amount) | all | not
		    then error("\($groom)'"'"'s variations are not numbers from 0 to 4")
		    elif [$h.Spec0, $h.Spec1, $h.SpecEdge, $h.SpecFront] | map(. == null or unit) | all | not
		    then error("\($groom)'"'"'s specular weights are not numbers from 0 to 1")
		    elif [$h.OpacityNear, $h.OpacityPowNear] | map(. == null or scale) | all | not
		    then error("\($groom)'"'"'s opacity curve is not of numbers from 0 to 16")
		    else ["groom", $groom, $card.mesh, $card.textures[1], $card.textures[0]]
		      + ([$h.hairMelanin, $h.hairRedness, $h.HairRoughness // 0.37, $h.MelaninVariationFine // 0,
		        $h.RoughnessVariation // 0, $h.Spec0 // 0.45, $h.Spec1 // 0.75, $h.SpecEdge // 0.5,
		        $h.SpecFront // 0.5, $h.OpacityNear // 2, $h.OpacityPowNear // 0.5] | map(tostring)) end
		  end
		| join("\t") end' "$resolved" 2>&1) || fail "Unreal/Grooms/GroomManifest.json: $rows"
	while IFS=$'\t' read -r kind groom mesh atlas tangents melanin redness roughness variations; do
		case $kind in
		skip) echo "import-metahuman: groom $groom not imported: $mesh" ;;
		groom)
			resolve "Unreal/Grooms/$mesh" file
			# Unreal's placeholder material, and the textures only it reads, give way to one material
			# named for the library (docs/rendering.md, "The material library"); prints its sets.
			sets=$(python3 -I - "$resolved" "$groom_work/${#groom_names[@]}.glb" "$name-$groom" <<'EOF'
import json, struct, sys
source, target, material = sys.argv[1:4]
data = open(source, "rb").read()
magic, version, _ = struct.unpack_from("<III", data, 0)
length, kind = struct.unpack_from("<II", data, 12)
if magic != 0x46546C67 or version != 2 or kind != 0x4E4F534A:
    sys.exit(f"{source} is not a binary glTF 2")
gltf = json.loads(data[20:20 + length])
rest = data[20 + length:]
gltf["materials"] = [{"name": material}]
for key in ("textures", "images", "samplers"):
    gltf.pop(key, None)
primitives = [p for mesh in gltf.get("meshes", []) for p in mesh["primitives"]]
for primitive in primitives:
    primitive["material"] = 0
text = json.dumps(gltf, separators=(",", ":")).encode()
text += b" " * (-len(text) % 4)
header = struct.pack("<III", magic, version, 20 + len(text) + len(rest)) + struct.pack("<II", len(text), kind)
open(target, "wb").write(header + text + rest)
print(max((sum(k.startswith("TEXCOORD_") for k in p["attributes"]) for p in primitives), default=0))
EOF
			) || fail "Unreal/Grooms/$mesh: $sets"
			[[ $sets -le 2 ]] || fail "Unreal/Grooms/$mesh has $sets texture coordinate sets, past the atlas's and the root's"
			resolve "Unreal/Grooms/$atlas" file
			groom_atlases+=("$resolved")
			resolve "Unreal/Grooms/$tangents" file
			groom_tangents+=("$resolved")
			groom_names+=("$groom")
			groom_hair+=("$melanin $redness $roughness $variations")
			groom_sets+=("$sets")
			;;
		esac
	done <<<"$rows"
fi

models="$source_dir/models/characters/$name"
textures="$source_dir/textures/characters/$name"
materials="$source_dir/materials/characters/$name"
mkdir -p "$models" "$textures" "$materials"
cp -- "$body_dna" "$models/$name-body.dna"
cp -- "$head_dna" "$models/$name-head.dna"

for row in "${table[@]}"; do
	read -r unreal ours how <<<"$row"
	in=${input[$unreal]}
	out="$textures/$name-$ours.png"
	case $how in
	copy) cp -- "$in" "$out" ;;
	flip-green) magick "$in" -alpha off -channel G -negate +channel "$out" ;;
	orm) magick "$in" -alpha off -channel R -evaluate set 100% +channel "$out" ;;
	esac
done
mask_slots=""
for slot in "${!masks[@]}"; do
	unreal=${needed_masks[$slot]}
	ours=$(sed -E 's/^(wm[0-9]+)_msk_0*([0-9]+)$/head-\1-\2-mask/' <<<"${masks[$slot]}")
	magick "${input[$unreal]}" "$textures/$name-$ours.png"
	mask_slots+="$(printf '  - slot: wrinkleMask%s\n    path: textures/characters/%s/%s-%s.png' \
		"$slot" "$name" "$name" "$ours")"$'\n'
done
skipped=$(jq -r --argjson mapped "$(jq -nc '$ARGS.positional' --args "${needed_maps[@]}" "${needed_masks[@]}")" \
	'(.files.maps + .files.masks) - $mapped | join(" ")' "$manifest")
if [[ -n $skipped ]]; then
	echo "import-metahuman: not imported, the table naming none: $skipped"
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
if [[ -n $skin_tint ]]; then
	skin_parameters+="
  - name: skinTint
    value: [$skin_tint, 0]"
fi
material body "$skin_parameters" "$(slot baseColor body-color; slot normal body-normal; slot orm body-orm)"
material head "$skin_parameters
  - name: wrinkleMapMasks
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
for i in "${!groom_names[@]}"; do
	groom=${groom_names[$i]}
	cp -- "$groom_work/$i.glb" "$models/$name-$groom.glb"
	# One level: the cards are their own levels, which the cook's simplifier would fold.
	{
		echo "# $name's $groom, from Unreal's export, written by scripts/import-metahuman.sh."
		echo "version: 1"
		echo "lod: {maxLevels: 1}"
		[[ ${groom_sets[$i]} -lt 2 ]] || echo "uvSets: [unique, root]"
	} >"$models/$name-$groom.glb.yaml"
	# The strands' colours and roughnesses, from the Attribute atlas: its red the cards' coverage, its
	# green how deep in the card a strand lies, its blue a seed a strand (read on Betty's, 2026-12-06).
	# The colour is the hair's as Unreal makes it from the melanin and redness (docs/metahuman-shading.md,
	# "Hair cards"): Chiang et al.'s (2016) colour of an absorption at their roughness 0.3, the absorption
	# by Unreal's own eumelanin and pheomelanin coefficients, so a MetaHuman's melanin shows the colour it
	# does there. Each strand's absorption is the hair's times e to the MelaninVariationFine times its
	# seed less a half, and its roughness the hair's times e to the RoughnessVariation times another of
	# its seed's less a half: the map holds each over the palest strand's or the smoothest's, which the
	# material's parameters hold, so an 8-bit map keeps a near-black hair's steps; a strand deep in the
	# card is a little occluded. Prints the base colour and the roughness.
	read -r width height < <(magick identify -format '%w %h\n' "${groom_atlases[$i]}")
	magick "${groom_atlases[$i]}" -depth 8 "rgb:$groom_work/attribute.rgb"
	read -r -a hair <<<"${groom_hair[$i]}"
	parameters=$(python3 -I - "$groom_work" "$width" "$height" "${hair[@]}" <<'EOF'
import math, sys
import numpy as np
work, width, height = sys.argv[1], int(sys.argv[2]), int(sys.argv[3])
melanin, redness, roughness, melanin_variation, roughness_variation = map(float, sys.argv[4:9])
spec0, spec1, spec_edge, spec_front, opacity_scale, opacity_power = map(float, sys.argv[9:15])
# Chiang et al.'s factor from an absorption to its colour at their roughness 0.3, and Unreal's
# absorption by eumelanin and by pheomelanin, by colour.
b = 0.3
chiang = 5.969 - 0.215 * b + 2.532 * b**2 - 10.73 * b**3 + 5.574 * b**4 + 0.245 * b**5
eumelanin = np.array([0.506, 0.841, 1.653])
pheomelanin = np.array([0.343, 0.733, 1.924])
# How much a strand deep in the card is occluded, and the step to a seed for the roughness that
# does not follow the colour's.
depth_occlusion = 0.5
seed_spread = 7.31
amount = -math.log(max(1.0 - melanin, 1e-4))
absorption = amount * ((1.0 - redness) * eumelanin + redness * pheomelanin)
atlas = np.fromfile(f"{work}/attribute.rgb", dtype=np.uint8).reshape(height, width, 3) / 255.0
coverage, depth, seed = atlas[..., 0], atlas[..., 1], atlas[..., 2]
def colour(scale):
    return np.exp(-np.sqrt(absorption * scale[..., None]) * chiang)
palest = colour(np.array(math.exp(-0.5 * melanin_variation)))
strands = colour(np.exp(melanin_variation * (seed - 0.5)))
ratio = np.where(palest > 0.0, strands / np.maximum(palest, 1e-30), 1.0).clip(0.0, 1.0)
srgb = np.where(ratio <= 0.0031308, ratio * 12.92, 1.055 * ratio ** (1 / 2.4) - 0.055)
# Unreal keeps a card's pixel where its opacity, the coverage scaled and raised by the material's
# curve, passes M_hair_v4's clip (hair_clip), dithered under temporal AA, which ours is not yet (J59d).
opacity = np.clip((coverage * opacity_scale) ** opacity_power, 0.0, 1.0)
rgba = np.dstack([srgb, opacity]) * 255.0
np.rint(rgba).astype(np.uint8).tofile(f"{work}/color.rgba")
roughest = roughness * math.exp(0.5 * roughness_variation)
roughnesses = roughness * np.exp(roughness_variation * ((seed * seed_spread) % 1.0 - 0.5))
# R's weight: Unreal's is twice the material's Specular, which M_hair_v4 makes a strand's lerp from
# Spec1 to Spec0 by its seed times one from SpecEdge to SpecFront across the card (their mean, here):
# the orm map's blue holds a strand's over the greatest, which the material's parameter holds.
across = 0.5 * (spec_edge + spec_front)
weights = spec1 + (spec0 - spec1) * seed
greatest = max(spec0, spec1, 1e-6)
reflection = 2.0 * greatest * across
orm = np.dstack([1.0 - depth_occlusion * depth, roughnesses / roughest, weights / greatest]) * 255.0
np.rint(orm).astype(np.uint8).tofile(f"{work}/orm.rgb")
print(", ".join(f"{c:.6g}" for c in palest), f"{roughest:.6g}", f"{reflection:.6g}", sep="\t")
EOF
	) || fail "Unreal/Grooms: $groom's maps: $parameters"
	IFS=$'\t' read -r color roughest reflection <<<"$parameters"
	magick -size "${width}x$height" -depth 8 "rgba:$groom_work/color.rgba" "PNG32:$textures/$name-$groom-color.png"
	magick -size "${width}x$height" -depth 8 "rgb:$groom_work/orm.rgb" "PNG24:$textures/$name-$groom-orm.png"
	# The strands' directions as Unreal's Tangent atlas holds them, linear ("mask" is the map word that
	# says so): rgb the direction in the card's tangent space, alpha the way from root to tip, unread.
	magick "${groom_tangents[$i]}" "PNG32:$textures/$name-$groom-strands-mask.png"
	# Hair as M_hair_v4 shades it on desktop: R by its Specular, the strongest strand's (the orm map's
	# blue weighs each), TT whole, and no light among the strands, its Scatter (Metallic) left
	# unconnected; cut at its clip.
	material "$groom" "  - name: baseColor
    value: [$color, 1]
  - name: metallicRoughness
    value: [0, $roughest, 0, 0]
  - name: hair
    value: [$reflection, 1, 0, 0]
  - name: alphaTest
    value: [$hair_clip, 0, 0, 0]
  - name: doubleSided
    value: [1, 0, 0, 0]" "$(slot baseColor "$groom-color"; slot orm "$groom-orm"; slot hairTangent "$groom-strands-mask")"
	echo "import-metahuman: groom $groom imported, its palest strand [$color], its roughest $roughest, R $reflection"
done
echo "import-metahuman: $name imported into $source_dir"
