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
#  --preset NAME    Debug preset (default: clang-debug), whose tree the suites, the smoke test and the
#                   reference views all run from
#  --log FILE       Write the full output to FILE and print only the stages, the summary and, if a
#                   stage fails, its errors and last lines
#  --force          Run even when the inputs are those of a gate that passed, and keep nothing of one that failed
#  --full           Build and run everything the gate builds and runs, not only what changed since
#                   the last gate that passed
#
# A gate that passed is not run again on the same inputs (scripts/lib/gate.sh), and a gate builds and
# runs only what the change since the last one that passed reaches (scripts/affected.py).
#
# A stage that fails does not end the run: those that need nothing of it go on, and the summary has all that
# failed. The run after it does what failed, what was not come to and what the mend reaches, and passes when
# nothing is left (--force begins anew).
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
	-h | --help) sed -n '2,37p' "$0"; exit 0 ;;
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
	echo "$preset $smoke $release $tidy $asan $tsan $weekly ${software[*]-} ${werror[*]-}"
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
# The stages that failed, and what the log has of each.
failed=()
told=()
current=""
started=$SECONDS
stage_start=$SECONDS
stage_line=0
complete=0
# The cards whose views are still to be tried (none, first or all), those being tried, and the run that does.
to_try=none
trying=()
views=""
# What a gate is made of, each a stage or more that pass or fail together: by each, the tree it last passed on, or
# none, and the names of those of its suites or views that failed there. The change since that tree and those names
# are what it has still to do. The reference views have besides all that were chosen for this change, which are
# drawn again when the mend reaches what draws them.
declare -A since=() owes=()
units=("$preset" smoke views cards clang-release clang-cpu asan-smoke clang-asan clang-tsan)
chosen=""
# Whether those are known yet, and so worth keeping when the run fails.
planned=0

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

# The stage under way failed. What the log has of it is taken now, since the next stage's lines follow its own.
fail_stage() {
	summary+=("$(printf 'FAIL %5ds  %s' $((SECONDS - stage_start)) "$current")")
	failed+=("$current")
	if [ -n "$log" ]; then
		local lines
		lines="$(tail -n +"$((stage_line + 1))" "$log")"
		told+=("$(
			echo "--- errors in '$current' (full output: $log)"
			grep -E '[Ee]rror:|ERROR|FAILED|[Ff]ailed|\*\*\*|Assertion|\[vulkan:error\]' <<<"$lines" | head -n 40 || true
			echo "--- last lines"
			grep -vE '^\[[0-9]+/[0-9]+\] ' <<<"$lines" | tail -n 15 || true
		)")
	fi
	say "==> FAILED: $current"
	current=""
}

# Runs a stage's command. One that fails fails the stage, and so the gate, and the caller (status 1) leaves out what
# needs it.
run() {
	"$@" || { fail_stage; return 1; }
}

