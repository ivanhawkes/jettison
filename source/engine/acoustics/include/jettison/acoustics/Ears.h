#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include <jettison/acoustics/Reverb.h>

namespace Jettison::Acoustics
{
// Which way a sound is from whoever hears it, by their own axes: 1 long, or less for one so near that
// it is hardly to one side, down to 0 for one within the head.
struct Toward
{
	float right{0.0f};
	float up{0.0f};
	float ahead{0.0f};
};

// How a measured head is made to fit whoever listens, 1 for as it was measured: how much later the far
// ear hears a sound than the near one, as by a larger head; and how much quieter, in decibels, pitch by
// pitch.
struct EarFit
{
	float size{1.0f};
	float shadow{1.0f};

	bool operator==(const EarFit &) const = default;
};

// People's heads lie within 7 hundredths of their middle by the first, and the dummy's is as far above
// it.
inline constexpr EarFit kLeastFit{0.7f, 0.5f};
inline constexpr EarFit kMostFit{1.3f, 1.5f};

// What a head and its ears make of a sound from each side, by which one that is behind is heard to be,
// with headphones on: as measured on one head, and no change to a sound from all sides together.
class Ears
{
  public:
	static constexpr std::size_t kTaps = 64;

	// How late an ear hears a sound at most, in frames; the nearer one, at its soonest, is one late.
	// Those measured are 36 at most, and the largest and the least shadowed fit of them under 60.
	static constexpr std::size_t kMostDelay = 60;

	// What the left ear and the right one hear from one side: a filter that starts at once, and how
	// many frames late.
	struct Side
	{
		std::array<std::array<float, kTaps>, kChannels> taps{};
		std::array<float, kChannels> delays{};
	};

	// How loud an ear hears one side's lows, middle and highs, as Reflection has them, and how many
	// frames late: a side told by as little as will do.
	struct Rough
	{
		float delay{0.0f};
		std::array<float, 3> bands{};
	};

	// Reads a file scripts/make-ears.py wrote, and has it fit, by a fit between the two there are.
	// Throws std::runtime_error for what is no such file.
	explicit Ears(std::span<const std::byte> bytes, const EarFit &fit = {});

	Side From(const Toward &toward) const;
	std::array<Rough, kChannels> RoughlyFrom(const Toward &toward) const;

	// No two have the same, not even one made where another was.
	std::uint64_t Id() const
	{
		return m_id;
	}

  private:
	struct Heard
	{
		std::array<float, kTaps> taps{};
		Rough rough;
	};

	void Fit(const EarFit &fit);

	// Each of those a side lies between, for each ear, with its share.
	template <typename Take> void Between(const Toward &toward, const Take &take) const;

	// By the left ear: from straight below up, and at each height from ahead round by the left. The
	// right one hears the mirrored side so.
	std::vector<Heard> m_heard;
	std::uint64_t m_id;
};

// One sound as it is heard by headphones, over interleaved stereo. It allocates and locks nothing.
class EarFilter
{
  public:
	// Turns the sound, the mean of its two channels, into what each ear hears of it from there, or with
	// no ears leaves it as it is, to the bit. The first of a sound is heard so at once; from then on
	// all that changes is eased to, and the ears given before are not read again once there are none.
	void Process(std::span<float> stereo, const Ears *pEars, const Toward &toward);

  private:
	// Frames worked on at once.
	static constexpr std::size_t kBlock = 128;

	// Frames of the sound kept: as late as an ear hears it, and two by which a time between is read.
	static constexpr std::size_t kKept = Ears::kMostDelay + 2;

	void Begin();
	void Aim(const Ears &ears, const Toward &toward);
	void Hear(std::span<float> stereo, bool on);
	void Delay(std::size_t ear, const float *pSound, std::span<float> out);

	bool m_begun{false};

	// How much of the sound is heard by the ears, and the rest as it came.
	float m_share{0.0f};

	// The side heard now and the one it goes over to, over some frames; and which way that is.
	Ears::Side m_now;
	Ears::Side m_next;
	std::size_t m_crossed{0};
	Toward m_toward;
	std::uint64_t m_heardBy{0};

	// How late each ear is, and what that follows, which follows where it is to be: so the pitch has no
	// steps as the head turns, a frame of the picture at a time.
	std::array<float, kChannels> m_late{};
	std::array<float, kChannels> m_followed{};

	// The last of the sound, and of what came to each ear.
	std::array<float, kKept> m_sound{};
	std::array<std::array<float, Ears::kTaps>, kChannels> m_past{};
};
} // namespace Jettison::Acoustics
