#include <jettison/app/Fonts.h>

#include <doctest/doctest.h>

#include <filesystem>

#include <jettison/test/Scratch.h>
#include <jettison/ui/UiSystem.h>
#include <jettison/vfs/FileSystem.h>

using namespace Jettison;


TEST_CASE("Fonts: the shell's faces load, and a game's under fonts/ come after them")
{
	const Test::Scratch scratch{"fonts-tests"};
	const std::filesystem::path game = scratch.Path("game");
	std::filesystem::create_directories(game / "fonts");
	std::filesystem::copy_file(
	    std::filesystem::path{JETTISON_ASSET_SOURCE_DIR} / "fonts/DroidSans.ttf",
	    game / "fonts/Extra.ttf");

	// One UI at a time.
	{
		Vfs::FileSystem engineOnly;
		engineOnly.AddMount({"engine", JETTISON_ASSET_SOURCE_DIR});
		Ui::UiSystem bare{engineOnly, 640, 480};
		CHECK(App::LoadShellFonts(bare) == 0);
		CHECK(bare.Problems() == 0);
	}

	Vfs::FileSystem withGame;
	withGame.AddMount({"engine", JETTISON_ASSET_SOURCE_DIR});
	withGame.AddMount({"game", game});
	Ui::UiSystem ui{withGame, 640, 480};
	CHECK(App::LoadShellFonts(ui) == 1);
	CHECK(ui.Problems() == 0);
}
