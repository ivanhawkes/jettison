#pragma once

#include <cmath>

namespace Jettison::Acoustics
{
// One step of the way to a number, by a share of what is left of it, and the last one all of it.
inline float Follow(float now, float to, float share, float least)
{
	const float next = now + share * (to - now);
	return std::abs(to - next) < least ? to : next;
}
} // namespace Jettison::Acoustics
