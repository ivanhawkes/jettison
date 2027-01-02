#include "SetupText.h"

#include <sodium.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <exception>
#include <format>
#include <iterator>
#include <system_error>
#include <utility>

#include <jettison/core/File.h>
#include <jettison/core/Text.h>
#include <jettison/script/ScriptDefinition.h>
#include <jettison/vfs/FileSystem.h>
#include <jettison/vfs/Pack.h>

namespace Jettison::App
{
namespace
{
constexpr int kBase64 = sodium_base64_VARIANT_URLSAFE_NO_PADDING;

// What a chat or a mail may have put into a long line.
constexpr const char *kBetween = " \t\r\n";
constexpr std::size_t kMostSetupName = 48;

// Beside the mods directory, for as long as a pack is looked into.
constexpr std::string_view kStagingDirectory = "setup";


class Staged
{
  public:
	Staged(const Mods &mods, std::string_view name)
	    : m_directory{mods.Directory().parent_path() / kStagingDirectory},
	      m_pack{m_directory / std::format("{}{}", name, Vfs::kPackExtension)}
	{
	}

	~Staged()
	{
		std::error_code error;
		std::filesystem::remove(m_pack, error);
		std::filesystem::remove(m_directory, error);
	}

	Staged(const Staged &) = delete;

	Staged &operator=(const Staged &) = delete;

	const std::filesystem::path &Pack() const
	{
		return m_pack;
	}

  private:
	std::filesystem::path m_directory;
	std::filesystem::path m_pack;
};


bool MayHold(const std::string &path)
{
	const auto under = [&](std::string_view directory)
	{ return path.starts_with(directory) && path.substr(directory.size()).starts_with('/'); };
	return path == Host::kPackageDescriptionFile ||
	       ((under("ui") || under("strings")) && !under(Script::kScreenScriptDirectory) &&
	        !Core::ToLowerAscii(path).ends_with(".wasm"));
}


// Its files and bytes, by what the pack says of them, and then each file read for its damage: nothing
// is unpacked before all of it is known to be small.
void Measure(Setup &setup, const std::filesystem::path &pack)
{
	Vfs::FileSystem alone;
	try
	{
		alone.AddMount({"setup", pack});
	}
	catch (const std::exception &problem)
	{
		throw SetupError{"damaged", {}, std::format("its pack does not open: {}", problem.what())};
	}
	for (const std::string &path : alone.EnumerateInMount(0, {}))
	{
		if (!MayHold(path))
			throw SetupError{"holds_more", path, std::format("it holds {}", path)};
		setup.bytes += std::min(alone.FindInMount(0, path)->size, kMostSetupBytes + 1);
		if (++setup.files > kMostSetupFiles || setup.bytes > kMostSetupBytes)
			throw SetupError{"too_large", {}, "it is larger than a set-up may be"};
	}
	try
	{
		for (const std::string &path : alone.EnumerateInMount(0, {}))
			alone.ReadInMount(0, path);
	}
	catch (const std::exception &problem)
	{
		throw SetupError{"damaged", {}, problem.what()};
	}
}


bool IsName(std::string_view name)
{
	return !name.empty() && name.size() <= kMostSetupName &&
	       std::ranges::all_of(
	           name, [](char c)
	           { return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '-' || c == '_'; });
}


std::string FreeName(const Mods &mods, const std::string &named)
{
	std::string name = named;
	for (int next = 2; mods.HasName(name); ++next)
		name = std::format("{}-{}", named, next);
	return name;
}
} // namespace


SetupError::SetupError(std::string key, std::string name, const std::string &told)
    : std::runtime_error{told}, m_key{std::move(key)}, m_name{std::move(name)}
{
}


std::string WriteSetup(const Mods &mods, const FoundMod &mod)
{
	std::string name = mod.mod.substr(0, kMostSetupName);
	std::ranges::replace_if(name, [](char c) { return !IsName({&c, 1}); }, '-');

	const Staged staged{mods, name};
	std::error_code error;
	if (std::filesystem::is_directory(mod.source, error))
	{
		// What is beside its description, and its sources, are its maker's and stay out.
		Vfs::FileSystem alone;
		alone.AddMount({.name = "setup", .source = mod.source, .confined = true});
		Vfs::PackOptions options;
		for (const std::string &path : alone.EnumerateInMount(0, {}))
		{
			if (MayHold(path))
				options.paths.push_back(path);
			else if (path.find('/') != std::string::npos && !path.starts_with("src/"))
				throw SetupError{"holds_more", path, std::format("it holds {}", path)};
		}
		if (options.paths.empty())
			throw SetupError{"damaged", {}, "it has no screens"};
		Vfs::WritePack(mod.source, staged.Pack(), std::move(options));
	}
	else
		Core::WriteFileDurably(staged.Pack(), Core::ReadFile(mod.source));

	Setup held;
	Measure(held, staged.Pack());
	const std::vector<std::byte> pack = Core::ReadFile(staged.Pack());
	std::string encoded(sodium_base64_encoded_len(pack.size(), kBase64), '\0');
	sodium_bin2base64(
	    encoded.data(), encoded.size(), reinterpret_cast<const unsigned char *>(pack.data()),
	    pack.size(), kBase64);
	encoded.pop_back();
	std::string text = std::format("{}{}:{}", kSetupMark, name, encoded);
	if (text.size() > kMostSetupText)
		throw SetupError{"too_large", {}, "it is larger than a set-up may be"};
	return text;
}


Setup ReadSetup(const Mods &mods, const Vfs::FileSystem &files, std::string_view text)
{
	text = Core::Trim(text, kBetween);
	if (!text.starts_with(kSetupMark))
		throw SetupError{
		    "not_one", std::string{kSetupMark}, std::format("it does not begin with {}", kSetupMark)};
	if (text.size() > kMostSetupText)
		throw SetupError{"too_long", {}, "the text is too long for a set-up"};
	text.remove_prefix(kSetupMark.size());
	const std::size_t colon = text.find(':');
	Setup setup;
	setup.named = text.substr(0, colon);
	if (colon == std::string_view::npos || !IsName(setup.named))
		throw SetupError{"damaged", {}, "it has no name of letters, digits, - and _"};
	text.remove_prefix(colon + 1);

	// Four characters are three bytes.
	setup.pack.resize(text.size() / 4 * 3 + 3);
	std::size_t size = 0;
	const char *pEnd = nullptr;
	if (sodium_base642bin(
	        reinterpret_cast<unsigned char *>(setup.pack.data()), setup.pack.size(), text.data(),
	        text.size(), kBetween, &size, &pEnd, kBase64) != 0 ||
	    pEnd != text.data() + text.size())
		throw SetupError{"damaged", {}, "it is not base64"};
	setup.pack.resize(size);

	const Staged staged{mods, FreeName(mods, setup.named)};
	Core::WriteFileDurably(staged.Pack(), setup.pack);
	Measure(setup, staged.Pack());
	setup.found = mods.Look(files, staged.Pack());
	return setup;
}
} // namespace Jettison::App
