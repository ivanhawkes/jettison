#!/usr/bin/env bash
#
# Frames of render_test, or of the ground sample, each written from inside its frame loop
# (--screenshot) on lavapipe under Xvfb, with the clocks moved a fixed step a frame and held while
# anything loads (--frame-step), so a view captured twice on one machine is the same to the byte.
#
#   scripts/capture.sh [options] <out.png> [render_test arguments...]   one frame
#   scripts/capture.sh [options] --references [--update] [name...]      the reference frames
#
# The reference frames are the views source/test/frames/views.txt lists, one a line: a name, then
# render_test's arguments, a | standing for a space within one and $CONTENT for the test content the
# tree cooked (build/<preset>/source/test/content); a view whose arguments start with
# --ground runs the ground sample instead, with the rest. Each view is captured and compared
# with source/test/frames/<name>.png, and the run fails if any pixel differs by more than 2%
# (another machine's lavapipe rounds a little differently), or if the validation layer reported
# anything; the frames and their differences are kept in the build tree. A capture is the same
# frame on any load (docs/build-and-gates.md, "Reference frames"), so a pixel past the fuzz is a
# change: one in a thousand, the allowance until 2026-11-18, hid stale references of up to 112.
# --update writes the references instead, and is how a change that is meant to change a frame
# records it. Names after --references take those views alone.
#
# With --gpu the views are drawn on that card with no display, to try its driver on every scene and
# setting they have: what fails a view is its run, the validation layer or VIEW_SECONDS gone by, and
# nothing is compared, since a card rounds otherwise than lavapipe. CARD_VIEWS at once and none after
# one that failed: a card that hung could take each one's whole time.
#
# Options:
#  --preset NAME   CMake preset to build and run (default: clang-debug)
#  --ground        Run the ground sample (source/samples/ground) in place of render_test, for a
#                  frame of a game's world: its bodies, say (the console's bodies on)
#  --no-build      Run the tree as it is
#  --window WxH    The frame's size (default: 960x540)
#  --frames N      Frames drawn with nothing loading before the one captured (default: 30)
#  --icd PATH      Pin an ICD manifest instead of finding lavapipe
#  --gpu NAME      With --references: part of the name of the card to try the views on
#  --beside-card   With --references: leave the cores and memory a run with --gpu takes beside this one
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")/.."
# shellcheck source=lib/headless.sh
source scripts/lib/headless.sh
# shellcheck source=lib/memory.sh
source scripts/lib/memory.sh

preset="clang-debug"
build=1
window="960x540"
frames=30
icd=""
gpu=""
# The longest one view may take on a card before it is stopped as hung: many times what the slowest does.
VIEW_SECONDS=300
# How many are drawn at once on a card: each is a core's work, reading textures and making programs, and
# little of the card's.
CARD_VIEWS=3
beside_card=0
# Where a run on a card keeps the pipelines its views have made.
pipelines=""
references=0
update=0
program="test/render_test"
while [ "$#" -gt 0 ]; do
	case "$1" in
	--preset) preset="$2"; shift 2 ;;
	--ground) program="samples/ground/ground"; shift ;;
	--no-build) build=0; shift ;;
	--window) window="$2"; shift 2 ;;
	--frames) frames="$2"; shift 2 ;;
	--icd) icd="$2"; shift 2 ;;
	--gpu) gpu="$2"; shift 2 ;;
	--beside-card) beside_card=1; shift ;;
	--references) references=1; shift ;;
	--update) update=1; shift ;;
	-h | --help) sed -n '2,36p' "$0"; exit 0 ;;
	*) break ;;
	esac
done
if [ "$references" -eq 0 ] && [ "$#" -lt 1 ]; then
	sed -n '2,36p' "$0" >&2
	exit 2
fi
if [ -n "$gpu" ] && { [ "$references" -eq 0 ] || [ "$update" -eq 1 ]; }; then
	echo "capture: --gpu tries the --references on a card, and writes none" >&2
	exit 2
fi

build_dir="build/$preset"
executable="$build_dir/source/$program"
ground="$build_dir/source/samples/ground/ground"
# The reference views run either program.
programs=("$executable")
[ "$references" -eq 0 ] || programs=("$build_dir/source/test/render_test" "$ground")
if [ "$build" -eq 1 ]; then
	targets=()
	for path in "${programs[@]}"; do
		targets+=("$(basename "$path")")
	done
	cmake --preset "$preset" >/dev/null
	cmake --build --preset "$preset" --target "${targets[@]}" >/dev/null
fi
for path in "${programs[@]}"; do
	[ -x "$path" ] || { echo "capture: no executable at $path" >&2; exit 1; }
done
if [ -z "$gpu" ]; then
	headless_use_lavapipe "$icd" || exit 1
	# The screen holds the window whole, though nothing reads the screen: the frame is the swapchain's.
	headless_start_xvfb "1920x1080x24" || exit 1
