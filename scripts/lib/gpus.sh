# shellcheck shell=bash
#
# Which GPUs the gate draws with on the user's workstation (docs/build-and-gates.md, "Offscreen").
# Sourced by scripts/ci.sh.

# The share of a card's memory, in percent, that has to be free for the gate to draw with a card
# driving no display: the 5070 Ti, which runs the user's local AI and is left alone while it does.
GPU_FREE_PERCENT=40

# The GPUs to draw the offscreen smoke test with, a name a line, each one render_test --gpu takes. On
# lythir, every NVIDIA card driving a display (the 5060 Ti), and every other with at least
# GPU_FREE_PERCENT of its memory free (the 5070 Ti, unless the local AI holds it); the 5060 Ti alone
# where nvidia-smi cannot say. A card with a display is last, so that what hangs a card is met on the
# other first. Elsewhere none, and the renderer chooses.
usable_gpus() {
	[ "$(uname -n)" = lythir ] || return 0
	local cards
	if ! cards="$(nvidia-smi --query-gpu=name,memory.total,memory.free,display_active \
		--format=csv,noheader,nounits 2>/dev/null)"; then
		echo "5060"
		return 0
	fi
	local name total free display last=""
	while IFS=',' read -r name total free display; do
		name="${name#"${name%%[![:space:]]*}"}"
		total="${total//[[:space:]]/}"
		free="${free//[[:space:]]/}"
		display="${display//[[:space:]]/}"
		if [ "$display" = Enabled ]; then
			last+="$name"$'\n'
		elif [ $((free * 100)) -ge $((total * GPU_FREE_PERCENT)) ]; then
			echo "$name"
		fi
	done <<<"$cards"
	printf '%s' "$last"
}
