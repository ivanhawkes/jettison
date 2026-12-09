#pragma once

#include <cstddef>
#include <filesystem>
#include <span>
#include <string_view>

namespace Jettison::Test
{
// A directory of the run's own, <temp>/jettison-<name>-<process ID>, made empty when this is made and
// removed when it goes, so a suite's files are its own and a run leaves none behind. Two at once need
// different names.
class Scratch
{
  public:
	explicit Scratch(std::string_view name);

	~Scratch();

	Scratch(const Scratch &) = delete;

	Scratch &operator=(const Scratch &) = delete;

	const std::filesystem::path &Directory() const;

	std::filesystem::path Path(const std::filesystem::path &relative) const;

	// Writes the file at the relative path whole, in place, over what was there, making the
	// directories above it; its path. Throws std::runtime_error naming it when it cannot be written.
	std::filesystem::path Put(const std::filesystem::path &relative, std::string_view contents) const;

	// The same for bytes.
	std::filesystem::path Put(
	    const std::filesystem::path &relative, std::span<const std::byte> bytes) const;

	// Removes the file at the relative path, if it is there.
	void Remove(const std::filesystem::path &relative) const;

  private:
	std::filesystem::path m_directory;
};
} // namespace Jettison::Test
