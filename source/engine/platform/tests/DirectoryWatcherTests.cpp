#include <jettison/platform/DirectoryWatcher.h>

#include <doctest/doctest.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <vector>

#include "FailingDirectory.h"

using namespace Jettison::Platform;
namespace fs = std::filesystem;
using namespace std::chrono_literals;

namespace
{
struct Tree
{
	explicit Tree(const char *name)
	    : root{
	          fs::temp_directory_path() / ("jettison-watcher-tests-" + std::to_string(getpid())) / name}
	{
		fs::remove_all(root);
		fs::create_directories(root);
	}


	~Tree()
	{
		fs::remove_all(root);
	}


	Tree(const Tree &) = delete;


	Tree &operator=(const Tree &) = delete;

	fs::path root;
};


void WriteText(const fs::path &path, const std::string &text)
{
	std::ofstream{path} << text;
}


// Whether the watcher reports the path within a bound far past any wait the kernel takes.
bool Reports(DirectoryWatcher &watcher, const fs::path &path)
{
	const auto deadline = std::chrono::steady_clock::now() + 5s;
	while (std::chrono::steady_clock::now() < deadline)
	{
		const std::vector<fs::path> changed = watcher.Wait(50ms);
		if (std::ranges::find(changed, path) != changed.end())
			return true;
	}
	return false;
}
} // namespace


TEST_CASE("DirectoryWatcher: a file written, renamed and deleted is reported, and nothing else")
{
	const Tree tree{"files"};
	DirectoryWatcher watcher{tree.root};
	CHECK(watcher.Wait(0ms).empty());

	WriteText(tree.root / "a.txt", "one");
	CHECK(Reports(watcher, tree.root / "a.txt"));

	// An editor's save: written beside the file, then renamed over it.
	WriteText(tree.root / "a.txt.tmp", "two");
	fs::rename(tree.root / "a.txt.tmp", tree.root / "a.txt");
	CHECK(Reports(watcher, tree.root / "a.txt"));

	fs::rename(tree.root / "a.txt", tree.root / "b.txt");
	CHECK(Reports(watcher, tree.root / "b.txt"));

	fs::remove(tree.root / "b.txt");
	CHECK(Reports(watcher, tree.root / "b.txt"));
	CHECK(watcher.Wait(50ms).empty());
}


TEST_CASE("DirectoryWatcher: a directory made or moved in is watched, one moved out is not")
{
	const Tree tree{"directories"};
	fs::create_directories(tree.root / "old" / "deep");
	DirectoryWatcher watcher{tree.root / "old"};
	WriteText(tree.root / "old" / "deep" / "a.txt", "one");
	CHECK(Reports(watcher, tree.root / "old" / "deep" / "a.txt"));

	fs::create_directories(tree.root / "old" / "new" / "below");
	CHECK(Reports(watcher, tree.root / "old" / "new" / "below"));
	WriteText(tree.root / "old" / "new" / "below" / "b.txt", "two");
	CHECK(Reports(watcher, tree.root / "old" / "new" / "below" / "b.txt"));

	// Made outside, with a file in it, and moved in whole: the file is reported as it is watched.
	fs::create_directories(tree.root / "outside");
	WriteText(tree.root / "outside" / "c.txt", "three");
	fs::rename(tree.root / "outside", tree.root / "old" / "moved");
	CHECK(Reports(watcher, tree.root / "old" / "moved" / "c.txt"));

	fs::rename(tree.root / "old" / "deep", tree.root / "gone");
	CHECK(Reports(watcher, tree.root / "old" / "deep"));
	WriteText(tree.root / "gone" / "d.txt", "four");
	CHECK(watcher.Wait(50ms).empty());
}


