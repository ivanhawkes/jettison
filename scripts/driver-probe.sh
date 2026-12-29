#!/usr/bin/env bash
#
# Tries on the RTX 5070 Ti a program that hung it, a table of 4,096 in a fragment shader, to learn whether a
# new driver has mended it (docs/faults-of-others.md). IT MAY HANG THE CARD, and whatever else runs there is
# then lost with it, so it is run by hand alone, once a driver, and never on a card with a monitor.
#
# Usage: scripts/driver-probe.sh    (after: cmake --build --preset clang-debug --target jettison_render_tests)
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")/.."

card="RTX 5070 Ti"
# How long the draw may take, in seconds: it is one triangle, and the rest of it the device's making.
limit=60
suite="build/clang-debug/source/engine/render/jettison_render_tests"
tried="build/driver-probe"

[ -x "$suite" ] || { echo "driver-probe: no $suite: build jettison_render_tests" >&2; exit 2; }
found="$(nvidia-smi --query-gpu=name,display_active,driver_version --format=csv,noheader | grep -F "$card")" ||
	{ echo "driver-probe: no $card here" >&2; exit 2; }
IFS=',' read -r _ display driver <<<"$found"
if [ "${display//[[:space:]]/}" != Disabled ]; then
	echo "driver-probe: the $card has a monitor, or does not say: not tried" >&2
	exit 2
fi
driver="${driver//[[:space:]]/}"
if grep -qsF "$driver:" "$tried"; then
	echo "driver-probe: tried already, by $(cat "$tried")" >&2
	exit 2
fi
# Written first, so that a run that takes the machine with it is not tried again.
echo "$driver: begun, and not ended" >"$tried"
status=0
env -u DISPLAY -u WAYLAND_DISPLAY JETTISON_PROBE_GPU=5070 timeout --kill-after=10 "$limit" \
	"$suite" --test-case="Constant table:*" || status=$?
if [ "$status" -eq 0 ]; then
	echo "$driver: read as it should be" >"$tried"
else
	echo "$driver: exit $status, 124 for one that did not end" >"$tried"
fi
echo "driver-probe: $(cat "$tried")"
exit "$status"
