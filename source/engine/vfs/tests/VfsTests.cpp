#include <jettison/core/Bytes.h>
#include <jettison/vfs/FileSystem.h>

#include <doctest/doctest.h>

#include <chrono>
#include <cstdint>
#include <fcntl.h>
#include <filesystem>
#include <optional>
#include <stdexcept>
#include <string>
#include <sys/stat.h>
#include <type_traits>
#include <utility>
#include <vector>

#include <jettison/core/File.h>
#include <jettison/test/Scratch.h>

using Jettison::Vfs::FileSystem;

namespace
{
struct Scratch : Jettison::Test::Scratch
{
	Scratch() : Jettison::Test::Scratch{"vfs-tests"}
	{
		std::filesystem::create_directories(Path("base"));
		std::filesystem::create_directories(Path("mod"));
	}


	FileSystem Mounted() const
	{
		FileSystem fileSystem;
		fileSystem.AddMount({"base", Path("base"), false});
		fileSystem.AddMount({"mod", Path("mod"), false});
		fileSystem.AddMount({"user", Path("user"), true});
		return fileSystem;
	}
};


std::string Text(const std::optional<std::vector<std::byte>> &bytes)
{
	REQUIRE(bytes.has_value());
	return std::string{Jettison::Core::AsText(*bytes)};
}


std::vector<std::byte> Bytes(std::string_view text)
{
	const std::span<const std::byte> bytes = Jettison::Core::AsBytes(text);
	return {bytes.begin(), bytes.end()};
}
} // namespace


TEST_CASE("Vfs: virtual paths are relative, forward-slashed, and cannot leave a mount")
{
	CHECK(FileSystem::IsValidPath("models/Fox.glb"));
	CHECK(FileSystem::IsValidPath("Fox.glb"));
	CHECK(FileSystem::IsValidPath(".gitkeep"));
	CHECK(FileSystem::IsValidPath("a/b c/d...e"));
	CHECK(FileSystem::IsValidPath("ünïcode/名前.yaml"));

	for (const char *invalid :
	     {"", "/models/Fox.glb", "models/", "models//Fox.glb", "../Fox.glb", "models/../../Fox.glb",
	      "./Fox.glb", "models/.", "models\\Fox.glb", "C:/Fox.glb", "Fox.glb:partial", "tab\there",
	      "del\x7f"})
	{
		CAPTURE(invalid);
		CHECK_FALSE(FileSystem::IsValidPath(invalid));
	}
}


TEST_CASE("Vfs: a hidden mount is found by its index alone, until it is shown")
{
	const Scratch scratch;
	scratch.Put("base/ui/a.rcss", "base");
	scratch.Put("mod/ui/a.rcss", "mod");
	scratch.Put("mod/ui/a.patch.rcss", "patch");
	scratch.Put("mod/ui/b.rcss", "b");
	FileSystem files;
	files.AddMount({"base", scratch.Path("base")});
	files.AddMount({.name = "mod", .source = scratch.Path("mod"), .hidden = true});
	const auto shown = [&]
	{
		CHECK(files.Exists("ui/b.rcss") == !files.Mounts()[1].hidden);
		return std::vector<std::size_t>{
		    files.Find("ui/a.rcss")->mount, files.ReadLayers("ui/a.rcss").size(),
		    files.ReadPatched("ui/a.rcss")->layers.size(), files.Enumerate("ui").size()};
	};
	const std::vector<std::size_t> without{0, 1, 1, 1};
	CHECK(shown() == without);
	CHECK(Text(files.Read("ui/a.rcss")) == "base");
	CHECK(Text(files.ReadInMount(1, "ui/a.rcss")) == "mod");
	CHECK(files.EnumerateInMount(1, "ui").size() == 3);
	files.SetHidden(1, false);
	CHECK(shown() == std::vector<std::size_t>{1, 2, 2, 3});
	CHECK(files.ReadPatched("ui/a.rcss")->replaced);
	files.SetHidden(1, true);
	CHECK(shown() == without);
}


