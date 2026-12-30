#!/usr/bin/env bash
#
# Headless smoke test: renders the scene through Vulkan, walks the shell's headless sequence
# (resizes, a reload, flight, a pick and a save: app/src/SmokeSequence.cpp) and shuts down with
# validation layers enabled, on a virtual X display and a software driver: the test content's three
# scenes in the render test, the shell with no game, then the ground sample, which drives the flight
# and the pick, and the sound lab, each in its own executable (source/samples), then the ray-tracing bench, whose figures
# cross their levels of detail under the ray check, and the transmission bench, which makes the opaque
# copy late, and on a real card, offscreen, the scene of every kind of hit by every lamp, which looks for
# a driver that hangs. The sequence's stages and the frames --run names count only frames with nothing loading, so a
# busy machine takes longer and does the same.
#
# The project builds GLFW Wayland-only by default, so a headless run needs the
# 'clang-headless' preset, which turns on GLFW's X11 backend, and a Vulkan implementation
# that does not need a physical GPU: Mesa's lavapipe (llvmpipe-backed) covers that.
#
# Usage: scripts/smoke-test.sh [--preset NAME] [--build-dir DIR] [--no-build]
#                              [--llvmpipe] [--icd PATH] [--xvfb] [--no-xvfb]
#                              [--offscreen] [--gpu NAME] [--no-every-hit]
#
#  --preset NAME   CMake preset to build (default: clang-headless)
#  --build-dir DIR Build tree (default: build/<preset>)
#  --build         Configure and build the preset before running (the default)
#  --no-build      Skip configure/build; the tree must already contain source/test/render_test
#  --llvmpipe      Pin the software Vulkan driver (lavapipe) for deterministic, GPU-free runs
#  --werror        Configure the build with warnings treated as errors
#  --icd PATH      Pin an explicit ICD manifest instead of lavapipe
#  --xvfb          Force running under a virtual X server (default: only when DISPLAY is unset)
#  --no-xvfb       Run on the current DISPLAY / compositor session
#  --screen GEOM   Xvfb screen geometry, WxHxD (default: 1280x720x24; keep it small for
#                  software rendering, which is fill-rate bound)
#  --offscreen     Draw offscreen (render_test --offscreen): no display, no Xvfb, no window on any
#                  desktop, on the device the renderer chooses; a GPU that cannot present where it
#                  runs, as no NVIDIA card can under Xvfb, then draws the run
#  --gpu NAME      Part of the name of the device to draw with (render_test --gpu); offscreen on
#                  lythir, the user's workstation, it is 5060 unless named, the card with the
#                  monitor: the 5070 Ti runs the local AI, and the gate names it only when it is
#                  free (scripts/lib/gpus.sh)
#  --no-every-hit  Leave out the runs that may hang a card, as the gate does on the one with the monitor
#                  where no other passed them first
#  --packed        Run the render test from the engine's assets and the test content, each packed
#                  into one file (assets.pack and content.pack, as a shipped build has them)
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")/.."
# shellcheck source=lib/headless.sh
source scripts/lib/headless.sh

preset="clang-headless"
build_dir=""
build=1
icd=""
software=0
werror=()
xvfb_mode="auto"
screen="1280x720x24"
packed=0
offscreen=0
gpu=""
every_hit=1

while [ "$#" -gt 0 ]; do
	case "$1" in
	--preset)
		preset="$2"
		shift 2
		;;
	--build-dir)
		build_dir="$2"
		shift 2
		;;
	--build)
		build=1
		shift
		;;
	--no-build)
		build=0
		shift
		;;
	--llvmpipe)
		software=1
		shift
		;;
	--werror)
		werror=(-DJETTISON_WERROR=ON)
		shift
		;;
	--icd)
		icd="$2"
		software=1
		shift 2
		;;
	--xvfb)
		xvfb_mode=force
		shift
		;;
	--no-xvfb)
		xvfb_mode=off
		shift
		;;
	--screen)
		screen="$2"
		shift 2
		;;
	--packed)
		packed=1
		shift
		;;
	--offscreen)
		offscreen=1
		shift
		;;
	--gpu)
		gpu="$2"
		shift 2
		;;
	--no-every-hit)
		every_hit=0
		shift
		;;
	-h | --help)
		sed -n '2,42p' "$0"
		exit 0
		;;
	*)
		echo "smoke-test: unknown argument: $1" >&2
		exit 2
		;;
	esac
