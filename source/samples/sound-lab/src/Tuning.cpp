#include "Tuning.h"

#include <algorithm>
#include <format>
#include <stdexcept>
#include <utility>

#include <jettison/audio/SurfaceSounds.h>
#include <jettison/core/File.h>
#include <jettison/core/Text.h>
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
} // namespace


Setting LoadedSetting(const Sim::DefinitionRegistry &definitions)
{
	Setting setting;
	for (const std::string &name : definitions.Names<Audio::RoomDefinition>())
		setting.rooms.emplace(name, *definitions.Find<Audio::RoomDefinition>(name));
	setting.surfaces = Audio::SurfaceSoundsOf(definitions);
	return setting;
}


std::string WithKey(
    std::string_view text, std::string_view key, const std::optional<std::string> &value)
{
	const std::string start = std::format("{}:", key);
	std::string out;
	bool found = false;
	while (!text.empty())
	{
		const std::size_t end = std::min(text.find('\n'), text.size() - 1) + 1;
		const std::string_view line = text.substr(0, end);
		text.remove_prefix(end);
		if (!line.starts_with(start))
		{
			out += line;
			continue;
		}
		found = true;
		if (!value)
			continue;
		const std::size_t comment = line.find(" #");
		out += std::format("{} {}", start, *value);
		out += comment != std::string_view::npos ? line.substr(line.find_last_not_of(' ', comment) + 1)
		                                         : std::string_view{"\n"};
	}
	if (!found && value)
	{
		if (!out.empty() && out.back() != '\n')
			out += '\n';
		out += std::format("{} {}\n", start, *value);
	}
	return out;
}


std::string Written(float value)
{
	return std::format("{:.3g}", value);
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
	const auto file = [](const std::filesystem::path &directory, const std::string &name)
	{ return directory / std::format("{}.yaml", name); };
	for (const auto &[name, room] : Now().rooms)
	{
		const Audio::RoomDefinition &was = m_loaded.rooms.at(name);
		const auto compare = [&](std::string_view key, const auto &before, const auto &now)
		{
			if (before != now)
				changes.push_back({file(m_origins.rooms, name), key, TextOf(now)});
		};
		compare("walls", was.walls, room.walls);
		compare("floor", was.floor, room.floor);
		compare("ceiling", was.ceiling, room.ceiling);
		compare("seconds", was.seconds, room.seconds);
		compare("bright", was.bright, room.bright);
		compare("low", was.low, room.low);
		compare("across", was.across, room.across);
		compare("amount", std::optional{was.amount}, std::optional{room.amount});
	}
	for (const auto &[name, surface] : Now().surfaces)
	{
		const Audio::SurfaceSound &was = m_loaded.surfaces.at(name);
		if (was == surface)
			continue;
		const auto home = std::ranges::find_if(
		    m_origins.surfaces, [&](const std::filesystem::path &directory)
		    { return std::filesystem::exists(file(directory, name)); });
		if (home == m_origins.surfaces.end())
			throw std::runtime_error(std::format("no file of the surface {}", name));
		if (was.wallDecibels != surface.wallDecibels)
			changes.push_back({file(*home, name), "wallDecibels", Written(surface.wallDecibels)});
		if (was.wallMuffle != surface.wallMuffle)
			changes.push_back({file(*home, name), "wallMuffle", Written(surface.wallMuffle)});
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
	m_loaded = Now();
	return files;
}
} // namespace Jettison::SoundLab
