#pragma once

#include <jettison/app/Mounts.h>
#include <jettison/host/Package.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace Jettison::Script
{
class ScriptHost;
}

namespace Jettison::Ui
{
class StringTable;
}

namespace Jettison::Vfs
{
class FileSystem;
}

// What the player's mods are, whether each is loaded and why not (docs/files-and-mods.md, "The player's
// mod list"), for the start, the screen, the console and the tests alike. It decides and does not draw.
namespace Jettison::App
{
class ModScreens;

// Why a mod is not loaded, or what of it is not. Each has its words in the string tables, by
// kModWhyKeys.
enum class ModWhy : std::uint8_t
{
	Off,
	Missing,
	Unreadable,
	NewerEngine,
	ClientWorld,
	ReservedName,
	BadKey,
	OtherKey,

	// Of another it requires.
	NeedsAbsent,
	NeedsOff,
	NeedsAfter,
	NeedsFailed,
	NeedsEachOther,

	// It is turned on or off, and that waits for the next start.
	LoadsNextStart,
	GoesNextStart,

	// A part of it, the rest of which is loaded: a script or a panel, named first.
	NeedsCommand,
	NeedsComponent,
	NeedsEvent,
	ScriptRefused,
	ScriptStopped,
	PanelRefused,
};

inline constexpr std::array<std::string_view, 21> kModWhyKeys{
    "off",           "missing",         "unreadable",  "newer_engine",   "client_world",
    "reserved_name", "bad_key",         "other_key",   "needs_absent",   "needs_off",
    "needs_after",   "needs_failed",    "needs_each",  "loads_later",    "goes_later",
    "needs_command", "needs_component", "needs_event", "script_refused", "script_stopped",
    "panel_refused"};
static_assert(static_cast<std::size_t>(ModWhy::PanelRefused) + 1 == kModWhyKeys.size());

struct ModReason
{
	ModWhy why{ModWhy::Off};

	// What the words name, in order: the mod required, the versions, the script and what it needs.
	std::vector<std::string> names;

	// For the log, which is in English and is written before there is a string table.
	std::string told;

	bool operator==(const ModReason &) const = default;
};

// The reason in the table's language.
std::string Worded(const ModReason &reason, const Ui::StringTable &strings);

// A mod in the mods directory, as it was at the start.
struct FoundMod
{
	std::string mod;
	std::filesystem::path source;
	Host::PackageDescription description;

	// What keeps it from loading whatever the others are.
	std::optional<ModReason> problem;

	// It holds screens, their scripts and texts alone, and takes the place of no picture there is, so
	// it comes and goes while the game runs. Found from its files, never declared.
	bool live{false};

	// What it asks for, each once and sorted: a capability as a script's definition has it
	// ("send:Trade.Bid"), "hear:" an event, "answer:" an input, "panel", "looks" where it changes the
	// game's own screens, and "content". A kind is what stands before the colon, and its words are the
	// string tables', so a new one needs no more than those.
	std::vector<std::string> asks;

	// Of its definitions, those that do not read.
	std::vector<ModReason> lacks;
};

// What a mod asks for in the table's language, a line a kind.
std::vector<std::string> AsksWorded(std::span<const std::string> asks, const Ui::StringTable &strings);

// The player's list and the mods there are.
class Mods
{
  public:
	// As a start finds them: the list in the file, if there is one, with each mod in the directory that
	// it does not name at the end, on, in the order of the identifiers' bytes. The file system has the
	// engine's assets and the game's content mounted, which a mod may require by their names, and no
	// mod.
	void Read(
	    const Vfs::FileSystem &files, const std::filesystem::path &directory,
	    const std::filesystem::path &list);

	const ModList &List() const
	{
		return m_list;
	}

	const FoundMod *Find(std::string_view mod) const;

	// For each of the list's, in order, why a start with that list would not load it; none where it
	// would.
	std::vector<std::optional<ModReason>> Judge(const ModList &list) const;

	// One that passed and could not be mounted, as its file changed since.
	void Refuse(std::string_view mod, std::string problem);

	void Pin(std::string_view mod, std::string key);

	// Writes what Read and Pin added, if the file read. Logs what it added, or why it could not.
	void Keep();

	// The player's change: made to the list as its file has it now, whoever wrote it last, and written
	// whole and durably, so a crash leaves the old one or the new. Throws std::runtime_error, saying
	// why, for a file that does not read or cannot be written, and nothing has changed then.
	void Change(const std::function<void(ModList &)> &edit);

  private:
	// The file's text and its list; an empty one for no file. Throws for one that does not read.
	struct Filed
	{
		std::string text;
		ModList list;
	};

	Filed ReadFile() const;

	void AddFound(ModList &list) const;

	std::filesystem::path m_file;

	// The names a mod requires the engine's assets and the game's content by.
	std::vector<std::string> m_packages;
	std::vector<FoundMod> m_found;
	ModList m_list;
	bool m_readable{true};
	std::vector<std::string> m_pinned;
	std::size_t m_listed{0};
};

// A line of the player's mods, as the screen and the console show it. Its maker's words are cut to a
// length and have no line's end.
struct ModStatus
{
	std::string mod;
	std::string name;
	std::string release;
	std::string author;
	std::string about;
	bool enabled{false};
	bool loaded{false};
	bool live{false};

	// Why it is not loaded, or what waits for the next start.
	std::optional<ModReason> why;

	// Loaded, but for these.
	std::vector<ModReason> lacks;
	std::vector<std::string> asks;
	std::vector<std::string> required;

	bool operator==(const ModStatus &) const = default;
};

// Every mod of the list, in order, as the run has them: loaded where the file system shows its mount,
// less what the scripts' host left out or stopped, and the panels refused; either may be null.
std::vector<ModStatus> DescribeMods(
    const Mods &mods, const Vfs::FileSystem &files, const Script::ScriptHost *pScripts,
    const ModScreens *pScreens);

// The mods loaded now, in mount order, with their versions: what a save records.
std::vector<Sim::ModVersion> LoadedMods(const Mods &mods, const Vfs::FileSystem &files);
} // namespace Jettison::App