TEST_CASE("Vfs: a later mount shadows an earlier one path by path")
{
	const Scratch scratch;
	scratch.Put("base/models/Fox.glb", "base fox");
	scratch.Put("base/models/Avocado.glb", "base avocado");
	scratch.Put("mod/models/Fox.glb", "mod fox");
	const FileSystem fileSystem = scratch.Mounted();

	CHECK(Text(fileSystem.Read("models/Fox.glb")) == "mod fox");
	CHECK(Text(fileSystem.Read("models/Avocado.glb")) == "base avocado");
	REQUIRE(fileSystem.Find("models/Fox.glb"));
	CHECK(fileSystem.Find("models/Fox.glb")->mount == 1);
	CHECK(fileSystem.Find("models/Fox.glb")->size == 7);
	CHECK(fileSystem.Find("models/Avocado.glb")->mount == 0);
	CHECK_FALSE(fileSystem.Find("models/Missing.glb"));
	CHECK(fileSystem.Exists("models/Avocado.glb"));
	CHECK_FALSE(fileSystem.Exists("models/Missing.glb"));
	CHECK_FALSE(fileSystem.Read("models/Missing.glb"));

	// A directory is not a file.
	CHECK_FALSE(fileSystem.Exists("models"));

	// An empty file is a file, read as no bytes.
	scratch.Put("base/empty.txt", "");
	CHECK(fileSystem.Read("empty.txt")->empty());
}


TEST_CASE("Vfs: a file under a directory that cannot be searched fails to read, not read from below")
{
	const Scratch scratch;
	scratch.Put("base/defs/a.txt", "base");
	scratch.Put("mod/defs/a.txt", "mod");
	const FileSystem fileSystem = scratch.Mounted();
	std::filesystem::permissions(scratch.Path("mod/defs"), std::filesystem::perms::owner_read);

	// Root searches it anyway, and the case is not made.
	std::error_code error;
	if (!std::filesystem::exists(scratch.Path("mod/defs/a.txt"), error))
	{
		CHECK_THROWS_AS((void)fileSystem.Read("defs/a.txt"), std::runtime_error);
		CHECK_THROWS_AS((void)fileSystem.ReadRangeInMount(1, "defs/a.txt", 0, 1), std::runtime_error);

		// Nor is it taken to be absent, or left out of a listing through a link to it.
		CHECK_THROWS_WITH_AS(
		    (void)fileSystem.Find("defs/a.txt"), doctest::Contains("mod/defs/a.txt"),
		    std::runtime_error);
		CHECK_FALSE(fileSystem.Stamp("defs/a.txt"));
		std::filesystem::create_symlink(scratch.Path("mod/defs/a.txt"), scratch.Path("mod/link.txt"));
		CHECK_THROWS_WITH_AS(
		    (void)fileSystem.Enumerate(""), doctest::Contains("mod/link.txt"), std::runtime_error);
	}
	std::filesystem::permissions(scratch.Path("mod/defs"), std::filesystem::perms::owner_all);
}


TEST_CASE(
    "Vfs: a link that leads out of a confined mount is refused, and one that stays in it is followed")
{
	const Scratch scratch;
	scratch.Put("outside/private.txt", "private");
	scratch.Put("mod-two/private.txt", "another's");
	scratch.Put("base/defs/a.txt", "base");
	scratch.Put("mod/defs/a.txt", "mod");
	const auto link = [&](const std::filesystem::path &to, const char *pName, bool directory = false)
	{
		const std::filesystem::path from = scratch.Path(std::string{"mod/"} + pName);
		if (directory)
			std::filesystem::create_directory_symlink(to, from);
		else
			std::filesystem::create_symlink(to, from);
	};
	const auto mounted = [&](bool confined)
	{
		FileSystem files;
		files.AddMount({"base", scratch.Path("base")});
		files.AddMount({.name = "mod", .source = scratch.Path("mod"), .confined = confined});
		return files;
	};
	link("a.txt", "defs/b.txt");
	link("defs", "same", true);
	link("nowhere.txt", "dangling.txt");
	std::filesystem::create_directory_symlink(scratch.Path("mod"), scratch.Path("to-mod"));
	FileSystem files = mounted(true);
	CHECK(Text(files.Read("defs/b.txt")) == "mod");
	CHECK(Text(files.Read("same/a.txt")) == "mod");
	CHECK_FALSE(files.Find("dangling.txt"));
	CHECK(
	    files.EnumerateInMount(1, "") ==
	    std::vector<std::string>{"defs/a.txt", "defs/b.txt", "same/a.txt", "same/b.txt"});

	// The mount's own source may be a link: the directory it leads to is the mod's.
	FileSystem linked;
	linked.AddMount({.name = "mod", .source = scratch.Path("to-mod"), .confined = true});
	CHECK(Text(linked.Read("defs/b.txt")) == "mod");

	// A file by its whole path and by a way up, a directory, one whose name begins as the mod's does,
	// and by a link to a link. A file of the mount below at the path does not stand in for it.
	std::string path;
	SUBCASE("whole path")
	{
		path = "defs/out.txt";
		link(scratch.Path("outside/private.txt"), "defs/out.txt");
		scratch.Put("base/defs/out.txt", "base");
	}
	SUBCASE("way up")
	{
		path = "defs/out.txt";
		link("../../outside/private.txt", "defs/out.txt");
	}
	SUBCASE("directory")
	{
		path = "out/private.txt";
		link(scratch.Path("outside"), "out", true);
	}
	SUBCASE("a name that begins the same")
	{
		path = "out/private.txt";
		link("../mod-two", "out", true);
	}
	SUBCASE("link to a link")
	{
		path = "second.txt";
		link("../outside/private.txt", "first.txt");
		link("first.txt", "second.txt");
	}
	CAPTURE(path);
	CHECK_THROWS_WITH_AS((void)files.Find(path), doctest::Contains("leads out of"), std::runtime_error);
	CHECK_THROWS_WITH_AS((void)files.Read(path), doctest::Contains("leads out of"), std::runtime_error);
	CHECK_THROWS_AS((void)files.ReadRangeInMount(1, path, 0, 1), std::runtime_error);
	CHECK_THROWS_WITH_AS(
	    (void)files.EnumerateInMount(1, ""), doctest::Contains("leads out of"), std::runtime_error);
	CHECK(Text(files.Read("defs/a.txt")) == "mod");

	// Elsewhere it is followed.
	CHECK_NOTHROW((void)mounted(false).Read(path).value());
}


