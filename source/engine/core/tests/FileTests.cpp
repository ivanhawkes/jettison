#include <jettison/core/File.h>
#include <jettison/core/FileLock.h>

#include "SystemCalls.h"

#include <doctest/doctest.h>

#include <fcntl.h>
#include <signal.h>
#include <sys/stat.h>
#include <sys/wait.h>

#include <array>
#include <atomic>
#include <cerrno>
#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <system_error>
#include <thread>
#include <unistd.h>
#include <utility>
#include <vector>

using namespace Jettison::Core;

namespace
{
std::filesystem::path Scratch()
{
	const auto directory =
	    std::filesystem::temp_directory_path() / ("jettison-file-tests-" + std::to_string(getpid()));
	std::error_code error;
	std::filesystem::remove_all(directory, error);
	return directory;
}


// Puts the system's own calls back when a test that failed one is done, however it ends.
class Restore
{
  public:
	Restore() = default;


	Restore(const Restore &) = delete;


	Restore &operator=(const Restore &) = delete;


	~Restore()
	{
		FileSystemCalls() = m_saved;
	}

  private:
	SystemCalls m_saved = FileSystemCalls();
};


bool IsDirectory(int descriptor)
{
	struct stat status{};
	return ::fstat(descriptor, &status) == 0 && S_ISDIR(status.st_mode);
}


// Kills and reaps a child of the test's, if a check ends the test before the test does.
struct Reaper
{
	pid_t child;


	~Reaper()
	{
		if (child == 0)
			return;
		::kill(child, SIGKILL);
		::waitpid(child, nullptr, 0);
	}
};


int Fail(int error)
{
	errno = error;
	return -1;
}


// The writes a short write allows before the disk fills.
int shortWritesLeft = 0;


// One of the calls under a durable write, failed as a full or failing disk fails it. A failure after
// the rename leaves the new file in place, since only the directory's entry for it is not yet sure.
struct Fault
{
	const char *call;
	void (*apply)(SystemCalls &calls);
	bool afterRename;
};


const std::array kFaults{
    Fault{
        "the partial's open",
        [](SystemCalls &calls)
        {
	        calls.open = [](const char *path, int flags, mode_t mode)
	        { return (flags & O_DIRECTORY) != 0 ? ::open(path, flags, mode) : Fail(EACCES); };
        },
        false},
    Fault{
        "a write", [](SystemCalls &calls)
        { calls.write = [](int, const void *, size_t) -> ssize_t { return Fail(ENOSPC); }; }, false},
    Fault{
        "a short write, then a failed one",
        [](SystemCalls &calls)
        {
	        shortWritesLeft = 1;
	        calls.write = [](int descriptor, const void *bytes, size_t) -> ssize_t
	        { return shortWritesLeft-- > 0 ? ::write(descriptor, bytes, 1) : Fail(ENOSPC); };
        },
        false},
    Fault{
        "the file's fsync",
        [](SystemCalls &calls)
        {
	        calls.fsync = [](int descriptor)
	        { return IsDirectory(descriptor) ? ::fsync(descriptor) : Fail(EIO); };
        },
        false},
    Fault{
        "the file's close",
        [](SystemCalls &calls)
        {
	        calls.close = [](int descriptor)
	        {
		        const bool directory = IsDirectory(descriptor);
		        return ::close(descriptor) == 0 && directory ? 0 : Fail(EIO);
	        };
        },
        false},
    Fault{
        "the rename",
        [](SystemCalls &calls)
        {
	        calls.rename = [](const char *, const char *) { return Fail(EXDEV); };
	        calls.renameat2 = [](int, const char *, int, const char *, unsigned) { return Fail(EIO); };
        },
        false},
    Fault{
        "the directory's open",
        [](SystemCalls &calls)
        {
	        calls.open = [](const char *path, int flags, mode_t mode)
	        { return (flags & O_DIRECTORY) != 0 ? Fail(EMFILE) : ::open(path, flags, mode); };
        },
        true},
    Fault{
        "the directory's fsync",
        [](SystemCalls &calls)
        {
	        calls.fsync = [](int descriptor)
	        { return IsDirectory(descriptor) ? Fail(EIO) : ::fsync(descriptor); };
        },
        true},
};
} // namespace


