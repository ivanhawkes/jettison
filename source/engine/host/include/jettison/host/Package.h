#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <jettison/vfs/Mount.h>
#include <jettison/vfs/Pack.h>

namespace Jettison::Vfs
{
class FileSystem;
}

namespace Jettison::Host
{
inline constexpr std::string_view kPackageDescriptionFile = "mod.yaml";
inline constexpr std::uint32_t kPackageFormatVersion = 1;

// A mod's mount name is this prefix and its identifier ("mod:copper") wherever mods are mounted: the
// shell's mounts, its session's and a server's, so one mod is one package on every end.
inline constexpr std::string_view kModMountPrefix = "mod:";

// Whether a mod is held to its own directory (Vfs::Mount::confined), as it is for players. In a
// development build a link may lead out of it, to where its maker keeps what they work on.
#ifdef NDEBUG
inline constexpr bool kModsConfined = true;
#else
inline constexpr bool kModsConfined = false;
#endif

// The engine's own assets' mount, under a game's content, which a package's requires names them by.
inline constexpr std::string_view kEngineMount = "engine";

// The directories that hold the world, which a server reads: definitions, scripts and the collision
// files baked from models (Physics::ReadCollisionFile), so a server collides as a client does and
// reads no model. The rest of a package (models, textures, scenes, UI, sounds, string tables) is
// presentation.
inline constexpr std::array<std::string_view, 4> kWorldDirectories{
    "defs", "scripts", "collision", "navigation"};

// Which side of a networked game a package is for ("side" in mod.yaml): both, the default, or the
// client alone, as a cosmetic mod is. A server leaves a client's package out, and its players need not
// match it, so it may hold no world content.
enum class Side : std::uint8_t
{
	Both,
	Client,
};

// What a package (a directory or a pack) says of itself in mod.yaml at its root.
struct PackageDescription
{
	std::string name;

	// Its own version, which a save records it by ("version" in the file is the format's).
	std::string release;

	// Who made it, and a line on what it is, for the screen of the player's mods: its maker's words, as
	// the name is, so shown as plain text and cut to a length.
	std::string author;
	std::string about;

	// The oldest engine version the package runs on, "major.minor.patch"; empty for any.
	std::string engine;

	// The packages that must be mounted before it, "requires" in the file: a mod by its identifier
	// ("copper", mounted as "mod:copper"), the engine's assets or a game's content by its mount name
	// ("engine", "manifest"). A mod named by its mount name is refused as the description is read.
	std::vector<std::string> required;

	// The oldest release that will do of those the file asks one of, "tally>=1.2.0", by their names,
	// which required has alone.
	std::map<std::string, std::string, std::less<>> oldest;

	Side side{Side::Both};

	// The name a game's content mounts under, which a mod's requires names it by ("manifest"); empty
	// for the shell's default, "base". A mod's own is its directory's or pack's name, so a mod's is
	// not read.
	std::string identifier;
};

// Reflects PackageDescription. Safe to call any number of times, by any number of sessions.
void RegisterPackageTypes();

// The description at the root of one mount of the file system (Vfs::FileSystem::ReadInMount), read
// as it was mounted, or none for a package with no mod.yaml. Throws for a description that does not
// read, one requiring a mod by its mount name among them. A field the file omits is left empty:
// whether one is required is the caller's policy.
std::optional<PackageDescription> DescribePackage(const Vfs::FileSystem &files, std::size_t mount);

// A mod's identifier: its directory's name, or its pack's without Vfs::kPackExtension, so a mod is the
// same mod to a save, to another's requirement and to a server and its client whether it is packed or
// not. A directory given with a trailing separator is named by the directory.
std::string PackageIdentifier(const std::filesystem::path &source);

// Whether the mount is the package a requires entry names (PackageDescription::required): the mount
// of that name, or the mod of that identifier.
bool Fulfils(std::string_view mount, std::string_view required);

// Whether the version is the required one or later. Throws std::invalid_argument for either that is
// not one to three numbers separated by dots.
bool EngineAtLeast(std::string_view engine, std::string_view required);

// Whether one mount of the file system holds a file under any of kWorldDirectories.
bool HoldsWorld(const Vfs::FileSystem &files, std::size_t mount);

// What keeps a package from running here whatever else is mounted.
enum class PackageFault : std::uint8_t
{
	// It is for an engine newer than this build.
	NewerEngine,

	// It is for the client alone and holds world content.
	ClientWorld,
};

struct PackageProblem
{
	PackageFault fault{PackageFault::NewerEngine};
	std::string message;
};

std::optional<PackageProblem> ProblemOf(
    const PackageDescription &description, const Vfs::FileSystem &files, std::size_t mount);

// Whether the release is none older than the description asks of the package by that name: one that
// says none, or that is not numbers, is older than any.
bool NewEnough(
    const PackageDescription &description, std::string_view required, std::string_view release);

// The message for a package that requires a newer release of another than there is, empty for none.
std::string NotNewEnough(
    const PackageDescription &description, std::string_view required, std::string_view release);

// The message for a package that requires one not mounted before it.
std::string NotBefore(std::string_view required);

// The package rules, which a session's content phase and the shell's mounts both keep, of the package
// one mount of the file system holds: throws std::runtime_error, saying why, for a description for a
// newer engine than this build, one requiring a package that none of the mounts before it is
// (Fulfils), a hidden one aside, or a newer release of it, and one for the client alone whose mount
// holds world content.
void CheckPackage(
    const PackageDescription &description, const Vfs::FileSystem &files, std::size_t mount,
    std::span<const Vfs::Mount> before);

// Packs what a server reads of a package directory, its mod.yaml and its world directories, and
// leaves its presentation out, for a dedicated server's bundle. Throws std::runtime_error for a
// package for the client alone or one with no world, and as Vfs::WritePack does.
Vfs::PackSummary WriteServerPack(
    const std::filesystem::path &directory, const std::filesystem::path &pack,
    int level = Vfs::PackOptions{}.level);
} // namespace Jettison::Host
