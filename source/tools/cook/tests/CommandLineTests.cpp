#include <doctest/doctest.h>

#include <signal.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>
#include <vector>

#include <jettison/core/Log.h>

// jettison_cook's exit codes (source/tools/cook/main.cpp): 0 cooked, 1 a source refused or the tree
// unreadable, 2 a command line it does not take. The executable's path comes from the build.

extern char **environ;

namespace fs = std::filesystem;

namespace
{
constexpr auto kWatchTimeout = std::chrono::seconds(30);
constexpr auto kWatchPoll = std::chrono::milliseconds(20);


pid_t Start(const std::vector<std::string> &arguments)
{
	std::vector<char *> argv{const_cast<char *>(JETTISON_COOK_PATH)};
	for (const std::string &argument : arguments)
		argv.push_back(const_cast<char *>(argument.c_str()));
	argv.push_back(nullptr);
	pid_t pid = 0;
	REQUIRE(posix_spawn(&pid, JETTISON_COOK_PATH, nullptr, nullptr, argv.data(), environ) == 0);
	return pid;
}


int ExitCode(pid_t pid)
{
	int status = 0;
	REQUIRE(waitpid(pid, &status, 0) == pid);
	REQUIRE(WIFEXITED(status));
	return WEXITSTATUS(status);
}


int Run(const std::vector<std::string> &arguments)
{
	return ExitCode(Start(arguments));
}


void WriteText(const fs::path &path, const std::string &text)
{
	fs::create_directories(path.parent_path());
	std::ofstream{path} << text;
}


struct Tree
{
	explicit Tree(const char *name)
	    : root{fs::temp_directory_path() / ("jettison-cook-cli-" + std::to_string(getpid())) / name},
	      source{root / "source"}, output{root / "output"}
	{
		fs::remove_all(root);
		WriteText(source / "notes" / "read-me.txt", "Not cooked, copied.\n");
	}


	~Tree()
	{
		fs::remove_all(root);
	}


	Tree(const Tree &) = delete;


	Tree &operator=(const Tree &) = delete;


	fs::path root;
	fs::path source;
	fs::path output;
};
} // namespace


TEST_CASE("jettison_cook exits 0 once a tree is cooked")
{
	const Tree tree{"cooked"};
	CHECK(Run({tree.source.string(), tree.output.string()}) == 0);
	CHECK(fs::exists(tree.output / "notes" / "read-me.txt"));
}


TEST_CASE("jettison_cook exits 1 when a source is refused, after cooking the rest")
{
	const Tree tree{"refused"};
	WriteText(tree.source / "models" / "broken.gltf", "not a model");
	CHECK(Run({tree.source.string(), tree.output.string()}) == 1);
	CHECK(fs::exists(tree.output / "notes" / "read-me.txt"));
}


TEST_CASE("jettison_cook exits 1 for a source tree that is not there")
{
	const Tree tree{"missing"};
	CHECK(Run({(tree.root / "nowhere").string(), tree.output.string()}) == 1);
}


TEST_CASE("jettison_cook exits 2 for a command line it does not take")
{
	const Tree tree{"usage"};
	const std::string source = tree.source.string();
	const std::string output = tree.output.string();
	CHECK(Run({}) == Jettison::Core::kUsageExitCode);
	CHECK(Run({source}) == Jettison::Core::kUsageExitCode);
	CHECK(Run({source, output, "--other"}) == Jettison::Core::kUsageExitCode);
	CHECK(Run({source, output, "--watch", "extra"}) == Jettison::Core::kUsageExitCode);
	CHECK(!fs::exists(tree.output));
}


TEST_CASE("jettison_cook --watch exits 0 on SIGTERM")
{
	const Tree tree{"watch"};
	const pid_t pid = Start({tree.source.string(), tree.output.string(), "--watch"});
	const auto deadline = std::chrono::steady_clock::now() + kWatchTimeout;
	while (!fs::exists(tree.output / "notes" / "read-me.txt") &&
	       std::chrono::steady_clock::now() < deadline)
		std::this_thread::sleep_for(kWatchPoll);
	const bool cooked = fs::exists(tree.output / "notes" / "read-me.txt");
	kill(pid, SIGTERM);
	CHECK(ExitCode(pid) == 0);
	CHECK(cooked);
}
