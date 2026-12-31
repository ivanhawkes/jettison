#include <jettison/core/Bytes.h>
#include <jettison/test/LogCapture.h>
#include <jettison/vfs/FileSystem.h>
#include <jettison/vfs/Pack.h>

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <fstream>
#include <future>
#include <limits>
#include <new>
#include <optional>
#include <stdexcept>
#include <string>
#include <sys/stat.h>
#include <thread>
#include <utility>
#include <vector>

#include <jettison/core/File.h>
#include <jettison/core/Log.h>
#include <jettison/test/Scratch.h>

// A sanitiser's runtime defines operator new itself, so the allocations are counted (the operator
// new at the end) only without one.
#if defined(__has_feature)
#if !__has_feature(address_sanitizer) && !__has_feature(thread_sanitizer)
#define JETTISON_PACK_TESTS_COUNT_ALLOCATIONS
#endif
#elif !defined(__SANITIZE_ADDRESS__) && !defined(__SANITIZE_THREAD__)
#define JETTISON_PACK_TESTS_COUNT_ALLOCATIONS
#endif

using Jettison::Vfs::FileSystem;
using Jettison::Vfs::MakePackSigningKey;
using Jettison::Vfs::PackKeyText;
using Jettison::Vfs::PackOptions;
using Jettison::Vfs::PackSigningKey;
using Jettison::Vfs::PackSummary;
using Jettison::Vfs::ParsePackKey;
using Jettison::Vfs::WritePack;

namespace
{
struct Scratch : Jettison::Test::Scratch
{
	Scratch() : Jettison::Test::Scratch{"pack-tests"}
	{
		std::filesystem::create_directories(Path("assets"));
	}


	std::string Contents(const std::string &name) const
	{
		return Jettison::Core::ReadTextFile(Path(name));
	}
};


std::string Text(const std::optional<std::vector<std::byte>> &bytes)
{
	REQUIRE(bytes.has_value());
	return std::string{Jettison::Core::AsText(*bytes)};
}


// The names in a directory, sorted.
std::vector<std::string> Entries(const std::filesystem::path &directory)
{
	std::vector<std::string> names;
	for (const auto &entry : std::filesystem::directory_iterator{directory})
		names.push_back(entry.path().filename().string());
	std::ranges::sort(names);
	return names;
}


// The allocations of at least gCountFrom bytes since it was set: how many buffers of a size a read
// makes, which tells the one it returns from a copy of it.
std::atomic<std::size_t> gCountFrom{std::numeric_limits<std::size_t>::max()};
std::atomic<std::size_t> gCounted{0};


template <typename Read> std::size_t BuffersOfAtLeast(std::size_t size, Read read)
{
	gCounted = 0;
	gCountFrom = size;
	read();
	gCountFrom = std::numeric_limits<std::size_t>::max();
	return gCounted;
}


// Text that compresses, and bytes that do not: a generator's output, the same every run.
std::string Repetitive(std::size_t size)
{
	std::string text;
	while (text.size() < size)
		text += "goods:\n  - {good: beer, stock: 55, production: 2, consumption: 1, target: 40}\n";
	text.resize(size);
	return text;
}


std::string Noise(std::size_t size)
{
	std::string bytes(size, '\0');
	std::uint64_t state = 0x9e3779b97f4a7c15ULL;
	for (char &byte : bytes)
	{
		state ^= state << 13;
		state ^= state >> 7;
		state ^= state << 17;
		byte = static_cast<char>(state & 0xff);
	}
	return bytes;
}


void PutBase(const Scratch &scratch)
{
	scratch.Put("assets/defs/goods/beer.yaml", Repetitive(4096));
	scratch.Put("assets/textures/noise.ktx2", Noise(8192));
	scratch.Put("assets/empty.txt", "");
	scratch.Put("assets/defs/ships/military/corvette.yaml", "version: 1\n");

	// A sibling whose name begins as the directory's does, which a listing of defs must leave out.
	scratch.Put("assets/defs2/other.yaml", "other");
}
} // namespace


TEST_CASE("Pack: a packed directory reads as the directory does")
{
	const Scratch scratch;
	PutBase(scratch);
	const PackSummary summary = WritePack(scratch.Path("assets"), scratch.Path("base.pack"));
	CHECK(summary.files == 5);
	CHECK(summary.skipped.empty());
	CHECK(summary.packedBytes == std::filesystem::file_size(scratch.Path("base.pack")));
	CHECK(summary.bytes == 4096 + 8192 + 11 + 5);

	FileSystem loose;
	loose.AddMount({"base", scratch.Path("assets")});
	FileSystem packed;
	packed.AddMount({"base", scratch.Path("base.pack")});

	for (const std::string directory : {"", "defs", "defs/ships", "textures", "nowhere"})
	{
		CAPTURE(directory);
		CHECK(packed.Enumerate(directory) == loose.Enumerate(directory));
	}
	CHECK(
	    packed.Enumerate("defs") ==
	    std::vector<std::string>{"defs/goods/beer.yaml", "defs/ships/military/corvette.yaml"});
	for (const std::string &path : loose.Enumerate(""))
	{
		CAPTURE(path);
		CHECK(Text(packed.Read(path)) == Text(loose.Read(path)));
		REQUIRE(packed.Find(path));
		CHECK(packed.Find(path)->size == loose.Find(path)->size);
	}
	CHECK(packed.Exists("defs/goods/beer.yaml"));
	CHECK_FALSE(packed.Exists("defs/goods"));
	CHECK_FALSE(packed.Read("defs/goods/wine.yaml"));
	CHECK(packed.Read("empty.txt")->empty());
	CHECK_THROWS_AS((void)packed.Read("../base.pack"), std::invalid_argument);
}


