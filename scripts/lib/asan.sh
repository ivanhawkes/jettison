#!/usr/bin/env bash
#
# The suites the gate runs under the sanitizers, sourced by scripts/ci.sh: one list, from which the
# stage's title, the targets it builds and the CTest pattern it runs are made, so a suite named here
# is built, run and announced, and one left out is none of them (docs/build-and-gates.md, "The gate").
# Why each is there: the state hashes pinned in the sim's suites, the readers of what a mod ships (vfs,
# script, geometry, render, audio, ui, cook, bake_collision), the saves and packets read from outside
# (serialise, net), what releases at teardown (host, resource) and the crash handler (platform).

asan_suites=(vfs serialise resource sim spatial physics transit ai dock script host net geometry animation ui
	bake_collision render audio cook platform)

# The build targets of a suite that has more than jettison_<suite>_tests, or another name for it: the
# script suite's modules are built with the tree, not as its dependency, so they are named.
declare -A asan_targets=(
	[script]="jettison_script_tests jettison_script_test_limits jettison_script_test_rogue
		jettison_script_test_events jettison_script_test_events_rs jettison_script_test_keys
		jettison_script_test_keys_rs jettison_script_test_reads jettison_script_test_reads_rs"
	[bake_collision]="jettison_collision_bake_tests"
)

# The stage's title: the suites, comma separated, the last after "and".
asan_title() {
	local last="${asan_suites[-1]}" head
	[ ${#asan_suites[@]} -gt 1 ] || { echo "unit tests: clang-asan ($last)"; return; }
	head="$(printf '%s, ' "${asan_suites[@]::${#asan_suites[@]}-1}")"
	echo "unit tests: clang-asan (${head%, } and $last)"
}

# The build targets of every suite, one a line.
asan_build_targets() {
	local suite
	for suite in "${asan_suites[@]}"; do
		# Word splitting is the point: a suite may name several targets.
		# shellcheck disable=SC2086
		printf '%s\n' ${asan_targets[$suite]:-jettison_${suite}_tests}
	done
}

# The CTest pattern that selects exactly the suites, and the parts of one that has them (TEST_PARTS in
# cmake/JettisonModule.cmake).
asan_pattern() {
	local joined
	joined="$(printf '%s|' "${asan_suites[@]}")"
	echo "^(${joined%|})(\.[a-z_]+)?$"
}
