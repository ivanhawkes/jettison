#!/usr/bin/env bash
#
# A review by the local model through pi, area by area (docs/build-and-gates.md, "Reviews by the local
# model"): each area a pi run of its own over the rules file and the area's file, one after another,
# the model's server watched for a crash and the tree checked after each.
#
# Usage: scripts/pi-review.sh DIR BASE AREA...
#
#  DIR   The review's directory, holding an AREA.md for each area: its commits, paths, claims,
#        earlier findings and what to look at (for example build/reviews/pi). The rules every area
#        shares are scripts/pi-review-rules.md, its limits on heavy work among them.
#        Each area's review is DIR/review-NN.md, written by pi, its final answer DIR/review-NN.out
#        and its errors DIR/review-NN.log, its session in DIR/sessions/.
#  BASE  What the change is measured against.
#  AREA  An area's file name without .md, its first two characters its number (03-materials-cook).
#
# PI_REPO names the repository reviewed (default this one, Jettison; ../manifest for Manifest): the
# rules and the review context stay this script's. PI_SERVER names the model's server (default
# http://127.0.0.1:9931, llama.cpp's). PI_THINKING is the thinking level, medium, high or xhigh (the
# default: a review costs only the machine's power, so it thinks hardest); the model is pi's own setting. Exit status: 0 every area reviewed, 3 an area changed the tree, 4 the server stopped
# answering, else pi's own.
set -uo pipefail
scripts="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)" || exit 2
cd "${PI_REPO:-$scripts/..}" || exit 2

[ "$#" -ge 3 ] || { sed -n '2,22p' "$0"; exit 2; }
thinking="${PI_THINKING:-xhigh}"
case "$thinking" in medium | high | xhigh) ;; *) echo "PI_THINKING must be medium, high or xhigh, not $thinking" >&2; exit 2 ;; esac
dir="$1"
base="$(git rev-parse --verify "$2^{commit}")" || exit 2
shift 2
mkdir -p "$dir/scratch" "$dir/sessions"
{
	cat "$scripts/review-context.md"
	echo
	cat "$scripts/pi-review-rules.md"
	echo
	echo "## This review"
	echo
	echo "Repository \`$(pwd)\`, branch \`$(git rev-parse --abbrev-ref HEAD)\`; <base> is \`$base\`;"
	echo "the review's directory is \`$dir\`."
} >"$dir/rules.md"
server="${PI_SERVER:-http://127.0.0.1:9931}"

# Any answer, 401 included, is a server alive; none within 10 s is one crashed or hung.
health() { curl -sS -m 10 -o /dev/null "$server/v1/models" 2>/dev/null; }

for area in "$@"; do
	n="${area:0:2}"
	health || { echo "$(date +%T) area $n: the model's server does not answer; stopping" >&2; exit 4; }
	before="$(git status --porcelain | sha256sum)"
	echo "$(date +%T) area $n: started"
	pi -p --thinking "$thinking" --session-dir "$dir/sessions" --exclude-tools edit \
		"@$dir/rules.md" "@$dir/$area.md" "Review area $n as these two files instruct." \
		</dev/null >"$dir/review-$n.out" 2>"$dir/review-$n.log" &
	pid=$!
	down=0
	while kill -0 "$pid" 2>/dev/null; do
		sleep 60
		if health; then
			down=0
		elif [ $((++down)) -ge 3 ]; then
			echo "$(date +%T) area $n: the model's server has not answered for three minutes; stopping pi" >&2
			kill "$pid"
			exit 4
		fi
	done
	wait "$pid"
	status=$?
	if [ ! -e "$dir/review-$n.md" ]; then
		mapfile -t suffixed < <(find "$dir" -maxdepth 1 -name "review-$n-*.md" | sort)
		if [ "${#suffixed[@]}" -eq 1 ]; then
			mv "${suffixed[0]}" "$dir/review-$n.md"
			echo "$(date +%T) area $n: the review was written as ${suffixed[0]##*/}; renamed to review-$n.md"
		fi
	fi
	written=missing
	[ -s "$dir/review-$n.md" ] && written=written
	echo "$(date +%T) area $n: pi exited $status, its review $written"
	if [ "$(git status --porcelain | sha256sum)" != "$before" ]; then
		echo "area $n changed the tree; look before keeping any of it:" >&2
		git status --short >&2
		exit 3
	fi
	[ "$status" = 0 ] || exit "$status"
done