TEST_CASE("Pack: a range of a stored or a compressed file reads as the loose file's does")
{
	const Scratch scratch;
	PutBase(scratch);
	WritePack(scratch.Path("assets"), scratch.Path("base.pack"));
	FileSystem loose;
	loose.AddMount({"base", scratch.Path("assets")});
	FileSystem packed;
	packed.AddMount({"base", scratch.Path("base.pack")});

	// The noise is stored, the text compressed; each range as the loose file has it.
	for (const std::string path : {"textures/noise.ktx2", "defs/goods/beer.yaml"})
		for (const auto &[offset, size] :
		     {std::pair<std::uint64_t, std::uint64_t>{0, 1}, {100, 1000}, {4000, 96}, {4096, 0}})
		{
			CAPTURE(path);
			CAPTURE(offset);
			CHECK(
			    Text(packed.ReadRangeInMount(0, path, offset, size)) ==
			    Text(loose.ReadRangeInMount(0, path, offset, size)));
		}
	CHECK_FALSE(packed.ReadRangeInMount(0, "defs/goods/wine.yaml", 0, 0));

	// Past a file's end, though not past the pack's: the next file's bytes are not read.
	for (const std::string path : {"textures/noise.ktx2", "defs/goods/beer.yaml"})
	{
		CAPTURE(path);
		const std::uint64_t size = packed.Find(path)->size;
		CHECK_THROWS_WITH_AS(
		    (void)packed.ReadRangeInMount(0, path, size - 1, 2),
		    doctest::Contains(path + " in the pack " + scratch.Path("base.pack").string()),
		    std::runtime_error);
		CHECK_THROWS_AS(
		    (void)packed.ReadRangeInMount(0, path, ~std::uint64_t{0}, 2), std::runtime_error);
	}
}


TEST_CASE("Pack: a file is compressed where that pays and stored where it does not")
{
	const Scratch scratch;
	PutBase(scratch);
	const PackSummary summary = WritePack(scratch.Path("assets"), scratch.Path("base.pack"));

	// The text alone: the noise does not shrink, and the small files are too small to.
	CHECK(summary.compressed == 1);
	CHECK(summary.packedBytes < summary.bytes);
	FileSystem packed;
	packed.AddMount({"base", scratch.Path("base.pack")});
	CHECK(packed.Find("defs/goods/beer.yaml")->compressed);
	CHECK_FALSE(packed.Find("textures/noise.ktx2")->compressed);

	// The same files give the same bytes.
	WritePack(scratch.Path("assets"), scratch.Path("again.pack"));
	CHECK(scratch.Contents("base.pack") == scratch.Contents("again.pack"));
	CHECK(Entries(scratch.Path(".")) == std::vector<std::string>{"again.pack", "assets", "base.pack"});

	CHECK_THROWS_AS(
	    WritePack(scratch.Path("assets"), scratch.Path("bad.pack"), {.level = 0, .paths = {}}),
	    std::invalid_argument);
	CHECK_THROWS_AS(
	    WritePack(scratch.Path("assets"), scratch.Path("bad.pack"), {.level = 23, .paths = {}}),
	    std::invalid_argument);
	CHECK_THROWS_AS(WritePack(scratch.Path("missing"), scratch.Path("bad.pack")), std::runtime_error);
}


TEST_CASE("Pack: a file read in ranges is stored as it is, however well it would compress")
{
	const Scratch scratch;
	scratch.Put("assets/models/rock.meshlets", std::string(4096, 'a'));
	scratch.Put("assets/models/rock.yaml", std::string(4096, 'a'));
	scratch.Put("assets/audio/hum.wav", std::string(4096, 'a'));
	scratch.Put("assets/audio/hum.flac", std::string(4096, 'a'));
	scratch.Put("assets/audio/hum.mp3", std::string(4096, 'a'));
	scratch.Put("assets/audio/hum.ogg", std::string(4096, 'a'));
	scratch.Put("assets/textures/rock.ktx2", std::string(4096, 'a'));
	const PackSummary summary = WritePack(scratch.Path("assets"), scratch.Path("base.pack"));
	CHECK(summary.files == 7);
	CHECK(summary.compressed == 1);
}


TEST_CASE("Pack: a file no virtual path could name is left out and reported")
{
	const Scratch scratch;
	scratch.Put("assets/good.yaml", "good");
	scratch.Put("assets/saves/slot:partial", "half a save");
	const PackSummary summary = WritePack(scratch.Path("assets"), scratch.Path("base.pack"));
	CHECK(summary.files == 1);
	CHECK(summary.skipped == std::vector<std::string>{"saves/slot:partial"});
}


TEST_CASE("Pack: a pack that cannot be written leaves nothing behind it, and the old pack as it was")
{
	const Scratch scratch;
	PutBase(scratch);
	WritePack(scratch.Path("assets"), scratch.Path("base.pack"));
	const std::string before = scratch.Contents("base.pack");
	scratch.Put("assets/locked.yaml", "locked");
	std::filesystem::permissions(scratch.Path("assets/locked.yaml"), std::filesystem::perms::none);

	// Root reads it anyway, and the case is not made.
	if (std::ifstream{scratch.Path("assets/locked.yaml")})
		return;

	CHECK_THROWS_AS(WritePack(scratch.Path("assets"), scratch.Path("base.pack")), std::runtime_error);
	CHECK(Entries(scratch.Path(".")) == std::vector<std::string>{"assets", "base.pack"});
	CHECK(scratch.Contents("base.pack") == before);
}