TEST_CASE("Vfs: a file system is moved, never copied, and reads and counts as it did after the move")
{
	static_assert(!std::is_copy_constructible_v<FileSystem> && !std::is_copy_assignable_v<FileSystem>);
	static_assert(std::is_nothrow_move_constructible_v<FileSystem>);
	const Scratch scratch;
	scratch.Put("base/a.txt", "base");
	FileSystem mounted = scratch.Mounted();
	const FileSystem moved = std::move(mounted);
	CHECK(Text(moved.Read("a.txt")) == "base");
	CHECK(moved.BytesRead() == 4);
}


TEST_CASE("Vfs: one mount's files are listed and read alone, whatever the others hold")
{
	const Scratch scratch;
	scratch.Put("base/defs/a.yaml", "base a");
	scratch.Put("base/defs/b.yaml", "base b");
	scratch.Put("mod/defs/b.yaml", "mod b");
	scratch.Put("mod/defs/sub/c.yaml", "mod c");
	const FileSystem fileSystem = scratch.Mounted();

	CHECK(
	    fileSystem.EnumerateInMount(0, "defs") ==
	    std::vector<std::string>{"defs/a.yaml", "defs/b.yaml"});
	CHECK(
	    fileSystem.EnumerateInMount(1, "") ==
	    std::vector<std::string>{"defs/b.yaml", "defs/sub/c.yaml"});
	CHECK(Text(fileSystem.ReadInMount(0, "defs/b.yaml")) == "base b");
	CHECK_FALSE(fileSystem.ReadInMount(1, "defs/a.yaml"));
	CHECK_THROWS_AS((void)fileSystem.EnumerateInMount(3, "defs"), std::out_of_range);
	CHECK_THROWS_AS((void)fileSystem.ReadInMount(3, "defs/a.yaml"), std::out_of_range);
}


