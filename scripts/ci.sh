#!/usr/bin/env bash
#
# The gate: everything CI runs, in one command, so the worktrunk pre-merge hook and the
# GitHub workflow check exactly the same thing a developer can reproduce locally.
#
# Usage: scripts/ci.sh [--skip-smoke] [--skip-release] [--tidy] [--werror] [--asan] [--tsan]
#                      [--weekly] [--llvmpipe] [--preset NAME] [--log FILE] [--force] [--full]
#
#  --skip-smoke     Format + compile only (use when no display/driver is available)
#  --skip-release   Skip the Release build and its tests (CI runs them; hooks usually do not need
#                   them)
#  --tidy           Also run clang-tidy (off by default: it is a weekly review step, not a gate
#                   stage; it needs a configured Debug tree for its database)
#  --werror         Configure with JETTISON_WERROR=ON, so warnings fail the build
#  --asan           Build clang-asan and run the smoke test (on lavapipe, whatever else is
#                   asked), and the simulation's suites, under the sanitizers; weekly, not in a
#                   gate
#  --tsan           Build clang-tsan and run every suite under the thread sanitizer, on lavapipe;
#                   weekly, and after a change to the worker pool or anything threads share
#  --weekly         The weekly review's run: --full --asan --tsan, and every suite of the Release
#                   and CPU trees, not only their fingerprint and smoke suites
#  --llvmpipe       Force software Vulkan (lavapipe) for the smoke test, on a virtual display;
#                   without it the plain smoke test draws offscreen on the GPU the renderer chooses
#  --preset NAME    Debug preset (default: clang-debug)
#  --log FILE       Write the full output to FILE and print only the stages, the summary and, if a
#                   stage fails, its errors and last lines
#  --force          Run even when the inputs are those of a gate that passed
#  --full           Build and run everything the gate builds and runs, not only what changed since
#                   the last gate that passed
#
# A gate that passed is not run again on the same inputs (scripts/lib/gate.sh), and a gate builds and
# runs only what the change since the last one that passed reaches (scripts/affected.py).
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")/.."

# One gate or build at a time across every worktree (scripts/heavy.sh).
[ -n "${JETTISON_HEAVY_HELD:-}" ] || exec scripts/heavy.sh scripts/ci.sh "$@"

# shellcheck source=lib/gpus.sh
source scripts/lib/gpus.sh
# shellcheck source=lib/gate.sh
source scripts/lib/gate.sh
# shellcheck source=lib/asan.sh
source scripts/lib/asan.sh

# The suites are separate processes, each writing only under a temporary directory named for its
# process, so they run side by side, at the machine's core count; CTEST_PARALLEL_LEVEL overrides.
# Nothing bounds them, on CI or here (docs/build-and-gates.md, "The gate", says why).
jobs="${CTEST_PARALLEL_LEVEL:-$(nproc)}"

preset="clang-debug"
headless_preset="${JETTISON_CI_HEADLESS_PRESET:-clang-headless}"
smoke=1
release=1
tidy=0
asan=0
tsan=0
weekly=0
software=()
werror=()
log=""
force=0
full=0

while [ "$#" -gt 0 ]; do
	case "$1" in
	--skip-smoke) smoke=0; shift ;;
	--skip-release) release=0; shift ;;
	--tidy) tidy=1; shift ;;
	--werror) werror=(-DJETTISON_WERROR=ON); shift ;;
	--asan) asan=1; shift ;;
	--tsan) tsan=1; shift ;;
	--weekly) weekly=1 asan=1 tsan=1 full=1; shift ;;
	--llvmpipe) software=(--llvmpipe); shift ;;
	--preset) preset="$2"; shift 2 ;;
	--log) log="$2"; shift 2 ;;
	--force) force=1; shift ;;
	--full) full=1; shift ;;
	-h | --help) sed -n '2,32p' "$0"; exit 0 ;;
	*) echo "ci: unknown argument: $1" >&2; exit 2 ;;
	esac
done
# No GPU device nodes (Claude Code's sandbox): the hardware drivers fail to enumerate, noisily.
[ -e /dev/dri ] || software=(--llvmpipe)

