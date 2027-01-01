#!/usr/bin/env bash
#
# The sound lab (docs/sample-game.md, "The sound lab"), built and opened in a window, with sound.
#
#   scripts/sound-lab.sh [the lab's arguments...]
#
# The recordings in build/show/cc0-clips, which are no part of the repository, are made mono WAV files in the
# lab's data directory, where each is one more thing for its loudspeakers to play (audio/clips; one whose name starts
# with "voice" is what they play as a voice). Where that folder is gone, copy it back from the archive
# (docs/build-and-gates.md, "Seeing the app"). Any other WAV, FLAC, MP3 or Ogg Vorbis put there is too.
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")/.."

cmake --preset clang-release >/dev/null
cmake --build --preset clang-release --target sound-lab

clips="${XDG_DATA_HOME:-$HOME/.local/share}/jettison-sound-lab/audio/clips"
voices=build/show/cc0-clips/voice-kenney
if [ -d "$voices" ]; then
	mkdir -p "$clips"
	for who in Male Female; do
		out="$clips/voice-${who,,}.wav"
		[ -d "$voices/$who" ] && [ ! -e "$out" ] || continue
		# All that one speaker says, one after another.
		list="$(mktemp)"
		find "$PWD/$voices/$who" -name '*.ogg' | sort | sed "s/'/'\\\\''/g; s/.*/file '&'/" >"$list"
		ffmpeg -v error -f concat -safe 0 -i "$list" -ac 1 -ar 48000 -c:a pcm_s16le "$out"
		rm -f "$list"
	done
fi

exec build/clang-release/source/samples/sound-lab/sound-lab "$@"