done

[ -n "$build_dir" ] || build_dir="build/$preset"
executable="$build_dir/source/test/render_test"
ground="$build_dir/source/samples/ground/ground"
lab="$build_dir/source/samples/sound-lab/sound-lab"
# The test content's scenes, from the tree the build cooks.
scenes="$PWD/$build_dir/source/test/content/scene"
# The scenes the render test walks, the default first (run_app says why each).
smoke_scenes=("" "$scenes/orbit.yaml" "$scenes/field.yaml")
# A geometry budget small enough that the field evicts meshlet pages and the orbit scene gives up
# finer levels (docs/rendering.md, "The geometry budget"): 6 MiB, its page pool 8 slots, of the 10
# the field's view takes; from 6 to 9 the pool fills and evicts, on lavapipe and the 5060 Ti alike.
budget_args=(--geometry-budget 6 --meshlet-pool 8)
# The sound lab's own, which holds all of it: its planter alone pins 11 pages, and it is run for its walker and its
# screens, not for what gives way.
lab_budget_args=(--geometry-budget 64 --meshlet-pool 64)
# The frame of the transmission run at which its balls are shown (run_app says why).
refraction_frame=30
# How long a run of the scene of every hit may take, in seconds: each takes some seconds, and up to a minute where the
# driver has none of its programs kept.
every_hit_limit=180
# How many of them were made.
every_hit_runs=0
# How long any other run on a card may take, in seconds, before it is stopped as hung: many times what the slowest does.
run_limit=300

if [ "$build" -eq 1 ]; then
	cmake --preset "$preset" ${werror[@]+"${werror[@]}"} >/dev/null
	# The render test alone, with the shaders and assets it stages: nothing else in this tree is run
	# here, and the Debug tree builds and tests the rest. In the sanitised tree the rest was a third
	# of the build, 18 s of 68 after a change to a header most of the engine includes.
	cmake --build --preset "$preset" --target render_test ground sound-lab >/dev/null
	if [ "$packed" -eq 1 ]; then
		cmake --build --preset "$preset" --target jettison_assets_pack jettison_test_content_pack >/dev/null
	fi
fi

# The packed run: every asset from the two packs, and for each scene a user directory of its own.
if [ "$packed" -eq 1 ]; then
	pack="$build_dir/assets.pack"
	content="$build_dir/source/test/content.pack"
	for file in "$pack" "$content"; do
		[ -f "$file" ] || { echo "smoke-test: no pack at $file (build jettison_assets_pack and jettison_test_content_pack)" >&2; exit 1; }
	done
fi

for program in "$executable" "$ground" "$lab"; do
	if [ ! -x "$program" ]; then
		echo "smoke-test: no executable at $program (GLFW's X11 backend needs the $preset preset)" >&2
		exit 1
	fi
done

# Software rendering is optional: on a machine with a GPU the same test is a real device run.
if [ -n "$icd" ] || [ "$software" -eq 1 ]; then
	headless_use_lavapipe "$icd" || exit 1
fi

# The debug build requests VK_LAYER_KHRONOS_validation, so fail early with a readable
# message rather than a Vulkan exception from deep inside device creation.
if [ -n "${VK_LAYER_PATH:-}" ] && [ ! -f "$VK_LAYER_PATH/VkLayer_khronos_validation.json" ]; then
	echo "smoke-test: validation layer manifest missing in VK_LAYER_PATH=$VK_LAYER_PATH" >&2
	exit 1
fi

