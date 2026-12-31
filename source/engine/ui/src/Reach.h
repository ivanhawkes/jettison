#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <jettison/ui/UiSystem.h>
#include <jettison/vfs/FileSystem.h>

namespace Jettison::Ui::Detail
{
// The most elements a mod's documents may make at once, in one load or one update. A list of 256 rows
// of eight cells is some 6000; a list repeated inside another, and again, is millions, and a hung
// frame.
inline constexpr std::size_t kMaxModElements = 20'000;

// What a mod's documents may read, and what RmlUi knows its files by. RmlUi keeps stylesheets,
// templates and pictures by path for every context at once, so a mod's path has a key of the mod's own
// before it,
// "@copper/ui/bids.rcss", and never names what another's does. Its files are its own mount's, over
// those of the mounts beneath (the engine's and the game's): no other mod's, nor the player's own.
class Reach
{
  public:
	// Throws std::invalid_argument for a name that RmlUi would take for part of an address.
	Reach(const Vfs::FileSystem &files, ModFiles mod);

	const std::string &Name() const
	{
		return m_mod.name;
	}

	std::size_t Mount() const
	{
		return m_mod.mount;
	}

	std::string Key(std::string_view path) const
	{
		return m_prefix + std::string{path};
	}

	// The virtual path a key of this mod's names; none for any other text, or for no valid path.
	std::optional<std::string_view> PathOf(std::string_view key) const;

	// What a document of the mod's means by a path it writes, as a key: relative to the document, or to
	// the root with a slash first. A key of nothing, which no read finds, for one that names no file.
	std::string Join(std::string_view documentKey, std::string_view written) const;

	// The topmost of the mod's files at the path.
	std::optional<Vfs::FileInfo> Find(std::string_view path) const;

	std::optional<std::vector<std::byte>> Read(std::string_view path) const;

	// A stylesheet with the patches beside it in the mounts the mod reads, as
	// Vfs::FileSystem::ReadPatched layers them.
	std::optional<std::vector<std::byte>> ReadStylesheet(std::string_view path) const;

	// The elements made for the mod in this load or update: past kMaxModElements its lists read as
	// empty, and its documents are closed (TakeOverfull).
	void StartCounting()
	{
		m_made = 0;
	}

	void CountElement()
	{
		m_overfull = ++m_made > kMaxModElements || m_overfull;
	}

	bool IsOverfull() const
	{
		return m_overfull;
	}

	bool TakeOverfull()
	{
		return std::exchange(m_overfull, false);
	}

  private:
	const Vfs::FileSystem &m_files;
	ModFiles m_mod;
	std::string m_prefix;

	// The mounts read, the topmost first.
	std::vector<std::size_t> m_mounts;
	std::size_t m_made{0};
	bool m_overfull{false};
};

// The texts one after another, a line between each two.
std::vector<std::byte> JoinStylesheets(const std::vector<std::vector<std::byte>> &texts);
} // namespace Jettison::Ui::Detail
