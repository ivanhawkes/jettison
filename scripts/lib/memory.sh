# shellcheck shell=bash
# How much memory a run may still take, for the scripts that draw many frames at once. Sourced.

# In KiB: what the machine has free or, where that is less, what is left within the limit of a group this
# shell is in. The lanes and the gate share one, and a run bounded by the machine alone was killed at it
# (2026-12-30). A group's file cache is let go when it wants room, so it counts as free. The two folders are
# a test's to give.
free_kib() {
	local proc="${1:-/proc}" groups="${2:-/sys/fs/cgroup}" free group limit left
	free="$(awk '/^MemAvailable:/ {print $2}' "$proc/meminfo")"
	group="$(sed -n 's/^0:://p' "$proc/self/cgroup" 2>/dev/null || true)"
	while [ -n "$group" ] && [ "$group" != / ]; do
		limit="$(cat "$groups$group/memory.max" 2>/dev/null || echo max)"
		if [ "$limit" != max ]; then
			left="$(awk -v left="$((limit - $(cat "$groups$group/memory.current")))" \
				'/^(in)?active_file / {left += $2} END {printf "%d", left / 1024}' "$groups$group/memory.stat")"
			[ "$free" -le "$left" ] || free="$left"
		fi
		group="${group%/*}"
	done
	echo "$free"
}
