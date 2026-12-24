#!/usr/bin/env bash
#
# Every lane of Jettison and Manifest (docs/build-and-gates.md, "Lanes"): its branch, how far it is
# from feature-base, the files its work changes against where it left feature-base, committed or
# not, and its note (build/lane.md). A free lane is detached at feature-base with nothing changed;
# the files are what a new task's plan checks for clashes. Last, each repository's local branches
# already merged into feature-base, which a merge leaves to be deleted; --prune deletes them.
#
# Usage: scripts/lanes.sh [--prune]
set -euo pipefail

prune=false
case "${1-}" in
	'') ;;
	--prune) prune=true ;;
	*) echo "usage: scripts/lanes.sh [--prune]" >&2; exit 2 ;;
esac

projects="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
for repo in jettison manifest; do
	for lane in "" .lane-b .lane-c .lane-d .lane-e; do
		dir="$projects/$repo$lane"
		[ -d "$dir" ] || continue
		on="$(git -C "$dir" symbolic-ref --short -q HEAD ||
			echo "detached at $(git -C "$dir" rev-parse --short HEAD)")"
		ahead="$(git -C "$dir" rev-list --count feature-base..HEAD)"
		behind="$(git -C "$dir" rev-list --count HEAD..feature-base)"
		echo "== $repo${lane:- (primary)}: $on, $ahead ahead of feature-base, $behind behind"
		[ ! -f "$dir/build/lane.md" ] || grep -v '^#' "$dir/build/lane.md" | sed '/^$/d; s/^/   note: /'
		fork="$(git -C "$dir" merge-base HEAD feature-base)"
		{ git -C "$dir" diff --name-only "$fork"; git -C "$dir" ls-files -o --exclude-standard; } |
			sort -u | sed 's/^/   /'
	done
done

# A task's branch is deleted once merged (docs/build-and-gates.md, "Lanes"). `git branch -d` deletes
# only what feature-base holds and refuses a branch a lane has checked out, so --prune loses no work.
for repo in jettison manifest; do
	dir="$projects/$repo"
	[ -d "$dir" ] || continue
	mapfile -t merged < <(git -C "$dir" branch --merged feature-base --format='%(refname:short)' |
		grep -vx -e feature-base -e main || true)
	[ "${#merged[@]}" -gt 0 ] || continue
	if $prune; then
		git -C "$dir" branch -d "${merged[@]}" | sed "s/^/== $repo: /" || true
	else
		echo "== $repo: ${#merged[@]} merged branches left (scripts/lanes.sh --prune deletes them): ${merged[*]}"
	fi
done