TEST_CASE("DirectoryWatcher: after an overflow, a directory moved out unseen is no longer watched")
{
	std::ifstream limit{"/proc/sys/fs/inotify/max_queued_events"};
	std::size_t queued = 0;
	limit >> queued;
	if (queued == 0 || queued > 65536)
	{
		MESSAGE("The inotify queue is too long to overflow here");
		return;
	}
	const Tree tree{"overflow"};
	fs::create_directories(tree.root / "watched" / "leaving");
	fs::create_directories(tree.root / "watched" / "flood");
	DirectoryWatcher watcher{tree.root / "watched"};

	// Each file is made and written, two events, so the queue overflows before the move.
	for (std::size_t file = 0; file < queued / 2 + 1; ++file)
		WriteText(tree.root / "watched" / "flood" / std::to_string(file), "");
	fs::rename(tree.root / "watched" / "leaving", tree.root / "left");
	CHECK(Reports(watcher, tree.root / "watched"));

	WriteText(tree.root / "left" / "a.txt", "unseen");
	const std::vector<fs::path> changed = watcher.Wait(50ms);
	CHECK(std::ranges::find(changed, tree.root / "watched" / "leaving" / "a.txt") == changed.end());
}


TEST_CASE("DirectoryWatcher: a root moved or deleted is an error naming it")
{
	const Tree tree{"root-gone"};
	fs::create_directories(tree.root / "watched");
	DirectoryWatcher watcher{tree.root / "watched"};
	fs::rename(tree.root / "watched", tree.root / "away");
	fs::create_directories(tree.root / "watched");
	std::string refusal;
	for (const auto deadline = std::chrono::steady_clock::now() + 5s;
	     refusal.empty() && std::chrono::steady_clock::now() < deadline;)
	{
		try
		{
			(void)watcher.Wait(50ms);
		}
		catch (const std::runtime_error &error)
		{
			refusal = error.what();
		}
	}
	CHECK(refusal.find((tree.root / "watched").string()) != std::string::npos);
	CHECK(refusal.find("moved or deleted") != std::string::npos);
}


TEST_CASE("DirectoryWatcher: a link below the root is not followed, so nothing outside is watched")
{
	const Tree tree{"links"};
	fs::create_directories(tree.root / "watched");
	fs::create_directories(tree.root / "outside");
	fs::create_directory_symlink(tree.root / "outside", tree.root / "watched" / "linked");
	fs::create_directory_symlink(tree.root / "watched", tree.root / "root-link");
	DirectoryWatcher watcher{tree.root / "root-link"};
	WriteText(tree.root / "outside" / "a.txt", "one");
	CHECK(watcher.Wait(200ms).empty());

	// The root is followed: a link to the tree watches the tree.
	WriteText(tree.root / "watched" / "b.txt", "two");
	CHECK(Reports(watcher, tree.root / "root-link" / "b.txt"));
}


TEST_CASE("DirectoryWatcher: a directory that cannot be listed to its end is an error naming it")
{
	const Tree tree{"unlisted"};
	const Tree outside{"unlisted-outside"};
	fs::create_directories(tree.root / "deep");
	fs::create_directories(outside.root / "in" / "deep");
	{
		const FailingDirectory failing;
		CHECK_THROWS_WITH_AS(
		    DirectoryWatcher{tree.root}, doctest::Contains(tree.root.c_str()), std::runtime_error);
	}

	// And one moved in, which would otherwise be watched in part.
	DirectoryWatcher watcher{tree.root};
	fs::rename(outside.root / "in", tree.root / "in");
	const FailingDirectory failing;
	CHECK_THROWS_WITH_AS(
	    (void)watcher.Wait(5s), doctest::Contains((tree.root / "in").c_str()), std::runtime_error);
}


TEST_CASE("DirectoryWatcher: what is not a directory is refused, naming it")
{
	const Tree tree{"refused"};
	WriteText(tree.root / "a.txt", "one");
	CHECK_THROWS_WITH_AS(
	    DirectoryWatcher{tree.root / "a.txt"}, doctest::Contains("a.txt"), std::runtime_error);
}
