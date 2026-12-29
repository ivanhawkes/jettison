#pragma once

#include <miniaudio.h>

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <span>

#include <jettison/audio/AudioSystem.h>

namespace Jettison::Audio
{
// Where a piece of music should be: at a frame of its file as it gives one of its own, and going on
// from there by so many frames of the file to each of its own, 0 where the music stands.
struct MusicLine
{
	double from{0.0};
	double at{0.0};
	double speed{0.0};

	double At(double frame) const
	{
		return at + (frame - from) * speed;
	}
};

// The lines it goes by, in their order: silent before the first.
struct MusicCourse
{
	std::array<MusicLine, 2> lines{};
	std::size_t count{0};

	// How often the clock has jumped, which the piece does with it; what else it is off by it takes up.
	std::uint32_t leaps{0};

	const MusicLine *LineAt(double frame) const;
};

// A piece of music that goes by a clock (docs/audio.md, "Music by a clock"), read from its file, which
// is decoded whole, wherever the clock has it. It is resampled, so its pitch goes with its speed.
//
// Go is the main thread's and Read the mix thread's; the rest is told to either.
class ClockedMusic final : public StreamFeed
{
  public:
	// The file is of one channel or two and at the mixer's rate, may still be being decoded, and
	// outlives this. Until it is told otherwise the piece plays from its start at its own tempo.
	ClockedMusic(ma_resource_manager_data_source &file, std::uint32_t channels, bool loops);

	std::uint32_t Channels() const override
	{
		return kMixChannels;
	}


	std::uint32_t SampleRate() const override
	{
		return kMixRate;
	}


	void Read(std::span<float> interleaved) override;

	void Go(const MusicCourse &course);

	// How late what it gives is by its course, in seconds; less than 0 for early, and 0 while it is
	// silent.
	double Late() const
	{
		return m_late.load(std::memory_order_relaxed);
	}


	// Whether it has come to its end, for one that does not loop.
	bool Over() const
	{
		return m_over.load(std::memory_order_relaxed);
	}

  private:
	// How many frames it settles where it is at once.
	static constexpr std::size_t kStep = 64;

	void Step(std::span<float> out);
	const MusicLine *LineAt(double frame) const;
	bool Begin(double at, double speed);
	void Smooth(double speed);
	void Resample(double step, std::span<float> out);
	void Take(std::int64_t from, std::span<float> into);
	void ReadFile(std::int64_t from, std::span<float> into);

	ma_resource_manager_data_source *m_pFile;
	std::uint32_t m_channels;
	bool m_loops;

	// What it was last told, taken up by the mix thread at its next Read but where it is just being
	// told, and then at the one after.
	std::mutex m_telling;
	MusicCourse m_told;
	std::atomic<double> m_late{0.0};
	std::atomic<bool> m_over{false};

	// The rest is the mix thread's. The file's frames, 0 for not known yet, and whether some that were
	// asked for were not decoded; and the next frame it gives.
	std::int64_t m_length{0};
	bool m_lacks{false};
	MusicCourse m_course;
	std::uint64_t m_frame{0};

	// Whether it sounds, how loud, for what begins or stops amid a sound, and since which leap; where
	// in the file the next frame that is heard is, a lap counted on; and how fast it goes, evened out.
	bool m_sounds{false};
	float m_level{0.0f};
	std::uint32_t m_leaps{0};
	double m_at{0.0};
	double m_speed{1.0};
};
} // namespace Jettison::Audio