TEST_CASE("Pack: each writer of a pack has a file of its own, and touches no other")
{
	const Scratch scratch;
	PutBase(scratch);
	scratch.Put("base.pack.partial", "someone else's");
	std::array<std::string, 2> problems;
	{
		std::vector<std::jthread> writers;
		writers.reserve(problems.size());
		for (std::string &problem : problems)
			writers.emplace_back(
			    [&]
			    {
				    try
				    {
					    for (int time = 0; time < 50; ++time)
						    WritePack(scratch.Path("assets"), scratch.Path("base.pack"));
				    }
				    catch (const std::exception &error)
				    {
					    problem = error.what();
				    }
			    });
	}
	CHECK(problems == std::array<std::string, 2>{});
	CHECK(
	    Entries(scratch.Path(".")) ==
	    std::vector<std::string>{"assets", "base.pack", "base.pack.partial"});
	CHECK(scratch.Contents("base.pack.partial") == "someone else's");
	WritePack(scratch.Path("assets"), scratch.Path("alone.pack"));
	CHECK(scratch.Contents("base.pack") == scratch.Contents("alone.pack"));
}


TEST_CASE("Pack: a pack is not written into what it packs, which the next would hold")
{
	const Scratch scratch;
	PutBase(scratch);
	const auto refused = [&](const char *pack, std::vector<std::string> paths)
	{
		CAPTURE(pack);
		CHECK_THROWS_WITH_AS(
		    WritePack(
		        scratch.Path("assets"), scratch.Path(pack), {.level = 19, .paths = std::move(paths)}),
		    doctest::Contains("beside"), std::runtime_error);
	};
	std::filesystem::create_directory_symlink(scratch.Path("assets"), scratch.Path("alias"));
	refused("assets/self.pack", {});
	refused("assets/new/self.pack", {});
	refused("alias/self.pack", {});
	refused("assets/defs/self.pack", {"defs"});
	scratch.Put("assets/old.pack", "an older one");
	refused("assets/old.pack", {"defs", "old.pack"});
	CHECK(scratch.Contents("assets/old.pack") == "an older one");
	CHECK_FALSE(std::filesystem::exists(scratch.Path("assets/new")));

	// Beside the directories packed, under the root they share, is not in them.
	CHECK_NOTHROW(WritePack(
	    scratch.Path("assets"), scratch.Path("assets/out.pack"), {.level = 19, .paths = {"defs"}}));
}


TEST_CASE("Pack: a signed pack never holds the key it is signed with, nor is written over it")
{
	const Scratch scratch;
	PutBase(scratch);
	const PackSigningKey signer = MakePackSigningKey();
	const std::string key = PackKeyText(signer.seed) + "\n";
	const auto refused = [&](const char *pack, std::vector<std::string> paths, const char *named)
	{
		CAPTURE(named);
		CHECK_THROWS_WITH_AS(
		    WritePack(
		        scratch.Path("assets"), scratch.Path(pack),
		        {.level = 1, .paths = std::move(paths), .signer = signer}),
		    doctest::Contains(named), std::runtime_error);
	};

	// Kept in the mod: by its own name, a copy of it, and through a link.
	scratch.Put("assets/tools/my.key", key);
	refused("mod.pack", {}, "my.key");
	refused("mod.pack", {"tools/my.key"}, "my.key");
	CHECK_NOTHROW(WritePack(
	    scratch.Path("assets"), scratch.Path("mod.pack"),
	    {.level = 1, .paths = {"defs"}, .signer = signer}));
	const std::string before = scratch.Contents("mod.pack");
	std::filesystem::rename(scratch.Path("assets/tools/my.key"), scratch.Path("my.key"));
	std::filesystem::create_symlink(scratch.Path("my.key"), scratch.Path("assets/linked.txt"));
	refused("mod.pack", {}, "linked.txt");
	CHECK(scratch.Contents("mod.pack") == before);
	std::filesystem::remove(scratch.Path("assets/linked.txt"));

	refused("my.key", {}, "my.key");
	CHECK(scratch.Contents("my.key") == key);
	CHECK_NOTHROW(WritePack(
	    scratch.Path("assets"), scratch.Path("mod.pack"), {.level = 1, .paths = {}, .signer = signer}));
}


TEST_CASE("Pack: a file that cannot be looked up is an error, not a file left out")
{
	const Scratch scratch;
	PutBase(scratch);
	scratch.Put("locked/a.yaml", "a");
	std::filesystem::create_symlink(scratch.Path("locked/a.yaml"), scratch.Path("assets/link.yaml"));
	std::filesystem::create_symlink(scratch.Path("nowhere"), scratch.Path("assets/dangling.yaml"));
	const std::size_t files = WritePack(scratch.Path("assets"), scratch.Path("base.pack")).files;
	std::filesystem::permissions(scratch.Path("locked"), std::filesystem::perms::none);

	// Root looks it up anyway, and the case is not made.
	std::error_code error;
	if (!std::filesystem::exists(scratch.Path("locked/a.yaml"), error))
		CHECK_THROWS_WITH_AS(
		    WritePack(scratch.Path("assets"), scratch.Path("base.pack")),
		    doctest::Contains("link.yaml"), std::runtime_error);
	std::filesystem::permissions(scratch.Path("locked"), std::filesystem::perms::owner_all);
	CHECK(WritePack(scratch.Path("assets"), scratch.Path("base.pack")).files == files);
}


