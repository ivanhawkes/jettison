#include <jettison/core/Log.h>
#include <jettison/host/Package.h>
#include <jettison/vfs/Pack.h>

#include <charconv>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

// jettison_pack <directory> <pack> [--level <1-22>] [--directory <virtual path>]... [--sign <key file>]
// [--server]: the files under the directory, or under the directories named within it, into a pack,
// which a Vfs::FileSystem mounts as it would the directory, signed with the key file's key when it is
// given. --server packs what a server reads of a package instead, its mod.yaml and world directories
// (Host::WriteServerPack), and takes no --directory and no --sign.
//
// jettison_pack --new-key <key file>: a new signing key, its seed written to the file (which must not
// exist yet) as 64 hexadecimal digits, readable by its owner alone, and its public key logged. The
// file is the author's secret: whoever holds it signs packs as them.

namespace
{
constexpr Jettison::Core::Category kPack{"pack"};


int Usage()
{
	Jettison::Core::Log(
	    Jettison::Core::Severity::Error, kPack,
	    "Usage: jettison_pack <directory> <pack> [--level <1-22>] [--directory <virtual path>]... "
	    "[--sign <key file>] [--server], or jettison_pack --new-key <key file>");
	return 2;
}


int NewKey(const std::filesystem::path &path)
{
	using Jettison::Core::Log;
	using Jettison::Core::Severity;
	std::error_code error;
	if (std::filesystem::exists(path, error))
	{
		Log(Severity::Error, kPack, "{} exists already, and is not written over", path.string());
		return 1;
	}
	const Jettison::Vfs::PackSigningKey key = Jettison::Vfs::MakePackSigningKey();
	{
		std::ofstream out{path, std::ios::binary};
		out << Jettison::Vfs::PackKeyText(key.seed) << '\n';
		if (!out)
		{
			Log(Severity::Error, kPack, "{} could not be written", path.string());
			return 1;
		}
	}
	std::filesystem::permissions(
	    path, std::filesystem::perms::owner_read | std::filesystem::perms::owner_write,
	    std::filesystem::perm_options::replace, error);
	if (error)
	{
		Log(Severity::Error, kPack, "{} could not be made private: {}", path.string(), error.message());
		return 1;
	}
	Log(Severity::Info, kPack, "{} holds a new key; its public key is {}", path.string(),
	    Jettison::Vfs::PackKeyText(key.publicKey));
	return 0;
}


// The key a key file's seed makes (NewKey's), or nothing, logged, for a file that is not one.
std::optional<Jettison::Vfs::PackSigningKey> ReadKey(const std::filesystem::path &path)
{
	std::ifstream in{path, std::ios::binary};
	std::string text{std::istreambuf_iterator<char>{in}, std::istreambuf_iterator<char>{}};
	while (!text.empty() && (text.back() == '\n' || text.back() == '\r'))
		text.pop_back();
	const std::optional<Jettison::Vfs::PackKey> seed = Jettison::Vfs::ParsePackKey(text);
	if (!seed)
	{
		Jettison::Core::Log(
		    Jettison::Core::Severity::Error, kPack, "{} is not a key file jettison_pack --new-key wrote",
		    path.string());
		return std::nullopt;
	}
	return Jettison::Vfs::PackSigningKeyFrom(*seed);
}
} // namespace


int main(int argc, char **argv)
{
	using Jettison::Core::Log;
	using Jettison::Core::Severity;

	if (argc == 3 && std::string_view{argv[1]} == "--new-key")
		return NewKey(argv[2]);
	if (argc < 3)
		return Usage();
	Jettison::Vfs::PackOptions options;
	bool server = false;
	for (int index = 3; index < argc; ++index)
	{
		const std::string_view flag{argv[index]};
		if (flag == "--server")
		{
			server = true;
			continue;
		}
		if (index + 1 == argc)
			return Usage();
		const std::string_view value{argv[++index]};
		if (flag == "--level")
		{
			const auto [end, error] =
			    std::from_chars(value.data(), value.data() + value.size(), options.level);
			if (error != std::errc{} || end != value.data() + value.size())
				return Usage();
		}
		else if (flag == "--directory")
			options.paths.emplace_back(value);
		else if (flag == "--sign")
		{
			options.signer = ReadKey(std::filesystem::path{value});
			if (!options.signer)
				return 1;
		}
		else
			return Usage();
	}

	if (server && (!options.paths.empty() || options.signer))
		return Usage();

	const std::filesystem::path pack{argv[2]};
	try
	{
		const std::filesystem::path directory{argv[1]};
		const Jettison::Vfs::PackSummary summary =
		    server ? Jettison::Host::WriteServerPack(directory, pack, options.level)
		           : Jettison::Vfs::WritePack(directory, pack, options);
		for (const std::string &skipped : summary.skipped)
			Log(Severity::Warning, kPack, "{} is left out: no virtual path can name it", skipped);
		Log(Severity::Info, kPack, "{}: {} files, {} of them compressed, {} bytes in {}", pack.string(),
		    summary.files, summary.compressed, summary.bytes, summary.packedBytes);
	}
	catch (const std::exception &error)
	{
		Log(Severity::Error, kPack, "{}", error.what());
		return 1;
	}
	return 0;
}
