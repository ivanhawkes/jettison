#include "Mods.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <exception>
#include <format>
#include <functional>
#include <iterator>
#include <map>
#include <ranges>
#include <set>
#include <stdexcept>
#include <system_error>
#include <utility>

#include <jettison/app/PanelDefinition.h>
#include <jettison/console/Console.h>
#include <jettison/core/Bytes.h>
#include <jettison/core/File.h>
#include <jettison/core/Log.h>
#include <jettison/core/Text.h>
#include <jettison/core/Version.h>
#include <jettison/host/Session.h>
#include <jettison/reflect/Reflect.h>
#include <jettison/script/ScriptDefinition.h>
#include <jettison/script/ScriptHost.h>
#include <jettison/serialise/Archive.h>
#include <jettison/ui/StringTable.h>
#include <jettison/ui/UiSystem.h>
#include <jettison/vfs/FileSystem.h>
#include <jettison/vfs/Pack.h>

#include "ModActions.h"
#include "ModScreens.h"

namespace Jettison::App
{
namespace
{
constexpr Core::Category kMounts{"mounts"};

// The shell's own mounts' names beside the engine's and the content's, which no mod may take; the first
// is the content's where it names none.
constexpr std::array<std::string_view, 2> kOwnMounts{"base", "user"};
constexpr std::string_view kScreens = "ui/";
constexpr std::string_view kStrings = "strings/";

// A mod's own sources, as the engine's are laid out: nothing reads them.
constexpr std::string_view kSources = "src/";
constexpr std::string_view kPanelAsk = "panel";
constexpr std::string_view kLooksAsk = "looks";
constexpr std::string_view kContentAsk = "content";

// The most characters of its maker's words, each on one line of the screen.
constexpr std::size_t kMostNameCharacters = 48;
constexpr std::size_t kMostReleaseCharacters = 16;
constexpr std::size_t kMostAboutCharacters = 160;


// With no "[[", which the UI would take for the name of a text of the string tables'.
std::string Unbracketed(std::string text)
{
	for (std::size_t at = text.find("[["); at != std::string::npos; at = text.find("[[", at))
		text.erase(at, 1);
	return text;
}


std::string Cut(std::string_view text, std::size_t most)
{
	constexpr unsigned char kSpace = 0x20;
	constexpr unsigned char kDelete = 0x7f;
	std::string cut;
	std::size_t characters = 0;
	for (std::size_t at = 0; at < text.size();)
	{
		if (characters++ == most)
			return Unbracketed(cut + "…");
		const auto lead = static_cast<unsigned char>(text[at]);
		const std::size_t length = std::max<std::size_t>(Core::Utf8SequenceLength(lead), 1);
		if (lead < kSpace || lead == kDelete)
			cut += ' ';
		else
			cut += text.substr(at, length);
		at += length;
	}
	return Unbracketed(std::move(cut));
}


// The mods directory's mods, in the order of their identifiers' bytes, one of each: a directory and a
// pack of one identifier are reported, and the directory kept.
std::vector<std::filesystem::path> SourcesIn(const std::filesystem::path &directory)
{
	std::vector<std::filesystem::path> mods;
	std::error_code error;
	for (std::filesystem::directory_iterator entry{directory, error};
	     !error && entry != std::filesystem::directory_iterator{}; entry.increment(error))
	{
		std::error_code entryError;
		if (entry->is_directory(entryError) ||
		    (entry->is_regular_file(entryError) && entry->path().extension() == Vfs::kPackExtension))
			mods.push_back(entry->path());
		else
			Core::Log(
			    Core::Severity::Warning, kMounts,
			    "{} is not a mod, which is a directory or a {} file, and is ignored",
			    entry->path().string(), Vfs::kPackExtension);
	}
	std::ranges::sort(
	    mods, {}, [](const std::filesystem::path &mod)
	    { return std::pair{Host::PackageIdentifier(mod), mod.extension() == Vfs::kPackExtension}; });
	std::vector<std::filesystem::path> unique;
	for (std::filesystem::path &mod : mods)
	{
		if (!unique.empty() && Host::PackageIdentifier(unique.back()) == Host::PackageIdentifier(mod))
			Core::Log(
			    Core::Severity::Warning, kMounts, "{} is a second mod {}, and is ignored", mod.string(),
			    Host::PackageIdentifier(mod));
		else
			unique.push_back(std::move(mod));
	}
	return unique;
}


// What a mod's own files say of it.
class Inventory
{
  public:
	// The mod is the only mount there is.
	explicit Inventory(const Vfs::FileSystem &alone) : m_alone{alone}
	{
		for (const std::string &path : alone.EnumerateInMount(0, {}))
			Take(path);
	}


	// Against the files it goes over: the engine's and the game's, of a file system that may have mods
	// too, and the other mods' pictures.
	void Finish(const Vfs::FileSystem &beneath, const std::set<std::string> &others, FoundMod &mod)
	{
		for (const std::string &document : m_documents)
			if (document.find(".patch.") != std::string::npos || IsIn(beneath, document))
				m_asks.emplace(kLooksAsk);
		const auto replaces = [&](const std::string &path)
		{ return others.contains(path) || IsIn(beneath, path); };
		mod.live = m_live && std::ranges::none_of(m_pictures, replaces);
		mod.asks.assign(m_asks.begin(), m_asks.end());
		mod.lacks = std::move(m_lacks);
	}


	const std::vector<std::string> &Pictures() const
	{
		return m_pictures;
	}

  private:
	static bool IsIn(const Vfs::FileSystem &beneath, const std::string &path)
	{
		const std::vector<Vfs::Mount> &mounts = beneath.Mounts();
		for (std::size_t mount = 0; mount < mounts.size(); ++mount)
			if (!mounts[mount].name.starts_with(Host::kModMountPrefix) && !mounts[mount].writable &&
			    beneath.FindInMount(mount, path))
				return true;
		return false;
	}


	static bool IsUnder(std::string_view path, std::string_view directory)
	{
		return path.starts_with(directory) && path.substr(directory.size()).starts_with('/');
	}