fi

# <program> <out.png> <log> [its arguments...]: one frame, its output in the log. The run's user
# directory is its own and empty, so no one's settings or saves are in the frame.
capture() {
	local program="$1" out="$2" log="$3"
	shift 3
	local user status=0
	user="$(mktemp -d "${TMPDIR:-/tmp}/jettison-capture-user.XXXXXX")"
	# On a card each view takes the pipelines the ones before it made: a driver's compiler is most of a view.
	[ -z "$pipelines" ] || cp -r "$pipelines" "$user/cache"
	# llvmpipe's vector width pinned to what it picks here, so a runner with wider vectors compiles
	# the same shaders. Nothing fades in (docs/rendering.md, "Fading in what loads late"), unless a
	# view's own --run sets a fade after this one.
	local device=(env LP_NATIVE_VECTOR_WIDTH=256 "$program")
	[ -z "$gpu" ] || device=(timeout --kill-after=10 "$VIEW_SECONDS" env -u DISPLAY -u WAYLAND_DISPLAY "$program"
		--offscreen --gpu "$gpu")
	"${device[@]}" --window "$window" --no-sound --user-dir "$user" \
		--frame-step 0.0166666666666667 --after-frames "$frames" --screenshot "$out" --run "fade_in 0" "$@" \
		>"$log" 2>&1 || status=$?
	if [ -n "$pipelines" ] && [ "$status" -eq 0 ]; then
		local made kept
		for made in "$user"/cache/pipelines-*.cache; do
			# The largest is kept, having most, and moved in whole, since other views read it.
			kept="$pipelines/$(basename "$made")"
			if [ "$(stat -c %s "$made")" -gt "$(stat -c %s "$kept" 2>/dev/null || echo 0)" ]; then
				cp "$made" "$pipelines-$BASHPID"
				mv "$pipelines-$BASHPID" "$kept"
			fi
		done
	fi
	rm -rf "$user"
	[ -z "$gpu" ] || [ "$status" -eq 0 ] || touch "$(dirname "$out")/failed"
	return "$status"
}

if [ "$references" -eq 0 ]; then
	out="$(realpath -m "$1")"
	shift
	log="$(mktemp "${TMPDIR:-/tmp}/jettison-capture.XXXXXX")"
	if ! capture "$executable" "$out" "$log" "$@"; then
		tail -n 20 "$log" >&2
		echo "capture: $(basename "$executable") failed (log: $log)" >&2
		exit 1
	fi
	issues="$(headless_validation_issues "$log")"
	[ -z "$issues" ] || { echo "$issues" >&2; echo "capture: the validation layer reported the above" >&2; exit 1; }
	echo "capture: $out"
	exit 0
fi

frames_dir="source/test/frames"
out_dir="$build_dir/frames${gpu:+-gpu}"
mkdir -p "$out_dir"
if [ -n "$gpu" ]; then
	# Made anew each run, so that every program is given to the driver once.
	pipelines="$out_dir/pipelines"
	rm -rf "$pipelines"
	mkdir "$pipelines"