TEST_CASE("Pack: the directories and files named are packed, each file once, and nothing beside them")
{
	const Scratch scratch;
	PutBase(scratch);
	scratch.Put("assets/CMakeFiles/rules.ninja", "the build system's");
	scratch.Put("assets/mod.yaml", "version: 1\n");
	const PackSummary summary = WritePack(
	    scratch.Path("assets"), scratch.Path("base.pack"),
	    {.level = 19, .paths = {"defs", "textures", "defs/ships", "mod.yaml", "defs/goods/beer.yaml"}});
	CHECK(summary.files == 4);
	FileSystem packed;
	packed.AddMount({"base", scratch.Path("base.pack")});
	CHECK(
	    packed.Enumerate("") == std::vector<std::string>{
	                                "defs/goods/beer.yaml", "defs/ships/military/corvette.yaml",
	                                "mod.yaml", "textures/noise.ktx2"});

	CHECK_THROWS_AS(
	    WritePack(
	        scratch.Path("assets"), scratch.Path("bad.pack"), {.level = 19, .paths = {"../assets"}}),
	    std::invalid_argument);
	CHECK_THROWS_AS(
	    WritePack(scratch.Path("assets"), scratch.Path("bad.pack"), {.level = 19, .paths = {"sounds"}}),
	    std::runtime_error);
}


TEST_CASE("Pack: an empty directory packs to a pack with nothing in it")
{
	const Scratch scratch;
	WritePack(scratch.Path("assets"), scratch.Path("base.pack"));
	FileSystem packed;
	packed.AddMount({"base", scratch.Path("base.pack")});
	CHECK(packed.Enumerate("").empty());
}


TEST_CASE("Pack: packs and directories layer as mounts, path by path")
{
	const Scratch scratch;
	PutBase(scratch);
	WritePack(scratch.Path("assets"), scratch.Path("base.pack"));
	scratch.Put("mod/defs/goods/beer.yaml", "a mod's beer");
	scratch.Put("mod/defs/goods/wine.yaml", "a mod's wine");
	scratch.Put("dlc/defs/goods/wine.yaml", "the dlc's wine");
	WritePack(scratch.Path("dlc"), scratch.Path("dlc.pack"));

	FileSystem files;
	files.AddMount({"base", scratch.Path("base.pack")});
	files.AddMount({"dlc", scratch.Path("dlc.pack")});
	files.AddMount({"mod", scratch.Path("mod")});
	files.AddMount({"user", scratch.Path("user"), true});

	CHECK(Text(files.Read("defs/goods/beer.yaml")) == "a mod's beer");
	CHECK(files.Find("defs/goods/beer.yaml")->mount == 2);
	CHECK(files.Find("defs/ships/military/corvette.yaml")->mount == 0);
	const std::vector<Jettison::Vfs::Layer> wine = files.ReadLayers("defs/goods/wine.yaml");
	REQUIRE(wine.size() == 2);
	CHECK(wine[0].mount == 1);
	CHECK(Text(wine[0].bytes) == "the dlc's wine");
	CHECK(wine[1].mount == 2);
	CHECK(
	    files.Enumerate("defs/goods") ==
	    std::vector<std::string>{"defs/goods/beer.yaml", "defs/goods/wine.yaml"});

	// A pack is read-only: a writable mount is a directory.
	FileSystem writable;
	CHECK_THROWS_AS(writable.AddMount({"user", scratch.Path("base.pack"), true}), std::runtime_error);
}


TEST_CASE("Pack: every prefix of a pack is refused as it is mounted")
{
	const Scratch scratch;
	PutBase(scratch);
	WritePack(scratch.Path("assets"), scratch.Path("base.pack"));
	const std::string whole = scratch.Contents("base.pack");
	for (std::size_t size = 0; size < whole.size(); ++size)
	{
		CAPTURE(size);
		scratch.Put("cut.pack", whole.substr(0, size));
		FileSystem files;
		CHECK_THROWS_AS(files.AddMount({"cut", scratch.Path("cut.pack")}), std::runtime_error);
	}
}


TEST_CASE("Pack: a damaged pack is refused, saying what is wrong")
{
	const Scratch scratch;
	PutBase(scratch);
	WritePack(scratch.Path("assets"), scratch.Path("base.pack"));
	const std::string whole = scratch.Contents("base.pack");
	const auto refused = [&scratch](const std::string &bytes, const char *problem)
	{
		CAPTURE(problem);
		scratch.Put("damaged.pack", bytes);
		FileSystem files;
		CHECK_THROWS_WITH_AS(
		    files.AddMount({"damaged", scratch.Path("damaged.pack")}), doctest::Contains(problem),
		    std::runtime_error);
	};

	std::string magic = whole;
	magic[0] = 'X';
	refused(magic, "does not begin as a pack does");
	std::string layout = whole;
	layout[8] = '\x02';
	refused(layout, "its layout is 2");

	// The index's first path, "defs/goods/beer.yaml", given a segment no virtual path has.
	std::string path = whole;
	path.replace(path.find("defs/goods/beer.yaml"), 4, "..//");
	refused(path, "not a virtual path");

	// Its second, "defs/ships/military/corvette.yaml", made to sort before the first.
	std::string order = whole;
	order[order.find("defs/ships/military")] = 'a';
	refused(order, "not sorted by path");
}