TEST_CASE("File: a durable write makes its directory, replaces the file whole, and leaves no partial")
{
	const std::filesystem::path directory = Scratch();
	const std::filesystem::path path = directory / "saves" / "slot.save";
	WriteFileDurably(path, std::string_view{"first, and longer"});
	CHECK(ReadTextFile(path) == "first, and longer");
	WriteFileDurably(path, std::string_view{"second"});
	CHECK(ReadTextFile(path) == "second");
	CHECK(std::distance(std::filesystem::directory_iterator{path.parent_path()}, {}) == 1);

	// Nothing at all is a file too.
	WriteFileDurably(path, std::string_view{});
	CHECK(std::filesystem::file_size(path) == 0);
	std::filesystem::remove_all(directory);
}


TEST_CASE("File: a write that fails says where, and leaves the old file and no partial")
{
	const std::filesystem::path directory = Scratch();
	const std::filesystem::path path = directory / "slot.save";
	WriteFileDurably(path, std::string_view{"kept"});

	// A directory no partial file can be made in: the open fails.
	using std::filesystem::perms;
	std::filesystem::permissions(directory, perms::owner_read | perms::owner_exec);
	try
	{
		WriteFileDurably(path, std::string_view{"lost"});
		FAIL("the write should have failed");
	}
	catch (const std::runtime_error &error)
	{
		CHECK(std::string{error.what()}.find(path.string()) != std::string::npos);
	}
	std::filesystem::permissions(directory, perms::owner_all);
	CHECK(ReadTextFile(path) == "kept");
	CHECK(std::distance(std::filesystem::directory_iterator{directory}, {}) == 1);

	// A file where its directory would be.
	CHECK_THROWS_AS(
	    WriteFileDurably(path / "under-a-file.save", std::string_view{"x"}), std::runtime_error);
	CHECK(ReadTextFile(path) == "kept");
	std::filesystem::remove_all(directory);
}


TEST_CASE("File: directories are made to any depth, once, and not through a file")
{
	const std::filesystem::path directory = Scratch();
	const std::filesystem::path nested = directory / "worlds" / "first" / "journal";
	CHECK(CreateDirectoriesDurably(nested));
	CHECK(std::filesystem::is_directory(nested));
	CHECK_FALSE(CreateDirectoriesDurably(nested));
	CHECK_FALSE(CreateDirectoriesDurably(directory / "worlds" / "first" / ""));

	WriteFileDurably(directory / "file", std::string_view{"x"});
	CHECK_THROWS_AS(CreateDirectoriesDurably(directory / "file"), std::runtime_error);
	CHECK_THROWS_AS(CreateDirectoriesDurably(directory / "file" / "under"), std::runtime_error);
	std::filesystem::remove_all(directory);
}


TEST_CASE("File: directories are made with the permissions given, and one already there kept as it is")
{
	using std::filesystem::perms;
	const std::filesystem::path directory = Scratch();
	std::filesystem::create_directories(directory);
	constexpr perms kShared = perms::owner_all | perms::group_read | perms::group_exec;
	std::filesystem::permissions(directory, kShared);
	const auto mode = [](const std::filesystem::path &path)
	{ return std::filesystem::status(path).permissions() & perms::mask; };

	CHECK(CreateDirectoriesDurably(directory / "a" / "b", perms::owner_all));
	CHECK(mode(directory) == kShared);
	CHECK(mode(directory / "a") == perms::owner_all);
	CHECK(mode(directory / "a" / "b") == perms::owner_all);

	// Through one it makes and back out: the directory named so is there already, and kept.
	CHECK(CreateDirectoriesDurably(directory / "new" / ".." / "made", perms::owner_all));
	CHECK(mode(directory) == kShared);
	CHECK(mode(directory / "new") == perms::owner_all);
	CHECK(mode(directory / "made") == perms::owner_all);
	std::filesystem::remove_all(directory);
}


TEST_CASE("File: a file is written with the permissions given, over a file and a partial left open")
{
	using std::filesystem::perms;
	const std::filesystem::path directory = Scratch();
	const std::filesystem::path path = directory / "secret";
	constexpr perms kPrivate = perms::owner_read | perms::owner_write;
	const auto mode = [](const std::filesystem::path &file)
	{ return std::filesystem::status(file).permissions() & perms::mask; };

	WriteFileDurably(path, std::string_view{"open"}, kFilePermissions);
	std::filesystem::permissions(path, kFilePermissions);

	// Its partial is new, so made private, whatever is open to everyone beside it.
	WriteFileDurably(path, std::string_view{"private"}, kPrivate);
	CHECK(ReadTextFile(path) == "private");
	CHECK(mode(path) == kPrivate);
	std::filesystem::remove_all(directory);
}


