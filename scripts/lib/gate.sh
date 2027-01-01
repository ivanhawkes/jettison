#!/usr/bin/env bash
#
# The gate's bookkeeping, sourced by scripts/ci.sh and by Manifest's, each from its repository's root
# (docs/build-and-gates.md, "The gate"). A gate that passed is not run again on the same inputs: the
# files of the working tree, tracked or untracked and not ignored, *.md aside, the toolchain, the
# drivers and the options. Its key is kept under build/gate-passed when the inputs are the same at the
# end of the run as at its start, with the working tree's Git tree, the base the next run's change is
# measured from (scripts/affected.py), and the drivers it drew by, whose change reaches everything. The
# Markdown's links and the kanban's cards, the checks that read *.md, take under a second and run first
# on every run.

gate_scripts="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
gate_passed="build/gate-passed"

# The working tree's contents as a Git tree, written through a scratch copy of the index, which the real
# one never sees. The copy keeps the index's time, by which Git knows to read a file edited in the
# second it was staged.
gate_tree() {
	local index tree
	index="$(mktemp "${TMPDIR:-/tmp}/gate-index.XXXXXX")" || return 1
	if tree="$(cp -p "$(git rev-parse --git-path index)" "$index" &&
		GIT_INDEX_FILE="$index" git add -A &&
		GIT_INDEX_FILE="$index" git write-tree)"; then
		rm -f "$index"
		echo "$tree"
	else
		rm -f "$index"
		echo "gate: could not fingerprint the working tree" >&2
		return 1
	fi
}

gate_tools() {
	clang --version && clang-format --version && clang-tidy --version && cmake --version || {
		echo "gate: could not read the toolchain's versions" >&2
		return 1
	}
}

# The drivers the gate draws by, a line each: NVIDIA's as the kernel has it, and lavapipe's Vulkan version
# and library, whose path names its build under Nix. One the machine has not has no line.
gate_drivers() {
	(
		sed -n 's/^NVRM version: *//p' /proc/driver/nvidia/version 2>/dev/null || true
		# shellcheck source=headless.sh
		source "$gate_scripts/lib/headless.sh"
		! headless_use_lavapipe >/dev/null 2>&1 ||
			sed -n 's/.*"\(api_version\|library_path\)": *"\([^"]*\)".*/lavapipe \2/p' "$VK_DRIVER_FILES"
	)
}

# The inputs' key: the working tree's contents, the toolchain, the drivers, and the arguments, the options
# every stage depends on. The presets set every option a stage reads, so a build's cache cannot hold one the
# key misses.
#
# A step that fails fails the key (status 1, nothing on stdout): a key made of less than the inputs
# would match a pass recorded on other inputs.
gate_key() {
	local tree
	tree="$(gate_tree)" || return 1
	gate_key_of "$tree" "$@"
}

# The key of a tree gate_tree wrote, with the options given.
gate_key_of() {
	local tree="$1" listing tools
	shift
	# The listing without its Markdown, which sed filters with a status of its own.
	listing="$(git ls-tree -r "$tree" | sed '/\.md$/d')" || return 1
	tools="$(gate_tools)" || return 1
	printf '%s\n%s\n%s\n%s\n' "$listing" "$tools" "$(gate_drivers)" "$*" | sha256sum | cut -d' ' -f1
}

# Where the tree of the last gate that passed with these options and this toolchain is kept: a pass
# with other options, or built by another compiler, is no base for this run's.
gate_base_file() {
	local tools
	tools="$(gate_tools)" || return 1
	echo "$gate_passed/base-$(printf '%s\n%s\n' "$tools" "$*" | sha256sum | cut -d' ' -f1)"
}

# The tree of the last gate that passed with these options, while Git still has it: a tree is written
# unreachable, and git gc prunes it after two weeks. Returns 1, printing why, when there is none, or when
# it passed by other drivers: what a driver makes of a program is only known by drawing it.
gate_base() {
	local file tree past now
	if ! file="$(gate_base_file "$@")" || ! tree="$(head -n 1 "$file" 2>/dev/null)" ||
		! git ls-tree -r "$tree" >/dev/null 2>&1; then
		echo "no gate has passed with these options and this toolchain"
		return 1
	fi
	past="$(tail -n +2 "$file")"
	now="$(gate_drivers)"
	if [ "$past" != "$now" ]; then
		past="${past:-drivers not kept}"
		echo "the last gate passed by other drivers: ${past//$'\n'/, }; now ${now//$'\n'/, }"
		return 1
	fi
	echo "$tree"
}

# Links between the repository's own files and to their headings (--offline leaves web links alone),
# then every card held to the website's front matter, its name and its folder (docs/kanban/README.md),
# with the tests of the scripts given. Returns 1 once all are done, saying which failed.
gate_doc_checks() {
	local status=0
	echo "==> markdown links (lychee $(lychee --version | awk '{print $NF}'), offline)"
	if ! git ls-files -z '*.md' | xargs -0 lychee --offline --include-fragments --no-progress; then
		echo "gate FAILED: broken markdown links" >&2
		status=1
	fi
	echo "==> kanban cards"
	if ! python3 "$gate_scripts/kanban.py" --root "$PWD" check; then
		echo "gate FAILED: kanban cards" >&2
		status=1
	fi
	if ! python3 -m pytest -q -p no:cacheprovider "$gate_scripts"/test_*.py "$@"; then
		echo "gate FAILED: the scripts' tests" >&2
		status=1
	fi
	return "$status"
}

# Whether a gate passed on the inputs of that key, saying when.
gate_passed_before() {
	[ -e "$gate_passed/$1" ] || return 1
	echo "gate passed: the inputs are those of the gate passed $(date -r "$gate_passed/$1" '+%F %T') (--force runs it)"
}

# A gate that passed, kept under the key its inputs had as it began, unless they changed while it ran
# (the same options given as gate_key had), and its tree as the base of the next run with them, the
# drivers under it.
gate_record_passed() {
	local key="$1"
	shift
	local now tree base
	if tree="$(gate_tree)" && now="$(gate_key_of "$tree" "$@")" && [ "$now" = "$key" ] &&
		base="$(gate_base_file "$@")"; then
		mkdir -p "$gate_passed" && touch "$gate_passed/$key" && { echo "$tree" && gate_drivers; } >"$base"
		echo "gate passed"
	else
		echo "gate passed, on inputs that changed while it ran: not recorded as passed"
	fi
}
