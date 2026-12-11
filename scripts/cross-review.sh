#!/usr/bin/env bash
#
# Cross-review: another model (Codex, or pi's local model) reviews the current branch adversarially
# against the project's documents, and the author answers each finding until it approves or the
# rounds run out, then the user decides.
#
# Usage: scripts/cross-review.sh --brief FILE [--base REF] [--scope NAME --paths PATH...]
#                                [--gate-log FILE] [--model NAME] [--effort LEVEL] [--no-post]
#        scripts/cross-review.sh --reply FILE [--scope NAME] [--full] [--gate-log FILE]
#                                [--model NAME] [--effort LEVEL] [--no-post]
#        scripts/cross-review.sh --new ...
#
#  --brief FILE     Round 1: what the change is for, its kanban card, what was measured and what
#                   the author believes holds. The reviewer attacks these claims.
#  --reply FILE     A later round: the author's answer to each finding of the last round (fixed,
#                   with what proves it, or disputed, with the evidence).
#  --base REF       What the change is measured against (default: feature-base, where work is
#                   merged before main); kept for later rounds
#  --scope NAME     A review of one subsystem of the branch, kept apart from its other reviews
#  --paths PATH...  Round 1 of a scoped review: the paths it covers, up to the next flag; kept for
#                   later rounds
#  --full           A later round reviews the whole change again, not only what changed since the
#                   last round and the findings still open
#  --gate-log FILE  A gate log for the reviewer to read
#  --reviewer NAME  The harness that reviews: codex (default) or pi; rounds may switch between them
#  --model NAME     The reviewer's model (default: gpt-6.3-astra for Codex, docs/model-policy.md;
#                   pi's own configuration for pi)
#  --effort LEVEL   The reviewer's reasoning effort, pi's thinking level (default: medium for Codex;
#                   pi's own configuration for pi). Escalate to high for a targeted deep round
#  --max-rounds N   Refuse a round past N (default: 3, the user's since 2026-12-03); past it the user settles what is open
#  --no-post        Do not post the summary to Discord
#  --new            Discard this branch's earlier rounds and start again
#
# Rounds are kept in build/reviews/<branch>[-<scope>]/: brief.md, round-N.md (the review), round-N.log (the
# reviewer's transcript; pi's is its session in pi-sessions/), reply-N.md (the author's answer to
# round N) and scratch/, the reviewer's reproductions. If JETTISON_REVIEW_WEBHOOK is set, or
# ~/.config/jettison/review-webhook holds a Discord webhook URL, each round's verdict and finding
# titles are posted there. Each round's model, effort, tokens and verdict are added to one ledger
# for every worktree, ~/.local/share/jettison/review-usage.tsv (JETTISON_REVIEW_USAGE). Exit status: 0 approved, 1 changes asked for, 2 usage, 3 the review
# failed or changed the tree and was discarded.
# Codex runs sandboxed; pi has no sandbox, so the tree check after a round is its only guard.
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")/.."
root="$(pwd)"

brief=""
reply=""
base=""
gate_log=""
reviewer=codex
model=()
effort=""
scope=""
paths=()
full=0
max_rounds=3
post=1
fresh=0

while [ "$#" -gt 0 ]; do
	case "$1" in
	--brief) brief="$2"; shift 2 ;;
	--reply) reply="$2"; shift 2 ;;
	--base) base="$2"; shift 2 ;;
	--gate-log) gate_log="$2"; shift 2 ;;
	--reviewer) reviewer="$2"; shift 2 ;;
	--model) model=(--model "$2"); shift 2 ;;
	--scope) scope="$2"; shift 2 ;;
	--paths)
		shift
		while [ "$#" -gt 0 ] && [ "${1#--}" = "$1" ]; do paths+=("$1"); shift; done
		;;
	--full) full=1; shift ;;
	--effort) effort="$2"; shift 2 ;;
	--max-rounds) max_rounds="$2"; shift 2 ;;
	--no-post) post=0; shift ;;
	--new) fresh=1; shift ;;
	-h | --help) sed -n '2,42p' "$0"; exit 0 ;;
	*) echo "cross-review: unknown argument: $1" >&2; exit 2 ;;
	esac
done
case "$reviewer" in
codex | pi) ;;
*) echo "cross-review: unknown reviewer: $reviewer (codex or pi)" >&2; exit 2 ;;
esac

