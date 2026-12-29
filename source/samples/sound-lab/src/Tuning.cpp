#include "Tuning.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <stdexcept>
#include <utility>

#include <jettison/audio/Structures.h>
#include <jettison/audio/SurfaceSounds.h>
#include <jettison/core/File.h>
#include <jettison/core/Text.h>
#include <jettison/reflect/Reflect.h>
#include <jettison/sim/DefinitionRegistry.h>

namespace Jettison::SoundLab
{
namespace
{
std::optional<std::string> TextOf(const std::optional<float> &value)
{
	return value ? std::optional{Written(*value)} : std::nullopt;
}


std::optional<std::string> TextOf(const std::string &surface)
{
	return surface.empty() ? std::nullopt : std::optional{surface};
}


std::optional<std::string> TextOf(const std::vector<Acoustics::Mode> &modes)
{
	std::string text;
	for (const Acoustics::Mode &mode : modes)
		text += std::format(
		    "\n  - {{hertz: {}, seconds: {}, decibels: {}}}", Written(mode.hertz),
		    Written(mode.seconds), Written(mode.decibels));
	return text.empty() ? std::nullopt : std::optional{text};
}


// What a definition's pitches keep to (docs/audio.md, "Structures").
constexpr float kLeastHertz = 20.0f;
constexpr float kMostHertz = 20'000.0f;
constexpr float kLeastSeconds = 0.002f;
constexpr float kMostSeconds = 10.0f;


std::vector<Acoustics::Mode> Moved(std::vector<Acoustics::Mode> modes, const Pitches &pitches)
{
	if (pitches == Pitches{})
		return modes;
	for (Acoustics::Mode &mode : modes)
	{
		mode.hertz = std::clamp(AsWritten(mode.hertz * pitches.height), kLeastHertz, kMostHertz);
		mode.seconds =
		    std::clamp(AsWritten(mode.seconds * pitches.seconds), kLeastSeconds, kMostSeconds);
	}
	return modes;
}


std::filesystem::path FileOf(const std::filesystem::path &directory, std::string_view name)
{
	return directory / std::format("{}.yaml", name);
}
} // namespace


Audio::StructureSound Setting::HeardFrame() const
{
	Audio::StructureSound heard = frame;
	heard.modes = Moved(frame.modes, framePitches);
	return heard;
}


Audio::HelmetSound Setting::HeardHelmet() const
{
	Audio::HelmetSound heard = helmet;
	heard.modes = Moved(helmet.modes, helmetPitches);
	return heard;
}


Audio::RoomDefinition RoomStart::Room() const
{
	Audio::RoomDefinition room;
	room.walls = walls;
	room.floor = floor == walls ? "" : floor;
	room.ceiling = ceiling == walls ? "" : ceiling;
	room.seconds = seconds;
	room.low = low;
	room.bright = bright;
	room.amount = amount;
	return room;
}


void RegisterRoomStarts()
{
	static const bool registered = []
	{
		using namespace Reflect;
		RegisterType<RoomStart>("SoundLab.RoomStart")
		    .Field<&RoomStart::name>("name", Attribute::Saved)
		    .Field<&RoomStart::metres>("metres", Attribute::Saved)
		    .Field<&RoomStart::walls>("walls", Attribute::Saved)
		    .Field<&RoomStart::floor>("floor", Attribute::Saved)
		    .Field<&RoomStart::ceiling>("ceiling", Attribute::Saved)
		    .Field<&RoomStart::seconds>("seconds", Attribute::Saved)
		    .Field<&RoomStart::low>("low", Attribute::Saved)
		    .Field<&RoomStart::bright>("bright", Attribute::Saved)
		    .Field<&RoomStart::amount>("amount", Attribute::Saved);
		RegisterType<RoomStarts>("SoundLab.RoomStarts")
		    .Field<&RoomStarts::rooms>("rooms", Attribute::Saved);
		return true;
	}();
	(void)registered;
}


Audio::RoomDefinition Like(const Audio::RoomDefinition &room, const Audio::RoomDefinition &other)
{
	Audio::RoomDefinition like = other;
	like.across = room.across;
	return like;
}


Audio::Head Setting::HeardHead() const
{
	return {head, {headSize / 100.0f, headShadow / 100.0f}};
}


void Setting::Take(const Audio::Head &worn)
{
	head = worn.name;
	headSize = std::round(worn.fit.size * 100.0f);
	headShadow = std::round(worn.fit.shadow * 100.0f);
}


Setting LoadedSetting(const Sim::DefinitionRegistry &definitions)
{
	Setting setting;
	for (const std::string &name : definitions.Names<Audio::RoomDefinition>())
		setting.rooms.emplace(name, *definitions.Find<Audio::RoomDefinition>(name));
	setting.surfaces = Audio::SurfaceSoundsOf(definitions);
	setting.frame = Audio::StructureSoundsOf(definitions).at(std::string{kFrame});
	setting.helmet = Audio::HelmetSoundsOf(definitions).at(std::string{kHelmet});
	return setting;
}


std::string WithKey(
    std::string_view text, std::string_view key, const std::optional<std::string> &value)
{
	const std::string start = std::format("{}:", key);
	const bool block = value && value->starts_with('\n');
	std::string out;
	bool found = false;

	// Whether the lines come to are still the key's, a list's or a map's under it.
	bool under = false;
	while (!text.empty())
	{
		const std::size_t end = std::min(text.find('\n'), text.size() - 1) + 1;
		const std::string_view line = text.substr(0, end);
		text.remove_prefix(end);
		under = under && (line.starts_with(' ') || line.starts_with('-'));
		if (under)
			continue;
		if (!line.starts_with(start))
		{
			out += line;
			continue;
		}
		found = true;
		under = true;
		if (!value)
			continue;
		const std::size_t comment = line.find(" #");
		if (block)
		{
			out += std::format("{}{}\n", start, *value);
			continue;
		}
		out += std::format("{} {}", start, *value);
		out += comment != std::string_view::npos ? line.substr(line.find_last_not_of(' ', comment) + 1)
		                                         : std::string_view{"\n"};
	}
	if (!found && value)
	{
		if (!out.empty() && out.back() != '\n')
			out += '\n';
		out += std::format("{}{}{}\n", start, block ? "" : " ", *value);
	}
	return out;
}


std::string Written(float value)
{
	// Past three figures the other would have an exponent.
	constexpr float kWhole = 999.5f;
	return std::abs(value) < kWhole ? std::format("{:.3g}", value) : std::format("{:.0f}", value);
}


float AsWritten(float value)
{
	return Core::ParseNumber<float>(Written(value)).value_or(value);
}


Tuning::Tuning(Setting loaded, Origins origins)
    : m_loaded{std::move(loaded)}, m_settings{m_loaded, m_loaded}, m_origins{std::move(origins)}
{
}


std::vector<Change> Tuning::Changes() const
{
	std::vector<Change> changes;
	std::filesystem::path file;
	const auto compare = [&](std::string_view key, const auto &before, const auto &now)
	{
		if (before != now)
			changes.push_back({file, key, TextOf(now)});
	};
	for (const auto &[name, room] : Now().rooms)
	{
		const Audio::RoomDefinition &was = m_loaded.rooms.at(name);
		file = FileOf(m_origins.rooms, name);
		compare("walls", was.walls, room.walls);
		compare("floor", was.floor, room.floor);
		compare("ceiling", was.ceiling, room.ceiling);
		compare("seconds", was.seconds, room.seconds);
		compare("bright", was.bright, room.bright);
		compare("low", was.low, room.low);
		compare("across", was.across, room.across);
		compare("amount", std::optional{was.amount}, std::optional{room.amount});
	}
	file = FileOf(m_origins.structures, kFrame);
	const Audio::StructureSound frame = Now().HeardFrame();
	compare("amount", std::optional{m_loaded.frame.amount}, std::optional{frame.amount});
	compare("below", std::optional{m_loaded.frame.below}, std::optional{frame.below});
	compare("modes", m_loaded.frame.modes, frame.modes);
	file = FileOf(m_origins.helmets, kHelmet);
	const Audio::HelmetSound helmet = Now().HeardHelmet();
	compare(
	    "shellDecibels", std::optional{m_loaded.helmet.shellDecibels},
	    std::optional{helmet.shellDecibels});
	compare(
	    "shellMuffle", std::optional{m_loaded.helmet.shellMuffle}, std::optional{helmet.shellMuffle});
	compare("amount", std::optional{m_loaded.helmet.amount}, std::optional{helmet.amount});
	compare("modes", m_loaded.helmet.modes, helmet.modes);
	for (const auto &[name, surface] : Now().surfaces)
	{
		const Audio::SurfaceSound &was = m_loaded.surfaces.at(name);
		if (was == surface)
			continue;
		const auto home = std::ranges::find_if(
		    m_origins.surfaces, [&](const std::filesystem::path &directory)
		    { return std::filesystem::exists(FileOf(directory, name)); });
		if (home == m_origins.surfaces.end())
			throw std::runtime_error(std::format("no file of the surface {}", name));
		file = FileOf(*home, name);
		compare("wallDecibels", std::optional{was.wallDecibels}, std::optional{surface.wallDecibels});
		compare("wallMuffle", std::optional{was.wallMuffle}, std::optional{surface.wallMuffle});
	}
	return changes;
}


std::vector<std::filesystem::path> Tuning::Save()
{
	std::map<std::filesystem::path, std::string> texts;
	for (const Change &change : Changes())
	{
		const auto text = texts.try_emplace(change.file).first;
		if (text->second.empty())
			text->second = Core::ReadTextFile(change.file);
		text->second = WithKey(text->second, change.key, change.value);
	}
	std::vector<std::filesystem::path> files;
	for (const auto &[path, text] : texts)
	{
		Core::WriteFileDurably(path, text);
		files.push_back(path);
	}

	// The pitches written are the ones loaded from now on.
	Setting &saved = Now();
	saved.frame = saved.HeardFrame();
	saved.helmet = saved.HeardHelmet();
	saved.framePitches = {};
	saved.helmetPitches = {};
	m_loaded = saved;
	return files;
}
} // namespace Jettison::SoundLab
