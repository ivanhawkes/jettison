#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace Jettison::Acoustics
{
// What everything here works at: interleaved stereo at this many frames a second.
inline constexpr std::uint32_t kRate = 48000;
inline constexpr std::size_t kChannels = 2;

// How a room sounds.
struct RoomSound
{
	// How long a sound in it takes to fall by 60 dB, and what share of that its highs take, at 5 kHz,
	// and its lows, at 125 Hz.
	float seconds{1.0f};
	float bright{0.5f};
	float low{1.0f};

	// How loud the whole of its ring is beside the sound that rings it: a linear gain.
	float amount{0.4f};

	// How far apart its walls are, in metres, on the whole: when the first echo comes, by which a
	// cabin and a hangar are told apart before either has rung.
	float across{5.0f};

	bool operator==(const RoomSound &) const = default;
};

// The ring of one room: a feedback delay network. Its lines, as long as the room is wide, feed one
// another through a matrix that loses nothing, and each loses what its length's share of the room's
// decay is, by three bands. The matrix turns slowly, so no pitch is favoured for long.
class Reverb
{
  public:
	// How many lines: 16, for twice the work, spread a room's pitches a little more evenly.
	enum class Lines : std::uint8_t
	{
		Eight = 8,
		Sixteen = 16
	};

	// Set up for a room, silent. It allocates, so it is the main thread's, and never while Process
	// runs.
	void Tune(const RoomSound &sound, Lines lines = Lines::Eight);

	// What the input rings, the ring alone, over as many frames of interleaved stereo as both spans
	// hold. It allocates and locks nothing, and once its ring has died away with nothing coming in it
	// does no work.
	void Process(std::span<const float> in, std::span<float> out);

  private:
	static constexpr std::size_t kMostLines = 16;
	static constexpr std::size_t kDiffusers = 6;

	// Frames worked on at once: under the shortest line, so that nothing read of a block was written in
	// it.
	static constexpr std::size_t kBlock = 128;

	struct Line
	{
		std::vector<float> samples;
		std::size_t at{0};
	};

	using Block = std::array<float, kBlock>;

	// Whether all that went back into the lines is too quiet to hear.
	template <std::size_t kLines> bool ProcessBlock(std::span<const float> in, std::span<float> out);
	static void Diffuse(Line &diffuser, std::span<float> samples);

	std::array<Line, kMostLines> m_lines;
	std::size_t m_count{0};

	// By line: what is left of a line's output, of its lows over that, what its one-pole low-pass keeps
	// of itself, and what the two filters hold.
	std::array<float, kMostLines> m_gains{};
	std::array<float, kMostLines> m_lowGains{};
	std::array<float, kMostLines> m_poles{};
	std::array<float, kMostLines> m_lows{};
	std::array<float, kMostLines> m_held{};

	// By pair of lines: how far it is turned, and by how much more each frame.
	std::array<float, kMostLines / 2> m_cosines{};
	std::array<float, kMostLines / 2> m_sines{};
	std::array<float, kMostLines / 2> m_turns{};

	// All-pass filters in turn on each channel coming in, which make one clap many before the lines.
	std::array<std::array<Line, kDiffusers>, kChannels> m_diffusers;
	float m_level{0.0f};

	// Frames since anything in it was loud enough to hear, and as many as empty it.
	std::size_t m_quiet{0};
	std::size_t m_longest{0};
};
} // namespace Jettison::Acoustics
