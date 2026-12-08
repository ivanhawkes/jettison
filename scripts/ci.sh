#!/usr/bin/env bash
#
# The gate: everything CI runs, in one command, so the worktrunk pre-merge hook and the
# GitHub workflow check exactly the same thing a developer can reproduce locally.
#
# Usage: scripts/ci.sh [--skip-smoke] [--skip-release] [--skip-tidy] [--werror] [--asan]
#                      [--llvmpipe] [--preset NAME] [--log FILE] [--force]
#
#  --skip-smoke     Format + compile only (use when no display/driver is available)
#  --skip-release   Skip the Release build and its tests (CI runs them; hooks usually do not need
#                   them)
#  --skip-tidy      Skip clang-tidy (it needs a configured Debug tree for its database)
#  --werror         Configure with JETTISON_WERROR=ON, so warnings fail the build
#  --asan           Build clang-asan and run the smoke test (on lavapipe, whatever else is
#                   asked), and the simulation's suites, under the sanitizers
#  --llvmpipe       Force software Vulkan (lavapipe) for the smoke test, on a virtual display;
#                   without it the plain smoke test draws offscreen on the GPU the renderer chooses
#  --preset NAME    Debug preset (default: clang-debug)
#  --log FILE       Write the full output to FILE and print only the stages, the summary and, if a
#                   stage fails, its errors and last lines
#  --force          Run even when the inputs are those of a gate that passed
#
# A gate that passed is not run again on the same inputs: the files of the working tree, tracked or
# untracked and not ignored, *.md aside, the toolchain and the options. Its key is kept under
# build/gate-passed when the inputs are the same at the end of the run as at its start. The Markdown's
# links and the kanban's cards, the checks that read *.md, take under a second and run first on every
# run.
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")/.."

# One gate or build at a time across every worktree (scripts/heavy.sh).
[ -n "${JETTISON_HEAVY_HELD:-}" ] || exec scripts/heavy.sh scripts/ci.sh "$@"

# shellcheck source=lib/gpus.sh
source scripts/lib/gpus.sh

# The suites are separate processes, each writing only under a temporary directory named for its
# process, so they run side by side, at the machine's core count; CTEST_PARALLEL_LEVEL overrides.
# Nothing bounds them, on CI or here (docs/build-and-gates.md, "The gate", says why).
jobs="${CTEST_PARALLEL_LEVEL:-$(nproc)}"

preset="clang-debug"
headless_preset="${JETTISON_CI_HEADLESS_PRESET:-clang-headless}"
smoke=1
release=1
tidy=1
asan=0
software=()
werror=()
log=""
force=0

while [ "$#" -gt 0 ]; do
	case "$1" in
	--skip-smoke) smoke=0; shift ;;
	--skip-release) release=0; shift ;;
	--skip-tidy) tidy=0; shift ;;
	--werror) werror=(-DJETTISON_WERROR=ON); shift ;;
	--asan) asan=1; shift ;;
	--llvmpipe) software=(--llvmpipe); shift ;;
	--preset) preset="$2"; shift 2 ;;
	--log) log="$2"; shift 2 ;;
	--force) force=1; shift ;;
	-h | --help) sed -n '2,25p' "$0"; exit 0 ;;
	*) echo "ci: unknown argument: $1" >&2; exit 2 ;;
	esac
done
# No GPU device nodes (Claude Code's sandbox): the hardware drivers fail to enumerate, noisily.
[ -e /dev/dri ] || software=(--llvmpipe)

# The working tree's contents through a scratch copy of the index, which the real one never sees.
# The presets set every option a stage depends on, so a build's cache cannot hold one the key misses.
gate_key() {
	local index tree
	index="$(mktemp "${TMPDIR:-/tmp}/jettison-gate-index.XXXXXX")"
	cp "$(git rev-parse --git-path index)" "$index"
	GIT_INDEX_FILE="$index" git add -A
	tree="$(GIT_INDEX_FILE="$index" git write-tree)"
	rm -f "$index"
	{
		git ls-tree -r "$tree" | grep -v '\.md$'
		clang --version
		clang-format --version
		clang-tidy --version
		cmake --version
		echo "$preset $headless_preset $smoke $release $tidy $asan ${software[*]-} ${werror[*]-}"
	} | sha256sum | cut -d' ' -f1
}
# Links between the repository's own files and to their headings; --offline leaves web links alone.
echo "==> markdown links (lychee $(lychee --version | awk '{print $NF}'), offline)"
if ! git ls-files -z '*.md' | xargs -0 lychee --offline --include-fragments --no-progress; then
	echo "gate FAILED: broken markdown links" >&2
	exit 1
fi
# Every card held to the website's front matter, its name and its folder (docs/kanban/README.md).
echo "==> kanban cards"
if ! python3 scripts/kanban.py check || ! python3 -m pytest -q -p no:cacheprovider scripts/test_kanban.py; then
	echo "gate FAILED: kanban cards" >&2
	exit 1