	void Take(const std::string &path)
	{
		// What is beside mod.yaml is for people.
		if (path.find('/') == std::string::npos || path.starts_with(kStrings) ||
		    path.starts_with(kSources))
			return;
		const bool definition = path.ends_with(".yaml") && !path.ends_with(".patch.yaml");
		const bool ofWorld = IsUnder(path, Script::kScriptDirectory);
		if (definition && (ofWorld || IsUnder(path, Script::kScreenScriptDirectory)))
			TakeScript(path);
		if (!path.starts_with(kScreens))
		{
			m_live = false;
			if (!(definition && ofWorld) && !path.ends_with(".wasm"))
				m_asks.emplace(kContentAsk);
			return;
		}
		if (IsUnder(path, kPanelDirectory))
			m_asks.emplace(kPanelAsk);
		else if (path.ends_with(".rml") || path.ends_with(".rcss"))
			m_documents.push_back(path);
		else if (!IsUnder(path, Script::kScreenScriptDirectory))
			m_pictures.push_back(path);
	}


	void TakeScript(const std::string &path)
	{
		try
		{
			const std::vector<std::byte> bytes = m_alone.ReadInMount(0, path).value();
			const auto script = Serialise::YamlArchive::Read<Script::ScriptDefinition>(
			    Core::AsText(bytes), {Script::kScriptVersion});
			for (const std::string &capability : script.capabilities)
				if (capability != Script::kLogCapability && capability != Script::kTimeCapability)
					m_asks.insert(capability);

			// What it hears of its own screens, keys, timers and instruments goes with those.
			constexpr std::array<std::string_view, 6> kOwnEvents{"Script.", "Screen.", "Action.",
			                                                     "Time.",   "Mod.",    "Midi."};
			for (const Script::EventHandler &handler : script.events)
				if (std::ranges::none_of(
				        kOwnEvents,
				        [&](std::string_view own) { return handler.event.starts_with(own); }))
					m_asks.insert("hear:" + handler.event);
			for (const Script::InputFunction &input : script.inputs)
				m_asks.insert("answer:" + input.input);
		}
		catch (const std::exception &problem)
		{
			m_lacks.push_back({ModWhy::ScriptRefused, {path, problem.what()}, problem.what()});
		}
	}


	const Vfs::FileSystem &m_alone;
	bool m_live{true};
	std::set<std::string> m_asks;
	std::vector<std::string> m_documents;

