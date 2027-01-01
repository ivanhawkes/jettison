#pragma once

#include <filesystem>
#include <optional>
#include <string>

#include <jettison/vfs/Pack.h>

namespace Jettison::Vfs
{
// One layer of the file system: a directory or a pack file (Pack.h) mapped under a virtual root.
// Later mounts shadow earlier ones path by path, which is how a mod overrides a base asset. Only
// the user mount is writable, and it is the last, so a file written is the file read back; a pack
// is read-only.
struct Mount
{
	std::string name;
	std::filesystem::path source;
	bool writable{false};

	// The key the source must be signed by, when set: FileSystem::AddMount refuses a directory, a
	// pack not signed, or one signed by another key.
	std::optional<PackKey> key{};

	// Mounted and not seen, until FileSystem::SetHidden shows it: a mod that is off, which may be
	// turned on as the game runs.
	bool hidden{false};
};
} // namespace Jettison::Vfs