fi

gate_passed="build/gate-passed"
key="$(gate_key)"
if [ "$force" -eq 0 ] && [ -e "$gate_passed/$key" ]; then
	message="gate passed: the inputs are those of the gate passed $(date -r "$gate_passed/$key" '+%F %T') (--force runs it)"
	[ -n "$log" ] && mkdir -p "$(dirname "$log")" && echo "$message" >"$log"
	echo "$message"
	exit 0
fi

# Each stage is timed, and the run ends with one line per stage whether it passed or not, so a
# reader (or an agent) can see what ran without reading the build's output. With --log that output
# goes to the file alone, and the terminal gets the stages, the summary and a failed stage's errors.
exec 3>&1
if [ -n "$log" ]; then
	mkdir -p "$(dirname "$log")"
	exec >"$log" 2>&1
fi
summary=()
current=""
started=$SECONDS
stage_start=$SECONDS
stage_line=0
complete=0

say() {
	echo "$@"
	[ -n "$log" ] && echo "$@" >&3
	return 0
}

stage() {
	end_stage
	current="$1"
	stage_start=$SECONDS
	[ -n "$log" ] && stage_line=$(wc -l <"$log")
	say "==> $1"
}

skip() {
	end_stage
	summary+=("$(printf 'skip        %s' "$1")")
	say "==> $1: skipped"
}

end_stage() {
	if [ -n "$current" ]; then
		summary+=("$(printf 'ok   %5ds  %s' $((SECONDS - stage_start)) "$current")")
	fi
	current=""
}

finish() {
	local status=$?
	# A signal ends the run with the status of the last command that finished, which is often 0.
	[ "$complete" -eq 1 ] || [ "$status" -ne 0 ] || status=143
	if [ "$status" -eq 0 ]; then
		end_stage
	elif [ -n "$current" ]; then
		summary+=("$(printf 'FAIL %5ds  %s' $((SECONDS - stage_start)) "$current")")
	fi
	# The failed stage's lines are read before anything is appended to the log they come from.
	local errors="" last=""
	if [ "$status" -ne 0 ] && [ -n "$log" ] && [ -n "$current" ]; then
		errors="$(tail -n +"$((stage_line + 1))" "$log" |
			grep -E '[Ee]rror:|ERROR|FAILED|[Ff]ailed|\*\*\*|Assertion|\[vulkan:error\]' | head -n 40 || true)"
		last="$(tail -n +"$((stage_line + 1))" "$log" | grep -vE '^\[[0-9]+/[0-9]+\] ' | tail -n 15 || true)"
	fi
	{
		if [ -n "$last" ]; then
			echo "--- errors in '$current' (full output: $log)"
			[ -n "$errors" ] && echo "$errors"
			echo "--- last lines"
			echo "$last"
		fi
		echo "--- gate summary ($((SECONDS - started)) s)"
		printf '%s\n' "${summary[@]}"
		if [ "$status" -ne 0 ]; then
			echo "gate FAILED (exit $status)"
		elif [ "$(gate_key)" = "$key" ]; then
			mkdir -p "$gate_passed" && touch "$gate_passed/$key"
			echo "gate passed"
		else
			echo "gate passed, on inputs that changed while it ran: not recorded as passed"
		fi
	} | if [ -n "$log" ]; then tee -a "$log" >&3; else cat; fi
}
trap finish EXIT

stage "format gate (.clang-format, clang-format $(clang-format --version | awk '{print $NF}'))"
./scripts/format-check.sh

stage "configure + build: $preset"
cmake --preset "$preset" ${werror[@]+"${werror[@]}"}
cmake --build --preset "$preset"
stage "unit tests: $preset (CTest)"
ctest --test-dir "build/$preset" --output-on-failure --no-tests=error -j "$jobs"

if [ "$tidy" -eq 1 ]; then
	stage "clang-tidy (.clang-tidy, $preset database)"
	./scripts/tidy.sh --summary --build-dir "build/$preset"
else
	skip "clang-tidy (--skip-tidy)"
fi

if [ "$release" -eq 1 ]; then
	stage "configure + build: clang-release"
	cmake --preset clang-release ${werror[@]+"${werror[@]}"}
	cmake --build --preset clang-release
	# The simulation's state hashes are pinned in the suites, and have to be the same in every
	# build: this is where Release is held to the Debug build's values.
	stage "unit tests: clang-release (CTest)"
	ctest --test-dir build/clang-release --output-on-failure --no-tests=error -j "$jobs"
else
	skip "clang-release build and tests (--skip-release)"
fi

# The CPU engine a game's server builds (Manifest's H03): no presentation, and Vulkan refused to
# find_package, so a configure that looks for it fails here. Its suites are the CPU modules'.
stage "configure + build + unit tests: clang-cpu (no presentation, no Vulkan)"
cmake --preset clang-cpu ${werror[@]+"${werror[@]}"}
cmake --build --preset clang-cpu
ctest --test-dir build/clang-cpu --output-on-failure --no-tests=error -j "$jobs"