TEST_CASE("File: partials writers that are gone left are removed, and nothing else is")
{
	// A process that has ended, whose ID nothing runs under once it is reaped.
	const ::pid_t gone = ::fork();
	REQUIRE(gone >= 0);
	if (gone == 0)
		::_exit(0);
	::waitpid(gone, nullptr, 0);
	const auto partialName = [](::pid_t writer)
	{ return std::format("{}.{}.{:016x}.0", kPartialPrefix, writer, 0); };
	const auto put = [](const std::filesystem::path &file)
	{
		std::ofstream{file} << "left";
		return file;
	};

	// Directories this process has not written into: each one's first write is the one that looks.
	const std::filesystem::path directory = Scratch() / "abandoned";
	std::filesystem::create_directories(directory);
	const std::filesystem::path abandoned = put(directory / partialName(gone));
	const std::filesystem::path running = put(directory / partialName(::getpid()));
	const std::filesystem::path notes = put(directory / "notes:partial");
	const std::filesystem::path shorter = put(directory / (partialName(gone) + "x"));

	// Names no writer gives, however near: a process group's negative ID, digits padded, a mark in
	// capitals.
	const std::vector<std::filesystem::path> near{
	    put(directory / std::format("{}.-{}.{:016x}.0", kPartialPrefix, gone, 0)),
	    put(directory / std::format("{}.0{}.{:016x}.0", kPartialPrefix, gone, 0)),
	    put(directory / std::format("{}.{}.{:016x}.00", kPartialPrefix, gone, 0)),
	    put(directory / std::format("{}.{}.{:016X}.0", kPartialPrefix, gone, 0xabcdefULL))};
	WriteFileDurably(directory / "slot.save", std::string_view{"written"});
	CHECK(ReadTextFile(directory / "slot.save") == "written");
	CHECK_FALSE(std::filesystem::exists(abandoned));
	CHECK(ReadTextFile(running) == "left");
	CHECK(ReadTextFile(notes) == "left");
	CHECK(ReadTextFile(shorter) == "left");
	for (const std::filesystem::path &kept : near)
	{
		CAPTURE(kept);
		CHECK(ReadTextFile(kept) == "left");
	}

	// A file named as a gone writer's partial is never taken for one when it is the file written.
	const std::filesystem::path own = Scratch() / "own";
	std::filesystem::create_directories(own);
	const std::filesystem::path target = put(own / partialName(gone));
	CHECK_THROWS_AS(WriteNewFileDurably(target, std::string_view{"over"}), FileExistsError);
	CHECK(ReadTextFile(target) == "left");
	std::filesystem::remove_all(directory.parent_path());
}


TEST_CASE("File: a file of a name as long as a file system allows is written, by both writes")
{
	// NAME_MAX on Linux's file systems, as the name a write's partial must not lengthen.
	constexpr std::size_t kLongestName = 255;
	const std::filesystem::path directory = Scratch();
	const std::filesystem::path path = directory / std::string(kLongestName, 'n');
	WriteFileDurably(path, std::string_view{"replaced"});
	CHECK(ReadTextFile(path) == "replaced");
	std::filesystem::remove(path);
	WriteNewFileDurably(path, std::string_view{"new"});
	CHECK(ReadTextFile(path) == "new");
	std::filesystem::remove_all(directory);
}