# The suites a Release or CPU tree runs in a gate, by CTest label (the modules' LABELS in CMake): the
# fingerprint suites pin state hashes and the smoke suites start and serve a session. --weekly: all.
release_only='^(fingerprint|smoke)$'
cpu_only='^smoke$'
[ "$weekly" -eq 0 ] || { release_only=''; cpu_only=''; }

# The options every stage depends on, in the gate's key.
options() {
	echo "$preset $headless_preset $smoke $release $tidy $asan $tsan $weekly ${software[*]-} ${werror[*]-}"
}
# Each stage is timed, and the run ends with one line per stage whether it passed or not, so a
# reader (or an agent) can see what ran without reading the build's output. With --log that output
# goes to the file alone, and the terminal gets the stages, the summary and a failed stage's errors.
# The log is opened first, so a check that fails early leaves its own text there, not a past run's.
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
# The cards whose views are still to be tried (none, first or all), those being tried, and the run that does.
to_try=none
trying=()
views=""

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

# What a pass leaves to a later gate.
say_owed() {
	say "NOT TRIED on a card: the reference views, by these drivers; the next --full gate with one free besides the monitor's tries them"
}

# A stage not run, and why.
skip() {
	end_stage
	summary+=("$(printf 'skip        %s (skipped: %s)' "$1" "$2")")
	say "==> $1: skipped: $2"
}

end_stage() {
	if [ -n "$current" ]; then
		summary+=("$(printf 'ok   %5ds  %s' $((SECONDS - stage_start)) "$current")")
	fi
	current=""
}

finish() {
	local status=$?
	# The views on a card stop at those being drawn, as after one that failed.
	[ -z "$views" ] || touch "build/$headless_preset/frames-gpu/failed" || true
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
		else
			if [ "$to_try" = none ]; then
				rm -f "$owed_file"
			else
				mkdir -p "$(dirname "$owed_file")"
				echo "$to_try" >"$owed_file"
				log="" say_owed
			fi
			gate_record_passed "$key" "$(options)"
		fi
	} | if [ -n "$log" ]; then tee -a "$log" >&3; else cat; fi
}
trap finish EXIT

# The Markdown's links and the kanban's cards, and the scripts' own tests, on every run, the cache
# below unread until they pass.
stage "documents: markdown links, kanban cards, the scripts' tests"
gate_doc_checks source/tools/unreal/test_jettison_unreal.py