# The end of a run that came to its end, whatever failed on the way.
conclude() {
	end_stage
	complete=1
	exit $((${#failed[@]} > 0))
}

# A stage passed on this tree, but for the suites or views named.
advance() {
	since[$1]="$head"
	owes[$1]="${*:2}"
}

finish() {
	local status=$?
	# The views on a card stop at those being drawn, as after one that failed.
	[ -z "$views" ] || touch "build/$preset/frames-gpu/failed" || true
	if [ "$complete" -eq 0 ]; then
		# A signal ends the run with the status of the last command that finished, which is often 0.
		[ "$status" -ne 0 ] || status=143
		[ -z "$current" ] || fail_stage
	fi
	{
		[ ${#told[@]} -eq 0 ] || printf '%s\n' "${told[@]}"
		echo "--- gate summary ($((SECONDS - started)) s)"
		printf '%s\n' "${summary[@]}"
		if [ "$status" -ne 0 ]; then
			[ "$planned" -eq 0 ] || keep_attempt
			echo "gate FAILED (exit $status)"
		else
			if [ "$to_try" = none ]; then
				rm -f "$owed_file"
			else
				mkdir -p "$(dirname "$owed_file")"
				echo "$to_try" >"$owed_file"
				log="" say_owed
			fi
			rm -f "$attempt_file"
			gate_record_passed "$key" "$(options)"
		fi
	} | if [ -n "$log" ]; then tee -a "$log" >&3; else cat; fi
}

# A run that failed is kept beside the base: what passed in it, for the next run to begin from, unless the tree was
# edited while it ran.
keep_attempt() {
	local unit now
	now="$(gate_tree)" && now="$(gate_key_of "$now" "$(options)")" && [ "$now" = "$key" ] ||
		{ echo "the inputs changed while it ran: what passed is not kept"; return 0; }
	mkdir -p "$(dirname "$attempt_file")"
	{
		echo "drivers $(gate_drivers | sha256sum)"
		echo "whole $whole"
		echo "chosen $chosen"
		for unit in "${units[@]}"; do echo "$unit ${since[$unit]} ${owes[$unit]}"; done
	} >"$attempt_file.part" && mv "$attempt_file.part" "$attempt_file"
	echo "what passed is kept: the next run does what failed, what was not come to and what changes until then"
}

# Takes up the run that failed last with these options, if there is one, by the same drivers, whose trees Git still
# has; a --full run only one that went through everything too.
resume() {
	local unit tree rest past_drivers past_whole past_chosen
	[ "$force" -eq 0 ] && [ -e "$attempt_file" ] || return 1
	{
		read -r _ past_drivers
		read -r _ past_whole
		read -r _ past_chosen || true
		[ "$past_drivers" = "$(gate_drivers | sha256sum)" ] && [ "$past_whole" -ge "$full" ] || return 1
		while read -r unit tree rest; do
			[ "$tree" = none ] || git cat-file -e "$tree^{tree}" 2>/dev/null || return 1
			since[$unit]="$tree"
			owes[$unit]="$rest"
		done
	} <"$attempt_file"
	whole="$past_whole"
	chosen="$past_chosen"
}
trap finish EXIT

# The Markdown's links and the kanban's cards, and the scripts' own tests, on every run, the cache
# below unread until they pass.
stage "documents: markdown links, kanban cards, the scripts' tests"
run gate_doc_checks source/tools/unreal/test_jettison_unreal.py || true

end_stage
# What a gate could not try on a card is left beside its base, "all" or "first" as below, and the next one
# with a card free besides the monitor's tries it, whatever changed.
owed_file="$(gate_base_file "$(options)")-views"
owed="$(cat "$owed_file" 2>/dev/null || true)"
attempt_file="$(gate_base_file "$(options)")"
attempt_file="${attempt_file/base-/attempt-}"
gpus=()
[ "$smoke" -eq 0 ] || [ ${#software[@]} -gt 0 ] || mapfile -t gpus < <(usable_gpus)
paying=0
[ -z "$owed" ] || [ ${#gpus[@]} -lt 2 ] || [ "$full" -eq 0 ] || paying=1
head="$(gate_tree)" && key="$(gate_key_of "$head" "$(options)")" ||
	{ echo "gate FAILED: the inputs have no key" >&2; exit 1; }
if [ "$force" -eq 0 ] && [ "$full" -eq 0 ] && message="$(gate_passed_before "$key")"; then
	[ ${#failed[@]} -eq 0 ] || conclude
	say "$message"
	[ -z "$owed" ] || say_owed
	trap - EXIT
	exit 0
fi

# What the change since a tree reaches: the files that reach every target without one of their own are
# scripts/affected.py's, and these are this repository's.
affected() {
	python3 scripts/affected.py --root "$PWD" --base "$1" --head "$head" \
		--everything scripts/smoke-test.sh --everything scripts/capture.sh --everything scripts/lib/headless.sh "${@:2}"
}
# Begins from the last gate that passed, or from nothing: with --full, and where there is no pass to measure a change
# from. Whole is whether what is reached is gone through whole: the Release and CPU trees, every reference view, and
# those on the cards.
begin() {
	local unit base from
	chosen=""
	whole="$full"
	if ! base="$(gate_base "$(options)")"; then
		scope="everything: $base"
		base=none
		whole=1
	elif [ "$full" -eq 1 ]; then
		scope="everything: --full"
	else
		scope="$(affected "$base" --print scope)"
	fi
	from="$base"
	[ "$full" -eq 0 ] || from=none
	for unit in "${units[@]}"; do since[$unit]="$from" owes[$unit]=""; done
	# The cards the reference views are to be tried on: all of them by a driver no gate has passed with, and
	# weekly; the first, whose driver is the others', for a program that changed, or the compiler that makes
	# them (devenv.lock).
	since[cards]="$base"
	[ "$weekly" -eq 0 ] || since[cards]=none
	# Every suite, whatever changed: --tsan is asked for where no change shows what threads share.
	since[clang-tsan]=none
	if [ "$scope" = some ]; then
		scope="what changed since the gate passed on tree ${base::12} reaches ($(affected "$base" --print changed | wc -w) files)"
	fi
}

stage "scope (scripts/affected.py)"
if resume; then
	scope="what the last run of the gate left, which failed, and what changed since"
else
	begin
fi
planned=1
if [ "${since[cards]}" = none ]; then
	to_try=all
else
	case " $(affected "${since[cards]}" --print changed) " in
	*" assets/shaders/"* | *" devenv.lock "*) to_try=first ;;
	esac
fi
if [ "$owed" = all ] || [ "$to_try" = none ]; then to_try="${owed:-$to_try}"; fi
# Off the workstation no card has a name to try them on.
[ ${#gpus[@]} -gt 0 ] || to_try=none
[ "$paying" -eq 0 ] || scope+=", and the reference views an earlier gate could not try on a card"
current="scope: $scope"
say "==> $current"
if [ "$scope" = documents ]; then
	skip "format, builds, clang-tidy, suites and smoke tests" "only documents changed"
	conclude
fi

# Configures a tree, asking CMake's file API for its target graph.
configure() {
	mkdir -p "build/$1/.cmake/api/v1/query" &&
		touch "build/$1/.cmake/api/v1/query/codemodel-v2" &&
		cmake --preset "$1" ${werror[@]+"${werror[@]}"}
}

# What a stage has still to do, by the target graph of a configured tree: everything, or the targets to build and the
# suites to run that the change since it last passed reaches, with the suites that failed then. With everything both
# stay empty.
plan() {
	local from="${since[$1]}" found
	everything=1
	targets=()
	suites=()
	[ "$from" != none ] || return 0
	# Said to end the run, as set -e does not in a function whose caller looks at its status: with nothing found,
	# nothing would be reached.
	found="$(affected "$from" --print scope)" || exit 1
	case "$found" in
	everything*) return 0 ;;
	# Words in a target's directory are none of its inputs.
	documents) from="$head" ;;
	esac
	everything=0
	found="$(affected "$from" --build-dir "$2" --owed "${owes[$1]}" --print targets tests)" || exit 1
	{
		read -ra targets
		read -ra suites || true
	} <<<"$found"
}

# Whether the change since a stage last passed reaches what the smoke tests and the reference frames run, render_test
# and the two samples, whose targets depend on the engine's assets and the test content, the frames' views among them.
draws() {
	plan "$1" "build/$preset"
	[ "$everything" -eq 0 ] || return 0
	case " ${targets[*]-} " in *" render_test "* | *" ground "* | *" sound-lab "*) return 0 ;; esac
	return 1
}

# The stages of a tree: its configure, its build, then, once the command given after it has run (clang-tidy,
# or :), its suites; each skipped when the change reaches none of it. ONLY, a CTest label regex or
# empty, narrows the suites to those it labels (the fingerprint and smoke suites of Release and CPU). A
# build goes on past what does not compile, to say all that does not, and its suites are then not run: they
# would be those of an earlier build. Returns 1 where it is not built.
build_and_test() {
	local preset="$1" only="$2" select=() failures="build/$1/Testing/Temporary/LastTestsFailed.log"
	shift 2
	[ -z "$only" ] || select=(-L "$only")
	stage "configure: $preset"
	run configure "$preset" || { skip "build and unit tests: $preset" "it did not configure"; return 1; }
	configured=1
	plan "$preset" "build/$preset"
	if [ "$everything" -eq 1 ] || [ ${#targets[@]} -gt 0 ]; then
		stage "build: $preset${targets[*]:+ (${#targets[@]} targets reached)}"
		run cmake --build --preset "$preset" ${targets[@]+--target "${targets[@]}"} -- -k 0 ||
			{ skip "unit tests: $preset" "it did not build"; return 1; }
	else
		skip "build: $preset" "nothing it covers changed"
	fi
	"$@"
	if [ "$everything" -eq 0 ]; then
		select+=(-R "^($(IFS='|'; echo "${suites[*]-}"))\$")
		# The suites reached that the labels leave out are not run either.
		if [ ${#suites[@]} -eq 0 ] || [[ "$(ctest --test-dir "build/$preset" -N "${select[@]}")" == *$'\nTotal Tests: 0'* ]]; then
			skip "unit tests: $preset (CTest${only:+ -L $only})" "nothing they cover changed"
			advance "$preset"
			return 0
		fi
	fi
	stage "unit tests: $preset (CTest${only:+ -L $only}${suites[*]:+: ${suites[*]}})"
	run_suites "$preset" "$failures" ${select[@]+"${select[@]}"}
}

# Runs a tree's suites, those CTest's arguments choose, and keeps the names of those that fail as what it owes.
run_suites() {
	local unit="$1" failures="$2"
	shift 2
	rm -f "$failures"
	if run test_tree "$unit" --no-tests=error -j "$jobs" "$@"; then
		advance "$unit"
	elif [ -s "$failures" ]; then
		# A line each, its number before its name.
		# shellcheck disable=SC2046 # words
		advance "$unit" $(cut -d: -f2 "$failures")
	fi
}

# CTest over a tree. The sanitised ones are on lavapipe alone: the render suite's device tests (tests/DeviceFixture.h)
# make an instance, which loads every driver the loader finds, and NVIDIA's leaks as it loads. With
# lavapipe given, a device test that cannot make its device fails rather than going unrun.
test_tree() {
	local preset="$1" where=(--test-dir "build/$1" --output-on-failure)
	shift
	case "$preset" in
	clang-asan | clang-tsan)
		# clang-tsan's preset has the sanitiser's options.
		[ "$preset" = clang-asan ] || where=(--preset clang-tsan)
		(
			# shellcheck source=lib/headless.sh
			source scripts/lib/headless.sh
			headless_use_lavapipe || exit 1
			export JETTISON_REQUIRE_DEVICE=1
			ctest "${where[@]}" "$@"
		)
		;;
	*) ctest "${where[@]}" "$@" ;;
	esac
}

# clang-tidy (only with --tidy) straight after the build that makes its database and generated headers.
run_tidy() {
	if [ "$tidy" -eq 1 ]; then
		stage "clang-tidy (.clang-tidy, $preset database)"
		run ./scripts/tidy.sh --summary --build-dir "build/$preset" || true
	else
		skip "clang-tidy" "off unless --tidy"
	fi
}

stage "format gate (.clang-format, clang-format $(clang-format --version | awk '{print $NF}'))"
run ./scripts/format-check.sh || true

configured=0
built=1
build_and_test "$preset" '' run_tidy || built=0
# The Debug tree's target graph decides the stages that have none of their own: the smoke tests and the
# sanitised suites.
if [ "$configured" -eq 0 ]; then
	skip "every other stage" "$preset did not configure"
	conclude
fi

if [ "$whole" -eq 0 ]; then
	skip "clang-release and clang-cpu, builds and tests" "off unless --full"
elif [ "$release" -eq 1 ]; then
	# The simulation's state hashes are pinned in the suites, and have to be the same in every
	# build: this is where Release, the build a server runs, is held to the Debug build's values. Its
	# build, the fingerprint suites that pin them and the smoke suites only; --weekly runs the rest.
	build_and_test clang-release "$release_only" : || true
else
	skip "clang-release build and tests" "--skip-release"
fi

# The CPU engine a game's server builds (Manifest's H03): no presentation, and Vulkan refused to
# find_package, so a configure that looks for it fails here. Its build and smoke suites only, as for
# Release; --weekly runs the CPU modules' suites.
[ "$whole" -eq 0 ] || build_and_test clang-cpu "$cpu_only" : || true

# The reference views among the words given, each once: one that failed may have been taken away since.
views_named() {
	{ tr -s ' ' '\n' <<<"$1" | grep -xFf <(awk '!/^#/ { print $1 }' source/test/frames/views.txt | grep .) || true; } | sort -u | paste -sd' '
}

# What is due of the smoke test, of the reference views and of the tries on the cards.
smoke_due=0
views_due=()
if [ "$smoke" -eq 1 ] && [ "$built" -eq 1 ]; then
	# What an earlier gate could not try on a card is tried with a smoke test of it, whatever changed.
	if [ "$paying" -eq 1 ] || draws smoke; then smoke_due=1; fi
	due="${owes[views]}"
	touched=""
	[ "${since[views]}" = none ] || touched="$(affected "${since[views]}" --touched --print views)" || exit 1
	if draws views; then
		# All of those chosen for the change, where a run that failed has drawn them: the mend reaches them all.
		if [ -n "$chosen" ]; then
			due="$chosen"
		elif [ "$whole" -eq 1 ]; then
			due=all
		else
			due="$(affected "${since[views]}" --print views)" || exit 1
		fi
	fi
	[ "$due" = all ] || due="$(views_named "$due $touched")"
	read -ra views_due <<<"$due"
	if [ "$due" = all ] || [ "$chosen" = all ]; then chosen=all; else chosen="$(views_named "$chosen $due")"; fi
fi

# From the packed assets, the engine's and the test content's, as a shipped build runs; the
# reference frames and the sanitised run read the staged directory.
# Offscreen on a GPU where there is one, since no NVIDIA card can present under Xvfb; on lavapipe
# under Xvfb, through the swapchain, as CI and the pre-merge hook run it (--llvmpipe), or where
# there are no device nodes.
# On lythir, on each card free to draw (scripts/lib/gpus.sh): the 5070 Ti unless the local AI holds
# it, then the 5060 Ti; elsewhere on the one the renderer chooses.
smoke_test() {
	local build=--build gpu every_hit=()
	if [ ${#software[@]} -gt 0 ]; then
		stage "smoke test: $preset (lavapipe, virtual display, packed)"
		run ./scripts/smoke-test.sh --preset "$preset" --build --xvfb --packed "${software[@]}" ${werror[@]+--werror}
		return
	fi
	# The runs that may hang a card are for the one with the monitor only once the other has passed them.
	if [ ${#gpus[@]} -eq 1 ] && [ -n "${gpus[0]}" ]; then
		every_hit=(--no-every-hit)
		skip "every kind of hit by every lamp" "only the monitor's card is free"
	fi
	for gpu in "${gpus[@]}"; do
		stage "smoke test: $preset (offscreen, ${gpu:-GPU}, packed)"
		run ./scripts/smoke-test.sh --preset "$preset" "$build" --offscreen --packed \
			${gpu:+--gpu "$gpu"} ${every_hit[@]+"${every_hit[@]}"} ${werror[@]+--werror} || return 1
		build=--no-build
		# One card's, unless everything is gone through.
		[ "$whole" -eq 1 ] || return 0
	done
}

# The same views on the cards, one card after another, and the UI's edges, which lavapipe does not draw as it should.
try_views() {
	local card
	for card in "${trying[@]}"; do
		if ! ./scripts/capture.sh --preset "$preset" --no-build --references --gpu "$card"; then
			echo "tried: $card FAILED in $((SECONDS - stage_start)) s"
			return 1
		fi
		if ! JETTISON_PROBE_GPU="$card" "build/$preset/source/engine/render/jettison_render_tests" \
			--test-case="OverlayRenderer:*"; then
			echo "tried: $card FAILED the UI's edges"
			return 1
		fi
		echo "tried: $card passed in $((SECONDS - stage_start)) s"
	done
}

# The frames phase 10 is judged by, against the references kept beside views.txt; always on
# lavapipe, which the references were taken on (scripts/capture.sh). Beside them, where there is cause, the views
# on the cards: lavapipe has the cores, and a card's views take two. Both are heard out, and the summary has how each went.
reference_views() {
	local views_log="build/$preset/views-tried.log" undone="build/$preset/frames/undone" went=() names=() beside=() build=()
	[ "${views_due[*]}" = all ] || names=(${views_due[@]+"${views_due[@]}"})
	# The smoke test has built what draws them.
	[ "$smoke_due" -eq 0 ] || build=(--no-build)
	local title="reference frames: $preset (lavapipe, virtual display${names[*]:+, ${#names[@]} views})"
	[ ${#trying[@]} -eq 0 ] || title+=", and the views tried on a card"
	[ ${#views_due[@]} -gt 0 ] || title="reference views tried on a card"
	stage "$title"
	mkdir -p "build/$preset"
	if [ ${#trying[@]} -gt 0 ]; then
		if [ "$smoke_due" -eq 0 ]; then
			run cmake --build --preset "$preset" --target render_test ground jettison_render_tests || return 0
			build=(--no-build)
		fi
		beside=(--beside-card)
		try_views >"$views_log" 2>&1 &
		views=$!
	fi
	if [ ${#views_due[@]} -gt 0 ]; then
		rm -f "$undone"
		if ./scripts/capture.sh --preset "$preset" ${build[@]+"${build[@]}"} --references ${beside[@]+"${beside[@]}"} ${names[@]+"${names[@]}"}; then
			went+=("lavapipe passed in $((SECONDS - stage_start)) s")
			advance views
		else
			went+=("lavapipe FAILED in $((SECONDS - stage_start)) s")
			# The names of those that failed, or no file where the run did not come to them.
			# shellcheck disable=SC2046 # words
			[ ! -s "$undone" ] || advance views $(<"$undone")
		fi
	fi
	if [ -n "$views" ]; then
		if wait "$views"; then
			to_try=none
			# Tried, so no more owed, whatever else of this run fails.
			rm -f "$owed_file"
			advance cards
		fi
		views=""
		went+=("$(sed -n 's/^tried: //p' "$views_log" | paste -sd, | sed 's/,/, /g')")
		cat "$views_log"
	fi
	[ ${#trying[@]} -eq 0 ] || current+=": $(printf '%s\n' "${went[@]}" | paste -sd, | sed 's/,/, /g')"
	[[ "${went[*]}" != *FAILED* ]] || fail_stage
}

if [ "$smoke" -eq 0 ]; then
	skip "smoke test and reference frames" "--skip-smoke"
elif [ "$built" -eq 0 ]; then
	skip "smoke test and reference frames" "$preset was not built"
else
	# The cards to try the views on. A gate that does not go through everything tries none, and leaves them owed.
	if [ ${#software[@]} -eq 0 ]; then
		mapfile -t gpus < <(usable_gpus)
		[ ${#gpus[@]} -gt 0 ] || gpus=("")
		if [ "$to_try" != none ] && [ ${#gpus[@]} -eq 1 ] && [ -n "${gpus[0]}" ]; then
			skip "reference views tried on a card" "only the monitor's card is free"
		elif [ "$whole" -eq 1 ] && [ "$to_try" = all ]; then
			trying=("${gpus[@]}")
		elif [ "$whole" -eq 1 ] && [ "$to_try" = first ]; then
			trying=("${gpus[0]}")
		fi
	fi
	if [ "$smoke_due" -eq 0 ]; then
		skip "smoke test" "nothing it covers changed"
	elif smoke_test; then
		advance smoke
	elif [ ${#trying[@]} -gt 0 ]; then
		# What hangs a card takes the desktop with it.
		trying=()
		skip "reference views tried on a card" "the smoke test failed"
	fi
	if [ ${#views_due[@]} -gt 0 ] || [ ${#trying[@]} -gt 0 ]; then
		reference_views
	else
		skip "reference frames" "nothing they cover changed"
		advance views
	fi
fi

if [ "$asan" -eq 1 ]; then
	# Always on lavapipe: the sanitizers are for this project's code, and a proprietary driver is
	# neither instrumented nor willing. NVIDIA's (615.71) fails vkCreateInstance under ASan, which the
	# loader reports, and LeakSanitizer then reports what it allocated before failing.
	if draws asan-smoke; then
		stage "smoke test: clang-asan (address + undefined sanitizers, lavapipe)"
		if run ./scripts/smoke-test.sh --preset clang-asan --build --xvfb --llvmpipe ${werror[@]+--werror}; then
			advance asan-smoke
		fi
	else
		skip "smoke test: clang-asan" "nothing it covers changed"
	fi
	# The suites, and why each is there, are listed in scripts/lib/asan.sh; of them, those the change
	# reaches in the Debug tree, whose suites are the sanitised tree's.
	plan clang-asan "build/$preset"
	if [ "$everything" -eq 0 ]; then
		reached=()
		for suite in "${asan_suites[@]}"; do
			# A suite, or a part of it that failed.
			case " ${suites[*]-} " in *" $suite "* | *" $suite."*) reached+=("$suite") ;; esac
		done
		asan_suites=(${reached[@]+"${reached[@]}"})
	fi
fi
if [ "$asan" -eq 1 ] && [ ${#asan_suites[@]} -eq 0 ]; then
	skip "unit tests: clang-asan" "nothing they cover changed"
	advance clang-asan
elif [ "$asan" -eq 1 ]; then
	stage "$(asan_title)"
	mapfile -t asan_build < <(asan_build_targets)
	if run cmake --preset clang-asan ${werror[@]+"${werror[@]}"} &&
		run cmake --build --preset clang-asan --target "${asan_build[@]}" -- -k 0; then
		run_suites clang-asan build/clang-asan/Testing/Temporary/LastTestsFailed.log -R "$(asan_pattern)"
	fi
fi

# Every suite, in a tree of its own (it cannot share a build with ASan).
[ "$tsan" -eq 0 ] || build_and_test clang-tsan '' : || true

conclude
