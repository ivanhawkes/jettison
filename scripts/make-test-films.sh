#!/usr/bin/env bash
# Makes the test content's films (source/test/content/films), small and generated, so none is anyone
# else's: AV1 and Opus in WebM, as the content build gives a film (docs/video.md). Each picture is
# flat, its luma 16 + 3 x its number, so a test reads which picture a screen shows from its luma.
# The encoders' output differs between their releases, so the films are committed as made, and this
# is run again only to change them.
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
out="$root/source/test/content/films"
mkdir -p "$out"

# 160 x 120 (4:3), 30 pictures a second for 2 s, a key picture each second, BT.709 limited range;
# lossless, so a picture's luma is its number's exactly. The colour is set on the pictures, not asked of
# the encoder, which would convert them to it from what it took them to be.
pictures=(-f lavfi -i "color=c=black:s=160x120:r=30:d=2,format=yuv420p,geq=lum='16+N*3':cb=100:cr=160,\
setparams=colorspace=bt709:color_primaries=bt709:color_trc=bt709:range=tv")
video=(-c:v libaom-av1 -aom-params lossless=1 -cpu-used 8 -row-mt 1 -g 30 -keyint_min 30 -pix_fmt yuv420p)

# With a 440 Hz tone, mono.
ffmpeg -hide_banner -loglevel error -y "${pictures[@]}" \
	-f lavfi -i "sine=frequency=440:sample_rate=48000:duration=2" \
	"${video[@]}" -c:a libopus -b:a 32k -ac 1 -fflags +bitexact -f webm "$out/test-pattern.webm"

# The same pictures with no sound.
ffmpeg -hide_banner -loglevel error -y "${pictures[@]}" \
	"${video[@]}" -fflags +bitexact -f webm "$out/test-pattern-silent.webm"

# As large as a screen in the world may be, five pictures of its finest detail: columns a pixel wide, luma 60 and
# 200, the pair changing places in each picture.
ffmpeg -hide_banner -loglevel error -y -f lavfi -i "color=c=black:s=3840x2160:r=30:d=0.16666,format=yuv420p,\
geq=lum='60+140*mod(X+N\,2)':cb=128:cr=128,\
setparams=colorspace=bt709:color_primaries=bt709:color_trc=bt709:range=tv" \
	"${video[@]}" -fflags +bitexact -f webm "$out/test-pattern-3840.webm"