# GLFW loads its window-system libraries at runtime, so an X11 tree needs libX11 findable
# when it runs, not only when it builds. A Nix shell puts package libraries nowhere unless
# the shell names them (devenv.nix does, in the enterShell list), and all GLFW reports is
# "X11: Failed to load Xlib", which says nothing about the shell that needs fixing.
if grep -q 'JETTISON_GLFW_X11:BOOL=ON' "$build_dir/CMakeCache.txt" 2>/dev/null; then
	x11=""
	IFS=':' read -r -a dirs <<< "${LD_LIBRARY_PATH:-}"
	for dir in ${dirs[@]+"${dirs[@]}"}; do
		[ -e "$dir/libX11.so.6" ] && { x11="$dir/libX11.so.6"; break; }
	done
	if [ -z "$x11" ] && [ -x "$(command -v ldconfig)" ]; then
		ldconfig -p 2>/dev/null | grep -q 'libX11\.so\.6' && x11="$(ldconfig -p | grep -m1 'libX11\.so\.6' | awk '{print $NF}')"
	fi
	if [ -z "$x11" ]; then
		echo "smoke-test: this tree builds GLFW's X11 backend, and libX11.so.6 is not findable at run time" >&2
		echo "smoke-test: GLFW dlopens X11, so LD_LIBRARY_PATH has to carry it (devenv.nix names it in enterShell)" >&2
		exit 1
	fi
	echo "smoke-test: X11 runtime $x11"
fi