TEST_CASE("Vfs: a range of a mount's file is read, and one past its end refused, naming it")
{
	const Scratch scratch;
	scratch.Put("base/pages.bin", "base pages");
	scratch.Put("mod/pages.bin", "0123456789");
	const FileSystem fileSystem = scratch.Mounted();

	const std::uint64_t before = fileSystem.BytesRead();
	CHECK(Text(fileSystem.ReadRangeInMount(1, "pages.bin", 2, 5)) == "23456");
	CHECK(fileSystem.BytesRead() - before == 5);
	CHECK(Text(fileSystem.ReadRangeInMount(1, "pages.bin", 0, 10)) == "0123456789");
	CHECK(fileSystem.ReadRangeInMount(1, "pages.bin", 10, 0)->empty());
	CHECK_FALSE(fileSystem.ReadRangeInMount(1, "missing.bin", 0, 0));
	CHECK_THROWS_AS((void)fileSystem.ReadRangeInMount(1, "../pages.bin", 0, 1), std::invalid_argument);

	// In one mount alone, whatever a mount above it holds.
	CHECK(Text(fileSystem.ReadRangeInMount(0, "pages.bin", 0, 4)) == "base");
	CHECK_FALSE(fileSystem.ReadRangeInMount(0, "missing.bin", 0, 0));
	REQUIRE(fileSystem.FindInMount(0, "pages.bin"));
	CHECK(fileSystem.FindInMount(0, "pages.bin")->size == 10);
	CHECK(fileSystem.FindInMount(0, "pages.bin")->mount == 0);
	CHECK_FALSE(fileSystem.FindInMount(0, "missing.bin"));
	CHECK_THROWS_AS(
	    (void)fileSystem.ReadRangeInMount(fileSystem.Mounts().size(), "pages.bin", 0, 1),
	    std::out_of_range);
	for (const auto &[offset, size] :
	     {std::pair<std::uint64_t, std::uint64_t>{8, 3},
	      {11, 0},
	      {1, ~std::uint64_t{0}},
	      {~std::uint64_t{0}, 2}})
	{
		CAPTURE(offset);
		CAPTURE(size);
		try
		{
			(void)fileSystem.ReadRangeInMount(1, "pages.bin", offset, size);
			FAIL("a range past the file's end was read");
		}
		catch (const std::runtime_error &error)
		{
			CHECK(std::string{error.what()}.find("pages.bin holds 10 bytes") != std::string::npos);
		}
	}
}


TEST_CASE("Vfs: a range of the file found is read from it alone, or not at all once it is replaced")
{
	const Scratch scratch;
	scratch.Put("base/song.bin", "base song!");
	scratch.Put("mod/song.bin", "0123456789");
	const FileSystem fileSystem = scratch.Mounted();
	const std::optional<Jettison::Vfs::FileInfo> found = fileSystem.Find("song.bin");
	REQUIRE(found);
	CHECK(Text(fileSystem.ReadRangeOf(*found, "song.bin", 2, 3)) == "234");

	// Replaced at the same size after it was found, as between a reader's check and its next read:
	// Read reads the replacement, and the range of the file found is no longer there.
	scratch.Put("mod/song.bin", "abcdefghij");
	std::filesystem::last_write_time(
	    scratch.Path("mod/song.bin"), found->time + std::chrono::seconds{1});
	CHECK(Text(fileSystem.Read("song.bin")) == "abcdefghij");
	CHECK_FALSE(fileSystem.ReadRangeOf(*found, "song.bin", 2, 3));

	// Removed from the mount above: Read falls through to the base's file, and the found one is
	// gone.
	const std::optional<Jettison::Vfs::FileInfo> replaced = fileSystem.Find("song.bin");
	REQUIRE(replaced);
	CHECK(Text(fileSystem.ReadRangeOf(*replaced, "song.bin", 0, 3)) == "abc");
	std::filesystem::remove(scratch.Path("mod/song.bin"));
	CHECK(Text(fileSystem.Read("song.bin")) == "base song!");
	CHECK_FALSE(fileSystem.ReadRangeOf(*replaced, "song.bin", 0, 4));

	Jettison::Vfs::FileInfo nowhere = *replaced;
	nowhere.mount = fileSystem.Mounts().size();
	CHECK_THROWS_AS((void)fileSystem.ReadRangeOf(nowhere, "song.bin", 0, 1), std::out_of_range);
}


TEST_CASE("Vfs: a loose file put in the place of the one found is not read, at its size and time")
{
	const Scratch scratch;
	scratch.Put("base/song.bin", "old!");
	const FileSystem fileSystem = scratch.Mounted();
	const std::optional<Jettison::Vfs::FileInfo> found = fileSystem.Find("song.bin");
	REQUIRE(found);

	// Renamed over it, as an editor saves: another inode.
	scratch.Put("new.bin", "new!");
	std::filesystem::last_write_time(scratch.Path("new.bin"), found->time);
	std::filesystem::rename(scratch.Path("new.bin"), scratch.Path("base/song.bin"));
	CHECK_FALSE(fileSystem.ReadRangeOf(*found, "song.bin", 0, 4));

	// Written in place and given its time back: the same inode, changed later.
	const std::optional<Jettison::Vfs::FileInfo> renamed = fileSystem.Find("song.bin");
	REQUIRE(renamed);
	CHECK(Text(fileSystem.ReadRangeOf(*renamed, "song.bin", 0, 4)) == "new!");
	scratch.Put("base/song.bin", "now!");
	std::filesystem::last_write_time(scratch.Path("base/song.bin"), renamed->time);
	CHECK_FALSE(fileSystem.ReadRangeOf(*renamed, "song.bin", 0, 4));
}