TEST_CASE("File: a new file is written, and one already there is refused and left as it was")
{
	const std::filesystem::path directory = Scratch();
	const std::filesystem::path path = directory / "new";
	WriteNewFileDurably(path, std::string_view{"first"});
	CHECK(ReadTextFile(path) == "first");

	try
	{
		WriteNewFileDurably(path, std::string_view{"second"});
		FAIL("the write over a file did not throw");
	}
	catch (const FileExistsError &refused)
	{
		CHECK(std::string{refused.what()}.find(path.string()) != std::string::npos);
	}
	CHECK(ReadTextFile(path) == "first");
	CHECK(std::distance(std::filesystem::directory_iterator{directory}, {}) == 1);

	// A directory is a file in the way too.
	std::filesystem::create_directories(directory / "dir");
	CHECK_THROWS_AS(WriteNewFileDurably(directory / "dir", std::string_view{"x"}), FileExistsError);
	CHECK(std::filesystem::is_directory(directory / "dir"));

	// The write that replaces still does.
	WriteFileDurably(path, std::string_view{"replaced"});
	CHECK(ReadTextFile(path) == "replaced");
	std::filesystem::remove_all(directory);
}


TEST_CASE("File: of writers making the same new file at once, one wins whole and the rest are refused")
{
	constexpr int kWriters = 8;
	constexpr int kRounds = 25;
	constexpr std::size_t kSize = 1 << 16;
	const std::filesystem::path directory = Scratch();
	for (int round = 0; round < kRounds; ++round)
	{
		const std::filesystem::path path = directory / ("new" + std::to_string(round));
		std::atomic<int> won{0};
		std::atomic<int> refused{0};
		std::vector<std::thread> writers;
		writers.reserve(kWriters);
		for (int writer = 0; writer < kWriters; ++writer)
			writers.emplace_back(
			    [&, writer]
			    {
				    const std::string text(kSize, static_cast<char>('a' + writer));
				    try
				    {
					    WriteNewFileDurably(path, text);
					    ++won;
				    }
				    catch (const FileExistsError &)
				    {
					    ++refused;
				    }
			    });
		for (std::thread &writer : writers)
			writer.join();
		CHECK(won == 1);
		CHECK(refused == kWriters - 1);
		const std::string content = ReadTextFile(path);
		CHECK(content == std::string(kSize, content.empty() ? '\0' : content.front()));
	}

	// Each round left its one file and no partial.
	CHECK(std::distance(std::filesystem::directory_iterator{directory}, {}) == kRounds);
	std::filesystem::remove_all(directory);
}


TEST_CASE(
    "File: each call under a durable write that fails throws naming the path, and leaves no partial")
{
	const std::filesystem::path directory = Scratch();
	const std::filesystem::path path = directory / "slot.save";
	for (const Fault &fault : kFaults)
	{
		CAPTURE(fault.call);
		for (const bool replacing : {true, false})
		{
			CAPTURE(replacing);
			std::filesystem::remove_all(directory);
			if (replacing)
				WriteFileDurably(path, std::string_view{"kept"});
			else
				CreateDirectoriesDurably(directory);
			{
				const Restore restore;
				fault.apply(FileSystemCalls());
				try
				{
					if (replacing)
						WriteFileDurably(path, std::string_view{"new"});
					else
						WriteNewFileDurably(path, std::string_view{"new"});
					FAIL("the write should have failed");
				}
				catch (const FileExistsError &)
				{
					FAIL("a failed write is not a file already there");
				}
				catch (const std::runtime_error &error)
				{
					CHECK(std::string{error.what()}.find(path.string()) != std::string::npos);
				}
			}
			if (fault.afterRename)
				CHECK(ReadTextFile(path) == "new");
			else if (replacing)
				CHECK(ReadTextFile(path) == "kept");
			else
				CHECK_FALSE(std::filesystem::exists(path));
			CHECK(
			    std::distance(std::filesystem::directory_iterator{directory}, {}) ==
			    (replacing || fault.afterRename ? 1 : 0));
		}
	}
	std::filesystem::remove_all(directory);
}


TEST_CASE("File: writes cut short are carried on until the file is whole")
{
	const std::filesystem::path directory = Scratch();
	const std::filesystem::path path = directory / "slot.save";
	{
		const Restore restore;
		FileSystemCalls().write = [](int descriptor, const void *bytes, size_t)
		{ return ::write(descriptor, bytes, 1); };
		WriteFileDurably(path, std::string_view{"whole, a byte at a time"});
	}
	CHECK(ReadTextFile(path) == "whole, a byte at a time");
	CHECK(std::distance(std::filesystem::directory_iterator{directory}, {}) == 1);
	std::filesystem::remove_all(directory);
}


