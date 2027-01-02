#include <jettison/app/Mounts.h>

#include <jettison/core/Log.h>
#include <jettison/host/Package.h>
#include <jettison/vfs/FileSystem.h>
#include <jettison/vfs/Pack.h>

#include <algorithm>
#include <exception>
#include <format>
#include <iterator>
#include <optional>
#include <stdexcept>
#include <string>
#include <system_error>
#include <vector>

#include "Mods.h"

namespace Jettison::App
{
namespace
{
constexpr Core::Category kMounts{"mounts"};

// The shell's own mounts' names, beside Host::kEngineMount, which a mod's identifier may not take:
// a mod requires them by these names, and another mod by its identifier.
constexpr std::string_view kContentMount = "base";
constexpr std::string_view kUserMount = "user";


const char *KindOf(const std::filesystem::path &source)
{
	std::error_code error;
	return std::filesystem::is_directory(source, error) ? "directory" : "pack";
}


// The package's description, or an empty one for none; throws for one that does not read or that
// breaks the package rules against what the file system mounts before it (Host::CheckPackage), and
// logs what it names.
Host::PackageDescription Describe(
    const Vfs::FileSystem &files, const std::filesystem::path &source, std::string_view mount)
{
	Vfs::FileSystem alone;
	alone.AddMount({"package", source});
	const Host::PackageDescription description =
	    Host::DescribePackage(alone, 0).value_or(Host::PackageDescription{});
	Host::CheckPackage(description, alone, 0, files.Mounts());
	if (!description.name.empty())
		Core::Log(
		    Core::Severity::Info, kMounts, "{} is {}{}", mount, description.name,
		    description.release.empty() ? "" : " " + description.release);
	return description;
}


// Mounts a mod, hidden where it is off and could be turned on as the game runs. False, and the reason
// kept, for one that cannot be.
bool MountMod(Vfs::FileSystem &files, Mods &mods, const ModEntry &entry, bool hidden)
{
	const FoundMod &mod = *mods.Find(entry.mod);
	try
	{
		files.AddMount(
		    {std::string{Host::kModMountPrefix} + entry.mod, mod.source, false,
		     entry.key.empty() ? std::nullopt : Vfs::ParsePackKey(entry.key), hidden,
		     Host::kModsConfined});
		const std::optional<Vfs::PackKey> signer = files.SignerOf(files.Mounts().size() - 1);
		if (signer && entry.key.empty())
			mods.Pin(entry.mod, Vfs::PackKeyText(*signer));
		Core::Log(
		    Core::Severity::Info, kMounts, "The mod {} is {}", entry.mod,
		    signer ? "signed by " + Vfs::PackKeyText(*signer) : std::string{"not signed"});
		return true;
	}
	catch (const std::exception &problem)
	{
		mods.Refuse(entry.mod, problem.what());
		return false;
	}
}


void MountMods(Vfs::FileSystem &files, Mods &mods)
{
	std::vector<std::optional<ModReason>> reasons = mods.Judge(mods.List());
	for (std::size_t place = 0; place < reasons.size(); ++place)
	{
		const ModEntry entry = mods.List().mods[place];
		const FoundMod *pMod = mods.Find(entry.mod);
		if (!reasons[place] && !MountMod(files, mods, entry, false))
			reasons = mods.Judge(mods.List());
		if (const std::optional<ModReason> &reason = reasons[place])
		{
			if (reason->why == ModWhy::Missing)
				Core::Log(
				    Core::Severity::Warning, kMounts,
				    "The mod {} is in the list and not in the mods directory; it keeps its place",
				    entry.mod);
			else if (reason->why == ModWhy::Off)
				Core::Log(Core::Severity::Info, kMounts, "The mod {} is disabled", entry.mod);
			else
				Core::Log(
				    Core::Severity::Error, kMounts, "The mod {} is left out: {}", pMod->source.string(),
				    reason->told);
			if (pMod != nullptr && pMod->live && !pMod->problem)
				MountMod(files, mods, entry, true);
			continue;
		}
		const Host::PackageDescription &description = pMod->description;
		if (!description.name.empty())
			Core::Log(
			    Core::Severity::Info, kMounts, "The mod {} is {}{}", entry.mod, description.name,
			    description.release.empty() ? "" : " " + description.release);
	}
}
} // namespace


std::vector<Sim::ModVersion> MountAssets(
    Vfs::FileSystem &files, const std::filesystem::path &assets, const std::filesystem::path &content,
    const std::filesystem::path &userData, const std::filesystem::path &modList, Mods *pMods)
{
	files.AddMount({std::string{Host::kEngineMount}, assets});

	// The content's name, its description's identifier or the default, which a mod's requires names.
	std::string contentMount{kContentMount};
	if (!content.empty())
	{
		try
		{
			// Only the engine's assets are mounted before it, as Host::Session holds a source to.
			const Host::PackageDescription description = Describe(files, content, "The content");
			if (!description.identifier.empty())
			{
				if (description.identifier == Host::kEngineMount ||
				    description.identifier == kUserMount ||
				    description.identifier.starts_with(Host::kModMountPrefix))
					throw std::runtime_error{std::format(
					    "its identifier, {}, is one of the shell's own mount names",
					    description.identifier)};
				contentMount = description.identifier;
			}
		}
		catch (const std::exception &problem)
		{
			throw std::runtime_error{
			    std::format("The content {} does not start: {}", content.string(), problem.what())};
		}
		files.AddMount({contentMount, content});
	}

	Mods own;
	Mods &mods = pMods != nullptr ? *pMods : own;
	mods.Read(files, userData / kModDirectory, modList);
	MountMods(files, mods);
	mods.Keep();

	files.AddMount({std::string{kUserMount}, userData, true});
	for (const Vfs::Mount &mount : files.Mounts())
		Core::Log(
		    Core::Severity::Info, kMounts, "{}: the {} {}", mount.name,
		    mount.writable ? "writable directory" : KindOf(mount.source), mount.source.string());
	return LoadedMods(mods, files);
}


std::vector<Vfs::Mount> SessionMounts(const Vfs::FileSystem &files)
{
	std::vector<Vfs::Mount> mounts;
	std::ranges::copy_if(
	    files.Mounts(), std::back_inserter(mounts),
	    [](const Vfs::Mount &mount) { return !mount.writable; });
	return mounts;
}
} // namespace Jettison::App
