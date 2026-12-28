#pragma once

#include <array>
#include <cstddef>
#include <span>
#include <vector>

#include <jettison/audio/AudioSystem.h>

namespace Jettison::Audio
{
// The ring of one room: a feedback delay network. Sixteen lines, as long as the room is wide, feed one
// another through a matrix that loses nothing, and each loses what its length's share of the room's
// decay is, its highs sooner. This class is all the mixer knows of a reverb, so another (miniaudio's
// verblib) can be put in its place: Tune sets it up, and Process rings.
class Reverb
{
  public:
	// Set up for a room, silent. It allocates, so it is the main thread's, and never while Process
	// runs.
	void Tune(const RoomSound &sound);

	// What the input rings, the ring alone, over as many frames of interleaved stereo as both spans
	// hold. The mix thread's: it allocates and locks nothing, and once its ring has died away with
	// nothing coming in it does no work.
	void Process(std::span<const float> in, std::span<float> out);

  private:
	static constexpr std::size_t kLines = 16;
	static constexpr std::size_t kDiffusers = 4;

	struct Line
	{
		std::vector<float> samples;
		std::size_t at{0};

		// Where the line is read and then written, moving on by one.
		float &Next()
		{
			float &sample = samples[at];
			at = at + 1 == samples.size() ? 0 : at + 1;
			return sample;
		}
	};

	std::array<Line, kLines> m_lines;

	// What each line's output is multiplied by and its one-pole low-pass keeps, and what that holds.
	std::array<float, kLines> m_gains{};
	std::array<float, kLines> m_poles{};
	std::array<float, kLines> m_held{};

	// All-pass filters in turn on each channel coming in, which make one clap many before the lines.
	std::array<std::array<Line, kDiffusers>, kMixChannels> m_diffusers;
	float m_level{0.0f};

	// Frames since anything in it was loud enough to hear, and as many as empty it.
	std::size_t m_quiet{0};
	std::size_t m_longest{0};
};
} // namespace Jettison::Audio