TEST_CASE("Vfs: a loose file found that has become a FIFO is refused, not waited on")
{
	const Scratch scratch;
	scratch.Put("base/song.bin", "old!");
	const FileSystem fileSystem = scratch.Mounted();
	const std::optional<Jettison::Vfs::FileInfo> found = fileSystem.Find("song.bin");
	REQUIRE(found);

	// No writer ever opens it: a blocking open would wait for one for ever.
	std::filesystem::remove(scratch.Path("base/song.bin"));
	REQUIRE(::mkfifo(scratch.Path("base/song.bin").c_str(), S_IRUSR | S_IWUSR) == 0);
	CHECK_FALSE(fileSystem.ReadRangeOf(*found, "song.bin", 0, 4));
	CHECK_FALSE(fileSystem.ReadRangeInMount(0, "song.bin", 0, 4));
	CHECK_FALSE(fileSystem.Find("song.bin"));
}


TEST_CASE(
    "Vfs: a loose file's time past 2262 is found, and one past the file clock's range held at its end")
{
	using namespace std::chrono;
	const Scratch scratch;
	scratch.Put("base/far.bin", "far");
	const FileSystem fileSystem = scratch.Mounted();
	const std::filesystem::path path = scratch.Path("base/far.bin");
	const auto stamped = [&](sys_seconds time)
	{
		const timespec times[2]{{0, UTIME_OMIT}, {time.time_since_epoch().count(), 0}};
		REQUIRE(::utimensat(AT_FDCWD, path.c_str(), times, 0) == 0);
		struct stat status{};
		REQUIRE(::stat(path.c_str(), &status) == 0);
		return status.st_mtim.tv_sec == time.time_since_epoch().count();
	};

	// 2400: past what nanoseconds from 1970 hold, within what the file clock does.
	REQUIRE(stamped(sys_days{2400y / January / 1}));
	const std::optional<Jettison::Vfs::FileInfo> found = fileSystem.Find("far.bin");
	REQUIRE(found);
	CHECK(file_clock::to_sys(time_point_cast<seconds>(found->time)) == sys_days{2400y / January / 1});

	// Past either end of the file clock, where the file system holds such a time (tmpfs does, ext4
	// does not): its end.
	if (stamped(sys_days{2500y / January / 1}))
		CHECK(fileSystem.Find("far.bin")->time == std::filesystem::file_time_type::max());
	else
		MESSAGE("this file system holds no time past 2466");
	if (stamped(sys_days{1800y / January / 1}))
		CHECK(fileSystem.Find("far.bin")->time == std::filesystem::file_time_type::min());
	else
		MESSAGE("this file system holds no time before 1882");
}


TEST_CASE("Vfs: an invalid path throws rather than reading as absent")
{
	const Scratch scratch;
	scratch.Put("secret.txt", "outside every mount");
	const FileSystem fileSystem = scratch.Mounted();
	CHECK_THROWS_AS((void)fileSystem.Exists("../secret.txt"), std::invalid_argument);
	CHECK_THROWS_AS((void)fileSystem.Read("../secret.txt"), std::invalid_argument);
	CHECK_THROWS_AS((void)fileSystem.Find("/etc/passwd"), std::invalid_argument);
	CHECK_THROWS_AS((void)fileSystem.ReadLayers("/etc/passwd"), std::invalid_argument);
	CHECK_THROWS_AS(fileSystem.Write("../secret.txt", Bytes("x")), std::invalid_argument);
	CHECK_THROWS_AS((void)fileSystem.Enumerate("models/"), std::invalid_argument);
}


