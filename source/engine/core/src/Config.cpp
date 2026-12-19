#include <jettison/core/Config.h>

#include <yaml-cpp/yaml.h>

#include <algorithm>
#include <format>
#include <stdexcept>
#include <system_error>
#include <utility>
#include <vector>

#include <jettison/core/File.h>
#include <jettison/core/Log.h>
#include <jettison/core/Text.h>

namespace Jettison::Core
{
namespace
{
constexpr Category kConfigLog{"config"};


bool IsKeyCharacter(char character)
{
	return (character >= 'a' && character <= 'z') || (character >= 'A' && character <= 'Z') ||
	       (character >= '0' && character <= '9') || character == '_';
}


// The one rule for a key, which the loader and Set both apply: dotted segments, none empty, of
// letters, digits and underscores. It is what lets a key be a path through nested YAML maps and
// come back from the file as the same key.
bool IsValidKey(std::string_view key)
{
	if (key.empty() || key.front() == '.' || key.back() == '.')
		return false;
	char previous = '\0';
	for (const char character : key)
	{
		if (character == '.' ? previous == '.' : !IsKeyCharacter(character))
			return false;
		previous = character;
	}
	return true;
}


// Whether one of the two keys is a map the other is a value in: "render" and "render.vsync".
bool IsPrefixPath(std::string_view shorter, std::string_view longer)
{
	return longer.size() > shorter.size() && longer.starts_with(shorter) &&
	       longer[shorter.size()] == '.';
}


// The one place a value enters the map, so Set and Load refuse the same keys.
void Insert(
    std::map<std::string, std::string, std::less<>> &values, std::string_view key, std::string value)
{
	if (!IsValidKey(key))
		throw std::invalid_argument{std::format("Config: '{}' is not a valid key", key)};
	for (const auto &[existing, existingValue] : values)
	{
		if (IsPrefixPath(existing, key) || IsPrefixPath(key, existing))
			throw std::invalid_argument{
			    std::format("Config: '{}' and '{}' cannot both hold values", key, existing)};
	}
	values.insert_or_assign(std::string{key}, std::move(value));
}


std::optional<std::string> ParseString(std::string_view text)
{
	return std::string{text};
}


[[noreturn]] void ThrowMalformed(const std::filesystem::path &path, const std::string &reason)
{
	throw std::runtime_error{std::format("Config {}: {}", path.string(), reason)};
}


// Flattens a YAML map into dotted keys. Anything other than maps and scalars is not a setting.
void Flatten(
    const YAML::Node &node, const std::string &prefix, const std::filesystem::path &path,
    std::map<std::string, std::string, std::less<>> &into)
{
	for (const auto &entry : node)
	{
		const auto name = entry.first.as<std::string>();
		const std::string key = prefix.empty() ? name : std::format("{}.{}", prefix, name);
		if (name.find('.') != std::string::npos || !IsValidKey(key))
			ThrowMalformed(path, std::format("'{}' is not a valid key", key));
		if (entry.second.IsMap())
			Flatten(entry.second, key, path, into);
		else if (entry.second.IsScalar())
			into.insert_or_assign(key, entry.second.Scalar());
		else
			ThrowMalformed(path, std::format("'{}' is not a value or a map of values", key));
	}
}
} // namespace


void Config::Load(const std::filesystem::path &path)
{
	// Missing is nothing to load. Unreadable is not: a settings file the user cannot see would be
	// replaced by the next save.
	std::error_code error;
	if (!std::filesystem::exists(path, error))
	{
		if (error)
			ThrowMalformed(path, error.message());
		return;
	}

	// Into a copy, so a file that fails part of the way through leaves the map as it was.
	Values merged = m_values;
	try
	{
		// Read whole first: yaml-cpp can take a file whose first read fails for an empty one.
		const YAML::Node root = YAML::Load(ReadTextFile(path));
		if (root.IsNull())
			return; // An empty file is nothing to load.
		if (!root.IsMap())
			ThrowMalformed(path, "the top level is not a map");
		Values loaded;
		Flatten(root, "", path, loaded);
		for (auto &[key, value] : loaded)
			Insert(merged, key, std::move(value));
	}
	catch (const YAML::Exception &exception)
	{
		ThrowMalformed(path, exception.what());
	}
	catch (const std::invalid_argument &exception)
	{
		ThrowMalformed(path, exception.what());
	}
	m_values = std::move(merged);
}


bool Config::IsKeySegment(std::string_view segment)
{
	return !segment.empty() && std::ranges::all_of(segment, IsKeyCharacter);
}


void Config::Set(std::string_view key, std::string value)
{
	Insert(m_values, key, std::move(value));
}


void Config::SetNumber(std::string_view key, double value)
{
	// std::format's default for a double is the shortest text that reads back as the same value.
	Set(key, std::format("{}", value));
}


void Config::Unset(std::string_view key)
{
	if (const auto entry = m_values.find(key); entry != m_values.end())
		m_values.erase(entry);
}


template <typename T>
std::optional<T> Config::Find(
    std::string_view key, std::string_view type, std::optional<T> (*parse)(std::string_view)) const
{
	const auto entry = m_values.find(key);
	if (entry == m_values.end())
		return std::nullopt;
	if (auto value = parse(entry->second))
		return value;
	Log(Severity::Warning, kConfigLog, "'{}' is '{}', which is not a {}; using the default", key,
	    entry->second, type);
	return std::nullopt;
}


std::optional<std::string> Config::GetString(std::string_view key) const
{
	return Find<std::string>(key, "string", ParseString);
}


std::optional<double> Config::GetNumber(std::string_view key) const
{
	return Find<double>(key, "number", ParseNumber<double>);
}


std::optional<bool> Config::GetBool(std::string_view key) const
{
	return Find<bool>(key, "bool", ParseSwitch);
}


void Config::Save(const std::filesystem::path &path) const
{
	// The keys come out of the map sorted, and every character a key may hold sorts after '.', so
	// the keys under one map are adjacent: the emitter opens a map when a key enters it and closes
	// it when the next key leaves it. Insert has refused any key that would need one segment to be
	// a value and a map at once.
	YAML::Emitter emitter;
	emitter << YAML::BeginMap;
	std::vector<std::string_view> open;
	for (const auto &[key, value] : m_values)
	{
		std::vector<std::string_view> segments;
		for (std::string_view rest = key;;)
		{
			const auto dot = rest.find('.');
			segments.push_back(rest.substr(0, dot));
			if (dot == std::string_view::npos)
				break;
			rest.remove_prefix(dot + 1);
		}

		std::size_t shared = 0;
		while (shared < open.size() && shared + 1 < segments.size() && open[shared] == segments[shared])
			++shared;
		for (; open.size() > shared; open.pop_back())
			emitter << YAML::EndMap;
		for (; open.size() + 1 < segments.size(); open.push_back(segments[open.size()]))
			emitter << YAML::Key << std::string{segments[open.size()]} << YAML::Value << YAML::BeginMap;
		emitter << YAML::Key << std::string{segments.back()} << YAML::Value << value;
	}
	for (; !open.empty(); open.pop_back())
		emitter << YAML::EndMap;
	emitter << YAML::EndMap;
	if (!emitter.good())
		throw std::runtime_error{std::format("Config {}: {}", path.string(), emitter.GetLastError())};

	try
	{
		WriteFileDurably(path, std::string{emitter.c_str()} + '\n');
	}
	catch (const std::runtime_error &error)
	{
		throw std::runtime_error{std::format("Config: {}", error.what())};
	}
}
} // namespace Jettison::Core