TEST_CASE("Pack: a file claiming more bytes than its stored bytes can hold is refused as it is mounted")
{
	const Scratch scratch;
	PutBase(scratch);
	WritePack(scratch.Path("assets"), scratch.Path("base.pack"));
	std::string bytes = scratch.Contents("base.pack");

	// The index's record of the compressed "defs/goods/beer.yaml": its path, then its method, offset
	// and stored size, then its size, set to a terabyte.
	const std::string path = "defs/goods/beer.yaml";
	const std::size_t size = bytes.rfind(path) + path.size() + 1 + 8 + 8;
	for (std::size_t byte = 0; byte < 8; ++byte)
		bytes[size + byte] = byte == 5 ? '\x01' : '\0';
	scratch.Put("claiming.pack", bytes);

	FileSystem files;
	CHECK_THROWS_WITH_AS(
	    files.AddMount({"claiming", scratch.Path("claiming.pack")}),
	    doctest::Contains("'defs/goods/beer.yaml' claims 1099511627776 bytes"), std::runtime_error);
}


TEST_CASE("Pack: a damaged file in a pack is caught as it is read")
{
	const Scratch scratch;
	PutBase(scratch);
	WritePack(scratch.Path("assets"), scratch.Path("base.pack"));
	std::string bytes = scratch.Contents("base.pack");

	// The compressed text is the first file's bytes, straight after the 32-byte header; one in its
	// middle changed fails its checksum, or its decoding.
	bytes[32 + 14] = static_cast<char>(bytes[32 + 14] ^ 0x5a);
	scratch.Put("damaged.pack", bytes);

	FileSystem files;
	files.AddMount({"damaged", scratch.Path("damaged.pack")});
	CHECK_THROWS_WITH_AS(
	    (void)files.Read("defs/goods/beer.yaml"), doctest::Contains("defs/goods/beer.yaml"),
	    std::runtime_error);

	// The rest still read.
	CHECK(Text(files.Read("defs/ships/military/corvette.yaml")) == "version: 1\n");
}


TEST_CASE("Pack: a pack replaced on the disk is read as it was mounted until the file system refreshes")
{
	const Scratch scratch;
	scratch.Put("assets/note.txt", "first");
	WritePack(scratch.Path("assets"), scratch.Path("base.pack"));
	FileSystem files;
	files.AddMount({"base", scratch.Path("base.pack")});

	scratch.Put("assets/note.txt", "second, and at another size");
	scratch.Put("assets/aaa-first.txt", "moves every offset");
	WritePack(scratch.Path("assets"), scratch.Path("base.pack"));
	CHECK(Text(files.Read("note.txt")) == "first");
	CHECK_FALSE(files.Exists("aaa-first.txt"));
	const auto before = files.Find("note.txt");

	// Refreshed, the new pack is read, and its files' info shows the change.
	Jettison::Core::SetLogLevel("resource", Jettison::Core::Severity::Debug);
	const Jettison::Test::LogCapture said{"resource", Jettison::Core::Severity::Debug};
	files.Refresh();
	CHECK(
	    said.Messages() ==
	    std::vector<std::string>{std::format("'{}' reloaded", scratch.Path("base.pack").string())});
	Jettison::Core::ResetLogLevel("resource");
	CHECK(Text(files.Read("note.txt")) == "second, and at another size");
	CHECK(files.Exists("aaa-first.txt"));
	CHECK(files.Find("note.txt") != before);
}


TEST_CASE("Pack: a reader on another thread is answered while a Refresh opens the new pack")
{
	const Scratch scratch;
	scratch.Put("assets/note.txt", "first");
	WritePack(scratch.Path("assets"), scratch.Path("base.pack"));
	FileSystem files;
	files.AddMount({"base", scratch.Path("base.pack")});
	scratch.Put("assets/note.txt", "second");
	WritePack(scratch.Path("assets"), scratch.Path("base.pack"));

	// Asked as the Refresh logs the pack it opened, before the Refresh has returned.
	std::thread reader;
	bool answered = false;
	const Jettison::Core::LogCallbackId id = Jettison::Core::AddLogCallback(
	    [&](const Jettison::Core::LogRecord &)
	    {
		    if (reader.joinable())
			    return;
		    std::promise<void> done;
		    std::future<void> found = done.get_future();
		    reader = std::thread{[&files, done = std::move(done)]() mutable
		                         {
			                         (void)files.Find("note.txt");
			                         done.set_value();
		                         }};
		    answered = found.wait_for(std::chrono::seconds{2}) == std::future_status::ready;
	    });
	Jettison::Core::SetLogLevel("resource", Jettison::Core::Severity::Debug);
	files.Refresh();
	Jettison::Core::ResetLogLevel("resource");
	Jettison::Core::RemoveLogCallback(id);
	REQUIRE(reader.joinable());
	reader.join();
	CHECK(answered);
}


