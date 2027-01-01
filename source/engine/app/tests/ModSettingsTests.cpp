#include "../src/ModSettings.h"

#include <jettison/core/File.h>
#include <jettison/script/ScriptDefinition.h>
#include <jettison/script/ScriptHost.h>
#include <jettison/test/LogCapture.h>
#include <jettison/test/Scratch.h>
#include <jettison/vfs/FileSystem.h>

#include <doctest/doctest.h>

#include <array>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

using namespace Jettison;

namespace
{
// One run of the program: a mod whose script keeps a colour for the player, over the player's file.
struct Run
{
	Vfs::FileSystem files;
	std::optional<Script::ScriptHost> scripts;
	std::optional<App::ModSettings> settings;


	explicit Run(const std::filesystem::path &file, const char *mod = "mod:meter")
	{
		files.AddMount({mod, JETTISON_SCRIPT_TEST_MODULES, false});
		scripts.emplace(files);
		Script::ScriptDefinition definition;
		definition.module = "settings.wasm";
		definition.capabilities = {"settings"};
		definition.inputs = {{"keeps", "keeps"}, {"reads", "reads"}};
		scripts->Load("meter", definition);
		settings.emplace(file, *scripts);
	}


	void Keep(std::int32_t colour)
	{
		REQUIRE(scripts->Call("meter", "keep", std::array{colour}));
	}


	std::int32_t Kept()
	{
		const std::optional<std::vector<std::int32_t>> kept = scripts->Call("meter", "kept", {});
		REQUIRE(kept);
		return kept->front();
	}
};
} // namespace


TEST_CASE(
    "Mod settings: what a script keeps for the player is there in the next run, and a gone mod's is")
{
	const Test::Scratch scratch{"mod-settings-tests"};
	const std::filesystem::path file = scratch.Path("config") / App::kModSettingsFile;
	{
		Run run{file};
		run.settings->Update(0.0);
		CHECK_FALSE(std::filesystem::exists(file));
		run.Keep(3);
		run.settings->Update(1.0);
		CHECK(std::filesystem::exists(file));
	}

	// A run without the mod, or with it under another name, in which another keeps something too.
	{
		Run run{file, "mod:renamed"};
		CHECK(run.Kept() == -1);
		run.Keep(9);
		run.settings->Write();
	}
	CHECK(Run{file}.Kept() == 3);
	CHECK(Run{file, "mod:renamed"}.Kept() == 9);
}


TEST_CASE(
    "Mod settings: a script that keeps something every frame is written now and then, and at the end")
{
	const Test::Scratch scratch{"mod-settings-tests"};
	const std::filesystem::path file = scratch.Path("mod-settings.bin");
	Run run{file};
	run.Keep(1);
	run.settings->Update(10.0);
	CHECK(Run{file}.Kept() == 1);
	run.Keep(2);
	run.settings->Update(10.0 + App::kModSettingsWriteSeconds / 2);
	CHECK(Run{file}.Kept() == 1);
	run.settings->Update(10.0 + App::kModSettingsWriteSeconds);
	CHECK(Run{file}.Kept() == 2);
	run.Keep(4);
	run.settings->Write();
	CHECK(Run{file}.Kept() == 4);
}


TEST_CASE(
    "Mod settings: a write cut off leaves the file before it, and one that does not read is kept aside")
{
	const Test::Scratch scratch{"mod-settings-tests"};
	const std::filesystem::path file = scratch.Path("mod-settings.bin");
	{
		Run run{file};
		run.Keep(5);
		run.settings->Write();
	}

	// What a crash in the middle of a write leaves: part of the new file, beside the old.
	scratch.Put(":partial.1.0123456789abcdef.0", "JB");
	CHECK(Run{file}.Kept() == 5);

	// Cut short by something else, it is not applied, and not lost by what is kept after.
	const std::vector<std::byte> whole = Core::ReadFile(file);
	const std::vector<std::byte> cut{whole.begin(), whole.end() - 3};
	Core::WriteFileDurably(file, cut);
	const Test::LogCapture said{"settings"};
	Run run{file};
	CHECK(said.Contains("was not read from"));
	CHECK(run.Kept() == -1);
	run.settings->Write();
	CHECK(Core::ReadFile(file) == cut);
	run.Keep(6);
	run.settings->Write();
	CHECK(Core::ReadFile(scratch.Path("mod-settings.bin.unread")) == cut);
	CHECK(Run{file}.Kept() == 6);
}


TEST_CASE("Mod settings: a write that fails is said once and tried again, and the run goes on")
{
	const Test::Scratch scratch{"mod-settings-tests"};

	// Something that is no directory where its directory would be.
	scratch.Put("config", "");
	const std::filesystem::path file = scratch.Path("config/mod-settings.bin");
	Run run{file};
	const Test::LogCapture said{"settings"};
	run.Keep(1);
	run.settings->Update(0.0);
	CHECK(said.Contains("is not written, and is tried again"));
	CHECK(run.Kept() == 1);
	std::filesystem::remove(scratch.Path("config"));
	run.settings->Update(App::kModSettingsWriteSeconds);
	CHECK(Run{file}.Kept() == 1);
}
