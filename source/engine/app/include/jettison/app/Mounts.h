#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <jettison/app/Areas.h>
#include <jettison/sim/SaveGame.h>
#include <jettison/vfs/Mount.h>

namespace Jettison::Vfs
{
class FileSystem;
}

namespace Jettison::App
{
class Mods;

// Where the user's mods are, under the user's data directory: each a directory, or a pack of one
// (vfs/Pack.h), its identifier the directory's name or the pack's without ".pack".
inline constexpr std::string_view kModDirectory = "mods";

// The player's list of mods, beside settings.yaml in the configuration directory.
inline constexpr std::string_view kModListFile = "mods.yaml";
inline constexpr std::uint32_t kModFormatVersion = 1;

// A mod's own description is a Host::PackageDescription. A mod without one mounts as a mod did before
// phase 12a, under its identifier and of no version.
struct ModEntry
{
	std::string mod;
	bool enabled{true};

	// The key its pack was signed by when it was first mounted (Vfs::PackKeyText), which it must be
	// signed by from then on; empty for a mod not yet mounted signed.
	std::string key{};

	// What it asked for when the player turned it on, was first found on, or last saw it
	// (App::FoundMod::asks): what it asks for beyond that is told as new.
	std::optional<std::vector<std::string>> asked{};

	// The player's own, over where each area begins for a mod.
	std::vector<AreaAllowance> areas{};

	// Whether its windows take the keyboard as they open by themselves.
	bool keyboard{false};

	// Turned on, or found, since the last start that went well (App::Mods::FinishStart).
	bool fresh{false};

	// Fresh as a start did not go well, and left out until the player turns it on again, or off.
	bool doubted{false};

	bool operator==(const ModEntry &) const = default;
};

// The player's list (mods.yaml), in mount order, a later mod winning where two change one file:
// written by the screen of the mods, and by MountAssets as it adds a mod it finds and the list does not
// name. Registered as "Shell.ModList", at version 1.
struct ModList
{
	std::vector<ModEntry> mods;

	// A start with a fresh mod is under way, or ended before it went well.
	bool starting{false};

	bool operator==(const ModList &) const = default;
};

// The shell's mounts, bottom to top: the engine's assets (a directory or a pack) as "engine"; the
// game's content over them (likewise), unless there is none, as its description's identifier
// (Host::PackageDescription), "base" when it has none, which a mod's requires may name; the user's mods
// in the data directory, as "mod:<identifier>" (Host::kModMountPrefix), which another mod's requires
// names by its identifier alone; the user's data directory itself, writable, as "user",
// where saves go. The mods are in the list's order and only those it enables; a mod found and not
// listed is added at the end, enabled, in the order of the identifiers' bytes, and the list written
// again, so a directory dropped in works and keeps its place; one listed and missing is reported and
// keeps its place. Without a list's path, every mod found mounts in the order of the identifiers'
// bytes. It is logged, with what each mount is.
//
// A mod's pack signed as a whole (Vfs::PackOptions::signer) is mounted only signed by the key the
// list holds for it, which the first mount of it signed writes there, as an SSH client pins a host's
// key: a later pack of it signed by another key, or not signed, is left out until its player removes
// the key from the list. A mod not signed mounts as before, and is logged as not signed.
//
// One bad mod does not stop the game: a mod that cannot be mounted (a damaged pack, or one signed
// otherwise than its pinned key), whose
// description does not read, or which breaks the package rules against the mounts before it
// (Host::CheckPackage: a newer engine, a package it requires not mounted, or for the client alone and
// holding world content), is reported and left out; anything else in the
// mods directory is reported and ignored; a list that does not read is reported, every mod found
// mounts, and the list is left as it is for its player to mend. Throws as Vfs::FileSystem::AddMount
// does for the assets, the content or the user's directory, and for content whose description
// (Host::PackageDescription) does not read or is for a newer engine: a game does not start on content
// it cannot run.
//
// A mod that is off, or wants another that is, and is of screens alone (FoundMod::live) is mounted
// hidden, so that it can be turned on as the game runs; any other that does not load is not mounted.
//
// Returns the mods mounted and shown, in order, with their versions, which a save records. What was
// found of every mod, and why one is not loaded, is in the Mods given.
//
// The user mount's root is the data directory, so its mods are under "mods/" in the virtual tree
// too; nothing reads there.
std::vector<Sim::ModVersion> MountAssets(
    Vfs::FileSystem &files, const std::filesystem::path &assets, const std::filesystem::path &content,
    const std::filesystem::path &userData, const std::filesystem::path &modList = {},
    Mods *pMods = nullptr);

// The sources a session of the shell's world mounts: the shell's, but the user's writable directory,
// names and all, so a mod is "mod:<identifier>" to the session's package checks too.
std::vector<Vfs::Mount> SessionMounts(const Vfs::FileSystem &files);

void RegisterModTypes();
} // namespace Jettison::App