TEST_CASE("Pack: readers on two threads read one version of a file whole as the pack is replaced")
{
	const Scratch scratch;

	// The version's letter, at a length of its own.
	const auto put = [&](int version)
	{
		const auto letter = static_cast<char>('a' + version % 26);
		scratch.Put(
		    "assets/note.txt", std::string(100 + static_cast<std::size_t>(version % 26) * 10, letter));
		WritePack(scratch.Path("assets"), scratch.Path("base.pack"));
	};
	const auto whole = [](const std::optional<std::vector<std::byte>> &bytes)
	{
		if (!bytes || bytes->empty())
			return false;
		const auto letter = static_cast<char>((*bytes)[0]);
		return bytes->size() == 100 + static_cast<std::size_t>(letter - 'a') * 10 &&
		       std::ranges::all_of(
		           *bytes, [&](std::byte value) { return static_cast<char>(value) == letter; });
	};
	put(0);
	FileSystem files;
	files.AddMount({"base", scratch.Path("base.pack")});

	std::atomic<bool> stop{false};
	std::atomic<int> broken{0};
	std::atomic<int> reads{0};
	const auto read = [&]
	{
		while (!stop.load())
		{
			const std::optional<Jettison::Vfs::FileInfo> info = files.Find("note.txt");
			if (!info || !whole(files.Read("note.txt")))
				++broken;
			const std::optional<std::vector<std::byte>> range =
			    files.ReadRangeOf(*info, "note.txt", 0, info->size);
			if (range && !whole(range))
				++broken;
			++reads;
		}
	};
	std::thread first{read};
	std::thread second{read};
	for (int version = 1; version <= 200; ++version)
	{
		put(version);
		files.Refresh();
	}
	stop = true;
	first.join();
	second.join();
	CHECK(broken == 0);
	CHECK(reads > 0);
}


TEST_CASE("Pack: a range of the file found is not read from the pack opened again since")
{
	const Scratch scratch;
	scratch.Put("assets/note.txt", "first");
	WritePack(scratch.Path("assets"), scratch.Path("base.pack"));
	FileSystem files;
	files.AddMount({"base", scratch.Path("base.pack")});
	const auto found = files.Find("note.txt");
	REQUIRE(found);
	CHECK(Text(files.ReadRangeOf(*found, "note.txt", 1, 3)) == "irs");

	// Opened again after the file was found, as between a reader's check and its next read:
	// ReadRangeInMount reads the new pack, and the range of the file found is no longer there.
	scratch.Put("assets/note.txt", "other");
	WritePack(scratch.Path("assets"), scratch.Path("base.pack"));
	files.Refresh();
	CHECK(Text(files.ReadRangeInMount(0, "note.txt", 1, 3)) == "the");
	CHECK_FALSE(files.ReadRangeOf(*found, "note.txt", 1, 3));
	CHECK(Text(files.ReadRangeOf(*files.Find("note.txt"), "note.txt", 1, 3)) == "the");
}


TEST_CASE("Pack: a range of the file found is not read from its pack written over in place")
{
	const Scratch scratch;
	scratch.Put("assets/note.txt", "old!");
	WritePack(scratch.Path("assets"), scratch.Path("base.pack"));
	FileSystem files;
	files.AddMount({"base", scratch.Path("base.pack")});
	const auto found = files.Find("note.txt");
	REQUIRE(found);

	// Removed from the disk, it is the same pack, still open and read.
	const std::string bytes = scratch.Contents("base.pack");
	std::filesystem::remove(scratch.Path("base.pack"));
	files.Refresh();
	CHECK(Text(files.ReadRangeOf(*found, "note.txt", 0, 4)) == "old!");

	// Put back and remounted, then its stored bytes changed at the same size and in place.
	scratch.Put("base.pack", bytes);
	FileSystem edited;
	edited.AddMount({"base", scratch.Path("base.pack")});
	const auto before = edited.Find("note.txt");
	REQUIRE(before);
	{
		std::fstream file{scratch.Path("base.pack"), std::ios::in | std::ios::out | std::ios::binary};
		file.seekp(static_cast<std::streamoff>(bytes.find("old!")));
		file << "new!";
	}
	CHECK_FALSE(edited.ReadRangeOf(*before, "note.txt", 0, 4));
}


TEST_CASE("Pack: a mounted pack's path become a FIFO is refused as it is opened again, not waited on")
{
	const Scratch scratch;
	scratch.Put("assets/note.txt", "kept");
	WritePack(scratch.Path("assets"), scratch.Path("base.pack"));
	FileSystem files;
	files.AddMount({"base", scratch.Path("base.pack")});

	// No writer ever opens it: a blocking open would wait for one for ever, holding the lock reads
	// take.
	std::filesystem::remove(scratch.Path("base.pack"));
	REQUIRE(::mkfifo(scratch.Path("base.pack").c_str(), S_IRUSR | S_IWUSR) == 0);
	files.Refresh();
	CHECK(Text(files.Read("note.txt")) == "kept");
}


