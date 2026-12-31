#!/usr/bin/env bash
#
# A Claude Code session in this repository, recorded with asciinema to
# ~/projects/jettison-asciinema/jettison-NNNN.cast, numbered one past the highest recording there. The
# session is named jettison-NNNN after its recording, so the two can be matched later. Recordings stay
# outside the repository.
#
#   scripts/record-claude.sh [claude arguments...]
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")/.."

directory="$HOME/projects/jettison-asciinema"
# Not made here: numbering in a new, empty folder would start again at 0000.
[[ -d "$directory" ]] || {
    echo "record-claude: no $directory: move ~/asciinema there first" >&2
    exit 1
}

# Run inside tmux; if the session is already up, attach to it rather than start a second recording.
# A server of its own (-L), as a shared one would give this session another project's environment.
# To reattach by hand: tmux -L jettison attach
[[ -n ${TMUX-} ]] || exec tmux -L jettison new -A -s jettison "$PWD/scripts/record-claude.sh" "$@"

next=0
shopt -s nullglob
for recording in "$directory"/jettison-[0-9][0-9][0-9][0-9]*.cast; do
    number="${recording##*/jettison-}"
    number="${number%.cast}"
    [[ $number =~ ^[0-9]+$ ]] || continue
    ((10#$number >= next)) && next=$((10#$number + 1))
done
printf -v name 'jettison-%04d' "$next"

# asciinema runs the command through sh -c, so each argument goes in quoted.
printf -v command '%q ' claude -n "$name" "$@"
recording="$directory/$name.cast"
# asciinema refuses to overwrite a file, so two sessions started at once cannot share one.
exec asciinema rec --command "$command" "$recording"
