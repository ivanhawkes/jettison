#include <jettison/host/Package.h>

#include <jettison/core/Bytes.h>
#include <jettison/core/Text.h>
#include <jettison/core/Version.h>
#include <jettison/reflect/Reflect.h>
#include <jettison/script/ScriptDefinition.h>
#include <jettison/serialise/Archive.h>
#include <jettison/vfs/FileSystem.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <cstddef>
#include <format>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

namespace Jettison::Host
{
namespace
{
std::array<unsigned, 3> VersionNumbers(std::string_view version)
{
	std::array<unsigned, 3> numbers{};
	std::size_t index = 0;
	const char *pAt = version.data();
	const char *pEnd = version.data() + version.size();
	while (true)
	{
		if (index == numbers.size())
			throw std::invalid_argument{std::format("'{}' is not a version of three numbers", version)};
		const auto [pNext, error] = std::from_chars(pAt, pEnd, numbers[index++]);
		if (error != std::errc{} || pNext == pAt)
			throw std::invalid_argument{std::format("'{}' is not a version of numbers", version)};
		if (pNext == pEnd)
			return numbers;
		if (*pNext != '.')
			throw std::invalid_argument{std::format("'{}' is not a version of numbers", version)};
		pAt = pNext + 1;
	}
}


// The world directories that hold a file in one mount of the file system, which a server pack is
// made of.
std::vector<std::string> HeldWorld(const Vfs::FileSystem &files, std::size_t mount)
{
	std::vector<std::string> held;
	for (const std::string_view directory : kWorldDirectories)
		if (!files.EnumerateInMount(mount, directory).empty())
			held.emplace_back(directory);
	return held;
}


std::string WorldDirectories()
{
	return Core::Join(kWorldDirectories, ", ", [](std::string_view directory) { return directory; });
}
} // namespace


void RegisterPackageTypes()
{
	static const bool registered = []
	{
		using Reflect::Attribute;

		Reflect::RegisterEnum<Side>("Host.Side")
		    .Value<Side::Both>("both")
		    .Value<Side::Client>("client");

		// The name it had in the shell, kept so a package's tooling that names it still reads.
		Reflect::RegisterType<PackageDescription>("Shell.ModDescription")
		    .Field<&PackageDescription::name>("name", Attribute::Saved)
		    .Field<&PackageDescription::release>("release", Attribute::Saved)
		    .Field<&PackageDescription::author>("author", Attribute::Saved)
		    .Field<&PackageDescription::about>("about", Attribute::Saved)
		    .Field<&PackageDescription::engine>("engine", Attribute::Saved)
		    .Field<&PackageDescription::required>("requires", Attribute::Saved)
		    .Field<&PackageDescription::side>("side", Attribute::Saved)
		    .Field<&PackageDescription::identifier>("identifier", Attribute::Saved);
		return true;
	}();
	(void)registered;
}


std::string PackageIdentifier(const std::filesystem::path &source)
{
	const std::filesystem::path named = source.has_filename() ? source : source.parent_path();
	return named.extension() == Vfs::kPackExtension ? named.stem().string() : named.filename().string();
}


std::optional<PackageDescription> DescribePackage(const Vfs::FileSystem &files, std::size_t mount)
{
	RegisterPackageTypes();
	const std::optional<std::vector<std::byte>> bytes =
	    files.ReadInMount(mount, kPackageDescriptionFile);
	if (!bytes)
		return std::nullopt;
	auto description =
	    Serialise::YamlArchive::Read<PackageDescription>(Core::AsText(*bytes), {kPackageFormatVersion});
	for (const std::string &required : description.required)
		if (required.starts_with(kModMountPrefix))
			throw std::runtime_error{std::format(
			    "it requires '{}', a mod's mount name; a mod is required by its identifier, '{}'",
			    required, required.substr(kModMountPrefix.size()))};
	return description;
}


bool Fulfils(std::string_view mount, std::string_view required)
{
	return mount == required ||
	       (mount.starts_with(kModMountPrefix) && mount.substr(kModMountPrefix.size()) == required);
}


bool EngineAtLeast(std::string_view engine, std::string_view required)
{
	return VersionNumbers(engine) >= VersionNumbers(required);
}


bool HoldsWorld(const Vfs::FileSystem &files, std::size_t mount)
{
	return !HeldWorld(files, mount).empty();
}


Vfs::PackSummary WriteServerPack(
    const std::filesystem::path &directory, const std::filesystem::path &pack, int level)
{
	Vfs::FileSystem alone;
	alone.AddMount({"package", directory});
	const std::optional<PackageDescription> description = DescribePackage(alone, 0);
	if (description && description->side == Side::Client)
		throw std::runtime_error{std::format(
		    "{} is for the client alone (side: client): a server has no use for it",
		    directory.string())};
	Vfs::PackOptions options{.level = level, .paths = HeldWorld(alone, 0)};
	if (options.paths.empty())
		throw std::runtime_error{std::format(
		    "{} holds no world content, under {}, for a server", directory.string(),
		    WorldDirectories())};
	if (description)
		options.paths.emplace_back(kPackageDescriptionFile);
	return Vfs::WritePack(directory, pack, std::move(options));
}


std::optional<PackageProblem> ProblemOf(
    const PackageDescription &description, const Vfs::FileSystem &files, std::size_t mount)
{
	if (!description.engine.empty() && !EngineAtLeast(Core::EngineVersion(), description.engine))
		return PackageProblem{
		    PackageFault::NewerEngine, std::format(
		                                   "it requires engine {}, newer than this build's {}",
		                                   description.engine, Core::EngineVersion())};
	if (description.side == Side::Client && HoldsWorld(files, mount))
		return PackageProblem{
		    PackageFault::ClientWorld,
		    std::format(
		        "it is for the client alone (side: client) yet holds world content, under {}: its "
		        "scripts go under {}",
		        WorldDirectories(), Script::kScreenScriptDirectory)};
	return std::nullopt;
}


std::string NotBefore(std::string_view required)
{
	return std::format("it requires the package '{}', which is not mounted before it", required);
}


void CheckPackage(
    const PackageDescription &description, const Vfs::FileSystem &files, std::size_t mount,
    std::span<const Vfs::Mount> before)
{
	if (const std::optional<PackageProblem> problem = ProblemOf(description, files, mount))
		throw std::runtime_error{problem->message};
	for (const std::string &required : description.required)
		if (std::ranges::none_of(
		        before, [&](const Vfs::Mount &other)
		        { return !other.hidden && Fulfils(other.name, required); }))
			throw std::runtime_error{NotBefore(required)};
}
} // namespace Jettison::Host