TEST_CASE("Pack: a pack written over in place fails every read, and one replaced is read as it was")
{
	const Scratch scratch;
	scratch.Put("assets/note.txt", "old!");
	PackOptions options;
	options.signer = MakePackSigningKey();
	WritePack(scratch.Path("assets"), scratch.Path("base.pack"), options);
	const std::string bytes = scratch.Contents("base.pack");
	FileSystem files;
	files.AddMount({"base", scratch.Path("base.pack")});
	const auto found = files.Find("note.txt");
	REQUIRE(found);

	// Replaced by a pack its signer did not sign: refused, and the old file, still open, read.
	scratch.Put("assets/note.txt", "bad!");
	PackOptions forged;
	forged.signer = MakePackSigningKey();
	WritePack(scratch.Path("assets"), scratch.Path("base.pack"), forged);
	files.Refresh();
	CHECK(Text(files.Read("note.txt")) == "old!");
	CHECK(Text(files.ReadRangeInMount(0, "note.txt", 0, 4)) == "old!");
	CHECK(Text(files.ReadRangeOf(*found, "note.txt", 0, 4)) == "old!");

	// Written over in place, which breaks its signature, so Refresh refuses it: the index read as it
	// was mounted no longer describes the file, so no read returns its bytes. The time is moved on
	// as a later write's is, which a coarse file system clock may not have done yet.
	scratch.Put("base.pack", bytes);
	FileSystem edited;
	edited.AddMount({"base", scratch.Path("base.pack")});
	const auto before = edited.Find("note.txt");
	REQUIRE(before);
	const auto time = std::filesystem::last_write_time(scratch.Path("base.pack"));
	{
		std::fstream file{scratch.Path("base.pack"), std::ios::in | std::ios::out | std::ios::binary};
		file.seekp(static_cast<std::streamoff>(bytes.find("old!")));
		file << "new!";
	}
	std::filesystem::last_write_time(scratch.Path("base.pack"), time + std::chrono::seconds{1});
	edited.Refresh();
	CHECK_THROWS_WITH_AS(
	    (void)edited.Read("note.txt"), doctest::Contains("written over in place"), std::runtime_error);
	CHECK_THROWS_WITH_AS(
	    (void)edited.ReadRangeInMount(0, "note.txt", 0, 4), doctest::Contains("written over in place"),
	    std::runtime_error);
	CHECK_FALSE(edited.ReadRangeOf(*before, "note.txt", 0, 4));
}


TEST_CASE("Pack: a compressed file's whole range is the one buffer it is decompressed into")
{
	const Scratch scratch;
	constexpr std::size_t size = std::size_t{32} << 20;
	scratch.Put("assets/sound.raw", std::string(size, 'a'));
	PackOptions options;
	options.storedSuffixes.clear();
	options.level = 1;
	REQUIRE(WritePack(scratch.Path("assets"), scratch.Path("old.pack"), options).compressed == 1);
	FileSystem files;
	files.AddMount({"old", scratch.Path("old.pack")});
	const auto found = files.Find("sound.raw");
	REQUIRE(found);

	// An older pack's sound, read whole once as it opens: one buffer of its size, as Read makes, not
	// a second copied from it.
	std::optional<std::vector<std::byte>> bytes;
	const std::size_t buffers =
	    BuffersOfAtLeast(size, [&] { bytes = files.ReadRangeOf(*found, "sound.raw", 0, size); });
#ifdef JETTISON_PACK_TESTS_COUNT_ALLOCATIONS
	CHECK(buffers == 1);
#else
	(void)buffers;
#endif
	REQUIRE(bytes);
	CHECK(bytes->size() == size);
	CHECK(Text(bytes).find_first_not_of('a') == std::string::npos);
	CHECK(Text(files.ReadRangeInMount(0, "sound.raw", 1, 3)) == "aaa");
}


TEST_CASE("Pack: a pack that changes and does not open keeps the old one until it changes again")
{
	const Scratch scratch;
	scratch.Put("assets/note.txt", "first");
	WritePack(scratch.Path("assets"), scratch.Path("base.pack"));
	FileSystem files;
	files.AddMount({"base", scratch.Path("base.pack")});

	// Not a pack: refused, and the one mounted is read as before, however often it is asked.
	scratch.Put("scratch.pack", "half written");
	std::filesystem::rename(scratch.Path("scratch.pack"), scratch.Path("base.pack"));
	files.Refresh();
	files.Refresh();
	CHECK(Text(files.Read("note.txt")) == "first");

	// The same bad file is not tried again, but a changed one is.
	scratch.Put("assets/note.txt", "third");
	WritePack(scratch.Path("assets"), scratch.Path("base.pack"));
	files.Refresh();
	CHECK(Text(files.Read("note.txt")) == "third");

	// A pack taken away is no change to act on.
	std::filesystem::remove(scratch.Path("base.pack"));
	files.Refresh();
	CHECK(Text(files.Read("note.txt")) == "third");
}


TEST_CASE("Pack: a pack replaced keeping its time and its files' sizes still changes their info")
{
	// The same sizes and the time put back: what the file system reads changes, and so must what
	// the resource manager and the scripts tell a change by.
	const Scratch scratch;
	scratch.Put("assets/note.txt", "first");
	WritePack(scratch.Path("assets"), scratch.Path("base.pack"));
	const auto time = std::filesystem::last_write_time(scratch.Path("base.pack"));
	FileSystem files;
	files.AddMount({"base", scratch.Path("base.pack")});
	const auto before = files.Find("note.txt");

	scratch.Put("assets/note.txt", "other");
	WritePack(scratch.Path("assets"), scratch.Path("base.pack"));
	std::filesystem::last_write_time(scratch.Path("base.pack"), time);
	files.Refresh();
	CHECK(Text(files.Read("note.txt")) == "other");
	REQUIRE(files.Find("note.txt"));
	CHECK(files.Find("note.txt")->size == before->size);
	CHECK(files.Find("note.txt") != before);
}