TEST_CASE("Vfs: every mount's file at a path is read as a layer, the bottom mount's first")
{
	const Scratch scratch;
	scratch.Put("base/defs/goods/beer.yaml", "base beer");
	scratch.Put("mod/defs/goods/beer.yaml", "mod beer");
	scratch.Put("mod/defs/goods/wine.yaml", "mod wine");
	FileSystem fileSystem = scratch.Mounted();
	fileSystem.Write("defs/goods/beer.yaml", Bytes("user beer"));

	const std::vector<Jettison::Vfs::Layer> beer = fileSystem.ReadLayers("defs/goods/beer.yaml");
	REQUIRE(beer.size() == 3);
	CHECK(beer[0].mount == 0);
	CHECK(Text(beer[0].bytes) == "base beer");
	CHECK(beer[1].mount == 1);
	CHECK(Text(beer[1].bytes) == "mod beer");
	CHECK(beer[2].mount == 2);
	CHECK(Text(beer[2].bytes) == "user beer");
	const std::vector<Jettison::Vfs::Layer> wine = fileSystem.ReadLayers("defs/goods/wine.yaml");
	REQUIRE(wine.size() == 1);
	CHECK(wine[0].mount == 1);
	CHECK(fileSystem.ReadLayers("defs/goods/mead.yaml").empty());
}


TEST_CASE("Vfs: a patched file is the topmost whole file and the patches over it, in mount order")
{
	const Scratch scratch;
	scratch.Put("base/defs/ship.yaml", "base ship");
	scratch.Put("base/defs/ship.patch.yaml", "base patch");
	scratch.Put("mod/defs/ship.patch.yaml", "mod patch");
	scratch.Put("base/defs/ore.yaml", "base ore");
	scratch.Put("mod/defs/ore.yaml", "mod ore");
	scratch.Put("base/defs/ore.patch.yaml", "patch below the mod's ore");
	scratch.Put("mod/defs/ghost.patch.yaml", "patches nothing");
	scratch.Put("base/defs/only.yaml", "only");
	FileSystem fileSystem = scratch.Mounted();

	// A mount's patch goes over its own whole file, then the later mounts' patches.
	std::optional<Jettison::Vfs::PatchedFile> ship = fileSystem.ReadPatched("defs/ship.yaml");
	REQUIRE(ship.has_value());
	REQUIRE(ship->layers.size() == 3);
	CHECK(Text(ship->layers[0].bytes) == "base ship");
	CHECK_FALSE(ship->layers[0].patch);
	CHECK(Text(ship->layers[1].bytes) == "base patch");
	CHECK(Text(ship->layers[2].bytes) == "mod patch");
	CHECK(ship->layers[2].patch);
	CHECK(ship->layers[2].name == "defs/ship.patch.yaml in 'mod'");
	CHECK_FALSE(ship->replaced);

	// A whole file in a later mount replaces the whole file below it and the patches there.
	std::optional<Jettison::Vfs::PatchedFile> ore = fileSystem.ReadPatched("defs/ore.yaml");
	REQUIRE(ore.has_value());
	REQUIRE(ore->layers.size() == 1);
	CHECK(Text(ore->layers[0].bytes) == "mod ore");
	CHECK(ore->replaced);

	// What is below it is looked for, not read: here it could not be.
	std::filesystem::permissions(scratch.Path("base/defs/ore.yaml"), std::filesystem::perms::none);
	const std::uint64_t read = fileSystem.BytesRead();
	ore = fileSystem.ReadPatched("defs/ore.yaml");
	CHECK(fileSystem.BytesRead() - read == std::string_view{"mod ore"}.size());
	CHECK(ore->replaced);

	CHECK_FALSE(fileSystem.ReadPatched("defs/only.yaml")->replaced);
	CHECK_FALSE(fileSystem.ReadPatched("defs/none.yaml").has_value());
	CHECK_THROWS_WITH_AS(
	    (void)fileSystem.ReadPatched("defs/ghost.yaml"),
	    doctest::Contains("defs/ghost.patch.yaml patches a file that no mount has a whole file for"),
	    std::runtime_error);
}


TEST_CASE("Vfs: a patch is named for its file, before the extension")
{
	CHECK(FileSystem::PatchPath("defs/ship.yaml") == "defs/ship.patch.yaml");
	CHECK(FileSystem::PatchPath("ui/panel.rcss") == "ui/panel.patch.rcss");
	CHECK(FileSystem::PatchPath("a.b/c.d.yaml") == "a.b/c.d.patch.yaml");
	CHECK_THROWS_AS((void)FileSystem::PatchPath("defs/ship"), std::invalid_argument);
	CHECK_THROWS_AS((void)FileSystem::PatchPath("a.b/ship"), std::invalid_argument);
	CHECK_THROWS_AS((void)FileSystem::PatchPath(".yaml"), std::invalid_argument);
	CHECK_THROWS_AS((void)FileSystem::PatchPath("../x.yaml"), std::invalid_argument);
}