TEST_CASE("File: a directory that cannot be made or flushed is named, and the ones under it not made")
{
	const std::filesystem::path directory = Scratch();
	const std::filesystem::path outer = directory / "outer";
	const std::filesystem::path path = outer / "inner";
	std::filesystem::create_directories(directory);
	const auto failure = [](const std::filesystem::path &target)
	{
		try
		{
			CreateDirectoriesDurably(target);
		}
		catch (const std::runtime_error &error)
		{
			return std::string{error.what()};
		}
		return std::string{};
	};
	{
		const Restore restore;
		FileSystemCalls().mkdir = [](const char *, mode_t) { return Fail(ENOSPC); };
		CHECK(failure(path).find(outer.string()) != std::string::npos);
		CHECK_FALSE(std::filesystem::exists(outer));
	}
	{
		// A directory made is reported, since it may not survive a power cut, and is left made.
		const Restore restore;
		FileSystemCalls().fsync = [](int) { return Fail(EIO); };
		CHECK(failure(path).find(outer.string() + " was made") != std::string::npos);
		CHECK(std::filesystem::is_directory(outer));
		CHECK_FALSE(std::filesystem::exists(path));
	}
	{
		// Asked again, the parent whose flush failed is flushed before the call succeeds.
		const Restore restore;
		static std::vector<std::string> flushed;
		FileSystemCalls().open = [](const char *opened, int flags, mode_t mode)
		{
			if ((flags & O_DIRECTORY) != 0)
				flushed.emplace_back(opened);
			return ::open(opened, flags, mode);
		};
		CHECK(CreateDirectoriesDurably(path));
		CHECK(std::ranges::find(flushed, directory.string()) != flushed.end());
		CHECK(std::ranges::find(flushed, outer.string()) != flushed.end());

		// And once flushed, not again.
		flushed.clear();
		CHECK_FALSE(CreateDirectoriesDurably(path));
		CHECK(flushed.empty());
	}
	std::filesystem::remove_all(directory);
}


TEST_CASE("File: a file reads whole, as bytes or text, and one that is not there is named or nothing")
{
	const std::filesystem::path directory = Scratch();
	const std::filesystem::path path = directory / "read.bin";
	const std::string text{"line\n\0binary", 12};
	WriteFileDurably(path, text);

	const std::vector<std::byte> bytes = ReadFile(path);
	REQUIRE(bytes.size() == text.size());
	CHECK(std::string(reinterpret_cast<const char *>(bytes.data()), bytes.size()) == text);
	CHECK(ReadTextFile(path) == text);
	CHECK(TryReadFile(path) == bytes);

	WriteFileDurably(directory / "empty", std::string_view{});
	CHECK(ReadFile(directory / "empty").empty());
	CHECK(ReadTextFile(directory / "empty").empty());

	const std::filesystem::path absent = directory / "absent";
	CHECK_FALSE(TryReadFile(absent).has_value());
	CHECK_THROWS_WITH_AS(ReadFile(absent), doctest::Contains("absent"), std::runtime_error);
	CHECK_THROWS_WITH_AS(ReadTextFile(absent), doctest::Contains("absent"), std::runtime_error);
	std::filesystem::remove_all(directory);
}


TEST_CASE("File: a path is within a directory by its names, and a file within one by its links too")
{
	CHECK(IsWithin("a/b/c", "a"));
	CHECK(IsWithin("a", "a"));
	CHECK_FALSE(IsWithin("ab", "a"));
	CHECK_FALSE(IsWithin("a/../b", "a"));
	CHECK_FALSE(IsWithin("/x", "/y"));

	const std::filesystem::path directory = Scratch();
	const std::filesystem::path inside = directory / "inside";
	WriteFileDurably(inside / "models" / "rock.bin", std::string_view{"rock"});
	WriteFileDurably(directory / "outside" / "secret", std::string_view{"secret"});
	std::filesystem::create_directory_symlink(directory / "outside", inside / "out");

	const std::optional<std::filesystem::path> found = FileWithin(inside, "models/rock.bin");
	REQUIRE(found.has_value());
	CHECK(*found == std::filesystem::canonical(inside / "models" / "rock.bin"));
	CHECK(FileWithin(inside, "models/missing.bin").has_value());
	CHECK_FALSE(FileWithin(inside, "../outside/secret").has_value());
	CHECK_FALSE(FileWithin(inside, "out/secret").has_value());
	CHECK_FALSE(FileWithin(inside, std::filesystem::absolute(inside / "models" / "rock.bin")));
	CHECK_FALSE(FileWithin(inside, "").has_value());
	std::filesystem::remove_all(directory);
}