if [ "$smoke" -eq 1 ]; then
	# From the packed assets, the engine's and the test content's, as a shipped build runs; the
	# reference frames and the sanitised run read the staged directory.
	# Offscreen on a GPU where there is one, since no NVIDIA card can present under Xvfb; on lavapipe
	# under Xvfb, through the swapchain, as CI and the pre-merge hook run it (--llvmpipe), or where
	# there are no device nodes.
	# On lythir, on each card free to draw (scripts/lib/gpus.sh): the 5060 Ti always, and the 5070 Ti
	# too unless the local AI holds it; elsewhere on the one the renderer chooses.
	if [ ${#software[@]} -eq 0 ]; then
		gpus=()
		mapfile -t gpus < <(usable_gpus)
		[ ${#gpus[@]} -gt 0 ] || gpus=("")
		build_smoke=--build
		for gpu in "${gpus[@]}"; do
			stage "smoke test: $headless_preset (offscreen, ${gpu:-GPU}, packed)"
			./scripts/smoke-test.sh --preset "$headless_preset" "$build_smoke" --offscreen --packed \
				${gpu:+--gpu "$gpu"} ${werror[@]+--werror}
			build_smoke=--no-build
		done
	else
		stage "smoke test: $headless_preset (X11 GLFW build, virtual display, packed)"
		./scripts/smoke-test.sh --preset "$headless_preset" --build --xvfb --packed ${software[@]+"${software[@]}"} ${werror[@]+--werror}
	fi
	# The frames phase 10 is judged by, against the references kept beside views.txt; always on
	# lavapipe, which the references were taken on (scripts/capture.sh).
	stage "reference frames: $headless_preset (lavapipe, virtual display)"
	./scripts/capture.sh --preset "$headless_preset" --no-build --references
else
	skip "smoke test (--skip-smoke)"
fi

if [ "$asan" -eq 1 ]; then
	# Always on lavapipe: the sanitizers are for this project's code, and a proprietary driver is
	# neither instrumented nor willing. NVIDIA's (615.71) fails vkCreateInstance under ASan, which the
	# loader reports, and LeakSanitizer then reports what it allocated before failing.
	stage "smoke test: clang-asan (address + undefined sanitizers, lavapipe)"
	./scripts/smoke-test.sh --preset clang-asan --build --xvfb --llvmpipe ${werror[@]+--werror}
	# The suites whose state hashes are pinned, held to the same values under the sanitizers, and
	# the spatial index steering reads; the file system's and the script host's, whose packs and
	# modules are bytes from a mod; the archives', whose binary reader parses every save; the
	# resource manager's, whose loaders' callbacks can move its slots; the host's, whose failed
	# start-ups and teardowns release what each phase built; net's, which reads a peer's packets; and
	# transit's, whose passages a cruise is built on, saved and loaded mid-way; geometry's, whose
	# reader decodes a model file a mod can ship and whose cook copies vertices by index; and the
	# rig loader's, the string tables', the collision baker's and render's, which refuse a mod's
	# malformed clips, translations, models and textures; audio's, whose decoders read a mod's
	# sounds; the cook's, which reads a source tree on threads of its own; and the platform's, whose
	# crash handler answers differently under the sanitiser.
	# The script suite's modules are built with the tree, not as its dependency, so they
	# are named.
	stage "unit tests: clang-asan (vfs, serialise, resource, sim, spatial, physics, transit, ai, dock, script, host, net, geometry, animation, ui, bake_collision, render, audio, cook and platform)"
	cmake --build --preset clang-asan --target jettison_vfs_tests jettison_serialise_tests jettison_resource_tests \
		jettison_sim_tests jettison_spatial_tests jettison_physics_tests jettison_transit_tests \
		jettison_ai_tests jettison_dock_tests jettison_script_tests jettison_script_test_limits jettison_script_test_rogue \
		jettison_script_test_events jettison_script_test_events_rs jettison_script_test_keys \
		jettison_script_test_keys_rs jettison_script_test_reads jettison_script_test_reads_rs \
		jettison_host_tests jettison_net_tests jettison_geometry_tests jettison_animation_tests \
		jettison_ui_tests jettison_collision_bake_tests jettison_render_tests jettison_audio_tests \
		jettison_cook_tests jettison_platform_tests
	# On lavapipe alone, for the reason above: the render suite's device tests (tests/DeviceFixture.h)
	# make an instance, which loads every driver the loader finds, and NVIDIA's leaks as it loads.
	(
		# shellcheck source=lib/headless.sh
		source scripts/lib/headless.sh
		headless_use_lavapipe || exit 1
		ctest --test-dir build/clang-asan -R '^(vfs|serialise|resource|sim|spatial|physics|transit|ai|dock|script|host|net|geometry|animation|ui|bake_collision|render|audio|cook|platform)$' \
			--output-on-failure --no-tests=error -j "$jobs"
	)
fi

complete=1
