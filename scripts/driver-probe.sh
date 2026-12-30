#!/usr/bin/env bash
#
# Tries on the RTX 5070 Ti what hung it, to learn whether a new driver has mended it (docs/faults-of-others.md).
# IT MAY HANG THE CARD, and whatever else runs there is then lost with it, so it is run by hand alone, and never on a
# card with a monitor. What is meant to hang is tried once a driver.
#
# Usage: scripts/driver-probe.sh [table | one-step | two-steps]
#   table      a table of 4,096 in a fragment shader: the default
#   one-step   the probes filled by one program, which hung every time
#   two-steps  the same in two, which should end: with the first, that it is the steps that part them
# After: cmake --build --preset clang-debug --target jettison_render_tests for the table, and for the probes
#        cmake --build --preset clang-release --target sound-lab
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")/.."

card="RTX 5070 Ti"
what="${1:-table}"
suite="build/clang-debug/source/engine/render/jettison_render_tests"
lab="build/clang-release/source/samples/sound-lab/sound-lab"
assets="build/clang-release/assets"
# The probes' programs of dfc9d928, in one step and in two, with each loop held to 4,096 turns, a limit none meets.
# Kept as compiled, since another program's end would say nothing of the driver. They fit for as long as the frame's
# block and sets gain at their ends alone.
modules="source/test/driver-probe"
tried=""
case "$what" in
table) program="$suite" tried="build/driver-probe" ;;
one-step) program="$lab" tried="build/driver-probe-one-step" ;;
two-steps) program="$lab" ;;
*) echo "usage: driver-probe.sh [table | one-step | two-steps]" >&2; exit 2 ;;
esac

[ -x "$program" ] || { echo "driver-probe: no $program: build ${program##*/}" >&2; exit 2; }
found="$(nvidia-smi --query-gpu=name,display_active,driver_version --format=csv,noheader | grep -F "$card")" ||
	{ echo "driver-probe: no $card here" >&2; exit 2; }
IFS=',' read -r _ display driver <<<"$found"
if [ "${display//[[:space:]]/}" != Disabled ]; then
	echo "driver-probe: the $card has a monitor, or does not say: not tried" >&2
	exit 2
fi
driver="${driver//[[:space:]]/}"
if [ -n "$tried" ] && grep -qsF "$driver:" "$tried"; then
	echo "driver-probe: tried already, by $(cat "$tried")" >&2
	exit 2
fi

say() {
	[ -z "$tried" ] || echo "$driver: $1" >"$tried"
	echo "driver-probe: $driver: $1"
}

# How long the draw may take, in seconds: it is one triangle, and the rest of it the device's making.
table_limit=60
try_table() {
	local status=0
	env -u DISPLAY -u WAYLAND_DISPLAY JETTISON_PROBE_GPU=5070 timeout --kill-after=10 "$table_limit" \
		"$suite" --test-case="Constant table:*" || status=$?
	if [ "$status" -eq 0 ]; then say "read as it should be"; else say "exit $status, 124 for one that did not end"; fi
	return "$status"
}

# The runs of the probes, each so long, in seconds, and stopped past the limit. The first has the programs to compile,
# which took 21 s of it.
probe_runs=6
probe_seconds=60
probe_limit=120
try_probes() {
	local work run status step=() load
	(cd "$modules" && sha256sum --check --quiet sha256sums) ||
		{ say "not tried: not the modules that were kept"; return 2; }
	work="$(mktemp -d)"
	# shellcheck disable=SC2064
	trap "rm -rf '$work'" EXIT
	cp -r "$assets" "$work/assets"
	cp "$modules"/*.spv "$work/assets/shaders/"
	[ "$what" = two-steps ] || step=(--one-step-probes)
	for ((run = 1; run <= probe_runs; ++run)); do
		status=0
		env -u DISPLAY -u WAYLAND_DISPLAY timeout --kill-after=10 "$probe_limit" "$lab" --offscreen --no-sound \
			--gpu 5070 --window 320x180 --user-dir "$work/lab" --assets "$work/assets" "${step[@]}" \
			--run "@${probe_seconds}s quit" >"$work/log" 2>&1 || status=$?
		# A loaded machine may hide the hang.
		load="at a load of $(cut -d' ' -f1 /proc/loadavg)"
		if grep -qF "device was lost" "$work/log" || [ "$status" -eq 124 ]; then
			say "HUNG in run $run, $load"
			return 1
		elif [ "$status" -ne 0 ] || ! grep -qF "filled over" "$work/log"; then
			tail -5 "$work/log" >&2
			say "not tried: the lab ended with $status, or filled no probes, in run $run"
			return 2
		fi
	done
	say "ended $probe_runs times of $probe_runs, $load"
}

# Written first, so that a run that takes the machine with it is not tried again.
[ -z "$tried" ] || echo "$driver: begun, and not ended" >"$tried"
status=0
if [ "$what" = table ]; then try_table || status=$?; else try_probes || status=$?; fi
# What was not tried may be, once it is put right.
[ "$what" = table ] || [ "$status" -ne 2 ] || rm -f "$tried"
exit "$status"
