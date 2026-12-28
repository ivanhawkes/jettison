#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <span>

#include <jettison/audio/AudioSystem.h>

namespace Jettison::Audio
{
// Adds the mean of stereo's two channels to a mono line, which begins again at its end, from that frame
// on, its gain going evenly from the one to the other.
inline void AddMean(
    std::span<float> line, std::uint64_t frame, std::span<const float> stereo, float fromGain,
    float toGain)
{
	const std::size_t frames = stereo.size() / kMixChannels;
	const float step = (toGain - fromGain) / static_cast<float>(frames);
	std::size_t done = 0;
	while (done < frames)
	{
		// As far as the line goes before it begins again.
		const std::size_t at = (frame + done) % line.size();
		const std::size_t run = std::min(frames - done, line.size() - at);
		float *pLine = &line[at];
		const float *pIn = &stereo[done * kMixChannels];
		const float gain = 0.5f * (fromGain + step * static_cast<float>(done));
		for (std::size_t each = 0; each < run; ++each)
			pLine[each] += (pIn[2 * each] + pIn[2 * each + 1]) *
			               (gain + 0.5f * step * static_cast<float>(static_cast<std::int32_t>(each)));
		done += run;
	}
}
} // namespace Jettison::Audio