TEST_CASE("Vfs: writes go to the user mount, replace a file whole, and shadow the base")
{
	const Scratch scratch;
	scratch.Put("base/settings.yaml", "base settings");
	const FileSystem fileSystem = scratch.Mounted();

	fileSystem.Write("settings.yaml", Bytes("user settings"));
	CHECK(Text(fileSystem.Read("settings.yaml")) == "user settings");
	CHECK(fileSystem.Find("settings.yaml")->mount == 2);

	// Directories are made as needed, and a second write replaces the first.
	fileSystem.Write("saves/slot1.bin", Bytes("first, and longer"));
	fileSystem.Write("saves/slot1.bin", Bytes("second"));
	CHECK(Text(fileSystem.Read("saves/slot1.bin")) == "second");
	CHECK_FALSE(std::filesystem::exists(scratch.Path("user/saves/slot1.bin:partial")));

	// The base file is untouched.
	CHECK(Jettison::Core::ReadTextFile(scratch.Path("base/settings.yaml")) == "base settings");
}


TEST_CASE("Vfs: enumeration lists every file under a directory once, sorted, across mounts")
{
	const Scratch scratch;
	scratch.Put("base/defs/ships/hauler.yaml", "");
	scratch.Put("base/defs/ships/fighter.yaml", "");
	scratch.Put("base/defs/goods.yaml", "");
	scratch.Put("mod/defs/ships/hauler.yaml", "");
	scratch.Put("mod/defs/ships/racer.yaml", "");
	scratch.Put("mod/other/readme.txt", "");
	FileSystem fileSystem = scratch.Mounted();
	fileSystem.Write("defs/ships/custom.yaml", Bytes(""));

	// An interrupted write leaves a partial file, which is not listed.
	scratch.Put("user/defs/ships/broken.yaml:partial", "");

	CHECK(
	    fileSystem.Enumerate("defs") == std::vector<std::string>{
	                                        "defs/goods.yaml", "defs/ships/custom.yaml",
	                                        "defs/ships/fighter.yaml", "defs/ships/hauler.yaml",
	                                        "defs/ships/racer.yaml"});
	CHECK(fileSystem.Enumerate("defs/ships").size() == 4);
	CHECK(fileSystem.Enumerate("").size() == 6);
	CHECK(fileSystem.Enumerate("nowhere").empty());
	CHECK_FALSE(fileSystem.Exists("defs/ships/broken.yaml"));
}


TEST_CASE("Vfs: mounts are checked as they are added")
{
	const Scratch scratch;
	FileSystem fileSystem;
	CHECK_THROWS_AS(fileSystem.AddMount({"", scratch.Path("base"), false}), std::invalid_argument);
	CHECK_THROWS_AS(
	    fileSystem.AddMount({"missing", scratch.Path("missing"), false}), std::runtime_error);

	// A file mounts as a pack, and one that is not a pack is refused, naming the mount.
	scratch.Put("notes.txt", "not a pack");
	CHECK_THROWS_WITH_AS(
	    fileSystem.AddMount({"notes", scratch.Path("notes.txt"), false}),
	    doctest::Contains("the mount 'notes' cannot be read"), std::runtime_error);
	CHECK(fileSystem.Mounts().empty());

	fileSystem.AddMount({"base", scratch.Path("base"), false});
	CHECK_THROWS_AS(fileSystem.AddMount({"base", scratch.Path("mod"), false}), std::invalid_argument);

	// No writable mount yet.
	CHECK_THROWS_AS(fileSystem.Write("save.bin", Bytes("x")), std::logic_error);

	// The writable mount is created, and nothing is mounted after it.
	fileSystem.AddMount({"user", scratch.Path("user/nested"), true});
	CHECK(std::filesystem::is_directory(scratch.Path("user/nested")));
	CHECK_THROWS_WITH_AS(
	    fileSystem.AddMount({"late", scratch.Path("mod"), false}),
	    doctest::Contains("after the writable mount 'user'"), std::invalid_argument);
	REQUIRE(fileSystem.Mounts().size() == 2);
	CHECK(fileSystem.Mounts()[1].source.is_absolute());
}