# The app's own stream is the record of what the layer noticed: the validation layer prints
# "Validation Error: ..." on its own, and DeviceContext's messenger prints the same events
# with a [vulkan:...] prefix. Keep the console output, keep the log, judge the run on the log.
status=0
run_app() {
	if grep -q '^CMAKE_BUILD_TYPE:STRING=Debug$' "$build_dir/CMakeCache.txt"; then
		empty_layers="$(mktemp -d "${TMPDIR:-/tmp}/jettison-empty-layers.XXXXXX")"
		startup_status=0
		startup_output="$(env VK_LAYER_PATH="$empty_layers" "$@" 2>&1)" || startup_status=$?
		rmdir "$empty_layers"
		if [ "$startup_status" -ne 1 ] || [[ "$startup_output" != *"validation layers requested, but not available"* ]]; then
			echo "smoke-test: failed startup did not exit cleanly (exit $startup_status)" >&2
			printf '%s\n' "$startup_output" >&2
			status=1
			return
		fi
		echo "smoke-test: missing validation layer exits cleanly"
		empty_assets="$(mktemp -d "${TMPDIR:-/tmp}/jettison-empty-assets.XXXXXX")"
		startup_status=0
		startup_output="$("$@" --assets "$empty_assets" --scene "$scenes/main.yaml" 2>&1)" || startup_status=$?
		rmdir "$empty_assets"
		if [ "$startup_status" -ne 1 ] || [[ "$startup_output" != *"failed to open file"* ]] ||
			[[ "$startup_output" == *"[vulkan:error"* ]] || [[ "$startup_output" == *"Validation Error:"* ]]; then
			echo "smoke-test: missing shader did not exit cleanly (exit $startup_status)" >&2
			printf '%s\n' "$startup_output" >&2
			status=1
			return
		fi
		echo "smoke-test: missing shader exits without validation errors"
	fi
	# Three scenes, one log: the default, the test content's scene/main.yaml (glTF models, a skinned
	# clip, the point light), the large-world scene, named (a station over a planet at real scale,
	# under an orbit camera and the sun), and the asteroid field (150 rocks drawn by meshlets, which
	# the meshlet check compares in the view and each cascade). Each walks the whole sequence; the run
	# fails if any does.
	app_log="$(mktemp "${TMPDIR:-/tmp}/jettison-smoke-app.XXXXXX")"
	status=0
	for scene in "${smoke_scenes[@]}"; do
		scene_args=()
		[ -n "$scene" ] && scene_args=(--scene "$scene")
		echo "smoke-test: scene ${scene:-default}"
		packed_args=()
		if [ "$packed" -eq 1 ]; then
			packed_user="$(mktemp -d "${TMPDIR:-/tmp}/jettison-smoke-user.XXXXXX")"
			packed_args=(--assets "$PWD/$pack" --content "$PWD/$content" --user-dir "$packed_user")
		fi
		if ! "$@" ${packed_args[@]+"${packed_args[@]}"} ${scene_args[@]+"${scene_args[@]}"} 2>&1 | tee -a "$app_log"; then
			scene_status=${PIPESTATUS[0]}
			[ "$scene_status" -ne 0 ] || scene_status=1
			status=$scene_status
		fi
		if [ "$packed" -eq 1 ]; then rm -rf "$packed_user"; fi
	done
	# The ground sample, from its staged content, packed or not: its scene, the rover its piloting
	# stages drive and the camera behind it.
	# Then the sound lab, from its own: its walker, and the documents on its plinths' screens.
	for sample in "$ground" "$lab"; do
		echo "smoke-test: the sample $(basename "$sample")"
		sample_command=()
		for word in "$@"; do
			[ "$word" = "$executable" ] && word="$sample"
			sample_command+=("$word")
		done
		[ "$sample" != "$lab" ] || sample_command+=("${lab_budget_args[@]}")
		if ! "${sample_command[@]}" 2>&1 | tee -a "$app_log"; then
			sample_status=${PIPESTATUS[0]}
			[ "$sample_status" -ne 0 ] || sample_status=1
			status=$sample_status
		fi
	done
	# The ray-tracing bench, its camera sent out and back in so its figures cross their levels of detail
	# with the ray check on; then again in a budget that has draws and structures give way, and with the
	# sun's and its lamp's shadows, the ambient occlusion and the reflections traced, which a software
	# device does only when asked.
	traced_log="$(mktemp "${TMPDIR:-/tmp}/jettison-smoke-traced.XXXXXX")"
	for traced_args in "" "--geometry-budget 3 --ray-shadows --ambient-occlusion --ray-occlusion --ray-reflections"; do
		echo "smoke-test: the ray-tracing bench ${traced_args:-in the budget of the others}"
		traced_user="$(mktemp -d "${TMPDIR:-/tmp}/jettison-smoke-user.XXXXXX")"
		# At a fixed step a frame: a change of level fades by the clock, which a fast machine's few frames
		# would leave where it was.
		traced_command=("$@" --frame-step 1/60)
		[ "$packed" -eq 0 ] || traced_command+=(--assets "$PWD/$pack" --content "$PWD/$content")
		# shellcheck disable=SC2086 # words, or none
		if ! "${traced_command[@]}" $traced_args --scene "$scenes/traced.yaml" \
			--run "@12 orbit 0.35 0.2 9 stage" --run "@20 orbit 0.35 0.2 18 stage" \
			--run "@28 orbit 0.35 0.2 2.5 stage" --user-dir "$traced_user" 2>&1 |
			tee -a "$app_log" "$traced_log"; then
			traced_status=${PIPESTATUS[0]}
			[ "$traced_status" -ne 0 ] || traced_status=1
			status=$traced_status
		fi
		rm -rf "$traced_user"
	done
	# The transmission bench without the sequence, packed as the scenes are, its refractive balls hidden
	# until the frame refraction_frame names and the run ended by a screenshot once they have loaded:
	# the run that makes the opaque copy, which the check below reads apart from the runs above.
	echo "smoke-test: the transmission bench, its balls shown at frame $refraction_frame"
	refraction_log="$(mktemp "${TMPDIR:-/tmp}/jettison-smoke-refraction.XXXXXX")"
	refraction_shot="$(mktemp --suffix .png "${TMPDIR:-/tmp}/jettison-smoke-refraction.XXXXXX")"
	refraction_user="$(mktemp -d "${TMPDIR:-/tmp}/jettison-smoke-user.XXXXXX")"
	refraction_command=()
	for word in "$@"; do
		[ "$word" = --smoke-test ] || refraction_command+=("$word")
	done
	# Without the sequence it would play on the machine's own device.
	refraction_command+=(--no-sound)
	[ "$packed" -eq 0 ] || refraction_command+=(--assets "$PWD/$pack" --content "$PWD/$content")
	if ! "${refraction_command[@]}" --scene "$scenes/transmission.yaml" --run "layer effects off" \
		--run "@$refraction_frame layer effects on" --screenshot "$refraction_shot" --user-dir "$refraction_user" 2>&1 |
		tee -a "$app_log" "$refraction_log"; then
		refraction_status=${PIPESTATUS[0]}
		[ "$refraction_status" -ne 0 ] || refraction_status=1
		status=$refraction_status
	fi
	rm -rf "$refraction_shot" "$refraction_user"
	# Every kind of hit by every shape of lamp, in every program that lights one (scene/every-hit.yaml), a run for each
	# level of the ball lights and of the reflections. It is for the drivers of real cards, one of which made a program of
	# these that never ended; lavapipe crashes on it by a fault of its own (docs/build-and-gates.md). With one user
	# directory, so what the first run has the driver make the others find. The first that fails is the last.
	[ "$software" -eq 0 ] && [ "$offscreen" -eq 1 ] && [ "$every_hit" -eq 1 ] || return 0
	local every_hit_user every_hit_status every_hit_started=$SECONDS every_hit_packs=()
	[ "$packed" -eq 0 ] || every_hit_packs=(--assets "$PWD/$pack" --content "$PWD/$content")
	every_hit_user="$(mktemp -d "${TMPDIR:-/tmp}/jettison-smoke-user.XXXXXX")"
	for every_hit_args in "" "--soft-shadows" "--glossy-reflections high" \
		"--soft-shadows --glossy-reflections high --probe-updates high"; do
		echo "smoke-test: every kind of hit by every lamp ${every_hit_args:-at the everyday settings}"
		every_hit_status=0
		every_hit_runs=$((every_hit_runs + 1))
		# shellcheck disable=SC2086 # words, or none
		timeout --kill-after=10 "$every_hit_limit" env -u DISPLAY -u WAYLAND_DISPLAY "$executable" --offscreen \
			--no-sound ${gpu_args[@]+"${gpu_args[@]}"} ${every_hit_packs[@]+"${every_hit_packs[@]}"} \
			$every_hit_args --ray-shadows --ray-reflections --ambient-occlusion --ray-occlusion \
			--scene "$scenes/every-hit.yaml" --frame-step 1/60 --after-frames 20 \
			--screenshot "$every_hit_user/frame.png" --user-dir "$every_hit_user" 2>&1 |
			tee -a "$app_log" || every_hit_status=${PIPESTATUS[0]}
		if [ "$every_hit_status" -ne 0 ]; then
			echo "smoke-test: FAIL (every kind of hit by every lamp ${every_hit_args:-at the everyday settings}${gpu:+, on '$gpu'}: exit $every_hit_status, 124 for one that did not end; VkResult -4 is a lost device)" >&2
			status=1
			break
		fi
	done
	rm -rf "$every_hit_user"
	echo "smoke-test: every kind of hit by every lamp took $((SECONDS - every_hit_started)) s"
}