end_stage
# What a gate could not try on a card is left beside its base, "all" or "first" as below, and the next one
# with a card free besides the monitor's tries it, whatever changed.
owed_file="$(gate_base_file "$(options)")-views"
owed="$(cat "$owed_file" 2>/dev/null || true)"
gpus=()
[ "$smoke" -eq 0 ] || [ ${#software[@]} -gt 0 ] || mapfile -t gpus < <(usable_gpus)
paying=0
[ -z "$owed" ] || [ ${#gpus[@]} -lt 2 ] || [ "$full" -eq 0 ] || paying=1
head="$(gate_tree)" && key="$(gate_key_of "$head" "$(options)")" ||
	{ echo "gate FAILED: the inputs have no key" >&2; exit 1; }
if [ "$force" -eq 0 ] && [ "$full" -eq 0 ] && message="$(gate_passed_before "$key")"; then
	say "$message"
	[ -z "$owed" ] || say_owed
	trap - EXIT
	exit 0
fi

# What the change since the last gate that passed with these options reaches, or everything: the files
# that reach every target without one of their own are scripts/affected.py's, and these are this
# repository's.
affected() {
	python3 scripts/affected.py --root "$PWD" --base "$base" --head "$head" \
		--everything 'source/external/*' --everything scripts/smoke-test.sh --everything scripts/capture.sh "$@"
}
stage "scope (scripts/affected.py)"
everything=1
# Whether what is reached is gone through whole: the Release and CPU trees, every reference view, and those on the
# cards. With --full, and where there is no pass to measure a change from.
whole="$full"
views_due=()
# The cards the reference views are to be tried on: all of them by a driver no gate has passed with, and
# weekly; the first, whose driver is the others', for a program that changed, or the compiler that makes
# them (devenv.lock).
if ! base="$(gate_base "$(options)")"; then
	reach="everything: $base"
	to_try=all
	whole=1
else
	found="$(affected --print scope changed views)"
	{
		read -r reach
		read -ra changed || true
		read -ra views_due || true
	} <<<"$found"
	[ "$whole" -eq 0 ] || views_due=()
	case " ${changed[*]}" in *" assets/shaders/"* | *" devenv.lock"*) to_try=first ;; esac
	[ "$weekly" -eq 0 ] || to_try=all
	if [ "$full" -eq 1 ]; then
		reach="everything: --full"
	elif [ "$reach" = some ]; then
		everything=0
		reach="what changed since the gate passed on tree ${base::12} reaches (${#changed[@]} files)"
	fi
fi
if [ "$owed" = all ] || [ "$to_try" = none ]; then to_try="${owed:-$to_try}"; fi
# Off the workstation no card has a name to try them on.
[ ${#gpus[@]} -gt 0 ] || to_try=none
[ "$paying" -eq 0 ] || reach+=", and the reference views an earlier gate could not try on a card"
current="scope: $reach"
say "==> $current"
if [ "$reach" = documents ]; then
	skip "format, builds, clang-tidy, suites and smoke tests" "only documents changed"
	complete=1
	exit 0
fi

# Configures a tree, asking CMake's file API for its target graph, and reads what the change reaches
# in it: the targets to build and the suites to run. With everything to run both stay empty.
configure() {
	local dir="build/$1" found
	mkdir -p "$dir/.cmake/api/v1/query"
	touch "$dir/.cmake/api/v1/query/codemodel-v2"
	cmake --preset "$1" ${werror[@]+"${werror[@]}"}
	targets=()
	suites=()
	if [ "$everything" -eq 0 ] && [[ "$reach" != documents* ]]; then
		found="$(affected --build-dir "$dir" --print targets tests)"
		{
			read -ra targets
			read -ra suites || true
		} <<<"$found"
	fi
}

# The stages of a configured tree: its build, then, once the command given after it has run (clang-tidy,
# or :), its suites; each skipped when the change reaches none of it. ONLY, a CTest label regex or
# empty, narrows the suites to those it labels (the fingerprint and smoke suites of Release and CPU).
build_and_test() {
	local preset="$1" only="$2" select=() reached=1
	shift 2
	[ -z "$only" ] || select=(-L "$only")
	if [ "$everything" -eq 1 ]; then
		stage "build: $preset"
		cmake --build --preset "$preset"
	elif [ ${#targets[@]} -gt 0 ]; then
		stage "build: $preset (${#targets[@]} targets reached)"
		cmake --build --preset "$preset" --target "${targets[@]}"
	else
		skip "build: $preset" "nothing it covers changed"
	fi
	"$@"
	if [ "$everything" -eq 0 ]; then
		if [ ${#suites[@]} -eq 0 ]; then
			reached=0
		else
			select+=(-R "^($(IFS='|'; echo "${suites[*]}"))\$")
			# The suites reached that the labels leave out are not run either.
			[[ "$(ctest --test-dir "build/$preset" -N "${select[@]}")" != *$'\nTotal Tests: 0'* ]] || reached=0
		fi
	fi
	if [ "$reached" -eq 0 ]; then
		skip "unit tests: $preset (CTest${only:+ -L $only})" "nothing they cover changed"
	else
		stage "unit tests: $preset (CTest${only:+ -L $only}${suites[*]:+: ${suites[*]}})"
		ctest --test-dir "build/$preset" --output-on-failure --no-tests=error -j "$jobs" \
			${select[@]+"${select[@]}"}
	fi
}

# clang-tidy (only with --tidy) straight after the build that makes its database and generated headers.
run_tidy() {
	if [ "$tidy" -eq 1 ]; then
		stage "clang-tidy (.clang-tidy, $preset database)"
		./scripts/tidy.sh --summary --build-dir "build/$preset"
	else
		skip "clang-tidy" "off unless --tidy"
	fi
}

stage "format gate (.clang-format, clang-format $(clang-format --version | awk '{print $NF}'))"
./scripts/format-check.sh

stage "configure: $preset"
configure "$preset"
# The Debug tree's reach decides the stages that have no tree of their own: the smoke tests and the
# sanitised suites.
debug_targets=" ${targets[*]-} "
debug_suites=" ${suites[*]-} "
build_and_test "$preset" '' run_tidy

if [ "$whole" -eq 0 ]; then
	skip "clang-release and clang-cpu, builds and tests" "off unless --full"
elif [ "$release" -eq 1 ]; then
	# The simulation's state hashes are pinned in the suites, and have to be the same in every
	# build: this is where Release, the build a server runs, is held to the Debug build's values. Its
	# build, the fingerprint suites that pin them and the smoke suites only; --weekly runs the rest.
	stage "configure: clang-release"
	configure clang-release
	build_and_test clang-release "$release_only" :
else
	skip "clang-release build and tests" "--skip-release"
fi

# The CPU engine a game's server builds (Manifest's H03): no presentation, and Vulkan refused to
# find_package, so a configure that looks for it fails here. Its build and smoke suites only, as for
# Release; --weekly runs the CPU modules' suites.
if [ "$whole" -eq 1 ]; then
	stage "configure: clang-cpu (no presentation, no Vulkan)"
	configure clang-cpu
	build_and_test clang-cpu "$cpu_only" :
fi

# What the smoke tests and the reference frames run is render_test and the two samples, whose
# targets depend on the engine's assets and the test content, the frames' views among them.
drawn=$everything
case "$debug_targets" in *" render_test "* | *" ground "* | *" sound-lab "*) drawn=1 ;; esac
[ "$paying" -eq 0 ] || drawn=1

if [ "$smoke" -eq 1 ] && [ "$drawn" -eq 0 ]; then
	skip "smoke test and reference frames" "nothing they cover changed"
elif [ "$smoke" -eq 1 ]; then
	# From the packed assets, the engine's and the test content's, as a shipped build runs; the
	# reference frames and the sanitised run read the staged directory.
	# Offscreen on a GPU where there is one, since no NVIDIA card can present under Xvfb; on lavapipe
	# under Xvfb, through the swapchain, as CI and the pre-merge hook run it (--llvmpipe), or where
	# there are no device nodes.
	# On lythir, on each card free to draw (scripts/lib/gpus.sh): the 5070 Ti unless the local AI holds
	# it, then the 5060 Ti; elsewhere on the one the renderer chooses.
	if [ ${#software[@]} -eq 0 ]; then
		mapfile -t gpus < <(usable_gpus)
		[ ${#gpus[@]} -gt 0 ] || gpus=("")
		build_smoke=--build
		# The runs that may hang a card are for the one with the monitor only once the other has passed them.
		every_hit=()
		if [ ${#gpus[@]} -eq 1 ] && [ -n "${gpus[0]}" ]; then
			every_hit=(--no-every-hit)
			skip "every kind of hit by every lamp" "only the monitor's card is free"
			[ "$to_try" = none ] || skip "reference views tried on a card" "only the monitor's card is free"
		elif [ "$to_try" = all ]; then
			trying=("${gpus[@]}")
		elif [ "$to_try" = first ]; then
			trying=("${gpus[0]}")
		fi
		# One card's smoke test, and no views on a card, which stay owed.
		[ "$whole" -eq 1 ] || { trying=(); gpus=("${gpus[0]}"); }
		for gpu in "${gpus[@]}"; do
			stage "smoke test: $headless_preset (offscreen, ${gpu:-GPU}, packed)"
			./scripts/smoke-test.sh --preset "$headless_preset" "$build_smoke" --offscreen --packed \
				${gpu:+--gpu "$gpu"} ${every_hit[@]+"${every_hit[@]}"} ${werror[@]+--werror}
			build_smoke=--no-build
		done
	else
		stage "smoke test: $headless_preset (X11 GLFW build, virtual display, packed)"
		./scripts/smoke-test.sh --preset "$headless_preset" --build --xvfb --packed ${software[@]+"${software[@]}"} ${werror[@]+--werror}
	fi
	# The frames phase 10 is judged by, against the references kept beside views.txt; always on
	# lavapipe, which the references were taken on (scripts/capture.sh).
	if [ ${#trying[@]} -eq 0 ]; then
		stage "reference frames: $headless_preset (lavapipe, virtual display${views_due[*]:+, ${#views_due[@]} views})"
		./scripts/capture.sh --preset "$headless_preset" --no-build --references ${views_due[@]+"${views_due[@]}"}
	else
		# Beside them, the same views on the cards, one card after another: lavapipe has the cores, and a card's
		# views take two. Both are heard out, and the summary has how each went.
		stage "reference frames: $headless_preset (lavapipe, virtual display), and the views tried on a card"
		mkdir -p "build/$headless_preset"
		views_log="build/$headless_preset/views-tried.log"
		try_views() {
			local card
			for card in "${trying[@]}"; do
				if ! ./scripts/capture.sh --preset "$headless_preset" --no-build --references --gpu "$card"; then
					echo "tried: $card FAILED in $((SECONDS - stage_start)) s"
					return 1
				fi
				echo "tried: $card passed in $((SECONDS - stage_start)) s"
			done
		}
		try_views >"$views_log" 2>&1 &
		views=$!
		went="lavapipe passed"
		./scripts/capture.sh --preset "$headless_preset" --no-build --references --beside-card || went="lavapipe FAILED"
		went+=" in $((SECONDS - stage_start)) s"
		wait "$views" && to_try=none
		views=""
		went+="$(sed -n 's/^tried: /, /p' "$views_log" | tr -d '\n')"
		cat "$views_log"
		current+=": $went"
		say "$went"
		[[ "$went" != *FAILED* ]]
	fi
else
	skip "smoke test and reference frames" "--skip-smoke"
fi

if [ "$asan" -eq 1 ]; then
	# Always on lavapipe: the sanitizers are for this project's code, and a proprietary driver is
	# neither instrumented nor willing. NVIDIA's (615.71) fails vkCreateInstance under ASan, which the
	# loader reports, and LeakSanitizer then reports what it allocated before failing.
	if [ "$drawn" -eq 1 ]; then
		stage "smoke test: clang-asan (address + undefined sanitizers, lavapipe)"
		./scripts/smoke-test.sh --preset clang-asan --build --xvfb --llvmpipe ${werror[@]+--werror}
	else
		skip "smoke test: clang-asan" "nothing it covers changed"
	fi
	# The suites, and why each is there, are listed in scripts/lib/asan.sh; of them, those the change
	# reaches in the Debug tree, whose suites are the sanitised tree's.
	if [ "$everything" -eq 0 ]; then
		reached=()
		for suite in "${asan_suites[@]}"; do
			case "$debug_suites" in *" $suite "*) reached+=("$suite") ;; esac
		done
		asan_suites=(${reached[@]+"${reached[@]}"})
	fi
fi
if [ "$asan" -eq 1 ] && [ ${#asan_suites[@]} -eq 0 ]; then
	skip "unit tests: clang-asan" "nothing they cover changed"
elif [ "$asan" -eq 1 ]; then
	stage "$(asan_title)"
	cmake --preset clang-asan ${werror[@]+"${werror[@]}"}
	mapfile -t asan_build < <(asan_build_targets)
	cmake --build --preset clang-asan --target "${asan_build[@]}"
	# On lavapipe alone, for the reason above: the render suite's device tests (tests/DeviceFixture.h)
	# make an instance, which loads every driver the loader finds, and NVIDIA's leaks as it loads.
	# With lavapipe given, a device test that cannot make its device fails rather than going unrun.
	(
		# shellcheck source=lib/headless.sh
		source scripts/lib/headless.sh
		headless_use_lavapipe || exit 1
		export JETTISON_REQUIRE_DEVICE=1
		ctest --test-dir build/clang-asan -R "$(asan_pattern)" \
			--output-on-failure --no-tests=error -j "$jobs"
	)
fi

if [ "$tsan" -eq 1 ]; then
	# Every suite, in a tree of its own (it cannot share a build with ASan), on lavapipe as the
	# sanitised suites are: scripts/lib/headless.sh.
	stage "unit tests: clang-tsan (thread sanitizer, every suite, lavapipe)"
	cmake --preset clang-tsan ${werror[@]+"${werror[@]}"}
	cmake --build --preset clang-tsan
	(
		# shellcheck source=lib/headless.sh
		source scripts/lib/headless.sh
		headless_use_lavapipe || exit 1
		export JETTISON_REQUIRE_DEVICE=1
		ctest --preset clang-tsan --no-tests=error -j "$jobs"
	)
fi

complete=1