# Codex's defaults are set here rather than left to ~/.codex/config.toml, so a change there cannot
# silently swap the reviewer (docs/model-policy.md).
if [ "$reviewer" = codex ]; then
	[ "${#model[@]}" -gt 0 ] || model=(--model gpt-6.3-astra)
	effort="${effort:-medium}"
fi

branch="$(git rev-parse --abbrev-ref HEAD)"
dir="build/reviews/${branch//\//-}${scope:+-$scope}"
[ "$fresh" = 1 ] && rm -rf "$dir"
mkdir -p "$dir/scratch"

last=0
while [ -f "$dir/round-$((last + 1)).md" ]; do last=$((last + 1)); done
round=$((last + 1))

if [ "$round" = 1 ]; then
	[ -n "$brief" ] || { echo "cross-review: round 1 needs --brief FILE" >&2; exit 2; }
	[ -z "$reply" ] || { echo "cross-review: no earlier round to reply to (use --brief)" >&2; exit 2; }
	cp "$brief" "$dir/brief.md"
	git rev-parse --verify "${base:-feature-base}^{commit}" >"$dir/base"
	[ "${#paths[@]}" = 0 ] || printf '%s\n' "${paths[@]}" >"$dir/paths"
else
	[ -n "$reply" ] || { echo "cross-review: round $round needs --reply FILE to round $last" >&2; exit 2; }
	if [ "$round" -gt "$max_rounds" ]; then
		echo "cross-review: $last rounds done; what is still open goes to the user" >&2
		exit 2
	fi
	[ "${#paths[@]}" = 0 ] || { echo "cross-review: --paths is round 1's; later rounds keep it" >&2; exit 2; }
	cp "$reply" "$dir/reply-$last.md"
	[ -z "$base" ] || git rev-parse --verify "$base^{commit}" >"$dir/base"
fi
base="$(cat "$dir/base")"
fork="$(git merge-base "$base" HEAD)"
paths=()
[ ! -s "$dir/paths" ] || mapfile -t paths <"$dir/paths"
[ "$scope" = "" ] || [ "${#paths[@]}" -gt 0 ] || { echo "cross-review: a scoped review needs --paths in round 1" >&2; exit 2; }
spec=()
[ "${#paths[@]}" = 0 ] || spec=(-- "${paths[@]}")
shown="${paths[*]:+ -- ${paths[*]}}"

# The tree as it stands, uncommitted work included, as a commit object that changes nothing, so
# a later round can show the reviewer what the author changed since this one.
snapshot() { local s; s="$(git stash create)"; echo "${s:-$(git rev-parse HEAD)}"; }
tree_state() { { git diff HEAD; git ls-files -o --exclude-standard; } | sha256sum; }
snap="$(snapshot)"
echo "$snap" >"$dir/round-$round.snap"

prompt="$dir/round-$round.prompt"
{
	cat scripts/review-context.md
	echo
	cat scripts/cross-review-prompt.md
	echo
	echo "# This review: round $round of at most $max_rounds"
	echo
	echo "Branch \`$branch\`, measured against \`${base:0:12}\` (merge base \`${fork:0:12}\`). The change,"
	echo "uncommitted work included, is \`git diff $fork$shown\`; its commits are"
	echo "\`git log --oneline $fork..HEAD$shown\`. Files touched:"
	echo
	echo '```'
	git diff --stat "$fork" "${spec[@]}" | tail -n 60
	echo '```'
	if [ "${#paths[@]}" -gt 0 ]; then
		echo
		echo "This review covers \`$scope\`: the paths above, and what they call or are called by"
		echo "where a finding needs it. The rest of the branch is reviewed apart."
	fi
	echo
	echo "Your scratch directory is \`$dir/scratch\`; it lasts until the review starts again."
	if [ -n "$gate_log" ]; then
		echo
		echo "## The gate"
		echo
		echo "The author's gate log is \`$gate_log\`."
	fi
	if [ "$round" -gt 1 ]; then
		prev="$(cat "$dir/round-$last.snap")"
		echo
		echo "## The last round"
		echo
		echo "Your review of round $last is \`$dir/round-$last.md\`. What the author changed since"
		echo "is \`git diff $prev $snap$shown\`. The author's reply follows. For each earlier finding say"
		echo "whether it is resolved, still open (and why the reply does not settle it) or withdrawn"
		echo "(and why you were wrong)."
		if [ "$full" = 1 ]; then
			echo "Then review the whole change again, as in round 1: the author asked for a full round."
		else
			echo "Then review what changed since, and the code the fixes reach (their callers, and"
			echo "wherever the fixed pattern repeats). Do not review again the code the earlier rounds"
			echo "covered and nothing since has changed, unless a fix's evidence points back into it."
		fi
		echo
		cat "$dir/reply-$last.md"
	fi
	echo
	echo "## The author's brief"
	echo
	echo "Read the diff and the code it touches first, and note what you would attack, before you read"
	echo "what the author believes; then attack the brief's claims as well."
	echo
	cat "$dir/brief.md"
} >"$prompt"