fi
names=()
declare -A view_args
while read -r name rest; do
	[[ -z "$name" || "$name" == \#* ]] && continue
	view_args[$name]="$rest"
	if [ "$#" -eq 0 ] || [[ " $* " == *" $name "* ]]; then
		names+=("$name")
	fi
done <"$frames_dir/views.txt"
[ "${#names[@]}" -gt 0 ] || { echo "capture: no view of those names in $frames_dir/views.txt" >&2; exit 2; }

# A view a core at once, on the one display: a run spends most of its start-up transcoding the
# planet's maps on one thread. Not all of them, and one run at a time on the machine, whatever
# JETTISON_HEAVY_HELD says: many a view holds four gigabytes and one held nearly six (2027-01-02, when
# a gate of every view was killed, at three allowed each), and two lanes' runs of every view together
# took all of the machine's memory (2026-12-24). So no more at once than the memory that is free holds,
# whatever is asked. Locked after the Xvfb started, so one left running does not hold the lock.
view_kib=$((5 * 1024 * 1024))
# One drawn on a card holds less, up to 1.4 GB (2026-12-30).
card_view_kib=$((3 * 1024 * 1024 / 2))
lock="${XDG_CACHE_HOME:-$HOME/.cache}/jettison/references.lock"
mkdir -p "$(dirname "$lock")"
exec 8>>"$lock"
# The few views on a card are no such load, and do not wait with the card held.
if [ -z "$gpu" ] && ! flock -n 8; then
	echo "capture: waiting for $lock, held by another run of the reference views" >&2
	flock 8
fi
jobs="${CTEST_PARALLEL_LEVEL:-$(nproc)}"
free="$(free_kib)"
each_kib="$view_kib"
if [ -n "$gpu" ]; then
	each_kib="$card_view_kib"
	room=$((free / card_view_kib))
	[ "$room" -le "$CARD_VIEWS" ] || room="$CARD_VIEWS"
else
	if [ "$beside_card" -eq 1 ]; then
		jobs=$((jobs - CARD_VIEWS))
		free=$((free - CARD_VIEWS * card_view_kib))
	fi
	room=$((free / view_kib))
fi
[ "$jobs" -le "$room" ] || jobs="$room"
[ "$jobs" -ge 1 ] || jobs=1
echo "capture: ${#names[@]} views, $jobs at once"
rm -f "$out_dir/failed"
# The views that fail, for a gate to draw again (scripts/ci.sh): all of them until they are gone through.
printf '%s\n' "${names[@]}" >"$out_dir/undone"
undone=()
# On lavapipe one job more than the views: the Xvfb.
others=1
[ -z "$gpu" ] || others=0
pids=()
for name in "${names[@]}"; do
	# Nor is another begun while there is no room for it, what else runs having grown since; one always goes on.
	while running="$(jobs -rp | wc -l)"; [ "$running" -ge $((jobs + others)) ] ||
		{ [ "$running" -gt "$others" ] && [ "$(free_kib)" -lt "$each_kib" ]; }; do sleep 0.1; done
	[ -z "$gpu" ] || [ ! -e "$out_dir/failed" ] || break
	# The arguments are words, with $CONTENT standing for the cooked test content, $PWD for the
	# repository and | for a space within one (a console line given to --run).
	view="${view_args[$name]//\$CONTENT/$PWD/$build_dir/source/test/content}"
	read -r -a args <<<"${view//\$PWD/$PWD}"
	args=("${args[@]//|/ }")
	program="$build_dir/source/test/render_test"
	if [ "${args[0]:-}" = "--ground" ]; then
		program="$ground"
		args=("${args[@]:1}")
	fi
	# What a debug view's colours mean is not written on a picture that is compared.
	capture "$program" "$PWD/$out_dir/$name.png" "$out_dir/$name.log" "${args[@]}" --run "view key off" &
	pids+=($!)
done
status=0
for index in "${!pids[@]}"; do
	name="${names[$index]}"
	failed=0
	wait "${pids[$index]}" || failed=$?
	if [ "$failed" -ne 0 ]; then
		tail -n 20 "$out_dir/$name.log" >&2
		[ "$failed" -ne 124 ] || echo "capture: $name: stopped after $VIEW_SECONDS s, as hung" >&2
		echo "capture: $name: the program failed (exit $failed, log: $out_dir/$name.log): ${view_args[$name]}" >&2
		status=1 undone+=("$name")
		continue
	fi
	issues="$(headless_validation_issues "$out_dir/$name.log")"
	if [ -n "$issues" ]; then
		echo "$issues" | head -n 10 >&2
		echo "capture: $name: the validation layer reported the above" >&2
		status=1 undone+=("$name")
		continue
	fi
	if [ -n "$gpu" ]; then
		echo "capture: $name: drawn"
		continue
	fi
	if [ "$update" -eq 1 ]; then
		cp "$out_dir/$name.png" "$frames_dir/$name.png"
		echo "capture: $name: reference written"
		continue
	fi
	if [ ! -f "$frames_dir/$name.png" ]; then
		echo "capture: $name: no reference (scripts/capture.sh --references --update $name)" >&2
		status=1 undone+=("$name")
		continue
	fi
	allowed=0
	differing="$(magick compare -metric AE -fuzz 2% "$frames_dir/$name.png" "$out_dir/$name.png" \
		"$out_dir/$name-diff.png" 2>&1 >/dev/null || true)"
	differing="${differing%% *}"
	# ImageMagick 7.1.2's AE adds up how far each pixel past the fuzz differs ("2.14118"), and does not
	# count them: any at all is over none, so it is rounded up. The picture shows how many.
	if [[ "$differing" =~ ^[0-9]+\.[0-9]+$ ]]; then
		differing="$(awk -v count="$differing" 'BEGIN { whole = int(count); print (count > whole) ? whole + 1 : whole }')"
	fi
	if ! [[ "$differing" =~ ^[0-9]+$ ]] || [ "$differing" -gt "$allowed" ]; then
		echo "capture: $name: differs from the reference by $differing, of $allowed allowed (a sum, and not a count of pixels; see $out_dir/$name-diff.png)" >&2
		status=1 undone+=("$name")
	else
		echo "capture: $name: differs by $differing, of $allowed allowed"
	fi
done
printf '%s' "${undone[*]-}" >"$out_dir/undone"
# Those that failed were beside each other, and one that takes the card may take the other with it.
if [ "${#pids[@]}" -lt "${#names[@]}" ]; then
	echo "capture: ${#pids[@]} of ${#names[@]} views drawn, and none after the failure; up to $jobs were drawn at once" >&2
	status=1
fi
exit "$status"
