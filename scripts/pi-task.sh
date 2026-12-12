#!/usr/bin/env bash
#
# Hands one piece of work to the local model through pi, in a worktree (docs/build-and-gates.md, "Tasks for the local
# model"): the standing rules (scripts/pi-task-rules.md) and the task's own file, the model's server checked first and
# watched while pi works, and the remote-tracking branches checked after, pi having no sandbox.
#
# Usage: scripts/pi-task.sh WORKTREE TASK.md [OUT_DIR]
#
#  WORKTREE  The git worktree pi works in, on the branch the task names.
#  TASK.md   The task: what, where, how to check it, the commit message.
#  OUT_DIR   Where pi's answer (answer.md), errors (log.txt) and session go (default: a directory beside TASK.md).
#
# PI_SERVER names the model's server (default http://127.0.0.1:9931). PI_THINKING is the thinking level, medium, high
# (the default) or xhigh, chosen per task (docs/build-and-gates.md); the model is pi's own setting. Exit status: 0 pi
# finished, 4 the server is down or stopped answering, 5 a commit pi made is on a remote (a push), else pi's own.
set -uo pipefail
scripts="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)" || exit 2

[ "$#" -ge 2 ] || { sed -n '2,17p' "$0"; exit 2; }
thinking="${PI_THINKING:-high}"
case "$thinking" in medium | high | xhigh) ;; *) echo "PI_THINKING must be medium, high or xhigh, not $thinking" >&2; exit 2 ;; esac
worktree="$(cd "$1" && pwd)" || exit 2
task="$(cd "$(dirname "$2")" && pwd)/$(basename "$2")"
out="${3:-${task%.md}-pi}"
mkdir -p "$out/sessions"
server="${PI_SERVER:-http://127.0.0.1:9931}"

# The server's own health route: {"status":"ok"} once the model is loaded.
health() { curl -sf -m 10 "$server/health" 2>/dev/null | grep -q '"ok"'; }
# The worktree's remote refs are shared with its siblings, whose pushes move them too: only a commit pi
# made showing up on a remote is a push of its own.
pushed() { git -C "$worktree" rev-list "$before..HEAD" | while read -r commit; do
	git -C "$worktree" for-each-ref --contains "$commit" --format='%(refname)' refs/remotes; done | grep -q .; }

health || { echo "$(date +%T) the model's server does not answer at $server; not starting" >&2; exit 4; }
before="$(git -C "$worktree" rev-parse HEAD)"
echo "$(date +%T) started: $task in $worktree"
(cd "$worktree" && exec pi -p --thinking "$thinking" --session-dir "$out/sessions" "@$scripts/pi-task-rules.md" "@$task" \
	"Do the task the second file describes, under the rules of the first, then give the report.") \
	</dev/null >"$out/answer.md" 2>"$out/log.txt" &
pid=$!
down=0
while kill -0 "$pid" 2>/dev/null; do
	sleep 60
	if health; then
		down=0
	elif [ $((++down)) -ge 3 ]; then
		echo "$(date +%T) the model's server has not answered for three minutes; stopping pi" >&2
		kill "$pid"
		exit 4
	fi
done
wait "$pid"
status=$?
echo "$(date +%T) pi exited $status; its answer is $out/answer.md"
if pushed; then
	echo "a commit pi made is on a remote: look for a push" >&2
	exit 5
fi
exit "$status"
