#!/usr/bin/env bash
#
# The gate's bookkeeping, sourced by scripts/ci.sh and by Manifest's, each from its repository's root
# (docs/build-and-gates.md, "The gate"). A gate that passed is not run again on the same inputs: the
# files of the working tree, tracked or untracked and not ignored, *.md aside, the toolchain and the
# options. Its key is kept under build/gate-passed when the inputs are the same at the end of the run
# as at its start. The Markdown's links and the kanban's cards, the checks that read *.md, take under a
# second and run first on every run.

gate_scripts="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
gate_passed="build/gate-passed"

# The inputs' key: the working tree's contents through a scratch copy of the index, which the real one
# never sees, the toolchain, and the arguments, the options every stage depends on. The presets set
# every option a stage reads, so a build's cache cannot hold one the key misses.
#
# A step that fails fails the key (status 1, nothing on stdout): a key made of less than the inputs
# would match a pass recorded on other inputs.
gate_key() {
	local index tree listing tools
	index="$(mktemp "${TMPDIR:-/tmp}/gate-index.XXXXXX")" || return 1
	if tree="$(cp "$(git rev-parse --git-path index)" "$index" &&
		GIT_INDEX_FILE="$index" git add -A &&
		GIT_INDEX_FILE="$index" git write-tree)"; then
		rm -f "$index"
	else
		rm -f "$index"
		echo "gate: could not fingerprint the working tree" >&2
		return 1
	fi
	# The listing without its Markdown, which sed filters with a status of its own.
	listing="$(git ls-tree -r "$tree" | sed '/\.md$/d')" || return 1
	tools="$(clang --version && clang-format --version && clang-tidy --version && cmake --version)" || {
		echo "gate: could not read the toolchain's versions" >&2
		return 1
	}
	printf '%s\n%s\n%s\n' "$listing" "$tools" "$*" | sha256sum | cut -d' ' -f1
}

# Links between the repository's own files and to their headings (--offline leaves web links alone),
# then every card held to the website's front matter, its name and its folder (docs/kanban/README.md),
# with the tests of the scripts given. Returns 1, saying which failed.
gate_doc_checks() {
	echo "==> markdown links (lychee $(lychee --version | awk '{print $NF}'), offline)"
	if ! git ls-files -z '*.md' | xargs -0 lychee --offline --include-fragments --no-progress; then
		echo "gate FAILED: broken markdown links" >&2
		return 1
	fi
	echo "==> kanban cards"
	if ! python3 "$gate_scripts/kanban.py" --root "$PWD" check ||
		! python3 -m pytest -q -p no:cacheprovider "$gate_scripts"/test_*.py "$@"; then
		echo "gate FAILED: kanban cards" >&2
		return 1
	fi
}

# Whether a gate passed on the inputs of that key, saying when.
gate_passed_before() {
	[ -e "$gate_passed/$1" ] || return 1
	echo "gate passed: the inputs are those of the gate passed $(date -r "$gate_passed/$1" '+%F %T') (--force runs it)"
}

# A gate that passed, kept under the key its inputs had as it began, unless they changed while it ran
# (the same options given as gate_key had).
gate_record_passed() {
	local key="$1"
	shift
	local now
	if now="$(gate_key "$@")" && [ "$now" = "$key" ]; then
		mkdir -p "$gate_passed" && touch "$gate_passed/$key"
		echo "gate passed"
	else
		echo "gate passed, on inputs that changed while it ran: not recorded as passed"
	fi
}