	// And whatever else the screens read that is not read again as the game runs.
	std::vector<std::string> m_pictures;
	std::vector<ModReason> m_lacks;
};


ModReason Reason(ModWhy why, std::vector<std::string> names, std::string told)
{
	return {why, std::move(names), std::move(told)};
}


std::vector<std::string> MoreAsked(const ModEntry &entry, const FoundMod &mod)
{
	std::vector<std::string> more;
	if (entry.asked)
		std::ranges::copy_if(
		    mod.asks, std::back_inserter(more), [&](const std::string &ask)
		    { return std::ranges::find(*entry.asked, ask) == entry.asked->end(); });
	return more;
}


std::optional<ModReason> KeyProblem(const Vfs::FileSystem &alone, const std::string &pinned)
{
	if (pinned.empty())
		return std::nullopt;
	const std::optional<Vfs::PackKey> key = Vfs::ParsePackKey(pinned);
	if (!key)
		return Reason(
		    ModWhy::BadKey, {pinned},
		    std::format("the key the list holds for it, '{}', is not a key", pinned));
	const std::optional<Vfs::PackKey> signer = alone.SignerOf(0);
	if (signer == key)
		return std::nullopt;
	return Reason(
	    ModWhy::OtherKey, {},
	    std::format(
	        "it must be signed by {}, and is {}; the list pins its key, which its player removes to "
	        "take another signer",
	        pinned, signer ? "signed by " + Vfs::PackKeyText(*signer) : std::string{"not signed"}));
}


// What the mod at the source is by itself, its files mounted alone; none of them where it cannot be
// read.
std::optional<Inventory> Examine(
    FoundMod &mod, const std::filesystem::path &source, Vfs::FileSystem &own,
    const std::map<std::string, std::string, std::less<>> &packages, const ModList &list)
{
	mod.mod = Host::PackageIdentifier(source);
	mod.source = source;
	try
	{
		own.AddMount(
		    {.name = std::string{Host::kModMountPrefix} + mod.mod,
		     .source = source,
		     .confined = Host::kModsConfined});
		mod.description = Host::DescribePackage(own, 0).value_or(Host::PackageDescription{});
		if (std::ranges::find(kOwnMounts, mod.mod) != kOwnMounts.end() || packages.contains(mod.mod))
			mod.problem = Reason(
			    ModWhy::ReservedName, {mod.mod},
			    std::format("its name is the shell's own mount, {}", mod.mod));
		else if (const auto problem = Host::ProblemOf(mod.description, own, 0))
			mod.problem = problem->fault == Host::PackageFault::NewerEngine
			                  ? Reason(
			                        ModWhy::NewerEngine,
			                        {mod.description.engine, std::string{Core::EngineVersion()}},
			                        problem->message)
			                  : Reason(ModWhy::ClientWorld, {}, problem->message);
		else if (const auto entry = std::ranges::find(list.mods, mod.mod, &ModEntry::mod);
		         entry != list.mods.end())
			mod.problem = KeyProblem(own, entry->key);
		return std::optional<Inventory>{std::in_place, own};
	}
	catch (const std::exception &problem)
	{
		mod.problem = Reason(ModWhy::Unreadable, {problem.what()}, problem.what());
	}
	return std::nullopt;
}
} // namespace


void RegisterModTypes()
{
	static const bool registered = []
	{
		using Reflect::Attribute;
		Reflect::RegisterEnum<Allowance>("Shell.Allowance")
		    .Value<Allowance::Nothing>("nothing")
		    .Value<Allowance::Look>("look")
		    .Value<Allowance::Act>("act");
		Reflect::RegisterType<AreaAllowance>("Shell.AreaAllowance")
		    .Field<&AreaAllowance::area>("area", Attribute::Saved)
		    .Field<&AreaAllowance::allow>("allow", Attribute::Saved);
		Reflect::RegisterType<ModEntry>("Shell.ModEntry")
		    .Field<&ModEntry::mod>("mod", Attribute::Saved)
		    .Field<&ModEntry::enabled>("enabled", Attribute::Saved)
		    .Field<&ModEntry::key>("key", Attribute::Saved)
		    .Field<&ModEntry::asked>("asked", Attribute::Saved)
		    .Field<&ModEntry::areas>("areas", Attribute::Saved)
		    .Field<&ModEntry::keyboard>("keyboard", Attribute::Saved)
		    .Field<&ModEntry::fresh>("fresh", Attribute::Saved)
		    .Field<&ModEntry::doubted>("doubted", Attribute::Saved);
		Reflect::RegisterType<ModList>("Shell.ModList")
		    .Field<&ModList::mods>("mods", Attribute::Saved)
		    .Field<&ModList::starting>("starting", Attribute::Saved);
		return true;
	}();
	(void)registered;
}


std::string Worded(const ModReason &reason, const Ui::StringTable &strings)
{
	std::vector<std::string> names;
	std::ranges::transform(reason.names, std::back_inserter(names), Unbracketed);
	return strings.FormatArguments(
	    std::format("mods.why.{}", kModWhyKeys.at(static_cast<std::size_t>(reason.why))), names);
}


std::string CutName(std::string_view name)
{
	return Cut(name, kMostNameCharacters);
}


std::string CutAbout(std::string_view about)
{
	return Cut(about, kMostAboutCharacters);
}


std::vector<std::string> AsksWorded(std::span<const std::string> asks, const Ui::StringTable &strings)
{
	std::map<std::string, std::vector<std::string>> kinds;
	for (const std::string &ask : asks)
	{
		const std::size_t colon = ask.find(':');
		std::vector<std::string> &named = kinds[ask.substr(0, colon)];
		if (colon != std::string::npos)
			named.push_back(ask.substr(colon + 1));
	}
	std::vector<std::string> lines;
	for (const auto &[kind, named] : kinds)
		lines.push_back(
		    strings.FormatArguments("mods.asks." + kind, std::vector{Core::Join(named, ", ")}));
	return lines;
}


Mods::Filed Mods::ReadFile() const
{
	Filed filed;
	std::error_code error;
	if (m_file.empty() || !std::filesystem::exists(m_file, error))
		return filed;
	filed.text = Core::ReadTextFile(m_file);
	filed.list = Serialise::YamlArchive::Read<ModList>(filed.text, {kModFormatVersion});
	std::set<std::string_view> seen;
	for (const ModEntry &entry : filed.list.mods)
		if (entry.mod.empty() || !seen.insert(entry.mod).second)
			throw Serialise::FormatError{
			    std::format("it names the mod '{}' twice, or a mod with no name", entry.mod)};
	return filed;
}


void Mods::AddFound(ModList &list) const
{
	for (const FoundMod &mod : m_found)
		if (std::ranges::find(list.mods, mod.mod, &ModEntry::mod) == list.mods.end())
		{
			ModEntry &added = list.mods.emplace_back();
			added.mod = mod.mod;
			added.fresh = true;
		}
}


bool Mods::NoteAsked(ModList &list) const
{
	bool noted = false;
	for (ModEntry &entry : list.mods)
	{
		const FoundMod *pMod = Find(entry.mod);
		if (!entry.enabled || entry.asked || pMod == nullptr || pMod->problem)
			continue;
		entry.asked = pMod->asks;
		noted = true;
	}
	return noted;
}


void Mods::Read(
    const Vfs::FileSystem &files, const std::filesystem::path &directory,
    const std::filesystem::path &list)
{
	RegisterModTypes();
	Script::RegisterTypes();
	m_file = list;
	m_directory = directory;
	m_found.clear();
	m_pinned.clear();
	m_packages.clear();
	for (std::size_t mount = 0; mount < files.Mounts().size(); ++mount)
		m_packages.emplace(
		    files.Mounts()[mount].name,
		    Host::DescribePackage(files, mount).value_or(Host::PackageDescription{}).release);

	m_readable = true;
	m_list = {};
	try
	{
		m_list = ReadFile().list;
	}
	catch (const std::exception &problem)
	{
		m_readable = false;
		Core::Log(
		    Core::Severity::Error, kMounts,
		    "{} does not read, so every mod found is mounted and the list is left as it is: {}",
		    m_file.string(), problem.what());
	}
	m_listed = m_list.mods.size();

	std::vector<Vfs::FileSystem> alone;
	std::vector<std::optional<Inventory>> held;
	const std::vector<std::filesystem::path> sources = SourcesIn(directory);
	alone.reserve(sources.size());
	for (const std::filesystem::path &source : sources)
	{
		Vfs::FileSystem &own = alone.emplace_back();
		held.emplace_back(Examine(m_found.emplace_back(), source, own, m_packages, m_list));
	}
	for (std::size_t index = 0; index < m_found.size(); ++index)
	{
		if (!held[index])
			continue;
		std::set<std::string> others;
		for (std::size_t other = 0; other < held.size(); ++other)
			if (other != index && held[other])
				others.insert(held[other]->Pictures().begin(), held[other]->Pictures().end());
		held[index]->Finish(files, others, m_found[index]);
	}
	AddFound(m_list);
	m_noted = NoteAsked(m_list);
	if (m_guarded && m_readable)
		BeginStart();
}


FoundMod Mods::Look(const Vfs::FileSystem &files, const std::filesystem::path &source) const
{
	FoundMod mod;
	Vfs::FileSystem own;
	if (std::optional<Inventory> held = Examine(mod, source, own, m_packages, m_list))
		held->Finish(files, {}, mod);
	return mod;
}


bool Mods::HasName(std::string_view name) const
{
	std::error_code error;
	return std::ranges::find(kOwnMounts, name) != kOwnMounts.end() || IsPackage(name) ||
	       Find(name) != nullptr ||
	       std::ranges::find(m_list.mods, name, &ModEntry::mod) != m_list.mods.end() ||
	       std::filesystem::exists(m_directory / name, error) ||
	       std::filesystem::exists(m_directory / std::format("{}{}", name, Vfs::kPackExtension), error);
}


void Mods::PutIn(FoundMod mod, std::span<const std::byte> pack)
{
	mod.source = m_directory / std::format("{}{}", mod.mod, Vfs::kPackExtension);

	// This run has no mount for it, so it is not one that comes and goes until the next.
	mod.live = false;
	Core::WriteNewFileDurably(mod.source, pack);
	m_found.push_back(std::move(mod));
	try
	{
		Change([](ModList & /*list*/) {});
	}
	catch (...)
	{
		std::error_code error;
		std::filesystem::remove(m_found.back().source, error);
		m_found.pop_back();
		throw;
	}
}


void Mods::BeginStart()
{
	const ModList before = m_list;

	// Those the file had: one found since was not in the start that broke.
	for (ModEntry &entry : m_list.mods | std::views::take(m_listed))
		if (before.starting && entry.enabled && entry.fresh)
		{
			entry.fresh = false;
			entry.doubted = true;
			Core::Log(
			    Core::Severity::Warning, kMounts,
			    "The last start did not finish, and the mod {} was new to it", entry.mod);
		}
	for (const ModEntry &entry : m_list.mods)
		if (entry.enabled && entry.fresh)
			m_starting.push_back(entry.mod);
	m_list.starting = !m_starting.empty();
	if (m_list == before || m_file.empty())
		return;
	try
	{
		Core::WriteFileDurably(m_file, Serialise::YamlArchive::Write(m_list, {kModFormatVersion}));
	}
	catch (const std::exception &problem)
	{
		Core::Log(
		    Core::Severity::Error, kMounts, "The list of mods is not written: {}", problem.what());
	}
}


void Mods::FinishStart()
{
	if (!std::exchange(m_guarded, false) || !m_readable || !m_list.starting)
		return;
	try
	{
		Change(
		    [this](ModList &list)
		    {
			    list.starting = false;
			    for (ModEntry &entry : list.mods)
				    if (std::ranges::find(m_starting, entry.mod) != m_starting.end())
					    entry.fresh = false;
		    });
	}
	catch (const std::exception &problem)
	{
		Core::Log(
		    Core::Severity::Error, kMounts,
		    "The list of mods does not say that the start went well: {}", problem.what());
	}
}


std::vector<std::string> Mods::Doubted() const
{
	std::vector<std::string> doubted;
	for (const ModEntry &entry : m_list.mods)
		if (entry.enabled && entry.doubted)
			doubted.push_back(entry.mod);
	return doubted;
}


const FoundMod *Mods::Find(std::string_view mod) const
{
	const auto found = std::ranges::find(m_found, mod, &FoundMod::mod);
	return found != m_found.end() ? &*found : nullptr;
}


bool Mods::LeadsTo(std::string_view from, std::string_view to) const
{
	std::set<std::string_view> seen;
	std::vector<std::string_view> left{from};
	while (!left.empty())
	{
		const FoundMod *pMod = Find(left.back());
		left.pop_back();
		if (pMod == nullptr || !seen.insert(pMod->mod).second)
			continue;
		for (const std::string &required : pMod->description.required)
		{
			if (required == to)
				return true;
			left.push_back(required);
		}
	}
	return false;
}


bool Mods::IsPackage(std::string_view required) const
{
	return m_packages.contains(required);
}


std::string_view Mods::ReleaseOf(std::string_view required) const
{
	if (const auto package = m_packages.find(required); package != m_packages.end())
		return package->second;
	return Find(required)->description.release;
}


namespace
{
// The mod whose function or event the ask is for, or none for one of the game's or the engine's.
std::optional<std::string> LibraryOf(std::string_view ask)
{
	const std::size_t slash = ask.find('/');
	for (const std::string_view prefix : {Script::kCallPrefix, Script::kHearPrefix})
		if (ask.starts_with(prefix) && slash != std::string_view::npos)
			return std::string{ask.substr(prefix.size(), slash - prefix.size())};
	return std::nullopt;
}


// Whether it is of a mod's own face: what others that lean on the mod do not do by it.
bool IsItsOwn(std::string_view ask)
{
	constexpr std::array<std::string_view, 5> kOwn{"ui", "panel", "looks", "actions", "content"};
	return std::ranges::find(kOwn, ask) != kOwn.end() || ask.starts_with("answer:") || LibraryOf(ask);
}


// Where the one required is there, and of a release too old.
std::optional<ModReason> TooOld(
    const FoundMod &mod, const std::string &required, std::string_view release)
{
	if (Host::NewEnough(mod.description, required, release))
		return std::nullopt;
	return Reason(
	    ModWhy::NeedsNewer,
	    {required, mod.description.oldest.find(required)->second,
	     release.empty() ? std::string{"?"} : std::string{release}},
	    Host::NotNewEnough(mod.description, required, release));
}
} // namespace


std::vector<ModThrough> Mods::Through(std::string_view mod) const
{
	std::vector<std::string> reached{std::string{mod}};
	std::vector<ModThrough> through;
	for (std::size_t index = 0; index < reached.size(); ++index)
	{
		const FoundMod *pMod = Find(reached[index]);
		if (pMod == nullptr)
			continue;
		for (const std::string &ask : pMod->asks)
			if (const std::optional<std::string> library = LibraryOf(ask);
			    library && std::ranges::find(reached, *library) == reached.end())
				reached.push_back(*library);
		if (index == 0)
			continue;
		ModThrough &does = through.emplace_back(pMod->mod, pMod->asks);
		std::erase_if(does.asks, IsItsOwn);
		if (does.asks.empty())
			through.pop_back();
	}
	return through;
}


std::vector<std::optional<ModReason>> Mods::Judge(const ModList &list) const
{
	std::vector<std::optional<ModReason>> reasons;
	std::set<std::string_view> loads;

	const auto lacks = [&](const FoundMod &mod, std::size_t place) -> std::optional<ModReason>
	{
		for (const std::string &required : mod.description.required)
		{
			if (loads.contains(required) || IsPackage(required))
			{
				if (std::optional<ModReason> old = TooOld(mod, required, ReleaseOf(required)))
					return old;
				continue;
			}
			const auto other = std::ranges::find(list.mods, required, &ModEntry::mod);
			const ModWhy why =
			    other == list.mods.end() || Find(required) == nullptr         ? ModWhy::NeedsAbsent
			    : LeadsTo(required, mod.mod)                                  ? ModWhy::NeedsEachOther
			    : !other->enabled                                             ? ModWhy::NeedsOff
			    : static_cast<std::size_t>(other - list.mods.begin()) > place ? ModWhy::NeedsAfter
			                                                                  : ModWhy::NeedsFailed;
			return Reason(
			    why,
			    why == ModWhy::NeedsEachOther ? std::vector{mod.mod, required} : std::vector{required},
			    Host::NotBefore(required));
		}
		return std::nullopt;
	};
	for (std::size_t place = 0; place < list.mods.size(); ++place)
	{
		const ModEntry &entry = list.mods[place];
		const FoundMod *pMod = Find(entry.mod);
		std::optional<ModReason> reason;
		if (pMod == nullptr)
			reason = Reason(ModWhy::Missing, {}, "it is not in the mods directory");
		else if (!entry.enabled)
			reason = Reason(ModWhy::Off, {}, "it is off");
		else if (pMod->problem)
			reason = pMod->problem;
		else if (entry.doubted)
			reason = Reason(ModWhy::BrokeStart, {}, "the last start with it did not finish");
		else
			reason = lacks(*pMod, place);
		if (!reason)
			loads.insert(pMod->mod);
		reasons.push_back(std::move(reason));
	}
	return reasons;
}


void Mods::PlanOn(ModPlan &plan, std::string_view mod) const
{
	// Each after all it requires, by way of whatever others.
	std::vector<std::string_view> needed;
	const std::function<void(std::string_view)> need = [&](std::string_view name)
	{
		if (plan.refused || std::ranges::find(needed, name) != needed.end())
			return;
		const FoundMod *pMod = Find(name);
		if (pMod == nullptr || pMod->problem)
		{
			plan.refused = {
			    std::string{name}, pMod == nullptr ? Reason(ModWhy::Missing, {}, "it is not here")
			                                       : pMod->problem.value()};
			return;
		}
		for (const std::string &required : pMod->description.required)
		{
			if (!IsPackage(required) && Find(required) == nullptr)
				plan.refused = {
				    pMod->mod,
				    Reason(ModWhy::NeedsAbsent, {required}, std::format("it needs {}", required))};
			else if (std::optional<ModReason> old = TooOld(*pMod, required, ReleaseOf(required)))
				plan.refused = {pMod->mod, *std::move(old)};
			else if (IsPackage(required))
				continue;
			else if (LeadsTo(required, name))
				plan.refused = {
				    pMod->mod, Reason(
				                   ModWhy::NeedsEachOther, {pMod->mod, required},
				                   std::format("it and {} need each other", required))};
			else
				need(required);
		}
		needed.push_back(name);
	};
	need(mod);
	if (plan.refused)
		return;

	std::vector<ModEntry> &mods = plan.list.mods;
	const auto placeOf = [&](std::string_view name)
	{ return std::ranges::find(mods, name, &ModEntry::mod); };
	for (const std::string_view name : needed)
	{
		const auto entry = placeOf(name);
		const bool turned = !entry->enabled || entry->doubted;
		if (name != mod && turned)
			plan.others.emplace_back(name);
		entry->enabled = true;
		entry->doubted = false;
		entry->fresh = entry->fresh || turned;
		entry->asked = Find(name)->asks;
	}

	// What is required by several goes before the first of them: the last needed are placed first.
	for (const std::string_view name : needed | std::views::reverse)
		for (const std::string &required : Find(name)->description.required)
		{
			const auto from = IsPackage(required) ? mods.end() : placeOf(required);
			const auto to = placeOf(name);
			if (from == mods.end() || from < to)
				continue;
			std::rotate(to, from, from + 1);
			if (std::ranges::find(plan.moved, required) == plan.moved.end())
				plan.moved.push_back(required);
		}
}


ModPlan Mods::Plan(const ModList &list, ModDeed deed, std::string_view mod) const
{
	ModPlan plan;
	plan.list = list;
	std::vector<ModEntry> &mods = plan.list.mods;
	const bool all = deed == ModDeed::AllOff || deed == ModDeed::AllBack;
	const auto entry = std::ranges::find(mods, mod, &ModEntry::mod);
	if (!all && entry == mods.end())
		throw std::invalid_argument{std::format("there is no mod '{}'", mod)};
	switch (deed)
	{
		case ModDeed::On: PlanOn(plan, mod); return plan;
		case ModDeed::Off:
			entry->enabled = false;
			entry->doubted = false;
			break;
		case ModDeed::Earlier:
			if (entry != mods.begin())
				std::iter_swap(entry, entry - 1);
			break;
		case ModDeed::Later:
			if (entry + 1 != mods.end())
				std::iter_swap(entry, entry + 1);
			break;
		case ModDeed::AllOff:
			for (ModEntry &each : mods)
				each.enabled = false;
			return plan;
		case ModDeed::AllBack:
			for (ModEntry &each : mods)
				if (std::ranges::find(m_back, each.mod) != m_back.end())
				{
					each.enabled = true;
					each.fresh = true;
				}
			return plan;
	}

	// Of those that loaded, which would not.
	const std::vector<std::optional<ModReason>> before = Judge(list);
	const std::vector<std::optional<ModReason>> after = Judge(plan.list);
	for (std::size_t place = 0; place < mods.size(); ++place)
	{
		const std::string &name = mods[place].mod;
		const auto was = std::ranges::find(list.mods, name, &ModEntry::mod) - list.mods.begin();
		if (name == mod && deed == ModDeed::Off)
			continue;
		if (!after[place] || before[static_cast<std::size_t>(was)])
			continue;
		if (deed == ModDeed::Off)
			plan.others.push_back(name);
		else if (!plan.refused)
			plan.refused = {name, *after[place]};
	}
	return plan;
}


ModPlan Mods::Plan(ModDeed deed, std::string_view mod) const
{
	return Plan(m_list, deed, mod);
}


void Mods::Carry(ModDeed deed, std::string_view mod, const ModPlan &agreed)
{
	if (agreed.refused)
		throw std::runtime_error{
		    std::format("{}: {}", agreed.refused->mod, agreed.refused->reason.told)};
	std::vector<std::string> on;
	bool another = false;
	Change(
	    [&](ModList &list)
	    {
		    for (const ModEntry &entry : list.mods)
			    if (entry.enabled)
				    on.push_back(entry.mod);
		    ModPlan plan = Plan(list, deed, mod);
		    another = plan.refused || plan.others != agreed.others;
		    if (!another)
			    list = std::move(plan.list);
	    });
	if (another)
		throw std::runtime_error{"the list of mods was changed meanwhile, and is read again"};
	if (deed == ModDeed::AllOff && !on.empty())
		m_back = std::move(on);
	else if (deed == ModDeed::AllBack)
		m_back.clear();
}


void Mods::Refuse(std::string_view mod, std::string problem)
{
	const auto found = std::ranges::find(m_found, mod, &FoundMod::mod);
	if (found != m_found.end())
		found->problem = Reason(ModWhy::Unreadable, {problem}, problem);
}


void Mods::Pin(std::string_view mod, std::string key)
{
	const auto entry = std::ranges::find(m_list.mods, mod, &ModEntry::mod);
	if (entry == m_list.mods.end())
		return;
	entry->key = std::move(key);
	m_pinned.emplace_back(mod);
}


void Mods::Keep()
{
	if (m_file.empty() || !m_readable || !m_keeps ||
	    (m_listed == m_list.mods.size() && m_pinned.empty() && !m_noted))
		return;
	try
	{
		Core::WriteFileDurably(m_file, Serialise::YamlArchive::Write(m_list, {kModFormatVersion}));
		for (const ModEntry &entry : m_list.mods | std::views::drop(m_listed))
			Core::Log(
			    Core::Severity::Info, kMounts, "The mod {} is added to {}", entry.mod, m_file.string());
		for (const std::string &name : m_pinned)
			Core::Log(
			    Core::Severity::Info, kMounts, "The key of the mod {} is pinned in {}", name,
			    m_file.string());
		m_listed = m_list.mods.size();
		m_pinned.clear();
		m_noted = false;
	}
	catch (const std::exception &problem)
	{
		Core::Log(
		    Core::Severity::Error, kMounts, "The list of mods is not written: {}", problem.what());
	}
}


void Mods::Change(const std::function<void(ModList &)> &edit)
{
	// As the file has it, so that what the player changed in it by hand meanwhile is kept.
	ModList list = m_list;
	if (!m_file.empty())
	{
		try
		{
			list = ReadFile().list;
		}
		catch (const std::exception &problem)
		{
			throw std::runtime_error{std::format(
			    "{} does not read, so it is not changed: {}", m_file.string(), problem.what())};
		}
		AddFound(list);
		NoteAsked(list);
	}
	edit(list);
	if (!m_file.empty())
		Core::WriteFileDurably(m_file, Serialise::YamlArchive::Write(list, {kModFormatVersion}));
	m_list = std::move(list);
	m_readable = true;
}


void Mods::ChangeEntry(std::string_view mod, const std::function<void(ModEntry &)> &edit)
{
	Change(
	    [&](ModList &list)
	    {
		    const auto entry = std::ranges::find(list.mods, mod, &ModEntry::mod);
		    if (entry == list.mods.end())
			    throw std::invalid_argument{std::format("there is no mod '{}'", mod)};
		    edit(*entry);
	    });
}


void Mods::Allow(std::string_view mod, std::string_view area, Allowance allow)
{
	ChangeEntry(
	    mod,
	    [&](ModEntry &entry)
	    {
		    const auto set = std::ranges::find(entry.areas, area, &AreaAllowance::area);
		    if (set != entry.areas.end())
			    set->allow = allow;
		    else
			    entry.areas.push_back({std::string{area}, allow});
	    });
}


void Mods::LetKeyboard(std::string_view mod, bool let)
{
	ChangeEntry(mod, [let](ModEntry &entry) { entry.keyboard = let; });
}


void Mods::SeeAsks(std::string_view mod)
{
	if (const FoundMod *pMod = Find(mod))
		ChangeEntry(mod, [pMod](ModEntry &entry) { entry.asked = pMod->asks; });
}


namespace
{
// Whether what is asked for has a type of the area's: a command, a component or an event; or is the
// area's own, as "midi".
bool IsOf(std::span<const std::string> asks, const Area &area)
{
	return std::ranges::any_of(
	    asks,
	    [&](const std::string &ask)
	    {
		    const std::size_t colon = ask.find(':');
		    const std::string type = colon != std::string::npos ? ask.substr(colon + 1) : ask;
		    return std::ranges::find(area.types, type) != area.types.end();
	    });
}


Allowance AllowedIn(const ModEntry &entry, const Area &area)
{
	const auto set = std::ranges::find(entry.areas, area.name, &AreaAllowance::area);
	return std::min(set != entry.areas.end() ? set->allow : area.mods, area.modsMost);
}


// The mod's mount, or none where the file system does not show it.
std::optional<std::size_t> ShownMount(const Vfs::FileSystem &files, std::string_view mod)
{
	const std::vector<Vfs::Mount> &mounts = files.Mounts();
	for (std::size_t index = 0; index < mounts.size(); ++index)
		if (mounts[index].name.starts_with(Host::kModMountPrefix) &&
		    mounts[index].name.substr(Host::kModMountPrefix.size()) == mod)
			return mounts[index].hidden ? std::nullopt : std::optional{index};
	return std::nullopt;
}


std::vector<ModReason> ScriptLacks(const Script::ScriptHost &scripts, std::string_view mount)
{
	std::vector<ModReason> lacks;
	for (const Script::ScriptRefusal &refused : scripts.Refused())
	{
		if (refused.mod != mount)
			continue;
		const auto needs = [&](ModWhy why)
		{ lacks.push_back(Reason(why, {refused.script, refused.lacking}, refused.message)); };
		switch (refused.lack)
		{
			case Script::Lack::Command: needs(ModWhy::NeedsCommand); break;
			case Script::Lack::Component: needs(ModWhy::NeedsComponent); break;
			case Script::Lack::Event: needs(ModWhy::NeedsEvent); break;
			case Script::Lack::Function: needs(ModWhy::NeedsFunction); break;
			case Script::Lack::None:
				lacks.push_back(
				    Reason(ModWhy::ScriptRefused, {refused.script, refused.message}, refused.message));
				break;
		}
	}
	for (const Script::ScriptStatus &script : scripts.Scripts())
	{
		if (script.mod != mount)
			continue;
		if (script.stopped)
			lacks.push_back(
			    Reason(ModWhy::ScriptStopped, {script.name, script.lastTrap}, script.lastTrap));
		for (const std::string &missing : script.missing)
			lacks.push_back(Reason(
			    ModWhy::GoesWithout, {script.name, missing},
			    std::format("the script {} goes without {}, which is off", script.name, missing)));
	}
	return lacks;
}
} // namespace


std::vector<ModStatus> DescribeMods(
    const Mods &mods, const Vfs::FileSystem &files, const Script::ScriptHost *pScripts,
    const ModScreens *pScreens, std::span<const Area> areas)
{
	const std::vector<std::optional<ModReason>> reasons = mods.Judge(mods.List());
	std::vector<ModStatus> lines;
	for (std::size_t place = 0; place < reasons.size(); ++place)
	{
		const ModEntry &entry = mods.List().mods[place];
		ModStatus &line = lines.emplace_back();
		line.mod = entry.mod;
		line.name = CutName(entry.mod);
		line.enabled = entry.enabled;
		line.loaded = ShownMount(files, entry.mod).has_value();
		line.why = reasons[place];
		if (const FoundMod *pMod = mods.Find(entry.mod))
		{
			const Host::PackageDescription &own = pMod->description;
			if (!own.name.empty())
				line.name = CutName(own.name);
			line.release = Cut(own.release, kMostReleaseCharacters);
			line.author = CutName(own.author);
			line.about = CutAbout(own.about);
			line.live = pMod->live;
			line.asks = pMod->asks;
			line.required = own.required;
			line.through = mods.Through(pMod->mod);
			for (const Area &area : areas)
				if (IsOf(pMod->asks, area) ||
				    std::ranges::any_of(
				        line.through, [&](const ModThrough &each) { return IsOf(each.asks, area); }))
					line.areas.push_back({area.name, AllowedIn(entry, area)});
			line.keyboard = entry.keyboard;
			if (entry.enabled)
				line.news = MoreAsked(entry, *pMod);
			if (line.loaded)
				line.lacks = pMod->lacks;
		}
		const std::string mount = std::string{Host::kModMountPrefix} + entry.mod;
		if (line.loaded && pScripts != nullptr)
			std::ranges::move(ScriptLacks(*pScripts, mount), std::back_inserter(line.lacks));
		if (line.loaded && pScreens != nullptr)
		{
			for (const ModScreens::RefusedPanel &panel : pScreens->Refused(mount))
				line.lacks.push_back(Reason(ModWhy::PanelRefused, {panel.path, panel.why}, panel.why));
			for (const Ui::RefusedRule &rule : pScreens->RefusedRules(mount))
				line.lacks.push_back(Reason(ModWhy::RuleRefused, {rule.place, rule.why}, rule.why));
		}
		if (!line.loaded && !line.why)
			line.why = Reason(ModWhy::LoadsNextStart, {}, "it loads at the next start");
		else if (line.loaded && line.why)
			line.why = Reason(ModWhy::GoesNextStart, {}, "it goes at the next start");
	}
	return lines;
}


std::vector<Area> WithOwnAreas(std::vector<Area> areas)
{
	constexpr std::string_view kMidi = Script::kMidiCapability;
	if (std::ranges::find(areas, kMidi, &Area::name) == areas.end())
		areas.push_back(
		    {.name = std::string{kMidi},
		     .types = {std::string{kMidi}, "Midi.Answered", "Midi.Heard", "Midi.Port", "Midi.Sent"}});
	return areas;
}


void HoldMods(
    const Mods &mods, std::span<const Area> areas, Script::ScriptHost &scripts, ModScreens *pScreens)
{
	std::set<std::string, std::less<>> keyboard;
	for (const ModEntry &entry : mods.List().mods)
	{
		std::vector<std::string> sent;
		std::vector<std::string> seen;
		for (const Area &area : areas)
		{
			const Allowance allowed = AllowedIn(entry, area);
			if (allowed != Allowance::Act)
				sent.insert(sent.end(), area.types.begin(), area.types.end());
			if (allowed == Allowance::Nothing)
				seen.insert(seen.end(), area.types.begin(), area.types.end());
		}
		const std::string mount = std::string{Host::kModMountPrefix} + entry.mod;
		scripts.Withhold(mount, sent, seen);
		if (entry.keyboard)
			keyboard.insert(mount);
	}
	if (pScreens != nullptr)
		pScreens->LetKeyboard(std::move(keyboard));
}


bool OrderWaits(const Mods &mods, const Vfs::FileSystem &files)
{
	std::size_t last = 0;
	for (const ModEntry &entry : mods.List().mods)
		if (const std::optional<std::size_t> mount = ShownMount(files, entry.mod))
		{
			if (*mount < last)
				return true;
			last = *mount;
		}
	return false;
}


ModChange ShowLiveMods(const Mods &mods, Vfs::FileSystem &files)
{
	const std::vector<Vfs::Mount> &mounts = files.Mounts();
	const std::vector<std::optional<ModReason>> reasons = mods.Judge(mods.List());
	ModChange change;
	for (std::size_t place = 0; place < reasons.size(); ++place)
	{
		const std::string &name = mods.List().mods[place].mod;
		const FoundMod *pMod = mods.Find(name);
		const auto mount =
		    std::ranges::find(mounts, std::string{Host::kModMountPrefix} + name, &Vfs::Mount::name);
		if (pMod == nullptr || !pMod->live || mount == mounts.end())
			continue;

		// In the list's order, so those it requires are as they will be.
		const bool hidden =
		    reasons[place].has_value() ||
		    std::ranges::any_of(
		        pMod->description.required, [&](const std::string &required)
		        { return mods.Find(required) != nullptr && !ShownMount(files, required); });
		if (hidden == mount->hidden)
			continue;
		(hidden ? change.hidden : change.shown).push_back(mount->name);
		files.SetHidden(static_cast<std::size_t>(mount - mounts.begin()), hidden);
	}
	return change;
}


void FollowMods(
    const ModChange &change, const Vfs::FileSystem &files, Host::Session &session, ModActions &actions,
    ModScreens *pScreens, Ui::UiSystem *pUi)
{
	// The scripts first: one that goes closes its windows.
	session.Show(change.shown, change.hidden);
	actions.Take(session.Scripts().Actions());
	if (pScreens != nullptr)
		pScreens->ReadPanels();
	if (pUi == nullptr)
		return;
	pUi->ReloadChanged();

	// The language read again has their texts, or is without them.
	const std::vector<Vfs::Mount> &mounts = files.Mounts();
	for (std::size_t mount = 0; mount < mounts.size(); ++mount)
		if ((std::ranges::find(change.shown, mounts[mount].name) != change.shown.end() ||
		     std::ranges::find(change.hidden, mounts[mount].name) != change.hidden.end()) &&
		    !files.EnumerateInMount(mount, "strings").empty())
		{
			try
			{
				pUi->SetLanguage(std::string{pUi->Strings().Language()});
			}
			catch (const std::exception &problem)
			{
				Core::Log(
				    Core::Severity::Error, kMounts,
				    "The mods' texts are not read, and stay as they were: {}", problem.what());
			}
			return;
		}
}


std::vector<std::string> ModLines(const ModStatus &mod, const Ui::StringTable *pStrings)
{
	const auto words = [&](const ModReason &reason)
	{ return "  " + (pStrings != nullptr ? Worded(reason, *pStrings) : reason.told); };
	std::vector<std::string> lines{std::format(
	    "{}: {}, {}{}{}", mod.mod, mod.enabled ? "on" : "off", mod.loaded ? "loaded" : "not loaded",
	    mod.name.empty() || mod.name == mod.mod ? "" : ", " + mod.name,
	    mod.release.empty() ? "" : " " + mod.release)};
	if (mod.why && mod.why->why != ModWhy::Off)
		lines.push_back(words(*mod.why));
	std::ranges::transform(mod.lacks, std::back_inserter(lines), words);
	if (!mod.news.empty())
		lines.push_back(
		    "  It asks for more than when it was turned on: " +
		    (pStrings != nullptr ? Core::Join(AsksWorded(mod.news, *pStrings), "; ")
		                         : Core::Join(mod.news, ", ")));
	for (const ModThrough &each : mod.through)
		lines.push_back(
		    std::format(
		        "  Through {}: {}", each.mod,
		        pStrings != nullptr ? Core::Join(AsksWorded(each.asks, *pStrings), "; ")
		                            : Core::Join(each.asks, ", ")));
	for (const AreaAllowance &area : mod.areas)
		lines.push_back(
		    std::format(
		        "  {}: {}", area.area, kAllowanceNames.at(static_cast<std::size_t>(area.allow))));
	if (mod.keyboard)
		lines.emplace_back("  Its windows take the keyboard as they open by themselves");
	return lines;
}


void RunModsCommand(
    Console::Console &console, std::span<const std::string> arguments, Mods &mods, const ModWays &ways,
    const Ui::StringTable *pStrings)
{
	const auto print = [&](const ModStatus &mod)
	{
		for (const std::string &line : ModLines(mod, pStrings))
			console.Print(line);
	};
	if (arguments.empty())
	{
		const std::vector<ModStatus> all = ways.describe();
		if (all.empty())
			console.Print("There are no mods");
		std::ranges::for_each(all, print);
		return;
	}

	// How far one may go: allow <name> <area> <nothing, look or act>, keyboard <name> <on or off>; and
	// seen <name>, by which what is new in what it asks for is so no longer.
	constexpr std::size_t kAllowWords = 4;
	constexpr std::size_t kKeyboardWords = 3;
	const auto printOne = [&](std::string_view name)
	{
		ways.apply();
		for (const ModStatus &mod : ways.describe())
			if (mod.mod == name)
				print(mod);
	};
	if (arguments[0] == "allow" && arguments.size() == kAllowWords)
	{
		const auto level = std::ranges::find(kAllowanceNames, arguments[3]);
		const auto area = std::ranges::find(ways.areas, arguments[2], &Area::name);
		if (area == ways.areas.end())
			throw std::invalid_argument{std::format(
			    "the game has no area '{}'; it has {}", arguments[2],
			    ways.areas.empty() ? std::string{"none"}
			                       : Core::Join(
			                             ways.areas, ", ", [](const Area &each)
			                             { return std::string_view{each.name}; }))};
		if (level == kAllowanceNames.end())
			throw std::invalid_argument{"a mod may do nothing, look or act"};
		if (level - kAllowanceNames.begin() > static_cast<std::ptrdiff_t>(area->modsMost))
			throw std::invalid_argument{std::format(
			    "the game lets mods do no more in '{}' than {}", area->name,
			    kAllowanceNames.at(static_cast<std::size_t>(area->modsMost)))};
		mods.Allow(arguments[1], arguments[2], static_cast<Allowance>(level - kAllowanceNames.begin()));
		printOne(arguments[1]);
		return;
	}
	if (arguments[0] == "seen" && arguments.size() == 2)
	{
		if (mods.Find(arguments[1]) == nullptr)
			throw std::invalid_argument{std::format("there is no mod '{}'", arguments[1])};
		mods.SeeAsks(arguments[1]);
		printOne(arguments[1]);
		return;
	}
	if (arguments[0] == "keyboard" && arguments.size() == kKeyboardWords)
	{
		const std::optional<bool> let = Core::ParseSwitch(arguments[2]);
		if (!let)
			throw std::invalid_argument{"its windows take the keyboard by themselves, on or off"};
		mods.LetKeyboard(arguments[1], *let);
		printOne(arguments[1]);
		return;
	}

	struct Way
	{
		std::string_view words;
		ModDeed deed;
	};
	constexpr std::array<Way, 6> kWays{{
	    {"on", ModDeed::On},
	    {"off", ModDeed::Off},
	    {"up", ModDeed::Earlier},
	    {"down", ModDeed::Later},
	    {"all off", ModDeed::AllOff},
	    {"all back", ModDeed::AllBack},
	}};
	const bool all = arguments[0] == "all" && arguments.size() == 2;
	const auto way = std::ranges::find(kWays, all ? "all " + arguments[1] : arguments[0], &Way::words);
	const bool needs = way != kWays.end() && way->deed == ModDeed::On && arguments.size() == 3 &&
	                   arguments[2] == "needs";
	if (way == kWays.end() || (arguments.size() != 2 && !needs))
		throw std::invalid_argument{
		    "takes on <name> [needs], off <name>, up <name>, down <name>, all off, all back, allow "
		    "<name> "
		    "<area> <nothing, look or act>, keyboard <name> <on or off>, or seen <name>"};
	if (way->deed == ModDeed::AllBack && !mods.HasBack())
		throw std::invalid_argument{"no mods were turned off at once in this run"};

	const std::string name = all ? std::string{} : arguments[1];
	const ModPlan plan = mods.Plan(way->deed, name);
	if (plan.refused)
		throw std::invalid_argument{std::format(
		    "{}: {}", plan.refused->mod,
		    pStrings != nullptr ? Worded(plan.refused->reason, *pStrings) : plan.refused->reason.told)};
	if (way->deed == ModDeed::On && !plan.others.empty() && !needs)
		throw std::invalid_argument{std::format(
		    "{0} needs {1}, off now: 'mods on {0} needs' turns on all of them", name,
		    Core::Join(plan.others, ", "))};
	mods.Carry(way->deed, name, plan);
	ways.apply();
	for (const ModStatus &mod : ways.describe())
		if (all || mod.mod == name || std::ranges::find(plan.others, mod.mod) != plan.others.end())
			print(mod);
	if (!plan.moved.empty())
		console.Print(std::format("Moved before what needs them: {}", Core::Join(plan.moved, ", ")));
	if (way->deed == ModDeed::Earlier || way->deed == ModDeed::Later)
		console.Print(
		    "The order: " + Core::Join(
		                        mods.List().mods, ", ",
		                        [](const ModEntry &entry) { return std::string_view{entry.mod}; }));
}


std::vector<Sim::ModVersion> LoadedMods(const Mods &mods, const Vfs::FileSystem &files)
{
	std::vector<Sim::ModVersion> loaded;
	for (const Vfs::Mount &mount : files.Mounts())
		if (mount.name.starts_with(Host::kModMountPrefix) && !mount.hidden)
		{
			const std::string mod = mount.name.substr(Host::kModMountPrefix.size());
			const FoundMod *pMod = mods.Find(mod);
			loaded.push_back({mod, pMod != nullptr ? pMod->description.release : std::string{}});
		}
	return loaded;
}
} // namespace Jettison::App