gpu_args=()
if [ "$offscreen" -eq 1 ] && [ -z "$gpu" ] && [ "$software" -eq 0 ] && [ "$(uname -n)" = lythir ]; then
	gpu=5060
fi
[ -n "$gpu" ] && gpu_args=(--gpu "$gpu")

if [ "$offscreen" -eq 1 ]; then
	echo "smoke-test: offscreen${gpu:+, on the GPU named '$gpu'}"
	run_app timeout --kill-after=10 "$run_limit" env -u DISPLAY -u WAYLAND_DISPLAY "$executable" --smoke-test --offscreen "${budget_args[@]}" \
		${gpu_args[@]+"${gpu_args[@]}"}
elif [ "$xvfb_mode" = off ] || { [ "$xvfb_mode" = auto ] && [ -n "${DISPLAY:-}" ]; }; then
	echo "smoke-test: running on DISPLAY=${DISPLAY:-unset} (native session)"
	run_app "$executable" --smoke-test "${budget_args[@]}" ${gpu_args[@]+"${gpu_args[@]}"}
else
	headless_start_xvfb "$screen" || exit 1
	run_app env DISPLAY="$HEADLESS_DISPLAY" "$executable" --smoke-test "${budget_args[@]}" \
		${gpu_args[@]+"${gpu_args[@]}"}