TEST_CASE("Pack: a signed pack names its signer, and one changed since it was signed is refused")
{
	const Scratch scratch;
	PutBase(scratch);
	const PackSigningKey signer = MakePackSigningKey();
	PackOptions options;
	options.signer = signer;
	const PackSummary summary = WritePack(scratch.Path("assets"), scratch.Path("signed.pack"), options);
	WritePack(scratch.Path("assets"), scratch.Path("plain.pack"));
	CHECK(summary.packedBytes == std::filesystem::file_size(scratch.Path("signed.pack")));
	CHECK(summary.packedBytes == std::filesystem::file_size(scratch.Path("plain.pack")) + 96);

	FileSystem files;
	files.AddMount({"signed", scratch.Path("signed.pack")});
	files.AddMount({"plain", scratch.Path("plain.pack")});
	CHECK(files.SignerOf(0) == signer.publicKey);
	CHECK_FALSE(files.SignerOf(1));
	CHECK(Text(files.ReadRangeInMount(0, "defs/goods/beer.yaml", 0, 4096)) == Repetitive(4096));

	// A seed makes its key pair again, and a key reads back from its text.
	CHECK(Jettison::Vfs::PackSigningKeyFrom(signer.seed).publicKey == signer.publicKey);
	CHECK(PackKeyText(signer.publicKey).size() == 64);
	CHECK(ParsePackKey(PackKeyText(signer.publicKey)) == signer.publicKey);
	CHECK_FALSE(ParsePackKey("not a key"));
	CHECK_FALSE(ParsePackKey(std::string(64, 'g')));

	// A mount that names a key takes a pack signed by it alone.
	const PackSigningKey other = MakePackSigningKey();
	FileSystem pinned;
	pinned.AddMount({"signed", scratch.Path("signed.pack"), false, signer.publicKey});
	CHECK_THROWS_WITH_AS(
	    pinned.AddMount({"other", scratch.Path("signed.pack"), false, other.publicKey}),
	    doctest::Contains("must be signed by " + PackKeyText(other.publicKey) + ", and is signed by"),
	    std::runtime_error);
	CHECK_THROWS_WITH_AS(
	    pinned.AddMount({"plain", scratch.Path("plain.pack"), false, signer.publicKey}),
	    doctest::Contains("and is not signed"), std::runtime_error);
	CHECK_THROWS_AS(
	    pinned.AddMount({"directory", scratch.Path("assets"), false, signer.publicKey}),
	    std::runtime_error);

	// Every byte is signed: one changed in a file's bytes, the index, the key or the signature
	// refuses the pack.
	const std::string whole = scratch.Contents("signed.pack");
	for (const std::size_t at :
	     {std::size_t{100}, whole.size() - 100, whole.size() - 90, whole.size() - 1})
	{
		CAPTURE(at);
		std::string changed = whole;
		changed[at] = static_cast<char>(changed[at] ^ 1);
		scratch.Put("changed.pack", changed);
		FileSystem refused;
		CHECK_THROWS_AS(
		    refused.AddMount({"changed", scratch.Path("changed.pack")}), std::runtime_error);
	}

	// A signature cut short is refused; one cut off leaves a pack not signed, which a mount that names
	// the key refuses.
	scratch.Put("short.pack", whole.substr(0, whole.size() - 1));
	FileSystem cut;
	CHECK_THROWS_AS(cut.AddMount({"short", scratch.Path("short.pack")}), std::runtime_error);
	scratch.Put("stripped.pack", whole.substr(0, whole.size() - 96));
	FileSystem stripped;
	stripped.AddMount({"stripped", scratch.Path("stripped.pack")});
	CHECK_FALSE(stripped.SignerOf(0));
}


TEST_CASE("Pack: a signed pack opened again keeps its signer, or the one before it is kept")
{
	const Scratch scratch;
	PutBase(scratch);
	PackOptions options;
	options.signer = MakePackSigningKey();
	WritePack(scratch.Path("assets"), scratch.Path("live.pack"), options);
	FileSystem files;
	files.AddMount({"live", scratch.Path("live.pack")});

	// Signed by another key, the new pack is not read.
	scratch.Put("assets/defs/goods/beer.yaml", "forged beer");
	PackOptions forged;
	forged.signer = MakePackSigningKey();
	WritePack(scratch.Path("assets"), scratch.Path("live.pack"), forged);
	files.Refresh();
	CHECK(Text(files.Read("defs/goods/beer.yaml")) == Repetitive(4096));
	CHECK(files.SignerOf(0) == options.signer->publicKey);

	// Signed by its own, it is.
	scratch.Put("assets/defs/goods/beer.yaml", "next release's beer");
	WritePack(scratch.Path("assets"), scratch.Path("live.pack"), options);
	files.Refresh();
	CHECK(Text(files.Read("defs/goods/beer.yaml")) == "next release's beer");
}


#ifdef JETTISON_PACK_TESTS_COUNT_ALLOCATIONS
// The suite's allocations, counted from gCountFrom bytes up. The other forms of new and delete,
// the array and nothrow ones, call these.
void *operator new(std::size_t size)
{
	if (size >= gCountFrom.load(std::memory_order_relaxed))
		gCounted.fetch_add(1, std::memory_order_relaxed);
	// A replacement operator new can only be built on malloc, and owns what it returns.
	// NOLINTNEXTLINE(cppcoreguidelines-no-malloc,cppcoreguidelines-owning-memory)
	if (void *pMemory = std::malloc(size == 0 ? 1 : size))
		return pMemory;
	throw std::bad_alloc{};
}


void operator delete(void *pMemory) noexcept
{
	// NOLINTNEXTLINE(cppcoreguidelines-no-malloc,cppcoreguidelines-owning-memory): new's malloc.
	std::free(pMemory);
}


void operator delete(void *pMemory, std::size_t /*size*/) noexcept
{
	// NOLINTNEXTLINE(cppcoreguidelines-no-malloc,cppcoreguidelines-owning-memory): new's malloc.
	std::free(pMemory);
}
#endif