out="$dir/round-$round.md"
before="$(tree_state)"
echo "cross-review: round $round by $reviewer on $branch against ${base:0:12}," \
	"transcript in $dir/round-$round.log" >&2
status=0
if [ "$reviewer" = codex ]; then
	codex exec -C "$root" -s workspace-write --color never "${model[@]}" \
		-c "model_reasoning_effort=\"$effort\"" -o "$out" - \
		<"$prompt" >"$dir/round-$round.log" 2>&1 || status=$?
else
	# Print mode writes the final answer alone to stdout; the session file keeps the transcript.
	pi -p --session-dir "$root/$dir/pi-sessions" "${model[@]}" ${effort:+--thinking "$effort"} \
		-- "$(cat "$prompt")" </dev/null >"$out" 2>"$dir/round-$round.log" || status=$?
fi

# What a round cost, discarded or not, for docs/model-policy.md's comparisons: the verdict, and the
# number of findings. Codex prints its total of tokens last; pi prints none.
record() {
	local tokens ledger="${JETTISON_REVIEW_USAGE:-${XDG_DATA_HOME:-$HOME/.local/share}/jettison/review-usage.tsv}"
	mkdir -p "$(dirname "$ledger")"
	tokens="$(grep -A1 -x 'tokens used' "$dir/round-$round.log" | tail -n 1 | tr -d ', ' || true)"
	[ -f "$ledger" ] ||
		printf 'date\treview\tround\treviewer\tmodel\teffort\ttokens\tverdict\tfindings\n' >"$ledger"
	printf '%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\n' "$(date -I)" "$(basename "$root")/${dir#build/reviews/}" "$round" \
		"$reviewer" "${model[1]:-default}" "${effort:-default}" "${tokens:--}" "$1" "$2" >>"$ledger"
}

discard() {
	record discarded 0
	echo "cross-review: $1; the review is kept as $out.discarded" >&2
	[ -f "$out" ] && mv "$out" "$out.discarded"
	rm -f "$dir/round-$round.snap"
	[ "$round" = 1 ] || mv "$dir/reply-$last.md" "$dir/reply-$last.md.unsent"
	exit 3
}
if [ "$(tree_state)" != "$before" ]; then
	git status --short >&2
	discard "the reviewer changed the tree (above); look before keeping any of it"
fi
[ "$status" = 0 ] && [ -s "$out" ] || discard "$reviewer failed (status $status)"

verdict="$(sed -n '/^## Verdict/,$p' "$out" | grep -oE '\b(approve|changes)\b' | head -n 1 || true)"
findings="$(grep -E '^### F[0-9]+' "$out" | sed 's/^### //' || true)"
record "${verdict:-unreadable}" "$(printf '%s' "$findings" | grep -c . || true)"
echo "verdict: ${verdict:-unreadable}"
[ -z "$findings" ] || echo "$findings"
echo "review: $out"

webhook="${JETTISON_REVIEW_WEBHOOK:-}"
[ -n "$webhook" ] || webhook="$(cat ~/.config/jettison/review-webhook 2>/dev/null || true)"
if [ "$post" = 1 ] && [ -n "$webhook" ]; then
	# Discord refuses a message over 2000 characters.
	text="$(printf '**%s**, round %s (%s): %s\n%s' "$branch" "$round" "$reviewer" \
		"${verdict:-unreadable}" "$findings" | head -c 1900)"
	jq -n --arg content "$text" '{content: $content}' |
		curl -fsS -H 'Content-Type: application/json' -d @- "$webhook" >/dev/null ||
		echo "cross-review: posting to Discord failed" >&2
fi

[ "$verdict" = approve ]
