#include "Reach.h"

#include <RmlUi/Core/SystemInterface.h>

#include <algorithm>
#include <format>
#include <functional>
#include <stdexcept>
#include <utility>

namespace Jettison::Ui::Detail
{
namespace
{
// Before a mod's name in its key. A colon or a bar would read to RmlUi as an address's scheme or a
// drive.
constexpr std::string_view kKeyMark = "@";

// What means something else in an address RmlUi reads: a scheme or a drive, parameters, a directory.
constexpr std::string_view kNotInName = ":|?/\\";

// Not a valid virtual path, whatever follows it, so nothing is found by it.
constexpr std::string_view kNowhere = ":";

// A line between the texts, so a patch is not glued to a last line the file left unterminated.
constexpr std::byte kStylesheetSeparator{'\n'};
} // namespace


Reach::Reach(const Vfs::FileSystem &files, ModFiles mod)
    : m_files{files}, m_mod{std::move(mod)}, m_prefix{std::format("{}{}/", kKeyMark, m_mod.name)},
      m_mounts{m_mod.beneath}
{
	if (m_mod.name.empty() || m_mod.name.find_first_of(kNotInName) != std::string::npos)
		throw std::invalid_argument{std::format(
		    "a mod named '{}' cannot have screens: its name holds one of {}", m_mod.name, kNotInName)};
	std::erase(m_mounts, m_mod.mount);
	std::ranges::sort(m_mounts, std::greater{});
	m_mounts.insert(m_mounts.begin(), m_mod.mount);
}


std::optional<std::string_view> Reach::PathOf(std::string_view key) const
{
	if (!key.starts_with(m_prefix))
		return std::nullopt;
	key.remove_prefix(m_prefix.size());
	return Vfs::FileSystem::IsValidPath(key) ? std::optional{key} : std::nullopt;
}


std::string Reach::Join(std::string_view documentKey, std::string_view written) const
{
	// A screen (screen:map), a drive, or a key: none is a path of the mod's.
	if (written.find_first_of(":|") != std::string_view::npos)
		return Key(std::string{kNowhere} + std::string{written});
	const std::string_view document =
	    documentKey.starts_with(m_prefix) ? documentKey.substr(m_prefix.size()) : std::string_view{};
	Rml::SystemInterface plain;
	Rml::String joined;
	plain.JoinPath(joined, Rml::String{document}, Rml::String{written});
	return Key(joined);
}


std::optional<Vfs::FileInfo> Reach::Find(std::string_view path) const
{
	for (const std::size_t mount : m_mounts)
		if (std::optional<Vfs::FileInfo> found = m_files.FindInMount(mount, path))
			return found;
	return std::nullopt;
}


std::optional<std::vector<std::byte>> Reach::Read(std::string_view path) const
{
	for (const std::size_t mount : m_mounts)
		if (std::optional<std::vector<std::byte>> bytes = m_files.ReadInMount(mount, path))
			return bytes;
	return std::nullopt;
}


std::optional<std::vector<std::byte>> Reach::ReadStylesheet(std::string_view path) const
{
	const std::string patch = Vfs::FileSystem::PatchPath(path);
	std::vector<std::vector<std::byte>> layers;
	for (const std::size_t mount : m_mounts)
	{
		if (std::optional<std::vector<std::byte>> bytes = m_files.ReadInMount(mount, patch))
			layers.push_back(std::move(*bytes));
		std::optional<std::vector<std::byte>> whole = m_files.ReadInMount(mount, path);
		if (!whole)
			continue;
		layers.push_back(std::move(*whole));
		std::ranges::reverse(layers);
		return JoinStylesheets(layers);
	}
	return std::nullopt;
}


std::vector<std::byte> JoinStylesheets(const std::vector<std::vector<std::byte>> &texts)
{
	std::vector<std::byte> joined;
	for (const std::vector<std::byte> &text : texts)
	{
		if (!joined.empty())
			joined.push_back(kStylesheetSeparator);
		joined.insert(joined.end(), text.begin(), text.end());
	}
	return joined;
}
} // namespace Jettison::Ui::Detail
