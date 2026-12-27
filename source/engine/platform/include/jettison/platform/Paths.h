#pragma once

#include <filesystem>

namespace Jettison::Platform
{
// Where the engine reads and writes outside its asset tree, following the XDG base directory
// specification (0.8): user data (saves), configuration (settings, keybindings), state (logs,
// console history), and cache (what is made again where it is gone: the device's pipelines), each under
// an application name.
//
// Resolving touches nothing on disk. The specification has a writer create a directory that does
// not exist yet, with mode 0700, when it first writes there, so that is the writer's job.
struct Paths
{
	std::filesystem::path userData;
	std::filesystem::path config;
	std::filesystem::path state;
	std::filesystem::path cache;
};

// One of the directories of Paths.
enum class Directory
{
	UserData,
	Config,
	State,
	Cache
};

// The paths for applicationName, from the process environment. The name is one relative path
// component ("jettison", not "games/jettison"); anything else throws std::invalid_argument.
// Throws std::runtime_error naming the variable when HOME is needed and is not an absolute path.
Paths ResolvePaths(const std::filesystem::path &applicationName);

// One of them alone, as ResolvePaths resolves it, for a program that writes to only some: HOME is
// needed only when this directory's own variable is not an absolute path.
std::filesystem::path ResolvePath(Directory directory, const std::filesystem::path &applicationName);

// The running executable, resolved through /proc/self/exe. Throws std::filesystem::filesystem_error
// when /proc is not mounted.
std::filesystem::path ExecutablePath();
} // namespace Jettison::Platform
