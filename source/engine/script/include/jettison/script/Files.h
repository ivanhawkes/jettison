#pragma once

#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace Jettison::Script
{
// What a script's file imports do (docs/scripts.md, "Files of the mod's own"), given to the host by
// what has the player's folder (ScriptHost::KeepFilesBy). Each mod has a place of its own, by its
// mount's name; a name is checked by the host (IsFileName). Throws a std::exception, saying what, where
// a file is there and cannot be read or cannot be written.
class Files
{
  public:
	virtual ~Files() = default;

	// Writes it whole, in place of one of that name. False, with the reason logged, for one past what a
	// mod may have.
	virtual bool Write(
	    std::string_view mount, std::string_view name, std::span<const std::byte> bytes) = 0;

	virtual std::optional<std::vector<std::byte>> Read(
	    std::string_view mount, std::string_view name) const = 0;

	// Their names, in order.
	virtual std::vector<std::string> Names(std::string_view mount) const = 0;
};

// Whether a mod may name a file so: 1 to 64 letters, digits, spaces and "-_.()", beginning and ending
// with none of the last but a bracket, and no name that Windows keeps for itself.
bool IsFileName(std::string_view name);
} // namespace Jettison::Script