fi

# A run that renders, resizes and exits cleanly is not a run the layer is happy about.
issues=0
if [ -n "${app_log:-}" ]; then
	found="$(headless_validation_issues "$app_log")"
	[ -z "$found" ] || issues=$(printf '%s\n' "$found" | wc -l)
	if [ "$issues" -gt 0 ]; then
		echo "smoke-test: FAIL (the validation layer reported $issues issue(s) in a run that exited $status)" >&2
		printf '%s\n' "$found" | head -20 >&2
		echo "smoke-test: full output in $app_log" >&2
		status=1
	elif [ -n "${VK_SMOKE_VERBOSE:-}" ]; then
		echo "smoke-test: validation reported nothing (log: $app_log)"
	fi
fi

# Nothing here is heard: a run that opened the machine's own device played, stuttering, on somebody's speakers.
if [ -n "${app_log:-}" ] && grep 'Playing through' "$app_log" | grep -qv 'Playing through Null'; then
	echo "smoke-test: FAIL (a run played through a real sound device)" >&2
	grep 'Playing through' "$app_log" | grep -v 'Playing through Null' >&2
	status=1
fi

# The meshlet check compared what the task stage kept wherever the path was on: a run that drew
# nothing by meshlets proves nothing of them (Application's "Meshlet check" line, once a scene).
if [ -n "${app_log:-}" ] && [ -f "${app_log:-}" ] && grep -q 'Path meshlets: on' "$app_log"; then
	if ! grep -Eq 'Meshlet check: [1-9][0-9]* frames compared, [1-9][0-9]* instances' "$app_log"; then
		echo "smoke-test: FAIL (the meshlet path was on and the meshlet check compared no instance)" >&2
		status=1
	fi
	# Occlusion culling is on unless a run turns it off, and the large asteroid hides rocks behind it.
	if ! grep -Eq 'Meshlet check: .* [1-9][0-9]* hidden,' "$app_log"; then
		echo "smoke-test: FAIL (the meshlet path was on and occlusion culling hid no meshlet)" >&2
		status=1
	fi
	if ! grep -Eq 'Meshlet streaming: [0-9]+ pages read and placed, [1-9][0-9]* evicted' "$app_log"; then
		echo "smoke-test: FAIL (the meshlet path was on and no page was evicted in the small budget)" >&2
		status=1
	fi
	# Every cooked model draws by meshlets: one sent to the indexed path, its page file refused or
	# its pinned pages not placed, is one the small budget would otherwise hide.
	if grep -q 'draws on the indexed path' "$app_log"; then
		echo "smoke-test: FAIL (the meshlet path was on and a model fell back to the indexed path)" >&2
		grep 'draws on the indexed path' "$app_log" | head -5 >&2
		status=1
	fi
fi

# The ray check traced against the structures wherever the path was on (Application's "Ray check" line,
# once a scene), and in both runs of the ray-tracing bench the deformed draws' structures were built and
# refitted; the first built more than its five deformed draws' own, so some crossed a level. A
# disagreement fails the run itself.
if [ -n "${traced_log:-}" ] && [ -f "$traced_log" ] && grep -q 'Path ray tracing: on' "$traced_log"; then
	if [ "$(grep -Ec 'Ray check: [1-9][0-9]* frames compared, .* [1-9][0-9]* agreed; [1-9][0-9]* structures built for deformed draws, [1-9][0-9]* refitted' "$traced_log")" -ne 2 ] ||
		! grep -Eq 'Ray check: .* ([6-9]|[1-9][0-9]+) structures built' "$traced_log"; then
		echo "smoke-test: FAIL (the ray-tracing path was on and the bench's structures were not built and refitted)" >&2
		grep 'Ray check:' "$traced_log" >&2 || true
		status=1
	fi
	if ! grep -q "the sun's shadows: by rays" "$traced_log"; then
		echo "smoke-test: FAIL (the ray-tracing path was on and no frame of the bench traced the sun's shadows)" >&2
		grep -E "ray-traced shadows|the sun's shadows" "$traced_log" >&2 || true
		status=1
	fi
	if ! grep -q "the local lights' shadows: by rays" "$traced_log"; then
		echo "smoke-test: FAIL (the ray-tracing path was on and no frame of the bench traced its lamp's shadows)" >&2
		grep -E "ray-traced shadows|the local lights' shadows" "$traced_log" >&2 || true
		status=1
	fi
	if ! grep -q "the ambient occlusion: by rays" "$traced_log"; then
		echo "smoke-test: FAIL (the ray-tracing path was on and no frame of the bench traced its ambient occlusion)" >&2
		grep -E "ambient occlusion" "$traced_log" >&2 || true
		status=1
	fi
	if ! grep -q "the reflections: by rays" "$traced_log"; then
		echo "smoke-test: FAIL (the ray-tracing path was on and no frame of the bench traced reflections)" >&2
		grep -E "reflections" "$traced_log" >&2 || true
		status=1
	fi
