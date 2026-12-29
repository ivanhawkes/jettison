#pragma once

#include <glm/glm.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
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

	// Whose head headphones are heard by, and how it is made to fit, in hundredths of what was
	// measured: the player's own settings, and no definition's.
	std::string head{Audio::kHeads.front()};
	float headSize{100.0f};
	float headShadow{100.0f};
	Audio::StructureSound frame;
	Pitches framePitches;
	Audio::HelmetSound helmet;
	Pitches helmetPitches;

	// The two as they are heard, their pitches moved.
	Audio::StructureSound HeardFrame() const;
	Audio::HelmetSound HeardHelmet() const;

	Audio::Head HeardHead() const;
	void Take(const Audio::Head &worn);

	bool operator==(const Setting &) const = default;
};

Setting LoadedSetting(const Sim::DefinitionRegistry &definitions);

// A common room to start tuning one from: its size, along, across and up in metres, what it is of, and
// how it rings.
struct RoomStart
{
	std::string name;
	glm::vec3 metres{0.0f};
	std::string walls;
	std::string floor;
	std::string ceiling;
	float seconds{1.0f};
	float low{1.0f};
	float bright{1.0f};
	float amount{0.5f};

	// The room it is, with a side left out that is as the walls are.
	Audio::RoomDefinition Room() const;
};

// The definition that has them (defs/room-starts/common.yaml).
struct RoomStarts
{
	std::vector<RoomStart> rooms;
};
inline constexpr std::string_view kRoomStartDirectory = "defs/room-starts";
inline constexpr std::string_view kCommonRooms = "common";
inline constexpr std::uint32_t kRoomStartVersion = 1;

// Registers those with Reflect. Safe to call again.
void RegisterRoomStarts();

// A room like another but for its first echo, which is by the size the room is.
Audio::RoomDefinition Like(const Audio::RoomDefinition &room, const Audio::RoomDefinition &other);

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

	// As loaded, or last saved.
	const Setting &Loaded() const
	{
		return m_loaded;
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
