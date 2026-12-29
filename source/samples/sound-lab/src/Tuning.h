#pragma once

#include <array>
#include <cstddef>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <jettison/audio/AudioSystem.h>
#include <jettison/audio/Rooms.h>

namespace Jettison::Sim
{
class DefinitionRegistry;
}

namespace Jettison::SoundLab
{
// The definitions of the cabin's frame (defs/structures) and of the helmet (defs/helmets).
inline constexpr std::string_view kFrame = "cabin";
inline constexpr std::string_view kHelmet = "closed";

// How far the pitches a thing rings at are from those it was loaded with, all alike: how high they are,
// and how long they ring.
struct Pitches
{
	float height{1.0f};
	float seconds{1.0f};

	bool operator==(const Pitches &) const = default;
};

// All that the panel changes: the rooms and the surfaces there are, by name, how many sounds have
// their first reflections, which no definition holds, the cabin's frame and the helmet.
struct Setting
{
	std::map<std::string, Audio::RoomDefinition, std::less<>> rooms;
	std::map<std::string, Audio::SurfaceSound, std::less<>> surfaces;
	float reflected{float{Audio::kMostReflected}};
	Audio::StructureSound frame;
	Pitches framePitches;
	Audio::HelmetSound helmet;
	Pitches helmetPitches;

	// The two as they are heard, their pitches moved.
	Audio::StructureSound HeardFrame() const;
	Audio::HelmetSound HeardHelmet() const;

	bool operator==(const Setting &) const = default;
};

Setting LoadedSetting(const Sim::DefinitionRegistry &definitions);

// Where the definitions are written back to: the directories of the source tree they were staged from.
struct Origins
{
	std::filesystem::path rooms;

	// A surface is in the first of these that has it.
	std::vector<std::filesystem::path> surfaces;
	std::filesystem::path structures;
	std::filesystem::path helmets;
};

// One key of one definition's file that is not as it was loaded, with what it is now, or nothing for
// one to be left out.
struct Change
{
	std::filesystem::path file;
	std::string_view key;
	std::optional<std::string> value;
};

// The text of a definition with one of its own keys changed, put at the end or taken out, with the
// lines under it that are the key's, and all else in it, its comments among it, as it was. A value of
// several lines begins with a new one.
std::string WithKey(
    std::string_view text, std::string_view key, const std::optional<std::string> &value);

// A number as the files have it, to three figures, and as it is read back: what is set is what is
// saved.
std::string Written(float value);
float AsWritten(float value);

// Two settings to go between, A and B, each as it was loaded to begin with.
class Tuning
{
  public:
	Tuning(Setting loaded, Origins origins);

	const Setting &Now() const
	{
		return m_settings[m_now];
	}

	Setting &Now()
	{
		return m_settings[m_now];
	}

	bool OnB() const
	{
		return m_now == 1;
	}

	bool Alike() const
	{
		return m_settings[0] == m_settings[1];
	}

	void Swap()
	{
		m_now = 1 - m_now;
	}

	// The one in use as it was loaded, or last saved.
	void ThrowAway()
	{
		Now() = m_loaded;
	}

	// What saving the one in use would write, by file.
	std::vector<Change> Changes() const;

	// Writes those, each file once, whole or not at all, and returns the files. Throws
	// std::runtime_error naming one that cannot be read or written; those before it are then written.
	std::vector<std::filesystem::path> Save();

  private:
	Setting m_loaded;
	std::array<Setting, 2> m_settings;
	Origins m_origins;
	std::size_t m_now{0};
};
} // namespace Jettison::SoundLab
