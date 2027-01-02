#include "SetupText.h"

#include <jettison/app/Mounts.h>
#include <jettison/core/File.h>
#include <jettison/test/LogCapture.h>
#include <jettison/test/Scratch.h>
#include <jettison/vfs/FileSystem.h>
#include <jettison/vfs/Pack.h>

#include <sodium.h>

#include <doctest/doctest.h>

#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <format>
#include <map>
#include <string>
#include <string_view>
#include <vector>

using namespace Jettison;

namespace
{
// A start of a program with the player's mods.
struct Start
{
	Vfs::FileSystem files;
	App::Mods mods;


	explicit Start(const Test::Scratch &scratch, const std::string &player = "user")
	{
		App::MountAssets(
		    files, JETTISON_ASSET_SOURCE_DIR, {}, scratch.Path(player),
		    scratch.Path(player + "-mods.yaml"), &mods);
	}


	// By its key, why the text is not a set-up; "one" for one that is.
	std::string Why(const std::string &text) const
	{
		try
		{
			App::ReadSetup(mods, files, text);
			return "one";
		}
		catch (const App::SetupError &problem)
		{
			return problem.Key();
		}
	}
};


std::string Encoded(std::string_view name, const std::vector<std::byte> &pack)
{
	constexpr int kForm = sodium_base64_VARIANT_URLSAFE_NO_PADDING;
	std::string text(sodium_base64_encoded_len(pack.size(), kForm), '\0');
	sodium_bin2base64(
	    text.data(), text.size(), reinterpret_cast<const unsigned char *>(pack.data()), pack.size(),
	    kForm);
	text.pop_back();
	return std::format("jettison-hud:{}:{}", name, text);
}


// What a directory holds as a stranger would pack it, whatever is in it.
std::vector<std::byte> Packed(const Test::Scratch &scratch, const std::string &directory)
{
	Vfs::WritePack(scratch.Path(directory), scratch.Path("made.pack"));
	return Core::ReadFile(scratch.Path("made.pack"));
}


std::map<std::string, std::vector<std::byte>> FilesOf(const std::filesystem::path &source)
{
	Vfs::FileSystem alone;
	alone.AddMount({"alone", source});
	std::map<std::string, std::vector<std::byte>> files;
	for (const std::string &path : alone.EnumerateInMount(0, {}))
		files[path] = alone.ReadInMount(0, path).value();
	return files;
}
} // namespace


TEST_CASE(
    "Set-up text: a display goes out as one line and back in to the same thing, at the next start")
{
	std::string mod;
	SUBCASE("gauge")
	{
		mod = "gauge";
	}
	SUBCASE("wings")
	{
		mod = "wings";
	}
	CAPTURE(mod);
	const Test::Scratch scratch{"setup-text-tests"};
	const std::filesystem::path source = std::filesystem::path{JETTISON_TEST_MODS_DIR} / mod;
	std::filesystem::create_directories(scratch.Path("maker/mods"));
	std::filesystem::copy(
	    source, scratch.Path("maker/mods/" + mod), std::filesystem::copy_options::recursive);
	scratch.Put("maker/mods/" + mod + "/src/notes.txt", "for its maker alone");
	const Start maker{scratch, "maker"};
	const std::string text = App::WriteSetup(maker.mods, *maker.mods.Find(mod));
	CHECK(text.starts_with("jettison-hud:" + mod + ":"));
	CHECK(text.find_first_of(" \n\"<&") == std::string::npos);

	// As a chat broke it, and with what it asks for before it is put in.
	Start start{scratch};
	std::string broken = "  " + text + "\n";
	broken.insert(600, "\r\n");
	App::Setup setup = App::ReadSetup(start.mods, start.files, broken);
	CHECK(setup.found.mod == mod);
	CHECK(setup.found.description.name == maker.mods.Find(mod)->description.name);
	CHECK(setup.found.asks == std::vector<std::string>{"panel"});
	CHECK_FALSE(setup.found.problem);
	CHECK(setup.files == FilesOf(source).size());
	const std::filesystem::path put = scratch.Path("user/mods/" + mod + ".pack");
	CHECK_FALSE(std::filesystem::exists(put));
	CHECK_FALSE(std::filesystem::exists(scratch.Path("user/setup")));

	start.mods.PutIn(std::move(setup.found), setup.pack);
	CHECK(FilesOf(put) == FilesOf(source));
	CHECK(start.files.Mounts().size() == 2);
	const Start next{scratch};
	CHECK(next.files.Mounts().size() == 3);
	CHECK(App::WriteSetup(next.mods, *next.mods.Find(mod)) == text);

	// Again, it goes beside the one there is, and writes over nothing.
	const App::Setup again = App::ReadSetup(next.mods, next.files, text);
	CHECK(again.found.mod == mod + "-2");
	CHECK(again.named == mod);
	CHECK(again.found.asks == std::vector<std::string>{"panel"});
}


TEST_CASE("Set-up text: a file that a link brings from outside the mod is not sent to others")
{
	const Test::Scratch scratch{"setup-text-tests"};
	std::filesystem::create_directories(scratch.Path("user/mods"));
	std::filesystem::copy(
	    std::filesystem::path{JETTISON_TEST_MODS_DIR} / "gauge", scratch.Path("user/mods/gauge"),
	    std::filesystem::copy_options::recursive);
	const Start start{scratch};
	scratch.Put("private.txt", "private");
	std::filesystem::create_symlink(
	    scratch.Path("private.txt"), scratch.Path("user/mods/gauge/ui/private.txt"));
	CHECK_THROWS_WITH_AS(
	    (void)App::WriteSetup(start.mods, *start.mods.Find("gauge")), doctest::Contains("leads out of"),
	    std::runtime_error);
}


