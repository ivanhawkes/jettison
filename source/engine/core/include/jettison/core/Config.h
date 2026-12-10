#pragma once

#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>

namespace Jettison::Core
{
// The user's settings: one map of values, read from and written to the user's settings file. Keys
// are dotted paths ("render.vsync", "audio.music"); in a file each segment is a level of a YAML map.
// Values are stored as text and read as the type asked for. What overrides a setting (a flag) and
// what stands in for a missing one (a default) is the caller's, at the read. Settings and keybindings
// are stored apart from saves (docs/persistence.md, "Settings apart from saves"); where the user file
// lives is the platform module's answer (Paths::config), not this class's.
//
// Not thread-safe: it is read and written on the main thread.
class Config
{
  public:
	// Whether the text is one segment of a key: letters, digits and underscores, at least one.
	static bool IsKeySegment(std::string_view segment);

	// Reads a YAML file over what the map already holds. A missing file is not an error; one that
	// cannot be checked or read, is malformed, or is not a map of maps and scalars throws naming the
	// path, and leaves the map as it was.
	void Load(const std::filesystem::path &path);

	// Throws std::invalid_argument for a key that is not dotted segments of letters, digits and
	// underscores, or that would make one of the keys both a value and a map ("render" and
	// "render.vsync"): the file format cannot hold that.
	void Set(std::string_view key, std::string value);

	void SetNumber(std::string_view key, double value);

	// Nothing if the map does not have the key.
	void Unset(std::string_view key);

	// The value in the type asked for. A value that does not read as that type is nullopt with a
	// warning, so a bad edit to the user file falls back to the caller's default.
	std::optional<std::string> GetString(std::string_view key) const;

	std::optional<double> GetNumber(std::string_view key) const;

	// "true" or "false" only.
	std::optional<bool> GetBool(std::string_view key) const;

	// Writes the map as YAML. Throws naming the path when it cannot be written.
	void Save(const std::filesystem::path &path) const;

  private:
	using Values = std::map<std::string, std::string, std::less<>>;

	template <typename T>
	std::optional<T> Find(
	    std::string_view key, std::string_view type, std::optional<T> (*parse)(std::string_view)) const;

	Values m_values;
};
} // namespace Jettison::Core