TEST_CASE("FileLock: one holder at a time in a process, and the next once it lets go")
{
	const std::filesystem::path directory = Scratch();
	std::filesystem::create_directories(directory);
	const std::filesystem::path path = directory / "lock";
	{
		std::optional<FileLock> held = FileLock::TryAcquire(path);
		REQUIRE(held);
		CHECK_FALSE(FileLock::TryAcquire(path));
		const FileLock moved = std::move(*held);
		held.reset();
		CHECK_FALSE(FileLock::TryAcquire(path));
	}
	CHECK(FileLock::TryAcquire(path));
	CHECK_THROWS_AS((void)FileLock::TryAcquire(directory / "missing" / "lock"), std::runtime_error);
	std::filesystem::remove_all(directory);
}


TEST_CASE("File: a directory is refused by name where a file is read")
{
	const std::filesystem::path directory = Scratch();
	std::filesystem::create_directories(directory);
	const std::string name = directory.string();
	CHECK_THROWS_WITH_AS(
	    (void)ReadFile(directory), doctest::Contains(name.c_str()), std::runtime_error);
	CHECK_THROWS_WITH_AS(
	    (void)ReadTextFile(directory), doctest::Contains(name.c_str()), std::runtime_error);
	CHECK_THROWS_WITH_AS(
	    (void)TryReadFile(directory), doctest::Contains(name.c_str()), std::runtime_error);
	std::filesystem::remove_all(directory);
}


TEST_CASE("FileLock: a lock file that does not read, or says too much, gives what it can")
{
	const std::filesystem::path directory = Scratch();
	std::filesystem::create_directories(directory);
	CHECK(FileLock::HolderOf(directory / "missing").empty());
	std::ofstream{directory / "long"} << std::string(kHolderLimit * 2, 'x') << "\nsecond line\n";
	CHECK(FileLock::HolderOf(directory / "long") == std::string(kHolderLimit, 'x'));
	std::ofstream{directory / "short"} << "7 left\nsecond line\n";
	CHECK(FileLock::HolderOf(directory / "short") == "7 left");
	std::filesystem::remove_all(directory);
}


TEST_CASE("FileLock: another process is refused, and a killed holder's lock is free")
{
	const std::filesystem::path directory = Scratch();
	std::filesystem::create_directories(directory);
	const std::filesystem::path path = directory / "lock";
	std::array<int, 2> ready{};
	REQUIRE(::pipe(ready.data()) == 0);
	const pid_t holder = ::fork();
	REQUIRE(holder >= 0);
	if (holder == 0)
	{
		// Ends at any failure, which closes the pipe, so the parent's read below cannot wait for ever.
		::close(ready[0]);
		try
		{
			const std::optional<FileLock> held = FileLock::TryAcquire(path);
			if (held && ::write(ready[1], "y", 1) == 1)
				::pause();
		}
		catch (const std::exception &)
		{
			::_exit(2);
		}
		::_exit(1);
	}
	::close(ready[1]);
	Reaper reaper{holder};
	char answer = 0;
	REQUIRE(::read(ready[0], &answer, 1) == 1);
	CHECK_FALSE(FileLock::TryAcquire(path));

	// The refused caller reads the holder's ID and program name, here the same program's.
	const std::string described = std::format("{} {}", holder, program_invocation_short_name);
	CHECK(FileLock::HolderOf(path) == described);

	// No destructor runs in a killed process: the kernel lets go of the lock, and the file still says
	// who held it until the next holder writes its own over it.
	REQUIRE(::kill(holder, SIGKILL) == 0);
	REQUIRE(::waitpid(holder, nullptr, 0) == holder);
	reaper.child = 0;
	CHECK(FileLock::HolderOf(path) == described);
	{
		const std::optional<FileLock> next = FileLock::TryAcquire(path);
		REQUIRE(next);
		CHECK(
		    FileLock::HolderOf(path) ==
		    std::format("{} {}", ::getpid(), program_invocation_short_name));
	}
	::close(ready[0]);
	std::filesystem::remove_all(directory);
}
