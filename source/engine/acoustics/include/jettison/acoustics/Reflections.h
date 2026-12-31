#pragma once

#include <array>
#include <cstddef>
#include <span>
#include <vector>

#include <jettison/acoustics/Reverb.h>

namespace Jettison::Acoustics
{
// A sound as one wall gives it back.
struct Reflection
{
	// How many frames after the sound itself it comes. Past Reflections::kMostDelay it is heard at
	// that.
	float delay{0.0f};

	// How loud its middle is in the left and in the right, linear gains, and its lows and its highs
	// beside that.
	std::array<float, kChannels> sides{};
	float low{1.0f};
	float high{1.0f};
};

// What six walls give back of one sound, each one copy, or one an ear, of it later, from its own side
// and by three bands. As whoever hears it walks, a copy goes smoothly to where it is aimed, between
// samples too. One aimed far from where it is fades, and comes up there, so nothing is heard to glide.
class Reflections
{
	// Frames worked on at once.
	static constexpr std::size_t kBlock = 128;

	// 170 ms, 58 m further than the sound's own way.
	static constexpr std::size_t kLineFrames = std::size_t{1} << 13;

  public:
	static constexpr std::size_t kWalls = 6;

	// One for each wall, and another for whoever has it come to the two ears apart, a Reflection each:
	// by when, how loud and how dull each ear hears that side. One that is silent costs nothing.
	static constexpr std::size_t kCount = kWalls * kChannels;
	static constexpr std::size_t kMostDelay = kLineFrames - kBlock - 2;
	using Each = std::array<Reflection, kCount>;

	Reflections();

	// Silent, and each where it is aimed. The main thread's, and never while Process runs.
	void Begin(const Each &aims);

	// Adds what comes back of a mono sound to interleaved stereo of as many frames. It allocates and
	// locks nothing, and does no work once there is nothing left to come back.
	void Process(std::span<const float> in, std::span<float> out, const Each &aims);

	// In how many frames, from the end of a sound, the last of it has come back.
	std::size_t Longest() const;

  private:
	using Block = std::array<float, kBlock>;

	// The sound whole, its lows and its highs, so that a wall's bands are a sum and no filter of its
	// own.
	static constexpr std::size_t kBands = 3;

	struct Copy
	{
		// Where it is, and what it follows, which follows where it is aimed: so its pitch has no steps
		// as it is aimed anew each frame of the picture.
		float delay{0.0f};
		float followed{0.0f};
		std::array<float, kChannels> sides{};
		float low{1.0f};
		float high{1.0f};
	};

	void Take(std::span<const float> in);
	void Give(Copy &copy, const Reflection &aim, std::size_t frames, float share);

	// Each band's line twice over, so that no read of it has to begin again at its end.
	std::array<std::vector<float>, kBands> m_lines;
	std::size_t m_at{0};

	// What the two filters that part the bands take of each frame, and what they hold.
	float m_lowShare;
	float m_middleShare;
	float m_low{0.0f};
	float m_middle{0.0f};
	std::array<Copy, kCount> m_copies{};
	std::array<Block, kChannels> m_given{};

	// Frames since anything came in.
	std::size_t m_quiet{kLineFrames};
};
} // namespace Jettison::Acoustics
