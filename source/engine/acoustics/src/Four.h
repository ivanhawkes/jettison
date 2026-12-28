#pragma once

#include <cstddef>
#include <cstring>

namespace Jettison::Acoustics
{
// Four floats worked on at once: frames of a line, a frame of four lines, or two of stereo.
constexpr std::size_t kLanes = 4;
using Four = float __attribute__((vector_size(kLanes * sizeof(float))));


inline Four Load(const float *pFrom)
{
	Four four;
	std::memcpy(&four, pFrom, sizeof(four));
	return four;
}


inline void Store(Four four, float *pTo)
{
	std::memcpy(pTo, &four, sizeof(four));
}
} // namespace Jettison::Acoustics
