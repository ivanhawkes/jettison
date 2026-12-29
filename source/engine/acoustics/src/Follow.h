#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace Jettison::Acoustics
{
// One step of the way to a number, by a share of what is left of it, and the last one all of it.
inline float Follow(float now, float to, float share, float least)
{
	const float next = now + share * (to - now);
	return std::abs(to - next) < least ? to : next;
}


// How many frames, of those left, a time so far past one sample stays short of the next or of that one,
// as it moves a step each frame: so many are read alike, side by side.
inline std::size_t FramesBetween(float past, float step, std::size_t left)
{
	auto frames = static_cast<float>(left);
	if (step > 0.0f)
		frames = std::min(frames, std::ceil((1.0f - past) / step));
	else if (step < 0.0f)
		frames = std::min(frames, std::floor(past / -step) + 1.0f);
	return std::max(static_cast<std::size_t>(frames), std::size_t{1});
}
} // namespace Jettison::Acoustics
