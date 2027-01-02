#pragma once

#include "Mods.h"

#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

// A mod of screens with no script as one line of text, to be sent, posted and pasted
// (docs/files-and-mods.md, "A set-up as text"): kSetupMark, its name, a colon, and its pack as base64.
namespace Jettison::App
{
inline constexpr std::string_view kSetupMark = "jettison-hud:";

// The most characters of such a text, and the most files and bytes of what is in it, which is read from
// a stranger: looked at before it is decoded, and before any of it is unpacked.
inline constexpr std::size_t kMostSetupText = std::size_t{1} << 20U;
inline constexpr std::size_t kMostSetupFiles = 256;
inline constexpr std::uintmax_t kMostSetupBytes = std::uintmax_t{8} << 20U;

// Why there is none, in English, and the key and the name its words in the player's language go by.
class SetupError : public std::runtime_error
{
  public:
	SetupError(std::string key, std::string name, const std::string &told);

	const std::string &Key() const
	{
		return m_key;
	}

	const std::string &Name() const
	{
		return m_name;
	}

  private:
	std::string m_key;
	std::string m_name;
};

// One read from a text, and nowhere yet but in memory.
struct Setup
{
	// Under a name that no mod of the player's has, which the text's own may be.
	FoundMod found;
	std::string named;
	std::vector<std::byte> pack;
	std::size_t files{0};
	std::uintmax_t bytes{0};
};

// Both write the pack beside the mods directory to look into it, and take it away again. They throw
// SetupError for one that is not a set-up, and std::runtime_error for a disk that cannot be written.
std::string WriteSetup(const Mods &mods, const FoundMod &mod);

Setup ReadSetup(const Mods &mods, const Vfs::FileSystem &files, std::string_view text);
} // namespace Jettison::App
