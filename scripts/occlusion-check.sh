#!/usr/bin/env bash
#
# Occlusion culling changes no pixel (docs/rendering.md, "Occlusion culling"): each frame drawn with it
# and without it on lavapipe, offscreen, and the two compared byte for byte.
#
#   scripts/occlusion-check.sh [--preset NAME] [--no-build] [name...]
#
# The names are the reference views' (source/test/frames/views.txt), and flight: the interior bench
# (scene/interior.yaml) with ambient occlusion, a frame at a time from the run's first, the camera
# turning and moving every frame and cut to another place every eighth, and the bulkhead that hides half
# the scene gone and back between one frame and the next. With no name, all of them but the views with
# meshlets forced off, which it has no part in. The frames are kept in build/<preset>/occlusion, one run
# after another: lavapipe takes every core it is given.
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")/.."
# shellcheck source=lib/headless.sh
source scripts/lib/headless.sh

preset="clang-headless"
build=1
while [ "$#" -gt 0 ]; do
	case "$1" in
	--preset) preset="$2"; shift 2 ;;
	--no-build) build=0; shift ;;
	-h | --help) sed -n '2,15p' "$0"; exit 0 ;;
	*) break ;;
	esac
done
build_dir="build/$preset"
content="$PWD/$build_dir/source/test/content"
if [ "$build" -eq 1 ]; then
	cmake --preset "$preset" >/dev/null
	cmake --build --preset "$preset" --target render_test ground >/dev/null
fi
headless_use_lavapipe "" || exit 1
out_dir="$PWD/$build_dir/occlusion"
flight_frames=64

# <on or off> <name> [render_test's arguments...]: the run's frames in out_dir/<on or off>.
draw() {
	local switch="$1" name="$2"
	shift 2
	local program="$build_dir/source/test/render_test"
	if [ "${1:-}" = "--ground" ]; then
		program="$build_dir/source/samples/ground/ground"
		shift
	fi
	local user log="$out_dir/$switch/$name.log" status=0
	user="$(mktemp -d "${TMPDIR:-/tmp}/jettison-occlusion-user.XXXXXX")"
	env -u DISPLAY -u WAYLAND_DISPLAY LP_NATIVE_VECTOR_WIDTH=256 "$program" --offscreen --window 960x540 \
		--no-sound --user-dir "$user" --frame-step 0.0166666666666667 --after-frames 30 \
		--screenshot "$out_dir/$switch/$name.png" --run "fade_in 0" --run "occlusion_culling $switch" "$@" \
		>"$log" 2>&1 || status=$?
	rm -rf "$user"
	if [ "$status" -ne 0 ] || [ -n "$(headless_validation_issues "$log")" ]; then
		echo "occlusion-check: $name, $switch: the run failed or the validation layer complained ($log)" >&2
		return 1
	fi
}

# The flight's console lines for one run, its frames beside its last.
flight_lines() {
	local frame switch="$1"
	flight=(--scene "$content/scene/interior.yaml" --ambient-occlusion)
	while read -r frame line; do
		flight+=(--run "@$frame $line")
	done < <(awk -v frames="$flight_frames" -v out="$out_dir/$switch" 'BEGIN {
		for (frame = 1; frame <= frames; ++frame) {
			cut = int((frame - 1) / 8) % 4
			step = (frame - 1) % 8
			# Down the corridor, out of its far end, over the habs, and among the rocks.
			if (cut == 0) printf "%d orbit %f 0.02 %f corridor-2\n", frame, 0.04 + step * 0.05, 7.5 - step * 0.6
			if (cut == 1) printf "%d orbit %f 0.05 %f corridor-4\n", frame, 3.0 + step * 0.04, 4 + step
			if (cut == 2) printf "%d orbit %f 0.35 %f hab-port\n", frame, 0.8 + step * 0.12, 30 - step * 1.5
			if (cut == 3) printf "%d orbit %f 0.1 %f rock-07\n", frame, step * 0.3, 20 + step * 4
			if (frame % 5 == 0) printf "%d layer effects %s\n", frame, frame % 10 == 0 ? "on" : "off"
			printf "%d screenshot %s/flight-%03d.png\n", frame, out, frame
		}
	}')
}

declare -A view_args
names=()
while read -r name rest; do
	[[ -z "$name" || "$name" == \#* ]] && continue
	view_args[$name]="$rest"
	[[ " $rest " == *" --no-meshlets "* ]] || names+=("$name")
done <source/test/frames/views.txt
names+=(flight)
[ "$#" -eq 0 ] || names=("$@")
for name in "${names[@]}"; do
	[ "$name" = flight ] || [ -n "${view_args[$name]:-}" ] || { echo "occlusion-check: no view $name" >&2; exit 2; }
done

rm -rf "$out_dir"
mkdir -p "$out_dir/on" "$out_dir/off"
status=0
for name in "${names[@]}"; do
	if [ "$name" = flight ]; then
		{ flight_lines on && draw on flight "${flight[@]}" && flight_lines off && draw off flight "${flight[@]}"; } || status=1
		continue
	fi
	# As scripts/capture.sh reads a view's arguments.
	view="${view_args[$name]//\$CONTENT/$content}"
	read -r -a args <<<"${view//\$PWD/$PWD}"
	args=("${args[@]//|/ }")
	{ draw on "$name" "${args[@]}" && draw off "$name" "${args[@]}"; } || status=1
done
frames=0
for on in "$out_dir"/on/*.png; do
	frames=$((frames + 1))
	if ! cmp -s "$on" "$out_dir/off/${on##*/}"; then
		echo "occlusion-check: ${on##*/} is not the frame drawn without it" >&2
		status=1
	fi
done
if [ "$status" -eq 0 ]; then
	echo "occlusion-check: PASS ($frames frames the same to the byte)"
else
	echo "occlusion-check: FAIL (of $frames frames; see $out_dir)" >&2
fi
exit "$status"