TEST_CASE("Set-up text: one that holds more than a display has is refused, and nothing is put anywhere")
{
	const Test::Scratch scratch{"setup-text-tests"};
	const Test::LogCapture log{{}, Core::Severity::Error};
	const Start start{scratch};
	const auto held = [&](const std::string &path, std::string_view text = "x")
	{
		std::filesystem::remove_all(scratch.Path("made"));
		scratch.Put("made/mod.yaml", "version: 1\nname: Made\n");
		scratch.Put("made/" + path, text);
		return start.Why(Encoded("made", Packed(scratch, "made")));
	};
	CHECK(held("ui/made.rml") == "one");
	CHECK(held("strings/en/made.yaml", "version: 1\n") == "one");
	CHECK(held("ui/scripts/made.yaml") == "holds_more");
	CHECK(held("ui/made.WASM") == "holds_more");
	CHECK(held("defs/goods/made.yaml") == "holds_more");
	CHECK(held("scripts/made.wasm") == "holds_more");
	CHECK(held("notes.txt") == "holds_more");
	CHECK(held("uix/made.rml") == "holds_more");

	// Little as a text, and large as it is unpacked: refused by what the pack says, before it is.
	CHECK(held("ui/zeros.png", std::string((std::size_t{8} << 20U) + 1, '\0')) == "too_large");
	for (int file = 0; file < 260; ++file)
		scratch.Put(std::format("many/ui/{}.rml", file), "x");
	CHECK(start.Why(Encoded("many", Packed(scratch, "many"))) == "too_large");

	// A path out of its folder, by the same length of one within it.
	held("ui/aaaa.rml");
	std::vector<std::byte> pack = Core::ReadFile(scratch.Path("made.pack"));
	const std::string_view within = "ui/aaaa.rml";
	const std::string_view out = "../aaaa.rml";
	const auto at = std::ranges::search(
	    pack, within,
	    [](std::byte byte, char letter) { return byte == static_cast<std::byte>(letter); });
	REQUIRE_FALSE(at.empty());
	std::ranges::transform(out, at.begin(), [](char letter) { return static_cast<std::byte>(letter); });
	CHECK(start.Why(Encoded("made", pack)) == "damaged");

	// A name that is a path, none, and one of the game's own.
	pack = Core::ReadFile(scratch.Path("made.pack"));
	for (const char *name : {"../made", "a/b", "", ".", "made.pack", "a b"})
		CHECK(start.Why(Encoded(name, pack)) == "damaged");
	CHECK(App::ReadSetup(start.mods, start.files, Encoded("user", pack)).found.mod == "user-2");
	CHECK(App::ReadSetup(start.mods, start.files, Encoded("engine", pack)).found.mod == "engine-2");

	// What the program cannot run is known before it is put in.
	scratch.Put("made/mod.yaml", "version: 1\nengine: 99.0.0\n");
	const App::Setup newer =
	    App::ReadSetup(start.mods, start.files, Encoded("made", Packed(scratch, "made")));
	REQUIRE(newer.found.problem);
	CHECK(newer.found.problem->why == App::ModWhy::NewerEngine);

	CHECK_FALSE(std::filesystem::exists(scratch.Path("user/mods")));
	CHECK_FALSE(std::filesystem::exists(scratch.Path("user/setup")));
}


TEST_CASE(
    "Set-up text: text that is broken, cut short or none is refused in words, wherever it is broken")
{
	const Test::Scratch scratch{"setup-text-tests"};
	const Test::LogCapture log{{}, Core::Severity::Error};
	const Start start{scratch};
	for (const char *text :
	     {"", "hello", "jettison-hud", "JETTISON-HUD:a:AAAA", "http://example.org/jettison-hud:a:AAAA"})
		CHECK(start.Why(text) == "not_one");
	for (const char *text :
	     {"jettison-hud:", "jettison-hud:a", "jettison-hud:a:", "jettison-hud:a:AAAA",
	      "jettison-hud:a:A", "jettison-hud:a:!!!!",
	      "jettison-hud:a:AAAA=", "jettison-hud:a:AAAA:AAAA"})
		CHECK(start.Why(text) == "damaged");
	CHECK(start.Why("jettison-hud:a:" + std::string(App::kMostSetupText, 'A')) == "too_long");

	scratch.Put("made/mod.yaml", "version: 1\nname: Made\n");
	scratch.Put("made/ui/panels/made.yaml", "version: 1\ndocument: ui/made.rml\n");
	scratch.Put("made/ui/made.rml", "<rml><head/><body/></rml>" + std::string(500, ' '));
	const std::vector<std::byte> pack = Packed(scratch, "made");
	const std::string whole = Encoded("made", pack);
	for (std::size_t length = 0; length < whole.size(); ++length)
		CHECK(start.Why(whole.substr(0, length)) != "one");

	// A bit turned in every byte of the pack: refused, or read as the same files with other bytes, and
	// never more.
	std::size_t refused = 0;
	for (std::size_t at = 0; at < pack.size(); ++at)
	{
		std::vector<std::byte> turned = pack;
		turned[at] ^= std::byte{1} << (at % 8);
		std::size_t files = 3;
		try
		{
			files = App::ReadSetup(start.mods, start.files, Encoded("made", turned)).files;
		}
		catch (const App::SetupError &)
		{
			++refused;
		}
		CHECK(files == 3);
	}
	CHECK(refused > pack.size() / 2);
	CHECK_FALSE(std::filesystem::exists(scratch.Path("user/setup")));
}
