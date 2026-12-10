#!/usr/bin/env bash
#
# Fuzzes one target of the clang-fuzz tree for a while (docs/build-and-gates.md, "Fuzzing"), holding
# the heavy lock: configures the tree if there is none, builds the target, and runs libFuzzer over
# the target's working corpus, build/clang-fuzz/fuzz/<target>/corpus, which keeps every input that
# reached new code for the next run, and its seeds. An input that crashes, leaks or runs past the
# timeout is written beside the corpus as crash-<sha1>, leak-<sha1> or timeout-<sha1>; the target
# given that file alone runs it again.
#
# Usage: scripts/fuzz.sh [--root R] [--sources S] <target> [seconds] [libFuzzer options...]
#        scripts/fuzz.sh [--root R] [--sources S] --list
#
# --root is the repository, this one by default, and --sources its fuzz targets' directory from that
# root, source/test/fuzz by default: Manifest calls this script with its own. A target is a name its
# CMakeLists.txt gives <project>_add_fuzz_target, built as <project>_fuzz_<target> in that directory of
# the tree, <project> the prefix there (jettison, manifest); its dictionary, where it has one, is
# dictionaries/<target>.dict there, and its seeds seeds/<target>, in the tree where the build writes
# them and in the sources otherwise. A run is 60 seconds unless given.
set -euo pipefail
script="$(realpath "${BASH_SOURCE[0]}")"
root="$(dirname "$script")/.."
sources=source/test/fuzz
usage() { echo "usage: scripts/fuzz.sh [--root R] [--sources S] <target> [seconds] [options...] | --list" >&2; exit 2; }
while [ "$#" -gt 0 ]; do
	case "$1" in
	--root) [ "$#" -ge 2 ] || usage; root="$2"; shift 2 ;;
	--sources) [ "$#" -ge 2 ] || usage; sources="$2"; shift 2 ;;
	*) break ;;
	esac
done
[ "$#" -ge 1 ] || usage
cd "$root"
# What the CMakeLists declares, as '<project> <target>' lines: the project is the prefix of the
# function that declares them, whatever the checkout is called. A missing file or no declaration fails.
[ -f "$sources/CMakeLists.txt" ] || { echo "fuzz: no $sources/CMakeLists.txt in $PWD" >&2; exit 2; }
declared="$(sed -n 's/^\([a-z]*\)_add_fuzz_target(\([a-z_]*\).*/\1 \2/p' "$sources/CMakeLists.txt")"
[ -n "$declared" ] || { echo "fuzz: $sources/CMakeLists.txt declares no fuzz target" >&2; exit 2; }
project="${declared%% *}"
targets=()
while read -r _ name; do targets+=("$name"); done <<<"$declared"
if [ "$1" = "--list" ]; then
	printf '%s\n' "${targets[@]}"
	exit 0
fi
target="$1"
seconds="${2:-60}"
[[ " ${targets[*]} " == *" $target "* ]] || { echo "fuzz: no target '$target' (--list)" >&2; exit 2; }
[[ "$seconds" =~ ^[0-9]+$ ]] || usage

# One gate or build at a time across every worktree (scripts/heavy.sh).
[ -n "${JETTISON_HEAVY_HELD:-}" ] ||
	exec "$(dirname "$script")/heavy.sh" "$script" --root "$PWD" --sources "$sources" "$@"

tree=build/clang-fuzz
[ -f "$tree/CMakeCache.txt" ] || cmake --preset clang-fuzz
cmake --build --preset clang-fuzz --target "${project}_fuzz_$target"

work="$tree/fuzz/$target"
mkdir -p "$work/corpus"
# Ten seconds an input is far past what any seed takes; a slower one is a hang, reported as a timeout.
options=(-max_total_time="$seconds" -timeout=10 -rss_limit_mb=2048 -print_final_stats=1
	-artifact_prefix="$work/")
dictionary="$sources/dictionaries/$target.dict"
[ -f "$dictionary" ] && options+=(-dict="$dictionary")
seeds="$tree/$sources/seeds/$target"
[ -d "$seeds" ] || seeds="$sources/seeds/$target"
"$tree/$sources/${project}_fuzz_$target" "${options[@]}" "${@:3}" "$work/corpus" "$seeds"