fi

# The opaque copy is made by the first frame with a refractive draw (docs/rendering-effects.md,
# "Refraction"): the test content's three scenes and the ground sample draw none, so the transmission
# run says it made one, once, and at its balls' frame or after; and each run of every kind of hit makes
# one, for the refracting pane in it. The renderer counts its frames
# from 0 and --run's from 1, so that frame is the renderer's refraction_frame - 1.
if [ -n "${refraction_log:-}" ] && [ -f "${refraction_log:-}" ]; then
	made=$(grep -c 'the opaque copy is made' "$app_log" || true)
	made_at=$(grep -oE 'the opaque copy is made at frame [0-9]+' "$refraction_log" |
		grep -oE '[0-9]+$' | head -n 1 || true)
	if [ "${made:-0}" -ne $((1 + every_hit_runs)) ] || [ -z "$made_at" ] || [ "$made_at" -lt $((refraction_frame - 1)) ]; then
		echo "smoke-test: FAIL (the opaque copy was made $made times in the runs, not $((1 + every_hit_runs)): by each run of every kind of hit, and by the transmission bench at its frame $((refraction_frame - 1)) or later${made_at:+; first at frame $made_at})" >&2
		grep 'the opaque copy is made' "$app_log" | head -5 >&2
		status=1
	fi
fi

# A packed run proves what it read: the engine's assets a pack and the content a pack over them,
# described by its mod.yaml, each said by the shell as it starts, once a scene, twice
# by the ray-tracing bench, once by the transmission bench and once a run of every kind of hit.
if [ "$packed" -eq 1 ] && [ -n "${app_log:-}" ]; then
	for said in "engine: the pack " "base: the pack " "The content is Jettison test content 1.0.0"; do
		count=$(grep -cF "$said" "$app_log" || true)
		if [ "${count:-0}" -ne $((${#smoke_scenes[@]} + 3 + every_hit_runs)) ]; then
			echo "smoke-test: FAIL (the packed run said '$said' $count times, not once a scene and a bench's run)" >&2
			status=1
		fi
	done
	if [ "$status" -eq 0 ]; then
		echo "smoke-test: the assets were read from $pack and $content"
	fi
fi

# The samples' piloting stages each waited for the rover to show it was driven and then turned, and the
# lab's walker that they walked and came to another room, as each game says; one that never did is a run
# the watchdog stopped.
if [ -n "${app_log:-}" ] && [ -f "${app_log:-}" ]; then
	for said in "[ground] The rover drove" "[ground] The rover turned" \
		"[lab] The walker walked" "[lab] The walker came to the hall"; do
		if [ "$(grep -cF "$said" "$app_log" || true)" -ne 1 ]; then
			echo "smoke-test: FAIL (the samples did not say '$said' once)" >&2
			status=1
		fi
	done
fi

if [ "$status" -eq 0 ]; then
	echo "smoke-test: PASS (the test content's three scenes, the ground sample and the sound lab, the ray-tracing bench; window resizes, minimize/restore, a scene reload, a save and a rover driven, pages evicted in a small geometry budget, the opaque copy made late, validation enabled)"
else
	echo "smoke-test: FAIL (exit $status)" >&2
fi
exit "$status"
