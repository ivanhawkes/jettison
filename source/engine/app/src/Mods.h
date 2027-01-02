#pragma once

#include <jettison/app/Mounts.h>
#include <jettison/host/Package.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace Jettison::Console
{
class Console;
}

namespace Jettison::Host
{
class Session;
}

namespace Jettison::Script
{
class ScriptHost;
}

namespace Jettison::Ui
{
class StringTable;
class UiSystem;
} // namespace Jettison::Ui

namespace Jettison::Vfs
{
class FileSystem;
}

// What the player's mods are, whether each is loaded and why not (docs/files-and-mods.md, "The player's
// mod list"), for the start, the screen, the console and the tests alike. It decides and does not draw.
namespace Jettison::App
{
class ModActions;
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

	// A start with it did not finish.
	BrokeStart,

	// Of another it requires.
	NeedsAbsent,
	NeedsOff,
	NeedsAfter,
	NeedsFailed,
	NeedsNewer,
	NeedsEachOther,

	// It is turned on or off, and that waits for the next start.
	LoadsNextStart,
	GoesNextStart,

	// A part of it, the rest of which is loaded: a script, a panel or a rule of a document's, named
	// first.
	NeedsCommand,
	NeedsComponent,
	NeedsEvent,
	NeedsFunction,
	ScriptRefused,
	ScriptStopped,
	GoesWithout,
	PanelRefused,
	RuleRefused,
};

inline constexpr std::array<std::string_view, 26> kModWhyKeys{
    "off",
    "missing",
    "unreadable",
    "newer_engine",
    "client_world",
    "reserved_name",
    "bad_key",
    "other_key",
    "broke_start",
    "needs_absent",
    "needs_off",
    "needs_after",
    "needs_failed",
    "needs_newer",
    "needs_each",
    "loads_later",
    "goes_later",
    "needs_command",
    "needs_component",
    "needs_event",
    "needs_function",
    "script_refused",
    "script_stopped",
    "goes_without",
    "panel_refused",
    "rule_refused"};
static_assert(static_cast<std::size_t>(ModWhy::RuleRefused) + 1 == kModWhyKeys.size());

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

// What a mod has done for it by another that it calls on or hears, whoever that one leans on in turn.
struct ModThrough
{
	std::string mod;

	// As FoundMod::asks, of the other.
	std::vector<std::string> asks;

	bool operator==(const ModThrough &) const = default;
};

// A name of its maker's on one line, cut to the length the screen and the console have for one.
std::string CutName(std::string_view name);

// The same of its line on what it is.
std::string CutAbout(std::string_view about);

// What a mod asks for in the table's language, a line a kind.
std::vector<std::string> AsksWorded(std::span<const std::string> asks, const Ui::StringTable &strings);

// What a player does to the list.
enum class ModDeed : std::uint8_t
{
	// On, with all it requires, all the way down, each before what requires it.
	On,

	// Off alone: what requires it stays on in the list, and is loaded again once it is back.
	Off,
	Earlier,
	Later,
	AllOff,

	// Those the last AllOff turned off.
	AllBack,
};

// What a deed would come to, for the player to say yes to.
struct ModPlan
{
	ModList list;

	// Besides the one named, in the list's order: those turned on with it, or those no longer loaded.
	std::vector<std::string> others;

	// Those moved before what requires them.
	std::vector<std::string> moved;

	// Why it cannot be done, and of which mod that is so.
	struct Refusal
	{
		std::string mod;
		ModReason reason;

