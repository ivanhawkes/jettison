#include <jettison/core/Config.h>
#include <jettison/core/File.h>

#include <doctest/doctest.h>

#include <filesystem>
#include <stdexcept>
#include <string>

#include <jettison/test/Scratch.h>

using namespace Jettison::Core;

namespace
{
// A directory of its own per test run, removed when the fixture goes.
struct Scratch : Jettison::Test::Scratch
{
	Scratch() : Jettison::Test::Scratch{"config-tests"}
	{
	}
};


} // namespace


TEST_CASE("Config: a value set reads back as the type asked for")
{
	Config config;
	config.SetNumber("audio.music", 0.8);
	config.Set("render.vsync", "false");
	config.Set("player.name", "Ivan");

	CHECK(config.GetNumber("audio.music") == 0.8);
	CHECK(config.GetBool("render.vsync") == false);
	CHECK(config.GetString("player.name") == "Ivan");
	CHECK_FALSE(config.GetString("missing.key").has_value());
}


TEST_CASE("Config: a value that does not read as the type asked for is nothing")
{
	Config config;
	config.Set("audio.music", "loud");
	CHECK_FALSE(config.GetNumber("audio.music").has_value());
	CHECK(config.GetString("audio.music") == "loud");

	config.Set("render.vsync", "yes");
	CHECK_FALSE(config.GetBool("render.vsync").has_value());
	config.Set("audio.volume", "0.5x");
	CHECK_FALSE(config.GetNumber("audio.volume").has_value());
}


TEST_CASE("Config: keys are dotted segments, and none is both a value and a map")
{
	Config config;
	CHECK_THROWS_AS(config.Set("", "x"), std::invalid_argument);
	CHECK_THROWS_AS(config.Set("render.", "x"), std::invalid_argument);
	CHECK_THROWS_AS(config.Set(".render", "x"), std::invalid_argument);
	CHECK_THROWS_AS(config.Set("render..vsync", "x"), std::invalid_argument);
	CHECK_THROWS_AS(config.Set("render vsync", "x"), std::invalid_argument);

	config.Set("render.vsync", "true");
	CHECK_THROWS_AS(config.Set("render", "x"), std::invalid_argument);
	CHECK_THROWS_AS(config.Set("render.vsync.mode", "x"), std::invalid_argument);

	// A sibling that shares the first characters of a segment is a different key.
	config.Set("renderer", "vulkan");
	config.Set("render.vsync", "false");
	CHECK(config.GetBool("render.vsync") == false);
}


TEST_CASE("Config: a key segment is letters, digits and underscores")
{
	CHECK(Config::IsKeySegment("bus_2"));
	CHECK(Config::IsKeySegment("Thrust"));
	CHECK_FALSE(Config::IsKeySegment(""));
	CHECK_FALSE(Config::IsKeySegment("render.vsync"));
	CHECK_FALSE(Config::IsKeySegment("a-b"));
}


TEST_CASE("Config: a nested YAML file loads as dotted keys")
{
	const Scratch scratch;
	const auto path = scratch.Put(
	    "settings.yaml",
	    "render:\n  vsync: false\n  window:\n    width: 1280\naudio:\n  music: 0.25\n");
	Config config;
	config.Load(path);
	CHECK(config.GetBool("render.vsync") == false);
	CHECK(config.GetNumber("render.window.width") == 1280.0);
	CHECK(config.GetNumber("audio.music") == 0.25);
}


TEST_CASE("Config: a missing or empty file loads nothing")
{
	const Scratch scratch;
	Config config;
	config.Load(scratch.Path("missing.yaml"));
	config.Load(scratch.Put("empty.yaml", ""));
	CHECK_FALSE(config.GetString("render.vsync").has_value());
}


TEST_CASE("Config: a file that opens and does not read is refused by name")
{
	const Scratch scratch;
	Config config;
	config.Set("render.vsync", "true");

	// A directory opens as a file does, and its first read fails.
	const auto path = scratch.Path("unreadable.yaml");
	std::filesystem::create_directory(path);
	CHECK_THROWS_WITH_AS(config.Load(path), doctest::Contains("unreadable.yaml"), std::runtime_error);
	CHECK(config.GetBool("render.vsync") == true);
}


TEST_CASE("Config: a malformed file throws naming the path, and leaves the values as they were")
{
	const Scratch scratch;
	Config config;
	config.Set("render.vsync", "true");

	const auto check = [&](const std::string &name, const std::string &contents)
	{
		const auto path = scratch.Put(name, contents);
		try
		{
			config.Load(path);
			FAIL("loaded ", name);
		}
		catch (const std::runtime_error &error)
		{
			CHECK(std::string{error.what()}.find(name) != std::string::npos);
		}
		CHECK(config.GetBool("render.vsync") == true);
		CHECK_FALSE(config.GetString("audio.music").has_value());
	};
	check("syntax.yaml", "audio:\n  music: 0.5\nrender: [unclosed\n");
	check("list.yaml", "audio:\n  music: 0.5\n- item\n");
	check("sequence.yaml", "audio:\n  music: 0.5\nrender:\n  modes: [a, b]\n");
	check("dotted.yaml", "audio:\n  music: 0.5\nrender.vsync: false\n");
	check("conflict.yaml", "audio:\n  music: 0.5\nrender:\n  vsync:\n    mode: on\n");
	check("null.yaml", "audio:\n  music: 0.5\nrender:\n  vsync:\n");
}


TEST_CASE("Config: the values round-trip through their file")
{
	const Scratch scratch;
	Config saved;
	saved.SetNumber("audio.effects", 0.1);
	saved.Set("render.vsync", "false");
	saved.SetNumber("render.window.width", 1280);
	saved.SetNumber("render.window.height", 720);
	saved.Set("renderer", "vulkan");
	saved.Set("player.name", "");
	saved.Set("player.motto", "null: # not a comment");
	saved.Set("player.title", "true");

	const auto path = scratch.Path("user.yaml");
	saved.Save(path);

	Config loaded;
	loaded.Load(path);
	for (const char *key :
	     {"audio.effects", "render.vsync", "render.window.width", "render.window.height", "renderer",
	      "player.name", "player.motto", "player.title"})
	{
		CAPTURE(key);
		CHECK(loaded.GetString(key) == saved.GetString(key));
	}
	CHECK(loaded.GetNumber("audio.effects") == 0.1);

	// Saving what was loaded writes the same file: the writer and the loader agree.
	const auto again = scratch.Path("again.yaml");
	loaded.Save(again);
	CHECK(ReadTextFile(again) == ReadTextFile(path));
}


TEST_CASE("Config: a key unset is gone, and unsetting a missing one is not an error")
{
	Config config;
	config.SetNumber("audio.music", 0.25);
	config.Unset("audio.music");
	CHECK_FALSE(config.GetNumber("audio.music").has_value());
	config.Unset("audio.music");
}