		bool operator==(const Refusal &) const = default;
	};
	std::optional<Refusal> refused;
};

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

	// What the mod at a source would be to this player, as Read has it, and nothing is made of it.
	FoundMod Look(const Vfs::FileSystem &files, const std::filesystem::path &source) const;

	const std::filesystem::path &Directory() const
	{
		return m_directory;
	}

	// Whether a mod of that name is here or in the list, or the name is the game's own.
	bool HasName(std::string_view name) const;

	// A pack looked at, put into the directory under the name it was looked at by, and into the list,
	// on: it loads at the next start, as files are mounted at a start alone. Throws std::runtime_error,
	// as Change does and where there is a file by that name.
	void PutIn(FoundMod mod, std::span<const std::byte> pack);

	// Before Read, for a run that shows the game: a mod turned on since the last start that went well
	// is doubted if that one did not, by a crash, a mod that stops the start or the player's ending it.
	// The file says that a start is under way from Read until FinishStart.
	//
	// shortcut: a crash in reading the files of a mod new to the directory is not caught, as it is not
	// in the list yet; a list written before they are read would catch it.
	void GuardStart()
	{
		m_guarded = true;
	}

	// Before Read, for a run that only tells of the content: the list is as a start would have it, in
	// memory alone, and Keep writes nothing.
	void LeaveFile()
	{
		m_keeps = false;
	}

	// The start went well: what was turned on before it is trusted, and not what was turned on since.
	// Once a run; any call after does nothing.
	void FinishStart();

	// Those left out since a start with them did not finish.
	std::vector<std::string> Doubted() const;

	const ModList &List() const
	{
		return m_list;
	}

	const FoundMod *Find(std::string_view mod) const;

	// Each mod here that it leans on, all the way down, with what that one may do beyond its own
	// screens: what a mod can have done by its libraries, whether they are on or off.
	std::vector<ModThrough> Through(std::string_view mod) const;

	// For each of the list's, in order, why a start with that list would not load it; none where it
	// would.
	std::vector<std::optional<ModReason>> Judge(const ModList &list) const;

	// Throws std::invalid_argument for a mod that is not in the list.
	ModPlan Plan(ModDeed deed, std::string_view mod) const;

	// Does it, as the plan the player agreed to has it. Throws std::runtime_error as Change does, for
	// one refused, and where the file was changed meanwhile so that the plan is another now: the list
	// is then as the file has it, and the player asked again.
	void Carry(ModDeed deed, std::string_view mod, const ModPlan &agreed);

	// How far the mod may go in an area, and whether its windows take the keyboard by themselves. As
	// Change, and std::invalid_argument for a mod that is not in the list.
	void Allow(std::string_view mod, std::string_view area, Allowance allow);

	void LetKeyboard(std::string_view mod, bool let);

	// The player has seen what the mod asks for now (ModStatus::news).
	void SeeAsks(std::string_view mod);

	// Whether there is an AllBack: for this run alone.
	bool HasBack() const
	{
		return !m_back.empty();
	}

	// One that passed and could not be mounted, as its file changed since.
	void Refuse(std::string_view mod, std::string problem);

	void Pin(std::string_view mod, std::string key);

	// Writes what Read and Pin added, if the file read and is not to be left (LeaveFile). Logs what it
	// added, or why it could not.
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

	// What each mod on asks for, where the list has never had it. Whether any was noted.
	bool NoteAsked(ModList &list) const;

	// Doubts what the last start broke on, and says in the file that one is under way.
	void BeginStart();

	void ChangeEntry(std::string_view mod, const std::function<void(ModEntry &)> &edit);

	ModPlan Plan(const ModList &list, ModDeed deed, std::string_view mod) const;

	void PlanOn(ModPlan &plan, std::string_view mod) const;

	// Whether one requires the other, by way of whatever others.
	bool LeadsTo(std::string_view from, std::string_view to) const;

	bool IsPackage(std::string_view required) const;

	std::filesystem::path m_file;
	std::filesystem::path m_directory;

	// The release of what a mod requires by this name, a mod or a package.
	std::string_view ReleaseOf(std::string_view required) const;

	// The names a mod requires the engine's assets and the game's content by, with the releases they
	// are.
	std::map<std::string, std::string, std::less<>> m_packages;
	std::vector<FoundMod> m_found;
	ModList m_list;
	bool m_readable{true};
	std::vector<std::string> m_pinned;
	bool m_noted{false};
	bool m_guarded{false};
	bool m_keeps{true};

	// The fresh ones this start is with. One turned on since is not, and waits for a start of its own.
	std::vector<std::string> m_starting;
	std::size_t m_listed{0};
	std::vector<std::string> m_back;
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

	// Of those, what it did not ask for when the player turned it on, until they have seen it.
	std::vector<std::string> news;
	std::vector<std::string> required;
	std::vector<ModThrough> through;

	// The game's areas that what it asks for is of, by itself or through another, and how far the
	// player lets it go in each.
	std::vector<AreaAllowance> areas;
	bool keyboard{false};

	bool operator==(const ModStatus &) const = default;
};

// Every mod of the list, in order, as the run has them: loaded where the file system shows its mount,
// less what the scripts' host left out or stopped, and the panels refused; either may be null.
std::vector<ModStatus> DescribeMods(
    const Mods &mods, const Vfs::FileSystem &files, const Script::ScriptHost *pScripts,
    const ModScreens *pScreens, std::span<const Area> areas = {});

// What the player lets each mod do and see, given to what holds it to that: again whenever the list
// changes. The screens may be null.
void HoldMods(
    const Mods &mods, std::span<const Area> areas, Script::ScriptHost &scripts, ModScreens *pScreens);

// The game's areas and the engine's own after them: "midi", the player's instruments, unless the game
// has one of that name, with limits of its own.
std::vector<Area> WithOwnAreas(std::vector<Area> areas);

// What the program does with the list: a change of it done to the run, the mods as they are, and the
// game's areas.
struct ModWays
{
	std::function<void()> apply;
	std::function<std::vector<ModStatus>()> describe;
	std::vector<Area> areas{};
};

// Whether the order in the list is another than the one the mounts have, which waits for the next
// start.
bool OrderWaits(const Mods &mods, const Vfs::FileSystem &files);

// The mounts shown and hidden to have the live mods as the list has them.
struct ModChange
{
	std::vector<std::string> shown;
	std::vector<std::string> hidden;
};

// Every live mod the list loads, and whose requirements are loaded now, is shown, and every other live
// one hidden. What the scripts, the screens and the keys make of it is the caller's.
ModChange ShowLiveMods(const Mods &mods, Vfs::FileSystem &files);

// What ShowLiveMods changed, followed by all that has something of those mods: their scripts in the
// session, which shows the same mounts, their keys, windows, panels, looks and texts. The UI and its
// screens may be null. Not from inside an event of the UI's, whose documents it reads again.
void FollowMods(
    const ModChange &change, const Vfs::FileSystem &files, Host::Session &session, ModActions &actions,
    ModScreens *pScreens, Ui::UiSystem *pUi);

// A mod in one line of the console's: "copper: on, loaded, Copper 1.2.0", and a line for each thing
// that is not as the player would have it, in the table's language, or in English with none.
std::vector<std::string> ModLines(const ModStatus &mod, const Ui::StringTable *pStrings);

// The console's "mods": every mod's lines; or a deed done, with the lines of each mod it touched.
// Throws std::invalid_argument for other words, for a deed refused, saying why, and for a mod to be
// turned on with others that are off, naming them, unless "needs" follows the name. Apply is called
// once the list is written, and describe after it.
void RunModsCommand(
    Console::Console &console, std::span<const std::string> arguments, Mods &mods, const ModWays &ways,
    const Ui::StringTable *pStrings);

// The mods loaded now, in mount order, with their versions: what a save records.
std::vector<Sim::ModVersion> LoadedMods(const Mods &mods, const Vfs::FileSystem &files);
} // namespace Jettison::App
